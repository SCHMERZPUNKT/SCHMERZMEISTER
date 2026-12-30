// mside image.bin [host rate]: the sidechain input. A 1 kHz tone (mid band) goes through the engine while a second signal arrives on the sidechain input:
//   1. sidechain mode off (the pedal's default)          -> sidechain loud / silent / no bus: the tone must not change
//   2. sidechain mode on (VU held, MODE tapped), no amounts set (default)
//   3. the mid band's amount (the engine holds VU and moves the knob, as in the manual): below the middle ducks the band when the key is loud, above boosts, the middle and a silent key do nothing
//   4. amounts asked for while the pedal is not in sidechain mode wait (nothing changes) and are applied when it is on
// Exit code 1 if the checks fail.
#include "engine.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>
static std::vector<uint8_t> img;
static double rate = 96000;
static uint64_t n = 0;
enum class Side { none, silent, loud };
static double run(sm::Engine& e, double seconds, Side side, double measureFrom = 0.4) {
    const int block = 96; double acc = 0; long cnt = 0; std::vector<float> l(block), r(block), ol(block), orr(block), sc(block);
    const double toneAmp = std::pow(10.0, -20.0 / 20), scAmp = std::pow(10.0, -6.0 / 20);
    for (int b = 0; b < (int)(seconds * rate / block); b++) {
        for (int i = 0; i < block; i++, n++) { l[i] = r[i] = (float)(toneAmp * std::sin(2 * M_PI * 1000.0 * n / rate)); sc[i] = side == Side::loud ? (float)(scAmp * std::sin(2 * M_PI * 200.0 * n / rate)) : 0.f; }
        e.process(l.data(), r.data(), ol.data(), orr.data(), block, side == Side::none ? nullptr : sc.data());
        if (b * block / rate > measureFrom) for (int i = 0; i < block; i++) { acc += ol[i] * ol[i]; cnt++; }
    }
    return cnt ? 20 * std::log10(std::sqrt(acc / cnt) + 1e-9) : -200;
}
static bool ok(const char* what, bool c) { std::printf("  %s: %s\n", c ? "ok  " : "FAIL", what); return c; }
int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); img.assign(std::istreambuf_iterator<char>(f), {});
    if (argc > 2) rate = std::atof(argv[2]);
    sm::Engine e; e.prepare(rate, 96);
    for (int k = 0; k < sm::kKnobs; k++) e.setKnob(k, 0.5f);
    e.setKnob(sm::kInputGain, 0.f);
    if (!e.start(img, {})) { std::printf("cannot start\n"); return 1; }
    run(e, 1.0, Side::silent);
    bool all = true;
    auto tone = [&](Side s) { if (s != Side::loud) run(e, 3.0, s); return run(e, 1.2, s); };   // the envelope follower's release is slow: let it settle before a quiet reading
    auto vuMode = [&]() { e.setButton(sm::kVu, true); run(e, 0.2, Side::silent); e.setButton(sm::kVu, false); e.requestVuModeCombo(); run(e, 2.0, Side::silent); };

    std::printf("1. sidechain mode off: amounts asked for wait\n");
    const double base = tone(Side::silent);
    e.setSidechainAmount(1, 0.0f); run(e, 3.0, Side::silent);
    const double offLoud = tone(Side::loud), offSilent = tone(Side::silent);
    std::printf("  mid amount asked for 0.0: tone with sidechain loud %.2f dB, silent %.2f dB (before: %.2f); stored amount %.2f\n", offLoud, offSilent, base, e.storedSidechainAmount(1));
    all &= ok("nothing changes while the pedal is not in sidechain mode", std::fabs(offLoud - base) < 0.3 && std::fabs(offSilent - base) < 0.3 && std::fabs(e.storedSidechainAmount(1) - 0.5) < 0.02);

    vuMode(); run(e, 3.0, Side::silent);
    std::printf("2. sidechain mode %s; the waiting amount is applied (stored %.2f)\n", e.sidechainMode() ? "on" : "off", e.storedSidechainAmount(1));
    all &= ok("the engine sees sidechain mode", e.sidechainMode());
    all &= ok("the amount asked for is now in the firmware", std::fabs(e.storedSidechainAmount(1) - 0.0) < 0.03);
    const double dLoud = tone(Side::loud), dSilent = tone(Side::silent), dNone = tone(Side::none);
    std::printf("  mid amount 0.0: tone with sidechain loud %.2f dB, silent %.2f dB, no bus %.2f dB\n", dLoud, dSilent, dNone);
    all &= ok("a loud sidechain ducks the band", dSilent - dLoud > 6.0);
    all &= ok("a silent sidechain and no bus do not", std::fabs(dSilent - base) < 0.3 && std::fabs(dNone - base) < 0.3);

    e.setSidechainAmount(1, 0.5f); run(e, 3.0, Side::silent);
    const double mLoud = tone(Side::loud), mSilent = tone(Side::silent);
    std::printf("3. mid amount 0.5 (none), stored %.2f: loud %.2f dB, silent %.2f dB\n", e.storedSidechainAmount(1), mLoud, mSilent);
    all &= ok("the middle does nothing", std::fabs(mLoud - mSilent) < 0.3 && std::fabs(e.storedSidechainAmount(1) - 0.5) < 0.03);

    e.setSidechainAmount(1, 1.0f); run(e, 3.0, Side::silent);
    const double bLoud = tone(Side::loud), bSilent = tone(Side::silent);
    std::printf("4. mid amount 1.0, stored %.2f: loud %.2f dB, silent %.2f dB\n", e.storedSidechainAmount(1), bLoud, bSilent);
    all &= ok("a positive amount boosts the band when the key is loud", bLoud - bSilent > 1.0);
    e.setSidechainAmount(1, 0.5f); run(e, 3.0, Side::silent);

    std::printf("5. the other bands: a low-band amount does not touch a 1 kHz tone\n");
    e.setSidechainAmount(0, 0.0f); run(e, 3.0, Side::silent);
    const double lLoud = tone(Side::loud), lSilent = tone(Side::silent);
    std::printf("  low amount 0.0 (stored %.2f): loud %.2f dB, silent %.2f dB\n", e.storedSidechainAmount(0), lLoud, lSilent);
    all &= ok("only the asked band is affected", std::fabs(lLoud - lSilent) < 0.5 && std::fabs(e.storedSidechainAmount(0) - 0.0) < 0.03);
    e.setSidechainAmount(0, 0.5f); run(e, 3.0, Side::silent);

    vuMode(); run(e, 2.0, Side::silent);
    std::printf("6. VU + MODE again: sidechain mode %s\n", e.sidechainMode() ? "on" : "off");
    all &= ok("sidechain mode off again", !e.sidechainMode());
    std::printf(all ? "all checks passed\n" : "SOME CHECKS FAILED\n");
    return all ? 0 : 1;
}
