#ifdef _WIN32
#include "worker_client.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const char* msg) {
  if(!ok) throw std::runtime_error(msg);
}
std::wstring widen(const char* s) {
  std::string str(s ? s : "");
  return std::wstring(str.begin(), str.end());
}
}

int main(int argc, char** argv) {
  try {
    require(argc >= 2, "Expected path to IntelOIDNWorker.exe");
    const std::wstring worker = widen(argv[1]);

    ion::DenoiseParams p;
    p.device = ion::Device::CPU;
    p.threads = 2;

    std::vector<float> image(32 * 32 * 3, 0.5f);
    std::vector<float> albedo(image.size(), 0.7f);
    std::vector<float> normal(image.size(), 0.f);
    for(size_t i = 2; i < normal.size(); i += 3) normal[i] = 1.f;

    int checks = 0;
    for(auto q : {ion::Quality::Fast, ion::Quality::Balanced, ion::Quality::High}) {
      p.quality = q;
      auto out = ion::denoiseViaWorker(32, 32, image, {}, {}, p, {}, worker);
      require(out.size() == image.size(), "size");
      for(float v : out) require(std::isfinite(v) && std::abs(v - 0.5f) < 0.15f, "constant preservation");
      ++checks;
    }

    std::vector<float> noisy = image;
    for(size_t i = 0; i < noisy.size(); ++i)
      noisy[i] += (int((i * 1664525u + 1013904223u) % 1000) - 500) * 0.0004f;
    auto smooth = ion::denoiseViaWorker(32, 32, noisy, {}, {}, p, {}, worker);
    double before = 0, after = 0;
    for(size_t i = 0; i < noisy.size(); ++i) {
      before += std::pow(noisy[i] - 0.5f, 2);
      after += std::pow(smooth[i] - 0.5f, 2);
    }
    require(after < before, "worker noise reduction");
    ++checks;

    p.mix = 0.5f;
    auto blended = ion::denoiseViaWorker(32, 32, noisy, {}, {}, p, {}, worker);
    for(size_t i = 0; i < noisy.size(); ++i)
      require(std::abs(blended[i] - (noisy[i] + smooth[i]) * 0.5f) < 1e-5f, "worker mix blend");
    ++checks;

    p.mix = 1.f;
    auto guided = ion::denoiseViaWorker(32, 32, image, albedo, normal, p, {}, worker);
    require(guided.size() == image.size(), "worker guided");
    ++checks;

    p.mix = 0.f;
    require(ion::denoiseViaWorker(32, 32, image, {}, {}, p, {}, worker) == image, "worker mix bypass");
    ++checks;

    p.mix = 1.f;
    p.residual = true;
    auto res = ion::denoiseViaWorker(32, 32, image, {}, {}, p, {}, worker);
    for(float v : res) require(std::abs(v) < 0.15f, "worker residual");
    ++checks;

    auto rejects = [&](auto fn) {
      bool caught = false;
      try { fn(); } catch(const std::exception&) { caught = true; }
      require(caught, "expected worker rejection");
      ++checks;
    };
    p.residual = false;
    rejects([&]{ ion::denoiseViaWorker(0, 32, image, {}, {}, p, {}, worker); });
    rejects([&]{ ion::denoiseViaWorker(32, 32, image, {}, normal, p, {}, worker); });
    rejects([&]{ ion::denoiseViaWorker(32, 32, image, {}, {}, p, []{ return true; }, worker); });
    image[0] = std::numeric_limits<float>::quiet_NaN();
    rejects([&]{ ion::denoiseViaWorker(32, 32, image, {}, {}, p, {}, worker); });

    std::cout << checks << " worker IPC scenarios passed\n";
    return 0;
  } catch(const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
#else
int main() { return 0; }
#endif
