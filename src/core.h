#pragma once
#include <OpenImageDenoise/oidn.hpp>
#include <vector>
#include <functional>
namespace ion {
enum class Quality { Fast, Balanced, High };
struct Settings {
  oidn::DeviceType device = oidn::DeviceType::Default;
  Quality quality = Quality::High;
  bool hdr = true, cleanAux = false, prefilter = true;
  int threads = 0, memoryMB = 0;
  float mix = 1.f;
  bool residual = false;
};
// Packed RGB, scene-linear color, linear albedo, signed normals. Alpha stays in host.
std::vector<float> denoise(int width, int height, const std::vector<float>& color,
 const std::vector<float>& albedo, const std::vector<float>& normal,
 const Settings&, std::function<bool()> cancelled = {});
}
