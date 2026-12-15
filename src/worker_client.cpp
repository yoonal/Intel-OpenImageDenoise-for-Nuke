#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "worker_client.h"
#include "ipc.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace ion {
namespace {
bool fileExists(const std::wstring& path) {
  DWORD attr = GetFileAttributesW(path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring parentDir(const std::wstring& path) {
  size_t pos = path.find_last_of(L"\\/");
  return pos == std::wstring::npos ? L"" : path.substr(0, pos);
}

std::wstring getCurrentModuleDir() {
  HMODULE mod = nullptr;
  if(!GetModuleHandleExW(
       GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
       reinterpret_cast<LPCWSTR>(&getCurrentModuleDir), &mod) || !mod) {
    return L"";
  }
  std::wstring buf(32768, L'\0');
  DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
  if(len == 0 || len >= buf.size()) return L"";
  buf.resize(len);
  return parentDir(buf);
}

std::wstring resolveWorkerExe(const std::wstring& explicitPath) {
  if(!explicitPath.empty()) {
    if(fileExists(explicitPath)) return explicitPath;
    throw std::runtime_error("Specified IntelOIDNWorker.exe does not exist");
  }
  const std::wstring dir = getCurrentModuleDir();
  if(dir.empty()) throw std::runtime_error("Failed to locate IntelOIDNDenoise module directory");

  // Probe single-version layout, unified installer layout, and flat dev layout.
  const std::wstring candidates[] = {
    dir + L"\\lib\\IntelOIDNWorker.exe",
    dir + L"\\..\\..\\lib\\IntelOIDNWorker.exe",
    dir + L"\\IntelOIDNWorker.exe",
  };
  for(const auto& c : candidates) {
    if(fileExists(c)) {
      std::wstring full(32768, L'\0');
      DWORD len = GetFullPathNameW(c.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
      if(len > 0 && len < full.size()) {
        full.resize(len);
        return full;
      }
      return c;
    }
  }
  throw std::runtime_error("IntelOIDNWorker.exe not found next to IntelOIDN runtime; please reinstall Intel OIDN for Nuke");
}

std::string formatExitCode(HANDLE hProc) {
  DWORD code = 0;
  if(hProc && GetExitCodeProcess(hProc, &code)) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(code));
    return buf;
  }
  return "unknown";
}

struct ScopedEvent {
  HANDLE h = nullptr;
  ScopedEvent() : h(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
  ~ScopedEvent() { if(h) CloseHandle(h); }
};

struct ScopedShm {
  HANDLE hMap = nullptr;
  void* view = nullptr;
  ~ScopedShm() {
    if(view) UnmapViewOfFile(view);
    if(hMap) CloseHandle(hMap);
  }
};

class WorkerSession {
  std::mutex mu_;
  HANDLE hJob_ = nullptr;
  HANDLE hProc_ = nullptr;
  HANDLE hPipe_ = nullptr;
  std::wstring workerPath_;
  std::atomic<uint64_t> seq_{1};

  void resetLocked() {
    if(hPipe_ && hPipe_ != INVALID_HANDLE_VALUE) {
      CancelIoEx(hPipe_, nullptr);
      DisconnectNamedPipe(hPipe_);
      CloseHandle(hPipe_);
    }
    hPipe_ = nullptr;
    if(hProc_) {
      if(WaitForSingleObject(hProc_, 250) == WAIT_TIMEOUT) {
        TerminateProcess(hProc_, 1);
        WaitForSingleObject(hProc_, 500);
      }
      CloseHandle(hProc_);
      hProc_ = nullptr;
    }
    if(hJob_) {
      CloseHandle(hJob_);
      hJob_ = nullptr;
    }
    workerPath_.clear();
  }

  bool isAliveLocked() const {
    return hProc_ && hPipe_ && hPipe_ != INVALID_HANDLE_VALUE &&
           WaitForSingleObject(hProc_, 0) == WAIT_TIMEOUT;
  }

  void ensureStartedLocked(const std::wstring& exePath) {
    if(isAliveLocked() && workerPath_ == exePath) return;
    resetLocked();

    const uint64_t id = seq_.fetch_add(1, std::memory_order_relaxed);
    char pipeNameA[128];
    std::snprintf(pipeNameA, sizeof(pipeNameA), "\\\\.\\pipe\\IntelOIDN_%lu_%llu",
                  static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned long long>(id));
    std::wstring pipeNameW(pipeNameA, pipeNameA + std::strlen(pipeNameA));

    hPipe_ = CreateNamedPipeW(
      pipeNameW.c_str(),
      PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
      PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
      1, 65536, 65536, 0, nullptr);
    if(hPipe_ == INVALID_HANDLE_VALUE) {
      hPipe_ = nullptr;
      throw std::runtime_error("Failed to create OIDN worker IPC pipe");
    }

    ScopedEvent connEv;
    if(!connEv.h) {
      resetLocked();
      throw std::runtime_error("Failed to create IPC event");
    }
    OVERLAPPED connOv = {};
    connOv.hEvent = connEv.h;
    BOOL connected = ConnectNamedPipe(hPipe_, &connOv);
    DWORD connErr = connected ? ERROR_SUCCESS : GetLastError();
    if(!connected && connErr != ERROR_IO_PENDING && connErr != ERROR_PIPE_CONNECTED) {
      resetLocked();
      throw std::runtime_error("Failed to listen on OIDN worker IPC pipe");
    }

    hJob_ = CreateJobObjectW(nullptr, nullptr);
    if(hJob_) {
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION info = {};
      info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
      SetInformationJobObject(hJob_, JobObjectExtendedLimitInformation, &info, sizeof(info));
    }

    std::wstring cmdLine = L"\"" + exePath + L"\" --pipe " + pipeNameW;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');
    const std::wstring workDir = parentDir(exePath);

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if(!CreateProcessW(
         exePath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE,
         CREATE_NO_WINDOW, nullptr, workDir.empty() ? nullptr : workDir.c_str(), &si, &pi)) {
      const DWORD err = GetLastError();
      resetLocked();
      throw std::runtime_error("Failed to start IntelOIDNWorker.exe (Win32 error " + std::to_string(err) + ")");
    }
    hProc_ = pi.hProcess;
    CloseHandle(pi.hThread);
    if(hJob_) AssignProcessToJobObject(hJob_, hProc_);

    if(!connected && connErr == ERROR_IO_PENDING) {
      HANDLE waits[2] = { connEv.h, hProc_ };
      DWORD w = WaitForMultipleObjects(2, waits, FALSE, 15000);
      if(w == WAIT_OBJECT_0) {
        DWORD dummy = 0;
        if(!GetOverlappedResult(hPipe_, &connOv, &dummy, FALSE)) {
          resetLocked();
          throw std::runtime_error("OIDN worker pipe handshake failed");
        }
      } else if(w == WAIT_OBJECT_0 + 1) {
        const std::string code = formatExitCode(hProc_);
        resetLocked();
        throw std::runtime_error("IntelOIDNWorker.exe exited during startup (code " + code + ")");
      } else {
        CancelIoEx(hPipe_, &connOv);
        resetLocked();
        throw std::runtime_error("Timed out waiting for IntelOIDNWorker.exe to start");
      }
    }
    workerPath_ = exePath;
  }

  void writePipeExactLocked(const void* src, size_t n) {
    const auto* p = static_cast<const uint8_t*>(src);
    ScopedEvent ev;
    if(!ev.h) throw std::runtime_error("Failed to create write event");
    size_t done = 0;
    while(done < n) {
      ResetEvent(ev.h);
      OVERLAPPED ov = {};
      ov.hEvent = ev.h;
      DWORD chunk = static_cast<DWORD>(std::min<size_t>(n - done, 1u << 20));
      DWORD put = 0;
      BOOL ok = WriteFile(hPipe_, p + done, chunk, &put, &ov);
      if(!ok) {
        DWORD err = GetLastError();
        if(err != ERROR_IO_PENDING) {
          const std::string code = formatExitCode(hProc_);
          resetLocked();
          throw std::runtime_error("OIDN worker IPC write failed (worker exit " + code + ")");
        }
        HANDLE waits[2] = { ev.h, hProc_ };
        DWORD w = WaitForMultipleObjects(2, waits, FALSE, 15000);
        if(w != WAIT_OBJECT_0 || !GetOverlappedResult(hPipe_, &ov, &put, FALSE)) {
          CancelIoEx(hPipe_, &ov);
          const std::string code = formatExitCode(hProc_);
          resetLocked();
          throw std::runtime_error("OIDN worker disconnected during request (exit " + code + ")");
        }
      }
      if(put == 0) {
        resetLocked();
        throw std::runtime_error("OIDN worker IPC write returned 0 bytes");
      }
      done += put;
    }
  }

  void readPipeExactLocked(void* dst, size_t n, IpcShmHeader* shmHdr, const std::function<bool()>& cancelled) {
    auto* p = static_cast<uint8_t*>(dst);
    ScopedEvent ev;
    if(!ev.h) throw std::runtime_error("Failed to create read event");
    size_t done = 0;
    bool cancelSent = false;
    ULONGLONG cancelStartMs = 0;

    while(done < n) {
      ResetEvent(ev.h);
      OVERLAPPED ov = {};
      ov.hEvent = ev.h;
      DWORD chunk = static_cast<DWORD>(std::min<size_t>(n - done, 1u << 20));
      DWORD got = 0;
      BOOL ok = ReadFile(hPipe_, p + done, chunk, &got, &ov);
      if(!ok) {
        DWORD err = GetLastError();
        if(err != ERROR_IO_PENDING) {
          const std::string code = formatExitCode(hProc_);
          resetLocked();
          throw std::runtime_error("OIDN worker terminated unexpectedly (exit code " + code + "); try CPU device or update GPU drivers");
        }
        HANDLE waits[2] = { ev.h, hProc_ };
        while(true) {
          DWORD w = WaitForMultipleObjects(2, waits, FALSE, 20);
          if(w == WAIT_OBJECT_0) {
            if(!GetOverlappedResult(hPipe_, &ov, &got, FALSE)) {
              const std::string code = formatExitCode(hProc_);
              resetLocked();
              throw std::runtime_error("OIDN worker terminated unexpectedly (exit code " + code + "); try CPU device or update GPU drivers");
            }
            break;
          }
          if(w == WAIT_OBJECT_0 + 1) {
            CancelIoEx(hPipe_, &ov);
            const std::string code = formatExitCode(hProc_);
            resetLocked();
            throw std::runtime_error("OIDN worker crashed (exit code " + code + "); try switching Compute device to CPU or updating GPU drivers");
          }
          if(w == WAIT_TIMEOUT) {
            if(cancelled && cancelled()) {
              if(!cancelSent) {
                if(shmHdr) shmHdr->cancelFlag.store(1u, std::memory_order_release);
                cancelSent = true;
                cancelStartMs = GetTickCount64();
              } else if(GetTickCount64() - cancelStartMs > 5000ULL) {
                CancelIoEx(hPipe_, &ov);
                resetLocked();
                throw std::runtime_error("Denoising cancelled");
              }
            }
            continue;
          }
          CancelIoEx(hPipe_, &ov);
          resetLocked();
          throw std::runtime_error("OIDN worker IPC wait failed");
        }
      }
      if(got == 0) {
        const std::string code = formatExitCode(hProc_);
        resetLocked();
        throw std::runtime_error("OIDN worker closed pipe unexpectedly (exit code " + code + ")");
      }
      done += got;
    }
  }

public:
  ~WorkerSession() {
    std::lock_guard<std::mutex> lock(mu_);
    resetLocked();
  }

  std::vector<float> denoise(int w, int h,
                             const std::vector<float>& color,
                             const std::vector<float>& albedo,
                             const std::vector<float>& normal,
                             const DenoiseParams& p,
                             const std::function<bool()>& cancelled,
                             const std::wstring& explicitWorkerPath) {
    if(w <= 0 || h <= 0 || size_t(w) > std::numeric_limits<size_t>::max() / size_t(h) / 3)
      throw std::invalid_argument("Invalid image dimensions");
    const size_t count = size_t(w) * size_t(h) * 3;
    if(color.size() != count || (!albedo.empty() && albedo.size() != count) ||
       (!normal.empty() && normal.size() != count))
      throw std::invalid_argument("Inputs must have matching RGB dimensions");
    if(!normal.empty() && albedo.empty())
      throw std::invalid_argument("Normal guidance requires albedo");
    if(p.mix < 0.f || p.mix > 1.f || !std::isfinite(p.mix) || p.threads < 0 || p.memoryMB < 0)
      throw std::invalid_argument("Invalid processing settings");
    for(const auto* image : {&color, &albedo, &normal})
      for(float v : *image) if(!std::isfinite(v)) throw std::invalid_argument("Input contains NaN or infinity");
    if(cancelled && cancelled()) throw std::runtime_error("Denoising cancelled");
    if(p.mix == 0.f && !p.residual) return color;

    const std::wstring exePath = resolveWorkerExe(explicitWorkerPath);

    std::lock_guard<std::mutex> lock(mu_);
    if(cancelled && cancelled()) throw std::runtime_error("Denoising cancelled");
    ensureStartedLocked(exePath);

    const size_t bufs = 1 + (albedo.empty() ? 0 : 1) + (normal.empty() ? 0 : 1);
    if(count > (std::numeric_limits<size_t>::max() - sizeof(IpcShmHeader)) / sizeof(float) / bufs)
      throw std::invalid_argument("Image buffer size overflow");
    const uint64_t totalBytes = uint64_t(sizeof(IpcShmHeader)) + uint64_t(count) * bufs * sizeof(float);

    const uint64_t shmId = seq_.fetch_add(1, std::memory_order_relaxed);
    char shmName[128];
    std::snprintf(shmName, sizeof(shmName), "Local\\IntelOIDN_Shm_%lu_%llu",
                  static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned long long>(shmId));

    ScopedShm shm;
    shm.hMap = CreateFileMappingA(
      INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
      static_cast<DWORD>(totalBytes >> 32),
      static_cast<DWORD>(totalBytes & 0xFFFFFFFFu),
      shmName);
    if(!shm.hMap) throw std::runtime_error("Failed to allocate shared memory for OIDN");
    shm.view = MapViewOfFile(shm.hMap, FILE_MAP_ALL_ACCESS, 0, 0, static_cast<SIZE_T>(totalBytes));
    if(!shm.view) throw std::runtime_error("Failed to map shared memory for OIDN");

    auto* hdr = static_cast<IpcShmHeader*>(shm.view);
    std::memset(hdr, 0, sizeof(IpcShmHeader));
    hdr->cancelFlag.store(0u, std::memory_order_relaxed);
    hdr->magic = kIpcMagic;
    hdr->version = kIpcVersion;

    auto* floats = reinterpret_cast<float*>(static_cast<uint8_t*>(shm.view) + sizeof(IpcShmHeader));
    std::memcpy(floats, color.data(), count * sizeof(float));
    size_t offset = count;
    if(!albedo.empty()) {
      std::memcpy(floats + offset, albedo.data(), count * sizeof(float));
      offset += count;
    }
    if(!normal.empty()) {
      std::memcpy(floats + offset, normal.data(), count * sizeof(float));
    }

    IpcRequest req;
    req.width = w;
    req.height = h;
    req.hasAlbedo = albedo.empty() ? 0 : 1;
    req.hasNormal = normal.empty() ? 0 : 1;
    req.hdr = p.hdr ? 1 : 0;
    req.cleanAux = p.cleanAux ? 1 : 0;
    req.prefilter = p.prefilter ? 1 : 0;
    req.residual = p.residual ? 1 : 0;
    req.quality = static_cast<uint8_t>(p.quality);
    req.device = static_cast<uint8_t>(p.device);
    req.threads = p.threads;
    req.memoryMB = p.memoryMB;
    req.mix = p.mix;
    const size_t nameLen = std::min(std::strlen(shmName), sizeof(req.shmName) - 1);
    std::memcpy(req.shmName, shmName, nameLen);
    req.shmName[nameLen] = '\0';

    writePipeExactLocked(&req, sizeof(req));

    IpcResponse resp = {};
    readPipeExactLocked(&resp, sizeof(resp), hdr, cancelled);
    if(resp.magic != kIpcMagic || resp.version != kIpcVersion) {
      resetLocked();
      throw std::runtime_error("Corrupt response from OIDN worker");
    }
    std::string errMsg;
    if(resp.errorLen > 0) {
      if(resp.errorLen > 65536) {
        resetLocked();
        throw std::runtime_error("Oversized error response from OIDN worker");
      }
      errMsg.resize(resp.errorLen);
      readPipeExactLocked(errMsg.data(), resp.errorLen, hdr, {});
    }
    if(resp.status != 0) {
      throw std::runtime_error(errMsg.empty() ? "OIDN worker failed" : errMsg);
    }

    std::vector<float> result(count);
    std::memcpy(result.data(), floats, count * sizeof(float));
    return result;
  }
};

WorkerSession& session() {
  // Intentionally leaked process-lifetime singleton to avoid waiting under the
  // Windows loader lock during DLL_PROCESS_DETACH; JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
  // ensures the OS terminates IntelOIDNWorker.exe automatically when Nuke exits.
  static WorkerSession* instance = new WorkerSession();
  return *instance;
}
} // namespace

std::vector<float> denoiseViaWorker(int width, int height,
 const std::vector<float>& color, const std::vector<float>& albedo,
 const std::vector<float>& normal, const DenoiseParams& params,
 std::function<bool()> cancelled,
 const std::wstring& explicitWorkerPath) {
  return session().denoise(width, height, color, albedo, normal, params, cancelled, explicitWorkerPath);
}
} // namespace ion
#endif
