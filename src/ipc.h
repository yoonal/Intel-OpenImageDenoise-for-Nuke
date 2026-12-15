#pragma once
#include <atomic>
#include <cstdint>
namespace ion {
constexpr uint32_t kIpcMagic = 0x4E44494Fu; // "OIDN"
constexpr uint32_t kIpcVersion = 1u;

struct alignas(64) IpcShmHeader {
  std::atomic<uint32_t> cancelFlag;
  uint32_t magic;
  uint32_t version;
  uint32_t reserved[13];
};
static_assert(sizeof(IpcShmHeader) == 64, "IpcShmHeader must be 64 bytes");

struct IpcRequest {
  uint32_t magic = kIpcMagic;
  uint32_t version = kIpcVersion;
  int32_t width = 0;
  int32_t height = 0;
  uint8_t hasAlbedo = 0;
  uint8_t hasNormal = 0;
  uint8_t hdr = 1;
  uint8_t cleanAux = 0;
  uint8_t prefilter = 1;
  uint8_t residual = 0;
  uint8_t quality = 2;
  uint8_t device = 0;
  int32_t threads = 0;
  int32_t memoryMB = 0;
  float mix = 1.f;
  uint32_t reserved = 0;
  char shmName[128] = {};
};

struct IpcResponse {
  uint32_t magic = kIpcMagic;
  uint32_t version = kIpcVersion;
  int32_t status = 0;    // 0 = ok, 1 = error, 2 = cancelled
  uint32_t errorLen = 0; // UTF-8 error message bytes immediately following
};
}
