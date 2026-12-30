// mmute image.bin: what the three mute lamps show, and what the band does, for a short press (mute) and a long press (compressor enable).
#include "engine.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>
static double rate = 96000;
static uint64_t n = 0;
static double run(sm::Engine& e, double seconds, double hz) {
    const int block = 96; double acc = 0; long cnt = 0; std::vector<float> l(block), r(block), ol(block), orr(block);
    for (int b = 0; b < (int)(seconds * rate / block); b++) {
        for (int i = 0; i < block; i++, n++) l[i] = r[i] = (float)(0.1 * std::sin(2 * M_PI * hz * n / rate));
        e.process(l.data(), r.data(), ol.data(), orr.data(), block);
        if (b * block / rate > seconds * 0.5) for (int i = 0; i < block; i++) { acc += ol[i] * ol[i]; cnt++; }
    }
    return cnt ? 20 * std::log10(std::sqrt(acc / cnt) + 1e-9) : -200;
}
static void show(sm::Engine& e, const char* what, double hz) {
    run(e, 0.5, hz); const auto l = e.leds(); const double level = run(e, 1.0, hz);
    std::printf("%-34s lamps low %.2f mid %.2f high %.2f   level %.1f dB\n", what, l.mute[0], l.mute[1], l.mute[2], level);
}
int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> img((std::istreambuf_iterator<char>(f)), {});
    sm::Engine e; e.prepare(rate, 96);
    for (int k = 0; k < sm::kKnobs; k++) e.setKnob(k, 0.5f);
    e.setKnob(sm::kInputGain, 0.f);
    if (!e.start(img, {})) { std::printf("cannot start\n"); return 1; }
    run(e, 1.0, 100);
    show(e, "start", 100);
    e.setButton(sm::kMuteLow, true); run(e, 0.3, 100); e.setButton(sm::kMuteLow, false);
    show(e, "after short press on low", 100);
    e.setButton(sm::kMuteLow, true); run(e, 0.3, 100); e.setButton(sm::kMuteLow, false);
    show(e, "after second short press on low", 100);
    e.setButton(sm::kMuteLow, true); run(e, 2.2, 100); e.setButton(sm::kMuteLow, false);
    show(e, "after 2.2 s hold on low", 100);
    e.setButton(sm::kMuteLow, true); run(e, 0.3, 100); e.setButton(sm::kMuteLow, false);
    show(e, "short press again on low", 100);
    e.setButton(sm::kMuteMid, true); run(e, 2.2, 1000); e.setButton(sm::kMuteMid, false);
    show(e, "after 2.2 s hold on mid", 1000);
    e.setButton(sm::kMuteLow, true); run(e, 2.2, 100); e.setButton(sm::kMuteLow, false);
    show(e, "hold on low again (comp back on?)", 100);
    e.setButton(sm::kMuteLow, true); run(e, 2.2, 100); e.setButton(sm::kMuteLow, false);
    show(e, "hold on low (comp off)", 100);
    e.setButton(sm::kMuteLow, true); run(e, 0.3, 100); e.setButton(sm::kMuteLow, false);
    show(e, "short press with comp off", 100);
    e.setButton(sm::kMuteLow, true); run(e, 0.3, 100); e.setButton(sm::kMuteLow, false);
    show(e, "short press again", 100);
    return 0;
}
