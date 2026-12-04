#include "core.h"
#include <cmath>
#include <stdexcept>
#include <limits>
#include <algorithm>
namespace ion {
std::vector<float> denoise(int w, int h, const std::vector<float>& color,
 const std::vector<float>& albedo, const std::vector<float>& normal,
 const Settings& s, std::function<bool()> cancelled) {
  if(w<=0 || h<=0 || size_t(w)>std::numeric_limits<size_t>::max()/size_t(h)/3)
    throw std::invalid_argument("Invalid image dimensions");
  const size_t count=size_t(w)*size_t(h)*3;
  if(color.size()!=count || (!albedo.empty() && albedo.size()!=count) ||
     (!normal.empty() && normal.size()!=count)) throw std::invalid_argument("Inputs must have matching RGB dimensions");
  if(!normal.empty() && albedo.empty()) throw std::invalid_argument("Normal guidance requires albedo");
  if(s.mix<0 || s.mix>1 || !std::isfinite(s.mix) || s.threads<0 || s.memoryMB<0)
    throw std::invalid_argument("Invalid processing settings");
  for(const auto* image : {&color,&albedo,&normal})
    for(float v:*image) if(!std::isfinite(v)) throw std::invalid_argument("Input contains NaN or infinity");
  if(cancelled && cancelled()) throw std::runtime_error("Denoising cancelled");
  if(s.mix==0 && !s.residual) return color;
  auto device=oidn::newDevice(s.device);
  if(!device) {
    const char* message=nullptr;
    oidnGetError(nullptr,&message);
    throw std::runtime_error(message && *message ? message : "Requested OIDN device is unavailable");
  }
  auto check=[&] { const char* message=nullptr; if(device.getError(message)!=oidn::Error::None)
    throw std::runtime_error(message?message:"OIDN error"); };
  if(device.get<oidn::DeviceType>("type")==oidn::DeviceType::CPU) {
    device.set("numThreads",s.threads);
  }
  device.commit(); check();
  // Explicit upload/download supports discrete GPUs without host-accessible buffers.
  auto upload=[&](const std::vector<float>& data) {
    auto buffer=device.newBuffer(count*sizeof(float));
    buffer.write(0,count*sizeof(float),data.data()); check(); return buffer;
  };
  auto c=upload(color);
  oidn::BufferRef a,n;
  if(!albedo.empty()) a=upload(albedo);
  if(!normal.empty()) n=upload(normal);
  auto progress=[](void* ptr,double) -> bool {
    auto& fn=*static_cast<std::function<bool()>*>(ptr); return !fn || !fn();
  };
  auto prepare=[&](oidn::FilterRef& filter) {
    if(s.memoryMB) filter.set("maxMemoryMB",s.memoryMB);
    filter.setProgressMonitorFunction(progress,&cancelled);
  };
  if(s.prefilter && !s.cleanAux) {
    for(auto item : {std::make_pair("albedo",a),std::make_pair("normal",n)}) {
      if(!item.second) continue;
      auto f=device.newFilter("RT");
      f.setImage(item.first,item.second,oidn::Format::Float3,w,h);
      f.setImage("output",item.second,oidn::Format::Float3,w,h);
      prepare(f); f.commit(); check(); f.execute(); check();
    }
  }
  auto output=device.newBuffer(count*sizeof(float));
  auto filter=device.newFilter("RT");
  filter.setImage("color",c,oidn::Format::Float3,w,h);
  filter.setImage("output",output,oidn::Format::Float3,w,h);
  if(a) filter.setImage("albedo",a,oidn::Format::Float3,w,h);
  if(n) filter.setImage("normal",n,oidn::Format::Float3,w,h);
  filter.set("hdr",s.hdr);
  filter.set("cleanAux",s.cleanAux || s.prefilter);
  filter.set("quality",s.quality==Quality::Fast?oidn::Quality::Fast:
    s.quality==Quality::Balanced?oidn::Quality::Balanced:oidn::Quality::High);
  prepare(filter); filter.commit(); check(); filter.execute(); check();
  std::vector<float> result(count);
  output.read(0,count*sizeof(float),result.data()); check();
  for(size_t i=0;i<count;++i) result[i]=s.residual ? color[i]-result[i] : color[i]+s.mix*(result[i]-color[i]);
  return result;
}
}
