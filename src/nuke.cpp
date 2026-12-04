// Derived from NukeCGDenoiser, Copyright (c) 2021-2026 Mateusz Wojt (MIT).
#include <DDImage/PlanarIop.h>
#include <DDImage/Knobs.h>
#include <DDImage/Knob.h>
#include <DDImage/Interest.h>
#include "core.h"
#include <mutex>
using namespace DD::Image;
namespace {
const char* qualities[]={"Fast preview","Balanced","High quality",nullptr};
const char* devices[]={"Auto","CPU","Intel GPU (SYCL)","NVIDIA GPU (CUDA)","AMD GPU (HIP)","Apple GPU (Metal)",nullptr};
const char* guidance[]={"Prefilter noisy guides","Guides already clean","Use guides directly",nullptr};
class IntelOIDN : public PlanarIop {
 int quality_=2,device_=0,guidance_=0,threads_=0,memory_=0;
 bool hdr_=true,residual_=false;
 double mix_=1.;
 std::mutex mutex_;
 Hash cached_hash_;
 Box cached_bounds_;
 std::vector<float> cached_result_;
public:
 IntelOIDN(Node* n):PlanarIop(n){}
 int minimum_inputs()const{return 1;}
 int maximum_inputs()const{return 3;}
 PackedPreference packedPreference()const{return ePackedPreferenceUnpacked;}
 bool useStripes()const{return false;}
 bool renderFullPlanes()const{return true;}
 const char* input_label(int n,char*)const{return n==0?"beauty":n==1?"albedo":"normal";}
 const char* Class()const{return "IntelOIDNDenoise";}
 const char* node_help()const{return "OIDN 2.5.1 spatial CG denoising. Connect scene-linear, unpremultiplied RGB; optional linear albedo and signed normals. Alpha and other channels pass through. No temporal denoising.";}
 void knobs(Knob_Callback f) {
  Enumeration_knob(f,&quality_,qualities,"quality","Quality");
  Bool_knob(f,&hdr_,"hdr","HDR / scene linear");
  Double_knob(f,&mix_,"mix","Denoise mix"); SetRange(f,0,1);
  Bool_knob(f,&residual_,"residual","Show removed noise");
  Tooltip(f,"Signed original minus denoised RGB, independent of mix. Alpha passes through.");
  Tab_knob(f,"Guides");
  Enumeration_knob(f,&guidance_,guidance,"guidance","Guide processing");
  Tooltip(f,"Connect optional albedo and normal inputs at the beauty format. Normal requires albedo. Prefilter is recommended for noisy render passes.");
  Tab_knob(f,"Performance");
  Enumeration_knob(f,&device_,devices,"device","Compute device");
  Tooltip(f,"An unavailable device reports an error. No silent fallback. GPU backends require matching OIDN modules and drivers.");
  Int_knob(f,&threads_,"threads","CPU threads");
  Tooltip(f,"0 uses OIDN automatic thread selection.");
  Int_knob(f,&memory_,"memory_mb","OIDN memory target (MB)");
  Tooltip(f,"0 keeps the OIDN default. This is not a limit on total Nuke memory.");
 }
 void _validate(bool for_real) {
  copy_info();
  for(int i=1;i<node_inputs();++i) {
   if(Iop* in=dynamic_cast<Iop*>(input(i))) in->validate(for_real);
  }
 }
 void getRequests(const Box& box,const ChannelSet& channels,int count,RequestOutput&)const {
  if(!input(0))return;
  input0().request(box,channels,count);
  ChannelSet requested(channels); requested += Mask_RGB;
  for(int i=0;i<node_inputs();++i) if(input(i)) input(i)->request(input(i)->info().format(),requested,count);
 }
 Hash computeCacheKey(const Box& bounds)const {
  Hash h;
  for(int i=0;i<3;++i) {
   if(Iop* in=dynamic_cast<Iop*>(input(i))) { h.append(true); h.append(in->hash().value()); }
   else h.append(false);
  }
  h.append(bounds.x()); h.append(bounds.y()); h.append(bounds.r()); h.append(bounds.t());
  h.append(quality_); h.append(device_); h.append(guidance_);
  h.append(threads_); h.append(memory_); h.append(hdr_); h.append(residual_); h.append(mix_);
  return h;
 }
 void renderStripe(ImagePlane& plane) {
  std::lock_guard<std::mutex> lock(mutex_);
  if(aborted()||cancelled()||!input(0))return;
  try {
   const Box bounds=info().format(); const int w=bounds.w(),h=bounds.h();
   const Hash key=computeCacheKey(bounds);
   if(cached_hash_!=key || cached_bounds_!=bounds || cached_result_.size()!=size_t(w)*h*3) {
    std::vector<float> images[3];
    for(int i=0;i<3;++i) {
     Iop* in=dynamic_cast<Iop*>(input(i)); if(!in)continue;
     const Box format=in->info().format();
     if(format.x()!=bounds.x()||format.y()!=bounds.y()||format.r()!=bounds.r()||format.t()!=bounds.t())
      throw std::runtime_error("Guide format differs from beauty; add a Reformat before the guide input");
     ImagePlane src(bounds,false,Mask_RGB,3); in->fetchPlane(src);
     if(aborted()||cancelled()||!src.readable())return;
     const Box sb=src.bounds();
     const int64_t cs=src.chanStride(),rs=src.rowStride(),xs=src.colStride();
     const int cr=src.chanNo(Chan_Red),cg=src.chanNo(Chan_Green),cb=src.chanNo(Chan_Blue);
     if(cr<0||cg<0||cb<0)throw std::runtime_error("Input is missing RGB channels");
     const int chIdx[3]={cr,cg,cb};
     images[i].assign(size_t(w)*h*3,0.f);
     for(int y=bounds.y();y<bounds.t();++y) {
      if(y<sb.y()||y>=sb.t())continue;
      for(int x=bounds.x();x<bounds.r();++x) {
       if(x<sb.x()||x>=sb.r())continue;
       const size_t dst=(size_t(y-bounds.y())*w+(x-bounds.x()))*3;
       const int sy=y-sb.y(),sx=x-sb.x();
       for(int c=0;c<3;++c)
        images[i][dst+c]=src.readable()[chIdx[c]*cs+sy*rs+sx*xs];
      }
     }
    }
    ion::Settings settings; settings.quality=static_cast<ion::Quality>(quality_);
    const oidn::DeviceType types[]={oidn::DeviceType::Default,oidn::DeviceType::CPU,oidn::DeviceType::SYCL,oidn::DeviceType::CUDA,oidn::DeviceType::HIP,oidn::DeviceType::Metal};
    if(device_<0||device_>5||quality_<0||quality_>2)throw std::runtime_error("Invalid device or quality selection");
    settings.device=types[device_]; settings.hdr=hdr_;settings.mix=float(mix_);
    settings.residual=residual_;settings.threads=threads_;settings.memoryMB=memory_;
    settings.prefilter=guidance_==0;settings.cleanAux=guidance_==1;
    cached_result_=ion::denoise(w,h,images[0],images[1],images[2],settings,[&]{return aborted()||cancelled();});
    cached_hash_=key;
    cached_bounds_=bounds;
   }
   // Fetch all requested original channels so alpha and arbitrary AOVs survive.
   plane.makeWritable();
   if(!plane.writable())return;
   ImagePlane original(plane.bounds(),false,plane.channels(),plane.channels().size());
   input0().fetchPlane(original);
   if(aborted()||cancelled())return;
   const bool hasOrig=original.readable()!=nullptr && original.bounds()==plane.bounds();
   const int64_t pcs=plane.chanStride(),prs=plane.rowStride(),pxs=plane.colStride();
   const int64_t ocs=original.chanStride(),ors=original.rowStride(),oxs=original.colStride();
   foreach(z,plane.channels()) {
    const int pc=plane.chanNo(z);
    if(pc<0)continue;
    const int oc=hasOrig ? original.chanNo(z) : -1;
    const int rgb=z==Chan_Red?0:z==Chan_Green?1:z==Chan_Blue?2:-1;
    for(int y=plane.bounds().y();y<plane.bounds().t();++y)for(int x=plane.bounds().x();x<plane.bounds().r();++x) {
     const int py=y-plane.bounds().y(),px=x-plane.bounds().x();
     const size_t src=size_t(y-bounds.y())*w+(x-bounds.x());
     const bool inBounds=rgb>=0 && x>=bounds.x() && x<bounds.r() && y>=bounds.y() && y<bounds.t();
     float val=inBounds ? cached_result_[src*3+rgb] : (oc>=0 ? original.readable()[oc*ocs+py*ors+px*oxs] : 0.f);
     plane.writable()[pc*pcs+py*prs+px*pxs]=val;
    }
   }
  }catch(const std::exception& e){if(!aborted()&&!cancelled())error("Intel OIDN: %s",e.what());}
 }
};
Iop* build(Node* n){return new IntelOIDN(n);}
const Iop::Description description("IntelOIDNDenoise","Filter/Intel OIDN Denoise",build);
}
