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
 void _validate(bool) {copy_info();}
 void getRequests(const Box& box,const ChannelSet& channels,int count,RequestOutput&)const {
  input0().request(box,channels,count);
  ChannelSet requested(channels); requested += Mask_RGB;
  for(int i=0;i<node_inputs();++i) if(input(i)) input(i)->request(input(i)->info().format(),requested,count);
 }
 void renderStripe(ImagePlane& plane) {
  std::lock_guard<std::mutex> lock(mutex_);
  if(aborted()||cancelled())return;
  try {
   const Box bounds=info().format(); const int w=bounds.w(),h=bounds.h();
   std::vector<float> images[3];
   for(int i=0;i<3;++i) {
    Iop* in=dynamic_cast<Iop*>(input(i)); if(!in)continue;
    if(!in->tryValidate(true))throw std::runtime_error("Input validation failed");
    const Box format=in->info().format();
    if(format.x()!=bounds.x()||format.y()!=bounds.y()||format.r()!=bounds.r()||format.t()!=bounds.t())
     throw std::runtime_error("Guide format differs from beauty; add a Reformat before the guide input");
    ImagePlane src(bounds,false,Mask_RGB,3); in->fetchPlane(src);
    images[i].resize(size_t(w)*h*3);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)for(int c=0;c<3;++c)
     images[i][(size_t(y)*w+x)*3+c]=src.readable()[c*src.chanStride()+y*src.rowStride()+x];
   }
   ion::Settings settings; settings.quality=static_cast<ion::Quality>(quality_);
   const oidn::DeviceType types[]={oidn::DeviceType::Default,oidn::DeviceType::CPU,oidn::DeviceType::SYCL,oidn::DeviceType::CUDA,oidn::DeviceType::HIP,oidn::DeviceType::Metal};
   if(device_<0||device_>5||quality_<0||quality_>2)throw std::runtime_error("Invalid device or quality selection");
   settings.device=types[device_]; settings.hdr=hdr_;settings.mix=float(mix_);
   settings.residual=residual_;settings.threads=threads_;settings.memoryMB=memory_;
   settings.prefilter=guidance_==0;settings.cleanAux=guidance_==1;
   auto result=ion::denoise(w,h,images[0],images[1],images[2],settings,[&]{return aborted()||cancelled();});
   // Fetch all requested original channels so alpha and arbitrary AOVs survive.
   ImagePlane original(plane.bounds(),false,plane.channels(),plane.channels().size());
   input0().fetchPlane(original);
   int c=0;
   foreach(z,plane.channels()) {
    const int rgb=z==Chan_Red?0:z==Chan_Green?1:z==Chan_Blue?2:-1;
    for(int y=plane.bounds().y();y<plane.bounds().t();++y)for(int x=plane.bounds().x();x<plane.bounds().r();++x) {
     const size_t src=size_t(y-bounds.y())*w+(x-bounds.x());
     plane.writable()[c*plane.chanStride()+(y-plane.bounds().y())*plane.rowStride()+x-plane.bounds().x()]=
      rgb>=0 && x>=bounds.x() && x<bounds.r() && y>=bounds.y() && y<bounds.t()?result[src*3+rgb]:original.readable()[c*original.chanStride()+(y-plane.bounds().y())*original.rowStride()+x-plane.bounds().x()];
    }
    ++c;
   }
  }catch(const std::exception& e){if(!aborted()&&!cancelled())error("Intel OIDN: %s",e.what());}
 }
};
Iop* build(Node* n){return new IntelOIDN(n);}
const Iop::Description description("IntelOIDNDenoise","Filter/Intel OIDN Denoise",build);
}
