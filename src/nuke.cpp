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
#include <set>
#include <string>
#include <unordered_map>
using namespace DD::Image;
namespace {
const char* qualities[]={"Fast preview","Balanced","High quality",nullptr};
const char* aovModes[]={"Beauty (RGB) only","Selected AOV(s)","Arnold + Karma AOVs (auto)","All color layers (exclude utility)",nullptr};
const char* devices[]={"Auto","CPU","Intel GPU (SYCL)","NVIDIA GPU (CUDA)","AMD GPU (HIP)","Apple GPU (Metal)",nullptr};
const char* guidance[]={"Prefilter noisy guides","Guides already clean","Use guides directly",nullptr};
class IntelOIDN : public PlanarIop {
 int quality_=2,aov_mode_=0,device_=0,guidance_=0,threads_=0,memory_=0;
 int temporal_radius_=0,temporal_search_=2;
 bool hdr_=true,residual_=false,auto_guides_=true;
 double mix_=1.,temporal_strength_=0.75,temporal_threshold_=0.15;
 ChannelSet albedo_channels_=Mask_None,normal_channels_=Mask_None;
 std::string aov_list_="rgba";
 std::mutex mutex_;
 Hash cached_hash_;
 Box cached_bounds_;
 std::unordered_map<int,std::vector<float>> cached_channels_;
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
  Enumeration_knob(f,&aov_mode_,aovModes,"aov_mode","Denoise layers");
  Tooltip(f,"Beauty only, custom multi-select AOV(s), automatic Arnold & Karma AOVs, or all color layers.");
  String_knob(f,&aov_list_,"aov_list","AOV(s)");
  Tooltip(f,"Comma-separated layer names for Selected AOV(s) mode (e.g. rgba, diffuse_indirect, specular_indirect). Utility/data layers are skipped.");
  PyScript_knob(f,"import nuke; _fn = getattr(nuke, '_intel_oidn_pick_aovs', None); _fn(nuke.thisNode()) if _fn else nuke.message('IntelOIDN menu helper not loaded.')","pick_aovs","Select AOV(s)...");
  ClearFlags(f,Knob::STARTLINE);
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
  if(auto_guides_ || aov_mode_>=1) requested += input0().channels();
  else { requested += albedo_channels_; requested += normal_channels_; }
  for(int k=0;k<split_input(0);++k) {
   if(Iop* in=dynamic_cast<Iop*>(Op::input(0,k))) in->request(in->info().format(),k==0?requested:(channels+requested),count);
  }
  for(int i=1;i<node_inputs();++i) {
   if(Iop* in=dynamic_cast<Iop*>(Op::input(i,0))) in->request(in->info().format(),channels+Mask_RGB,count);
  }
 }
 static std::string toLower(const char* s) {
  std::string out;
  if(!s) return out;
  for(;*s;++s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*s))));
  return out;
 }
 static std::string layerOf(Channel z) {
  if(z==Chan_Red||z==Chan_Green||z==Chan_Blue) return "rgba";
  const char* cname=getName(z);
  if(!cname) return "";
  const char* dot=std::strrchr(cname,'.');
  return dot ? std::string(cname,dot-cname) : std::string(cname);
 }
 static bool isUtilityLayer(const std::string& lower) {
  static const char* const kExact[]={"n","p","pref","z","pz","nn","vn","ng","ns","dpdu","dpdv","id","uv","st","a","alpha","mask","holdout","depth","normal","motion","velocity","forward","backward"};
  for(const char* e : kExact) if(lower==e) return true;
  static const char* const kSub[]={"albedo","crypto","depth","normal","variance","sample","opacity","motion","velocity"};
  for(const char* sub : kSub) if(lower.find(sub)!=std::string::npos) return true;
  return false;
 }
 static bool isArnoldOrKarmaAov(const std::string& lower) {
  if(isUtilityLayer(lower)) return false;
  if(lower=="rgba"||lower=="rgb"||lower=="c"||lower=="direct"||lower=="indirect"||lower=="emission"||lower=="emit"||lower=="background"||lower=="subsurface"||lower=="reflect"||lower=="refract") return true;
  static const char* const kPrefixes[]={"rgba_","rgb_","c_","diffuse","specular","coat","transmission","sss","sheen","volume","reflect","refract","direct_","indirect_","light_","lpe_","beauty"};
  for(const char* p : kPrefixes) if(lower.rfind(p,0)==0) return true;
  return false;
 }
 static ChannelSet findLayerByNames(const ChannelSet& available,const char* const* names,int count) {
  for(int i=0;i<count;++i) {
   const std::string prefix=toLower(names[i])+".";
   ChannelSet match(Mask_None);
   foreach(z,available) {
    const std::string lname=toLower(getName(z));
    if(lname.rfind(prefix,0)==0) match += z;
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
  h.append(aov_mode_);
  h.append(aov_list_);
  h.append(quality_); h.append(device_); h.append(guidance_);
  h.append(threads_); h.append(memory_); h.append(hdr_); h.append(residual_); h.append(mix_);
  h.append(auto_guides_);
  foreach(z,albedo_channels_) h.append(int(z));
  h.append(-2);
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
   if(cached_hash_!=key || cached_bounds_!=bounds || cached_channels_.empty()) {
    auto fetchChannels=[&](Iop* in,const ChannelSet& chans,std::vector<float>& dstBuf,Channel outCh[3],bool strictFormat) -> bool {
     if(!in || chans.empty()) return false;
     const Box format=in->info().format();
     if(format.x()!=bounds.x()||format.y()!=bounds.y()||format.r()!=bounds.r()||format.t()!=bounds.t()) {
      if(strictFormat) throw std::runtime_error("Guide format differs from beauty; add a Reformat before the guide input");
      return false;
     }
     ChannelSet picked(Mask_None);
     int nCh=0;
     foreach(z,chans) {
      if(nCh<3) { outCh[nCh++]=z; picked += z; }
     }
     if(nCh<3) return false;
     ImagePlane src(bounds,false,picked,3); in->fetchPlane(src);
     if(aborted()||cancelled()||!src.readable()) return false;
     const Box sb=src.bounds();
     const int64_t cs=src.chanStride(),rs=src.rowStride(),xs=src.colStride();
     const int chIdx[3]={src.chanNo(outCh[0]),src.chanNo(outCh[1]),src.chanNo(outCh[2])};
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
    if(!beautyIn) return;
    std::vector<float> guideAlbedo,guideNormal;
    Channel dummyCh[3];
    Iop* albedoIn=dynamic_cast<Iop*>(Op::input(1,0));
    if(albedoIn) {
     fetchChannels(albedoIn,Mask_RGB,guideAlbedo,dummyCh,true);
    } else if(!albedo_channels_.empty()) {
     fetchChannels(beautyIn,albedo_channels_,guideAlbedo,dummyCh,false);
    } else if(auto_guides_) {
     static const char* const kAlbedoNames[]={"denoise_albedo","albedo","diffuse_albedo","karma_albedo","ci_albedo"};
     ChannelSet autoA=findLayerByNames(beautyIn->channels(),kAlbedoNames,5);
     if(!autoA.empty()) fetchChannels(beautyIn,autoA,guideAlbedo,dummyCh,false);
    }
    Iop* normalIn=dynamic_cast<Iop*>(Op::input(2,0));
    if(normalIn) {
     fetchChannels(normalIn,Mask_RGB,guideNormal,dummyCh,true);
    } else if(!guideAlbedo.empty()) {
     if(!normal_channels_.empty()) {
      fetchChannels(beautyIn,normal_channels_,guideNormal,dummyCh,false);
     } else if(auto_guides_) {
      static const char* const kNormalNames[]={"N","normal","denoise_normal","karma_n","world_normal"};
      ChannelSet autoN=findLayerByNames(beautyIn->channels(),kNormalNames,5);
      if(!autoN.empty()) fetchChannels(beautyIn,autoN,guideNormal,dummyCh,false);
     }
    }
    if(aborted()||cancelled()) return;

    std::vector<ChannelSet> targets;
    if(aov_mode_==0) {
     targets.push_back(Mask_RGB);
    } else {
     std::set<std::string> wanted;
     if(aov_mode_==1) {
      std::string tok;
      for(char ch : aov_list_) {
       if(ch==','||ch==';'||ch==' '||ch=='\t'||ch=='\n'||ch=='\r') {
        if(!tok.empty()) { wanted.insert(toLower(tok.c_str())); tok.clear(); }
       } else tok.push_back(ch);
      }
      if(!tok.empty()) wanted.insert(toLower(tok.c_str()));
      if(wanted.count("rgb")) wanted.insert("rgba");
     }
     std::unordered_map<std::string,ChannelSet> byLayer;
     std::vector<std::string> order;
     foreach(z,beautyIn->channels()) {
      const std::string lname=layerOf(z);
      if(lname.empty()) continue;
      if(byLayer.find(lname)==byLayer.end()) order.push_back(lname);
      byLayer[lname] += z;
     }
     for(const auto& lname : order) {
      const ChannelSet& cs=byLayer[lname];
      if(cs.size()<3) continue;
      const std::string lower=toLower(lname.c_str());
      if(isUtilityLayer(lower)) continue;
      if(aov_mode_==1 && !wanted.count(lower)) continue;
      if(aov_mode_==2 && !isArnoldOrKarmaAov(lower)) continue;
      targets.push_back(cs);
     }
     if(targets.empty()) targets.push_back(Mask_RGB);
    }

    ion::Settings settings; settings.quality=static_cast<ion::Quality>(quality_);
    const oidn::DeviceType types[]={oidn::DeviceType::Default,oidn::DeviceType::CPU,oidn::DeviceType::SYCL,oidn::DeviceType::CUDA,oidn::DeviceType::HIP,oidn::DeviceType::Metal};
    if(device_<0||device_>5||quality_<0||quality_>2)throw std::runtime_error("Invalid device or quality selection");
    settings.device=types[device_]; settings.hdr=hdr_;settings.mix=float(mix_);
    settings.residual=residual_;settings.threads=threads_;settings.memoryMB=memory_;
    settings.prefilter=guidance_==0;settings.cleanAux=guidance_==1;

    std::unordered_map<int,std::vector<float>> newCache;
    for(const ChannelSet& layerChans : targets) {
     std::vector<float> colorBuf;
     Channel layerCh[3]={Chan_Black,Chan_Black,Chan_Black};
     if(!fetchChannels(beautyIn,layerChans,colorBuf,layerCh,aov_mode_==0)) continue;
     if(aborted()||cancelled()) return;
     if(temporal_radius_>0 && temporal_strength_>0.) {
      const int splits=split_input(0);
      std::vector<std::vector<float>> neighborBufs;
      neighborBufs.reserve(splits>1 ? splits-1 : 0);
      for(int k=1;k<splits;++k) {
       std::vector<float> buf;
       Channel nCh[3];
       if(fetchChannels(dynamic_cast<Iop*>(Op::input(0,k)),layerChans,buf,nCh,false))
        neighborBufs.push_back(std::move(buf));
       if(aborted()||cancelled()) return;
      }
      if(!neighborBufs.empty()) {
       std::vector<const std::vector<float>*> framePtrs;
       framePtrs.push_back(&colorBuf);
       for(const auto& b : neighborBufs) framePtrs.push_back(&b);
       ion::TemporalSettings ts;
       ts.radius=std::clamp(temporal_radius_,0,2);
       ts.strength=float(temporal_strength_);
       ts.threshold=float(temporal_threshold_);
       ts.searchRadius=std::clamp(temporal_search_,0,4);
       colorBuf=ion::temporalStabilize(w,h,framePtrs,0,ts,[&]{return aborted()||cancelled();});
      }
     }
     std::vector<float> denoised=ion::denoise(w,h,colorBuf,guideAlbedo,guideNormal,settings,[&]{return aborted()||cancelled();});
     for(int c=0;c<3;++c) {
      auto& chOut=newCache[int(layerCh[c])];
      chOut.resize(size_t(w)*h);
      for(size_t p=0;p<size_t(w)*h;++p) chOut[p]=denoised[p*3+c];
     }
    }
    if(newCache.empty()) return;
    cached_channels_=std::move(newCache);
    cached_hash_=key;
    cached_bounds_=bounds;
   }
   // Write denoised channels; alpha and unselected AOVs pass through unchanged.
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
    auto it=cached_channels_.find(int(z));
    const float* denoisedPtr=(it!=cached_channels_.end() && it->second.size()==size_t(w)*h) ? it->second.data() : nullptr;
    for(int y=plane.bounds().y();y<plane.bounds().t();++y)for(int x=plane.bounds().x();x<plane.bounds().r();++x) {
     const int py=y-plane.bounds().y(),px=x-plane.bounds().x();
     const size_t src=size_t(y-bounds.y())*w+(x-bounds.x());
     const bool inBounds=denoisedPtr && x>=bounds.x() && x<bounds.r() && y>=bounds.y() && y<bounds.t();
     float val=inBounds ? denoisedPtr[src] : (oc>=0 ? original.readable()[oc*ocs+py*ors+px*oxs] : 0.f);
     plane.writable()[pc*pcs+py*prs+px*pxs]=val;
    }
   }
  }catch(const std::exception& e){if(!aborted()&&!cancelled())error("Intel OIDN: %s",e.what());}
 }
};
Iop* build(Node* n){return new IntelOIDN(n);}
const Iop::Description description("IntelOIDNDenoise","Custom/Intel OIDN Denoise",build);
}
