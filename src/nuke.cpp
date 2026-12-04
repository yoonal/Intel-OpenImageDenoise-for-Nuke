// Derived from NukeCGDenoiser, Copyright (c) 2021-2026 Mateusz Wojt (MIT).
#include <DDImage/PlanarIop.h>
#include <DDImage/Knobs.h>
#include <DDImage/Knob.h>
#include <DDImage/Interest.h>
#include "core.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
using namespace DD::Image;
namespace {
const char* qualities[]={"Fast preview","Balanced","High quality",nullptr};
const char* devices[]={"Auto","CPU","Intel GPU (SYCL)","NVIDIA GPU (CUDA)","AMD GPU (HIP)","Apple GPU (Metal)",nullptr};
const char* guidance[]={"Prefilter noisy guides","Guides already clean","Use guides directly",nullptr};
class IntelOIDN : public PlanarIop {
 int quality_=2,device_=0,guidance_=0,threads_=0,memory_=0;
 int temporal_radius_=0,temporal_search_=2;
 bool hdr_=true,residual_=false,auto_guides_=true;
 double mix_=1.,temporal_strength_=0.75,temporal_threshold_=0.15;
 ChannelSet albedo_channels_=Mask_None,normal_channels_=Mask_None;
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
  Divider(f,"Denoise");
  Enumeration_knob(f,&quality_,qualities,"quality","Quality");
  Bool_knob(f,&hdr_,"hdr","HDR / scene linear");
  Double_knob(f,&mix_,"mix","Denoise mix"); SetRange(f,0,1);
  Bool_knob(f,&residual_,"residual","Show removed noise");
  Tooltip(f,"Signed original minus denoised RGB, independent of mix. Alpha passes through.");

  Divider(f,"Guides (Albedo / Normal)");
  Bool_knob(f,&auto_guides_,"auto_guides","Auto-detect EXR guides");
  Tooltip(f,"When albedo/normal inputs are unconnected, automatically look for EXR layers such as denoise_albedo/albedo and N/normal.");
  Input_ChannelSet_knob(f,&albedo_channels_,0,"albedo_layer","Albedo layer");
  Tooltip(f,"Optional albedo layer from beauty pipe when the albedo input is unconnected.");
  Input_ChannelSet_knob(f,&normal_channels_,0,"normal_layer","Normal layer");
  Tooltip(f,"Optional normal layer from beauty pipe when the normal input is unconnected.");
  Enumeration_knob(f,&guidance_,guidance,"guidance","Guide processing");
  Tooltip(f,"Connect optional albedo and normal inputs, or select/auto-detect EXR layers. Normal requires albedo.");

  Divider(f,"Temporal Stabilization");
  Int_knob(f,&temporal_radius_,"temporal_radius","Temporal radius"); SetRange(f,0,2);
  Tooltip(f,"0 = single frame; 1 = 3 frames (t-1..t+1); 2 = 5 frames (t-2..t+2). Stabilizes sequence flicker and improves detail even without albedo/normal.");
  Double_knob(f,&temporal_strength_,"temporal_strength","Temporal strength"); SetRange(f,0,1);
  Tooltip(f,"Blend weight of multi-frame temporal stabilization before OIDN spatial denoising.");
  Double_knob(f,&temporal_threshold_,"temporal_threshold","Anti-ghosting threshold"); SetRange(f,0.01,0.5);
  Tooltip(f,"Motion/occlusion rejection sensitivity. Lower values prevent ghosting more strictly.");
  Int_knob(f,&temporal_search_,"temporal_search","Motion search radius"); SetRange(f,0,4);
  Tooltip(f,"Patch search radius in pixels across adjacent frames.");

  Divider(f,"Performance");
  Enumeration_knob(f,&device_,devices,"device","Compute device");
  Tooltip(f,"An unavailable device reports an error. No silent fallback. GPU backends require matching OIDN modules and drivers.");
  Int_knob(f,&threads_,"threads","CPU threads");
  Tooltip(f,"0 uses OIDN automatic thread selection.");
  Int_knob(f,&memory_,"memory_mb","OIDN memory target (MB)");
  Tooltip(f,"0 keeps the OIDN default. This is not a limit on total Nuke memory.");
 }
 int split_input(int n)const {
  return (n==0 && temporal_radius_>0) ? (1+2*std::clamp(temporal_radius_,0,2)) : 1;
 }
 const OutputContext& inputContext(int n,int offset,OutputContext& context)const {
  context=outputContext();
  if(n==0 && temporal_radius_>0 && offset>0) {
   const int r=std::clamp(temporal_radius_,0,2);
   const int delta=(offset<=r) ? (offset-r-1) : (offset-r);
   context.setFrame(outputContext().frame()+delta);
  }
  return context;
 }
 void _validate(bool for_real) {
  copy_info();
  for(int k=1;k<split_input(0);++k) {
   if(Iop* in=dynamic_cast<Iop*>(Op::input(0,k))) in->validate(for_real);
  }
  for(int i=1;i<node_inputs();++i) {
   if(Iop* in=dynamic_cast<Iop*>(Op::input(i,0))) in->validate(for_real);
  }
 }
 void getRequests(const Box& box,const ChannelSet& channels,int count,RequestOutput&)const {
  if(!input(0))return;
  input0().request(box,channels,count);
  ChannelSet requested(channels); requested += Mask_RGB;
  if(auto_guides_) requested += input0().channels();
  else { requested += albedo_channels_; requested += normal_channels_; }
  for(int k=0;k<split_input(0);++k) {
   if(Iop* in=dynamic_cast<Iop*>(Op::input(0,k))) in->request(in->info().format(),k==0?requested:(channels+Mask_RGB),count);
  }
  for(int i=1;i<node_inputs();++i) {
   if(Iop* in=dynamic_cast<Iop*>(Op::input(i,0))) in->request(in->info().format(),channels+Mask_RGB,count);
  }
 }
 static ChannelSet findLayerByNames(const ChannelSet& available,const char* const* names,int count) {
  for(int i=0;i<count;++i) {
   const std::string prefix=std::string(names[i])+".";
   ChannelSet match(Mask_None);
   foreach(z,available) {
    const char* cname=getName(z);
    if(cname && std::strncmp(cname,prefix.c_str(),prefix.size())==0) match += z;
   }
   if(match.size()>=3) return match;
  }
  return Mask_None;
 }
 Hash computeCacheKey(const Box& bounds)const {
  Hash h;
  const int splits=split_input(0);
  h.append(splits);
  for(int k=0;k<splits;++k) {
   if(Iop* in=dynamic_cast<Iop*>(Op::input(0,k))) { h.append(true); h.append(in->hash().value()); }
   else h.append(false);
  }
  for(int i=1;i<3;++i) {
   if(Iop* in=dynamic_cast<Iop*>(Op::input(i,0))) { h.append(true); h.append(in->hash().value()); }
   else h.append(false);
  }
  h.append(bounds.x()); h.append(bounds.y()); h.append(bounds.r()); h.append(bounds.t());
  h.append(quality_); h.append(device_); h.append(guidance_);
  h.append(threads_); h.append(memory_); h.append(hdr_); h.append(residual_); h.append(mix_);
  h.append(auto_guides_);
  foreach(z,albedo_channels_) h.append(int(z));
  h.append(-1);
  foreach(z,normal_channels_) h.append(int(z));
  h.append(temporal_radius_); h.append(temporal_strength_); h.append(temporal_threshold_); h.append(temporal_search_);
  return h;
 }
 void renderStripe(ImagePlane& plane) {
  std::lock_guard<std::mutex> lock(mutex_);
  if(aborted()||cancelled()||!input(0))return;
  try {
   const Box bounds=info().format(); const int w=bounds.w(),h=bounds.h();
   const Hash key=computeCacheKey(bounds);
   if(cached_hash_!=key || cached_bounds_!=bounds || cached_result_.size()!=size_t(w)*h*3) {
    auto fetchChannels=[&](Iop* in,const ChannelSet& chans,std::vector<float>& dstBuf,bool strictFormat) -> bool {
     if(!in || chans.empty()) return false;
     const Box format=in->info().format();
     if(format.x()!=bounds.x()||format.y()!=bounds.y()||format.r()!=bounds.r()||format.t()!=bounds.t()) {
      if(strictFormat) throw std::runtime_error("Guide format differs from beauty; add a Reformat before the guide input");
      return false;
     }
     ChannelSet picked(Mask_None);
     Channel chArr[3]={Chan_Black,Chan_Black,Chan_Black};
     int nCh=0;
     foreach(z,chans) {
      if(nCh<3) { chArr[nCh++]=z; picked += z; }
     }
     if(nCh<3) return false;
     ImagePlane src(bounds,false,picked,3); in->fetchPlane(src);
     if(aborted()||cancelled()||!src.readable()) return false;
     const Box sb=src.bounds();
     const int64_t cs=src.chanStride(),rs=src.rowStride(),xs=src.colStride();
     const int chIdx[3]={src.chanNo(chArr[0]),src.chanNo(chArr[1]),src.chanNo(chArr[2])};
     if(chIdx[0]<0||chIdx[1]<0||chIdx[2]<0) {
      if(strictFormat) throw std::runtime_error("Input is missing required channels");
      return false;
     }
     dstBuf.assign(size_t(w)*h*3,0.f);
     for(int y=bounds.y();y<bounds.t();++y) {
      if(y<sb.y()||y>=sb.t())continue;
      for(int x=bounds.x();x<bounds.r();++x) {
       if(x<sb.x()||x>=sb.r())continue;
       const size_t dst=(size_t(y-bounds.y())*w+(x-bounds.x()))*3;
       const int sy=y-sb.y(),sx=x-sb.x();
       for(int c=0;c<3;++c)
        dstBuf[dst+c]=src.readable()[chIdx[c]*cs+sy*rs+sx*xs];
      }
     }
     return true;
    };
    Iop* beautyIn=dynamic_cast<Iop*>(Op::input(0,0));
    std::vector<float> images[3];
    if(!fetchChannels(beautyIn,Mask_RGB,images[0],true)) return;
    Iop* albedoIn=dynamic_cast<Iop*>(Op::input(1,0));
    if(albedoIn) {
     fetchChannels(albedoIn,Mask_RGB,images[1],true);
    } else if(!albedo_channels_.empty()) {
     fetchChannels(beautyIn,albedo_channels_,images[1],false);
    } else if(auto_guides_ && beautyIn) {
     static const char* const kAlbedoNames[]={"denoise_albedo","albedo","diffuse_albedo","DenoiseAlbedo","DiffuseAlbedo","Albedo"};
     ChannelSet autoA=findLayerByNames(beautyIn->channels(),kAlbedoNames,6);
     if(!autoA.empty()) fetchChannels(beautyIn,autoA,images[1],false);
    }
    Iop* normalIn=dynamic_cast<Iop*>(Op::input(2,0));
    if(normalIn) {
     fetchChannels(normalIn,Mask_RGB,images[2],true);
    } else if(!images[1].empty()) {
     if(!normal_channels_.empty()) {
      fetchChannels(beautyIn,normal_channels_,images[2],false);
     } else if(auto_guides_ && beautyIn) {
      static const char* const kNormalNames[]={"N","normal","Normal","denoise_normal","DenoiseNormal","world_normal","WorldNormal"};
      ChannelSet autoN=findLayerByNames(beautyIn->channels(),kNormalNames,7);
      if(!autoN.empty()) fetchChannels(beautyIn,autoN,images[2],false);
     }
    }
    if(aborted()||cancelled()) return;
    if(temporal_radius_>0 && temporal_strength_>0.) {
     const int splits=split_input(0);
     std::vector<std::vector<float>> neighborBufs;
     neighborBufs.reserve(splits>1 ? splits-1 : 0);
     for(int k=1;k<splits;++k) {
      std::vector<float> buf;
      if(fetchChannels(dynamic_cast<Iop*>(Op::input(0,k)),Mask_RGB,buf,false))
       neighborBufs.push_back(std::move(buf));
      if(aborted()||cancelled()) return;
     }
     if(!neighborBufs.empty()) {
      std::vector<const std::vector<float>*> framePtrs;
      framePtrs.push_back(&images[0]);
      for(const auto& b : neighborBufs) framePtrs.push_back(&b);
      ion::TemporalSettings ts;
      ts.radius=std::clamp(temporal_radius_,0,2);
      ts.strength=float(temporal_strength_);
      ts.threshold=float(temporal_threshold_);
      ts.searchRadius=std::clamp(temporal_search_,0,4);
      images[0]=ion::temporalStabilize(w,h,framePtrs,0,ts,[&]{return aborted()||cancelled();});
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
const Iop::Description description("IntelOIDNDenoise","Custom/Intel OIDN Denoise",build);
}
