#pragma once
#include <cstdint>
#include <functional>
#include <vector>
namespace ion {
enum class Quality : uint8_t { Fast = 0, Balanced = 1, High = 2 };
enum class Device : uint8_t { Default = 0, CPU = 1, SYCL = 2, CUDA = 3, HIP = 4, Metal = 5 };
struct DenoiseParams {
  Device device = Device::Default;
  Quality quality = Quality::High;
  bool hdr = true, cleanAux = false, prefilter = true;
  int threads = 0, memoryMB = 0;
  float mix = 1.f;
  bool residual = false;
};
struct TemporalSettings {
  int radius = 0;        // 0 = disabled, 1 = 3 frames, 2 = 5 frames, up to 4 = 9 frames
  float strength = 0.7f; // 0..1 temporal blend weight
  float threshold = 0.15f; // anti-ghosting sensitivity (smaller = stricter)
  int searchRadius = 2;  // spatial patch-match search radius in pixels
};
// Patch-matched temporal stabilization across multi-frame RGB buffers (center frame + neighbors).
std::vector<float> temporalStabilize(int width, int height,
 const std::vector<const std::vector<float>*>& frames, int centerIndex,
 const TemporalSettings&, std::function<bool()> cancelled = {});
}
