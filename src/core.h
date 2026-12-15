#pragma once
#include "temporal.h"
#include <OpenImageDenoise/oidn.hpp>
namespace ion {
struct Settings {
  oidn::DeviceType device = oidn::DeviceType::Default;
  Quality quality = Quality::High;
  bool hdr = true, cleanAux = false, prefilter = true;
  int threads = 0, memoryMB = 0;
  float mix = 1.f;
  bool residual = false;
};
inline oidn::DeviceType toOidnDevice(Device d) {
  switch(d) {
    case Device::Default: return oidn::DeviceType::Default;
    case Device::CPU: return oidn::DeviceType::CPU;
    case Device::SYCL: return oidn::DeviceType::SYCL;
    case Device::CUDA: return oidn::DeviceType::CUDA;
    case Device::HIP: return oidn::DeviceType::HIP;
    case Device::Metal: return oidn::DeviceType::Metal;
  }
  return oidn::DeviceType::Default;
}
inline Settings toSettings(const DenoiseParams& p) {
  Settings s;
  s.device = toOidnDevice(p.device);
  s.quality = p.quality;
  s.hdr = p.hdr;
  s.cleanAux = p.cleanAux;
  s.prefilter = p.prefilter;
  s.threads = p.threads;
  s.memoryMB = p.memoryMB;
  s.mix = p.mix;
  s.residual = p.residual;
  return s;
}
// Packed RGB, scene-linear color, linear albedo, signed normals. Alpha stays in host.
std::vector<float> denoise(int width, int height, const std::vector<float>& color,
 const std::vector<float>& albedo, const std::vector<float>& normal,
 const Settings&, std::function<bool()> cancelled = {});
}
