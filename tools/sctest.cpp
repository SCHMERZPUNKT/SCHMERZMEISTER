// sctest: the sidechain through the plugin itself (MeisterProcessor with its sidechain bus connected, 4 channel buffers). A 1 kHz tone on the main input, a loud 200 Hz tone on the
// sidechain. The "Sidechain mid band" parameter is set to 0 (ducks), then the pedal is put into sidechain mode (VU held, MODE tapped, as the panel does), and the tone must drop.
#include <cmath>
#include <cstdio>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "Processor.h"

namespace {
bool ok(const char* what, bool c) { std::printf("  %s: %s\n", c ? "ok  " : "FAIL", what); return c; }
}  // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI init;
    const double rate = argc > 1 ? std::atof(argv[1]) : 48000.0; const int block = 256;
    MeisterProcessor p;
    auto layout = p.getBusesLayout();
    layout.inputBuses.getReference(1) = juce::AudioChannelSet::stereo();
    bool all = ok("the processor accepts a stereo sidechain", p.setBusesLayout(layout));
    p.setNonRealtime(true); p.prepareToPlay(rate, block);
    juce::AudioBuffer<float> buf(4, block); juce::MidiBuffer midi; uint64_t n = 0;
    enum class Key { silent, loud, off };
    auto run = [&](double seconds, Key key, double* level = nullptr) {
        double acc = 0; long cnt = 0;
        for (int b = 0; b < (int)(seconds * rate / block); b++) {
            for (int k = 0; k < block; k++, n++) {
                const float s = 0.1f * (float)std::sin(2 * M_PI * 1000.0 * (double)n / rate), c = key == Key::loud ? 0.5f * (float)std::sin(2 * M_PI * 200.0 * (double)n / rate) : 0.f;
                buf.setSample(0, k, s); buf.setSample(1, k, s); buf.setSample(2, k, c); buf.setSample(3, k, c);
            }
            if (key == Key::off) { juce::AudioBuffer<float> two(buf.getArrayOfWritePointers(), 2, block); p.processBlock(two, midi); }   // the sidechain bus is disconnected (see below)
            else p.processBlock(buf, midi);
            if (level) for (int k = 0; k < block; k++) { acc += buf.getSample(0, k) * buf.getSample(0, k); cnt++; }
        }
        if (level) *level = 20 * std::log10(std::sqrt(acc / std::max(1L, cnt)) + 1e-9);
    };
    run(3.0, Key::silent);
    double base = 0, off = 0, loud = 0, silent = 0, loud2 = 0;
    run(1.0, Key::silent, &base);
    p.sidechainAmount(1)->setValueNotifyingHost(0.0f);
    run(4.0, Key::silent); run(1.0, Key::loud, &loud);
    std::printf("1. amount -100 %% on the mid band, the pedal not in sidechain mode: tone %.2f dB (before %.2f), with a loud sidechain %.2f dB\n", base, base, loud);
    all &= ok("no effect until the pedal is in sidechain mode", std::fabs(loud - base) < 0.3);

    p.button(sm::kVu, true); run(0.2, Key::silent); p.button(sm::kVu, false); p.engine().requestVuModeCombo(); run(3.0, Key::silent);   // as the panel's drag from VU to MODE does
    run(4.0, Key::silent);
    std::printf("2. sidechain mode %s; stored amount %.2f; parameter shows \"%s\"\n", p.engine().sidechainMode() ? "on" : "off", p.engine().storedSidechainAmount(1), static_cast<juce::AudioProcessorParameter*>(p.sidechainAmount(1))->getText(0.f, 20).toRawUTF8());
    all &= ok("the pedal is in sidechain mode and holds the amount", p.engine().sidechainMode() && std::fabs(p.engine().storedSidechainAmount(1)) < 0.03);
    run(1.0, Key::loud); run(1.0, Key::loud, &loud2);
    run(3.0, Key::silent); run(1.2, Key::silent, &silent);
    auto none = layout; none.inputBuses.getReference(1) = juce::AudioChannelSet::disabled();   // the host disconnects the sidechain
    p.releaseResources(); p.setBusesLayout(none); p.prepareToPlay(rate, block);
    run(3.0, Key::off); run(1.2, Key::off, &off);
    std::printf("   tone with a loud sidechain %.2f dB, silent %.2f dB, sidechain not connected %.2f dB\n", loud2, silent, off);
    all &= ok("a loud sidechain ducks the mid band by more than 6 dB", silent - loud2 > 6.0);
    all &= ok("a silent or disconnected sidechain does not", std::fabs(silent - base) < 0.4 && std::fabs(off - base) < 0.4);

    // a preset recall style change: put the amount back to none through the parameter
    p.sidechainAmount(1)->setValueNotifyingHost(0.5f); run(5.0, Key::silent);
    double back = 0; run(1.0, Key::loud); run(1.0, Key::loud, &back);
    std::printf("3. amount back to 0 %%: loud sidechain %.2f dB\n", back);
    all &= ok("the middle does nothing again", std::fabs(back - base) < 0.5);
    std::printf(all ? "all checks passed\n" : "SOME CHECKS FAILED\n");
    return all ? 0 : 1;
}
