#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "core.h"
#include "ipc.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
bool readExact(HANDLE h, void* dst, size_t n) {
  auto* p = static_cast<uint8_t*>(dst);
  size_t done = 0;
  while(done < n) {
    DWORD chunk = static_cast<DWORD>(std::min<size_t>(n - done, 1u << 20));
    DWORD got = 0;
    if(!ReadFile(h, p + done, chunk, &got, nullptr) || got == 0) return false;
    done += got;
  }
  return true;
}

bool writeExact(HANDLE h, const void* src, size_t n) {
  const auto* p = static_cast<const uint8_t*>(src);
  size_t done = 0;
  while(done < n) {
    DWORD chunk = static_cast<DWORD>(std::min<size_t>(n - done, 1u << 20));
    DWORD put = 0;
    if(!WriteFile(h, p + done, chunk, &put, nullptr) || put == 0) return false;
    done += put;
  }
  return true;
}

bool sendResponse(HANDLE pipe, int32_t status, const std::string& err = {}) {
  ion::IpcResponse resp;
  resp.status = status;
  const std::string trimmed = err.size() > 4096 ? err.substr(0, 4096) : err;
  resp.errorLen = static_cast<uint32_t>(trimmed.size());
  if(!writeExact(pipe, &resp, sizeof(resp))) return false;
  if(!trimmed.empty() && !writeExact(pipe, trimmed.data(), trimmed.size())) return false;
  FlushFileBuffers(pipe);
  return true;
}

struct ScopedMap {
  HANDLE hMap = nullptr;
  void* view = nullptr;
  ~ScopedMap() {
    if(view) UnmapViewOfFile(view);
    if(hMap) CloseHandle(hMap);
  }
};
}

int main(int argc, char** argv) {
  // Never pop up modal Windows error/crash dialogs inside a headless worker.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

  std::string pipeName;
  for(int i = 1; i + 1 < argc; ++i) {
    if(std::strcmp(argv[i], "--pipe") == 0) {
      pipeName = argv[i + 1];
      break;
    }
  }
  if(pipeName.empty()) return 2;

  HANDLE pipe = INVALID_HANDLE_VALUE;
  for(int attempt = 0; attempt < 50; ++attempt) {
    pipe = CreateFileA(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if(pipe != INVALID_HANDLE_VALUE) break;
    if(GetLastError() == ERROR_PIPE_BUSY) {
      WaitNamedPipeA(pipeName.c_str(), 1000);
    } else {
      Sleep(50);
    }
  }
  if(pipe == INVALID_HANDLE_VALUE) return 3;

  ion::IpcRequest req;
  while(readExact(pipe, &req, sizeof(req))) {
    if(req.magic != ion::kIpcMagic || req.version != ion::kIpcVersion) {
      sendResponse(pipe, 1, "Invalid OIDN worker IPC request");
      break;
    }
    req.shmName[sizeof(req.shmName) - 1] = '\0';

    try {
      if(req.width <= 0 || req.height <= 0 ||
         size_t(req.width) > std::numeric_limits<size_t>::max() / size_t(req.height) / 3) {
        throw std::invalid_argument("Invalid image dimensions");
      }
      const size_t count = size_t(req.width) * size_t(req.height) * 3;
      const size_t bufs = 1 + (req.hasAlbedo ? 1 : 0) + (req.hasNormal ? 1 : 0);
      if(count > (std::numeric_limits<size_t>::max() - sizeof(ion::IpcShmHeader)) / sizeof(float) / bufs) {
        throw std::invalid_argument("Image buffer size overflow");
      }
      const size_t totalBytes = sizeof(ion::IpcShmHeader) + count * bufs * sizeof(float);

      ScopedMap shm;
      shm.hMap = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, req.shmName);
      if(!shm.hMap) throw std::runtime_error("Failed to open shared memory mapping");
      shm.view = MapViewOfFile(shm.hMap, FILE_MAP_ALL_ACCESS, 0, 0, totalBytes);
      if(!shm.view) throw std::runtime_error("Failed to map shared memory view");

      auto* hdr = static_cast<ion::IpcShmHeader*>(shm.view);
      if(hdr->magic != ion::kIpcMagic || hdr->version != ion::kIpcVersion) {
        throw std::runtime_error("Corrupt shared memory header");
      }
      auto* floats = reinterpret_cast<float*>(static_cast<uint8_t*>(shm.view) + sizeof(ion::IpcShmHeader));

      std::vector<float> color(floats, floats + count);
      std::vector<float> albedo, normal;
      size_t offset = count;
      if(req.hasAlbedo) {
        albedo.assign(floats + offset, floats + offset + count);
        offset += count;
      }
      if(req.hasNormal) {
        normal.assign(floats + offset, floats + offset + count);
      }

      ion::DenoiseParams params;
      if(req.device > 5 || req.quality > 2) {
        throw std::invalid_argument("Invalid device or quality selection");
      }
      params.device = static_cast<ion::Device>(req.device);
      params.quality = static_cast<ion::Quality>(req.quality);
      params.hdr = req.hdr != 0;
      params.cleanAux = req.cleanAux != 0;
      params.prefilter = req.prefilter != 0;
      params.residual = req.residual != 0;
      params.threads = req.threads;
      params.memoryMB = req.memoryMB;
      params.mix = req.mix;

      auto cancelledFn = [hdr]() -> bool {
        return hdr->cancelFlag.load(std::memory_order_acquire) != 0;
      };

      std::vector<float> out = ion::denoise(req.width, req.height, color, albedo, normal, ion::toSettings(params), cancelledFn);
      if(out.size() != count) throw std::runtime_error("OIDN returned unexpected buffer size");
      std::memcpy(floats, out.data(), count * sizeof(float));

      if(!sendResponse(pipe, 0)) break;
    } catch(const std::exception& e) {
      const std::string msg = e.what() ? e.what() : "OIDN worker error";
      const int32_t st = (msg == "Denoising cancelled") ? 2 : 1;
      if(!sendResponse(pipe, st, msg)) break;
    }
  }

  CloseHandle(pipe);
  return 0;
}
#else
int main() { return 0; }
#endif
