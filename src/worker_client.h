#pragma once
#include "temporal.h"
#include <string>
#ifdef _WIN32
namespace ion {
// Run OIDN denoising in an isolated worker process (IntelOIDNWorker.exe) via shared memory
// so Nuke's older bundled msvcp140.dll / TBB never collides with OIDN 2.5.1 runtime DLLs.
std::vector<float> denoiseViaWorker(int width, int height,
 const std::vector<float>& color, const std::vector<float>& albedo,
 const std::vector<float>& normal, const DenoiseParams& params,
 std::function<bool()> cancelled = {},
 const std::wstring& explicitWorkerPath = {});
}
#endif
