// enginetest image.bin [hostRate] [block]: headless check of the Engine: boot time, a tone through it at the host rate, latency from an impulse,
// bypass and mute through the switch sync, and the lamps.
#include "engine.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
using namespace sm;
static double rms(const std::vector<float>& v, size_t a, size_t b) { double s = 0; for (size_t i = a; i < b && i < v.size(); i++) s += (double)v[i] * v[i]; return std::sqrt(s / std::max<size_t>(1, b - a)); }
int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> img((std::istreambuf_iterator<char>(f)), {});
    const double rate = argc > 2 ? std::atof(argv[2]) : 96000; const int block = argc > 3 ? std::atoi(argv[3]) : 256;
    Engine e; auto t0 = std::chrono::steady_clock::now();
    e.prepare(rate, block);
    if (!e.start(img, {})) { std::printf("start failed\n"); return 1; }
    std::printf("boot %.2f s, host %.0f Hz, block %d, latency %d samples (%.2f ms; latencyFor %d)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), rate, block, e.latencySamples(), 1000.0 * e.latencySamples() / rate, Engine::latencyFor(rate));
    std::vector<float> l(block), r(block), ol(block), orr(block); std::vector<float> outL;
    auto run = [&](double seconds, auto gen) { const size_t total = (size_t)(seconds * rate); for (size_t done = 0; done < total; done += block) { for (int i = 0; i < block; i++) { auto s = gen(done + i); l[i] = s.first; r[i] = s.second; } e.process(l.data(), r.data(), ol.data(), orr.data(), block); outL.insert(outL.end(), ol.begin(), ol.end()); } };
    auto tone = [&](size_t n) { float s = 0.25f * (float)std::sin(2 * M_PI * 1000.0 * n / rate); return std::make_pair(s, s); };
    outL.clear(); run(3.0, tone);
    Leds ld = e.leds();
    std::printf("tone 1 kHz -12 dBFS: out rms %.4f (in %.4f), cpu load %.2f, engaged=%.2f\n", rms(outL, (size_t)(2 * rate), outL.size()), 0.25 / std::sqrt(2.0), e.cpuLoad(), ld.engaged);
    e.wantEngaged(0); outL.clear(); run(2.5, tone);
    std::printf("after wantEngaged(0): engaged=%.2f, out rms %.4f (dry = %.4f)\n", (double)e.leds().engaged, rms(outL, (size_t)(1.5 * rate), outL.size()), 0.25 / std::sqrt(2.0));
    e.wantEngaged(1); outL.clear(); run(2.5, tone);
    std::printf("after wantEngaged(1): engaged=%.0f, out rms %.4f\n", (double)e.leds().engaged, rms(outL, (size_t)(1.5 * rate), outL.size()));
    e.wantMuted(1, 1); outL.clear();
    for (int s = 0; s < 12; s++) { run(0.25, tone); Leds q = e.leds(); std::printf("   t=%4d ms mute lamps %.2f %.2f %.2f\n", (s + 1) * 250, q.mute[0], q.mute[1], q.mute[2]); }
    ld = e.leds(); std::printf("after mid mute: lamps low/mid/high=%.2f %.2f %.2f, out rms %.4f\n", ld.mute[0], ld.mute[1], ld.mute[2], rms(outL, (size_t)(1.5 * rate), outL.size()));
    e.wantMuted(1, 0); outL.clear(); run(2.0, tone);
    // latency: an impulse in silence
    outL.clear(); run(0.5, [](size_t) { return std::make_pair(0.f, 0.f); });
    const size_t at = outL.size(); outL.clear();
    run(0.3, [&](size_t n) { return std::make_pair(n == 0 ? 0.8f : 0.f, 0.f); }); (void)at;
    size_t pk = 0; float mx = 0; for (size_t i = 0; i < outL.size(); i++) if (std::fabs(outL[i]) > mx) { mx = std::fabs(outL[i]); pk = i; }
    std::printf("impulse: peak %.4f at +%zu samples (%.2f ms) after the impulse\n", mx, pk, 1000.0 * pk / rate);
}
