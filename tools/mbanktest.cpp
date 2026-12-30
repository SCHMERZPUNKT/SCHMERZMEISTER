// mbanktest image.bin: the nine band values reach the firmware. 100 Hz tone, level of the output for different bank values:
// eq low (tone in both channels), m/side low (tone in antiphase = pure side); a bank edited while another mode is showing takes effect when its mode is visited.
#include "engine.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
static std::vector<uint8_t> img;
static uint64_t n = 0;
static double rms(sm::Engine& e, double antiphase, double secs) {
    double acc = 0; long cnt = 0; std::vector<float> l(96), r(96), ol(96), orr(96);
    for (int b = 0; b < (int)(secs * 1000); b++) {
        for (int i = 0; i < 96; i++, n++) { float s = 0.1f * (float)std::sin(2 * M_PI * 100.0 * n / 96000.0); l[i] = s; r[i] = antiphase ? -s : s; }
        e.process(l.data(), r.data(), ol.data(), orr.data(), 96);
        if (b > 200) for (int i = 0; i < 96; i++) { acc += ol[i] * ol[i]; cnt++; }
    }
    return 20 * std::log10(std::sqrt(acc / cnt) + 1e-9);
}
static void tap(sm::Engine& e, int button) { e.setButton(button, true); rms(e, 0, 0.15); e.setButton(button, false); rms(e, 0, 0.6); }
static bool ok(const char* what, bool c) { std::printf("  %s: %s\n", c ? "ok  " : "FAIL", what); return c; }
int main(int, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); img.assign(std::istreambuf_iterator<char>(f), {});
    bool all = true;
    auto make = [&](float eqLow, float msLow, sm::Engine& e) { e.prepare(96000, 96); for (int k = 0; k < sm::kKnobs; k++) e.setKnob(k, 0.5f); e.setKnob(sm::kInputGain, 0); e.setBank(0, 0, eqLow); e.setBank(2, 0, msLow); e.start(img, {}); rms(e, 0, 1.0); };
    double eqHi, eqLo, msHi, msLo;
    { sm::Engine e; make(0.9f, 0.5f, e); eqHi = rms(e, 0, 1); }
    { sm::Engine e; make(0.1f, 0.5f, e); eqLo = rms(e, 0, 1); }
    { sm::Engine e; make(0.5f, 0.9f, e); msHi = rms(e, 1, 1); }
    { sm::Engine e; make(0.5f, 0.1f, e); msLo = rms(e, 1, 1); }
    std::printf("eq low 0.9 %.1f dB, 0.1 %.1f dB; m/side low 0.9 %.1f dB, 0.1 %.1f dB (pure side tone)\n", eqHi, eqLo, msHi, msLo);
    all &= ok("eq bank value at start-up changes the tone", eqHi - eqLo > 10);
    all &= ok("m/side bank value at start-up changes the side tone", std::fabs(msHi - msLo) > 3);
    {   // visit the m/side bank after changing it from outside
        sm::Engine e; make(0.5f, 0.1f, e); const double before = rms(e, 1, 1);
        e.setBank(2, 0, 0.9f); const double stillEq = rms(e, 1, 1);
        tap(e, sm::kMode); tap(e, sm::kMode);   // comp, then m/side
        std::printf("mode now %d\n", e.mode()); const double after = rms(e, 1, 1.5);
        std::printf("side tone: before %.1f, edited while in eq %.1f, after visiting m/side %.1f\n", before, stillEq, after);
        all &= ok("in m/side", e.mode() == 2);
        all &= ok("visiting m/side applies the new value", std::fabs(after - before) > 3 && std::fabs(after - msHi) < 2);
        tap(e, sm::kMode);   // back to eq
        const double eqBack = rms(e, 0, 1.5); std::printf("mode %d, eq tone back %.1f (was %.1f)\n", e.mode(), eqBack, rms(e, 0, 0.1));
        all &= ok("back in eq", e.mode() == 0);
        e.setBank(0, 0, 0.9f); const double eq9 = rms(e, 0, 1.5); std::printf("eq 0.9 after the trip %.1f (at start-up %.1f)\n", eq9, eqHi); all &= ok("eq knob still works after the trip", std::fabs(eq9 - eqHi) < 2 && eq9 - eqBack > 3);
    }
    {   // the firmware's own stored values: after start-up, and after a preset save and recall
        sm::Engine e; make(0.9f, 0.3f, e); e.setBank(1, 1, 0.7f); rms(e, 0, 1.0);
        std::printf("stored: eq low %.3f (set 0.9), m/side low %.3f (0.3), comp mid %.3f (0.5; edited to 0.7 from outside, not visited)\n", e.stored(0, 0), e.stored(2, 0), e.stored(1, 1));
        all &= ok("stored values read back what was set", std::fabs(e.stored(0, 0) - 0.9f) < 0.01 && std::fabs(e.stored(2, 0) - 0.3f) < 0.01 && std::fabs(e.stored(1, 1) - 0.5f) < 0.01);
        e.setButton(sm::kPreset, true); rms(e, 0, 2.6); e.setButton(sm::kPreset, false); rms(e, 0, 0.5);   // save: hold, pick slot, hold
        tap(e, sm::kPreset); tap(e, sm::kPreset);
        e.setButton(sm::kPreset, true); rms(e, 0, 2.6); e.setButton(sm::kPreset, false); rms(e, 0, 1.0);
        e.setBank(0, 0, 0.1f); rms(e, 0, 1.5); std::printf("after moving eq low to 0.1: stored %.3f\n", e.stored(0, 0));
        all &= ok("the knob moves the stored value", std::fabs(e.stored(0, 0) - 0.1f) < 0.01);
        tap(e, sm::kPreset); tap(e, sm::kPreset); tap(e, sm::kPreset); tap(e, sm::kBypass); rms(e, 0, 1.5);
        std::printf("after recalling the slot: stored eq low %.3f\n", e.stored(0, 0));
        all &= ok("recall brings the saved value back into the firmware", std::fabs(e.stored(0, 0) - 0.9f) < 0.01);
    }
    std::printf(all ? "all checks passed\n" : "SOME CHECKS FAILED\n");
    return all ? 0 : 1;
}
