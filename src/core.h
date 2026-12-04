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
struct TemporalSettings {
  int radius = 0;        // 0 = disabled, 1 = 3 frames, 2 = 5 frames
  float strength = 0.7f; // 0..1 temporal blend weight
  float threshold = 0.15f; // anti-ghosting sensitivity (smaller = stricter)
  int searchRadius = 2;  // spatial patch-match search radius in pixels
};
// Patch-matched temporal stabilization across multi-frame RGB buffers (center frame + neighbors).
std::vector<float> temporalStabilize(int width, int height,
 const std::vector<const std::vector<float>*>& frames, int centerIndex,
 const TemporalSettings&, std::function<bool()> cancelled = {});
// Packed RGB, scene-linear color, linear albedo, signed normals. Alpha stays in host.
std::vector<float> denoise(int width, int height, const std::vector<float>& color,
 const std::vector<float>& albedo, const std::vector<float>& normal,
 const Settings&, std::function<bool()> cancelled = {});
}
