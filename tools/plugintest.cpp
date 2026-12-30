// Headless host for the built VST3, the way a DAW drives it. plugintest <plugin.vst3>   (PT_RATE=48000, PT_BLOCK=512)
//  1. real time: how long until the firmware is in the audio path, level of a tone through it, reported latency, CPU
//  2. parameters: volume up, bypass (output equals the delayed dry input), mute
//  3. state: save, load into a fresh instance, parameters come back
//  4. offline: a bounce is the same at two block sizes, and waits for the firmware to start
#include <chrono>
#include <cmath>
#include <functional>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>

namespace {
const double kRate = std::getenv("PT_RATE") ? std::atof(std::getenv("PT_RATE")) : 48000.0;
const int kBlock = std::getenv("PT_BLOCK") ? std::atoi(std::getenv("PT_BLOCK")) : 512;
using Clock = std::chrono::steady_clock;

std::unique_ptr<juce::AudioPluginInstance> load(juce::AudioPluginFormatManager& fm, const juce::String& path, int block = kBlock) {
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : fm.getFormats()) f->findAllTypesForFile(found, path);
    if (found.isEmpty()) return nullptr;
    juce::String err;
    auto p = fm.createPluginInstance(*found[0], kRate, block, err);
    if (!p) std::fprintf(stderr, "cannot load: %s\n", err.toRawUTF8());
    return p;
}
// A hosted VST3 exposes numeric parameter ids, so parameters are found by their display name.
juce::AudioProcessorParameter* param(juce::AudioPluginInstance& p, const char* name) {
    for (auto* q : p.getParameters()) if (q->getName(64) == name) return q;
    std::fprintf(stderr, "no parameter named %s\n", name); std::exit(3);
}
double rms(const std::vector<float>& v, size_t a, size_t b) { double s = 0; for (size_t i = a; i < b && i < v.size(); ++i) s += (double)v[i] * v[i]; return std::sqrt(s / std::max<size_t>(1, b - a)); }

struct Run {
    juce::AudioPluginInstance& p; int block; bool realtime; uint64_t n = 0; std::vector<float> out; double wall = 0;
    std::function<float(uint64_t)> gen;   // input sample n; default: the test tone
    void go(double seconds) {
        juce::AudioBuffer<float> b(2, block); juce::MidiBuffer m; auto next = Clock::now(); const int blocks = (int)(seconds * kRate / block);
        const auto t0 = Clock::now();
        for (int i = 0; i < blocks; ++i) {
            if (realtime) { next += std::chrono::microseconds((long)(1e6 * block / kRate)); std::this_thread::sleep_until(next); }
            for (int k = 0; k < block; ++k, ++n) { const float s = gen ? gen(n) : 0.25f * (float)std::sin(2 * M_PI * 1000.0 * (double)n / kRate); b.setSample(0, k, s); b.setSample(1, k, s); }
            p.processBlock(b, m);
            out.insert(out.end(), b.getReadPointer(0), b.getReadPointer(0) + block);
        }
        wall += std::chrono::duration<double>(Clock::now() - t0).count();
    }
};
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: plugintest plugin.vst3\n"); return 2; }
    juce::ScopedJuceInitialiser_GUI init;
    juce::AudioPluginFormatManager fm; fm.addFormat(new juce::VST3PluginFormat());
    const double dryRms = 0.25 / std::sqrt(2.0); int fails = 0;
    auto check = [&](bool ok, const char* what) { std::printf("  %s: %s\n", ok ? "ok  " : "FAIL", what); fails += !ok; };

    if (std::getenv("PT_LATENCY")) {   // impulse through the plugin at this rate: the reported latency against the measured peak
        auto p = load(fm, argv[1]); p->setPlayConfigDetails(2, 2, kRate, kBlock); p->setNonRealtime(true); p->prepareToPlay(kRate, kBlock);
        Run r{*p, kBlock, false}; const uint64_t at = (uint64_t)(2.0 * kRate) / kBlock * kBlock;
        r.gen = [&](uint64_t n) { return n == at ? 0.8f : 0.f; }; r.go(2.6);
        size_t pk = at; float mx = 0; for (size_t i = at; i < r.out.size(); ++i) if (std::fabs(r.out[i]) > mx) { mx = std::fabs(r.out[i]); pk = i; }
        const int measured = (int)(pk - at), reported = p->getLatencySamples();
        std::printf("  %7.0f Hz: reported %5d samples, impulse peak at +%5d (%+d)\n", kRate, reported, measured, reported - measured);
        return std::abs(reported - measured) <= 3 ? 0 : 1;
    }
    std::printf("1. real time, %.0f Hz, block %d\n", kRate, kBlock);
    auto plugin = load(fm, argv[1]); if (!plugin) return 1;
    plugin->setPlayConfigDetails(2, 2, kRate, kBlock); plugin->prepareToPlay(kRate, kBlock);
    std::printf("  parameters: %d, latency reported: %d samples (%.2f ms)\n", plugin->getParameters().size(), plugin->getLatencySamples(), 1000.0 * plugin->getLatencySamples() / kRate);
    Run rt{*plugin, kBlock, true};
    rt.go(0.6);   // before the firmware is up the output is the input, delayed by the reported latency: no gap, no jump
    const double early = rms(rt.out, (size_t)(0.3 * kRate), rt.out.size());
    std::printf("  start-up (first 0.6 s): out rms %.4f against %.4f dry\n", early, dryRms);
    check(std::fabs(early - dryRms) < 0.2 * dryRms, "until the firmware is up the audio is the delayed input, not silence");
    double readyAt = -1; for (int s = 0; s < 8 && readyAt < 0; ++s) { rt.go(0.5); if (std::fabs(rms(rt.out, rt.out.size() - (size_t)(0.25 * kRate), rt.out.size()) - dryRms) > 0.15 * dryRms) readyAt = (s + 1) * 0.5; }
    std::printf("  firmware in the audio path after about %.1f s (until then the audio passes through)\n", readyAt);
    check(readyAt > 0, "firmware starts and processes audio");
    rt.go(2.0);
    const double wet = rms(rt.out, rt.out.size() - (size_t)kRate, rt.out.size());
    std::printf("  tone -12 dBFS in, out rms %.4f (%.1f dB re input)\n", wet, 20 * std::log10(wet / dryRms));
    check(wet > 0.0005 && wet < 0.5, "the processed signal is present at a sensible level");
    std::printf("  wall time per audio time: %.2f\n", rt.wall / (rt.out.size() / kRate));

    std::printf("2. parameters\n");
    param(*plugin, "Volume")->setValueNotifyingHost(0.95f); rt.out.clear(); rt.go(1.5);
    const double louder = rms(rt.out, rt.out.size() - (size_t)(0.5 * kRate), rt.out.size());
    check(louder > wet * 1.2, "volume up raises the level");
    param(*plugin, "Bypass")->setValueNotifyingHost(1.f); rt.out.clear(); rt.go(3.0);
    const double byp = rms(rt.out, rt.out.size() - (size_t)(0.5 * kRate), rt.out.size());
    check(std::fabs(byp - dryRms) < 0.01, "bypass passes the dry input");
    param(*plugin, "Bypass")->setValueNotifyingHost(0.f); rt.out.clear(); rt.go(3.0);
    std::printf("  after bypass off: out rms %.4f (dry %.4f)\n", rms(rt.out, rt.out.size() - (size_t)(0.5 * kRate), rt.out.size()), dryRms);
    check(std::fabs(rms(rt.out, rt.out.size() - (size_t)(0.5 * kRate), rt.out.size()) - louder) < 0.25 * louder, "bypass off returns to the level it had before");
    param(*plugin, "Mute mid")->setValueNotifyingHost(1.f); rt.out.clear(); rt.go(3.0);
    const double muted = rms(rt.out, rt.out.size() - (size_t)(0.5 * kRate), rt.out.size());
    check(muted < louder * 0.3, "muting the mid band takes a 1 kHz tone down");

    std::printf("3. state\n");
    juce::MemoryBlock state; plugin->getStateInformation(state);
    auto fresh = load(fm, argv[1]); fresh->setPlayConfigDetails(2, 2, kRate, kBlock); fresh->prepareToPlay(kRate, kBlock);
    fresh->setStateInformation(state.getData(), (int)state.getSize());
    std::printf("  state %zu bytes; volume %.3f -> %.3f, mute mid %.0f -> %.0f\n", state.getSize(), param(*plugin, "Volume")->getValue(), param(*fresh, "Volume")->getValue(), param(*plugin, "Mute mid")->getValue(), param(*fresh, "Mute mid")->getValue());
    check(std::fabs(param(*fresh, "Volume")->getValue() - 0.95f) < 0.001f && param(*fresh, "Mute mid")->getValue() > 0.5f, "parameters round-trip");
    fresh.reset();
    plugin.reset();

    std::printf("3b. sidechain input bus\n");
    {
        auto withBus = load(fm, argv[1]); auto layout = withBus->getBusesLayout();
        check(layout.inputBuses.size() >= 2, "the plugin offers a sidechain input bus (off by default)");
        if (layout.inputBuses.size() >= 2) {
            check(layout.inputBuses[1].isDisabled(), "the sidechain is off until the host connects it");
            layout.inputBuses.getReference(1) = juce::AudioChannelSet::stereo();
            check(withBus->setBusesLayout(layout), "a stereo sidechain input is accepted");
            auto without = load(fm, argv[1]);
            withBus->setNonRealtime(true); withBus->prepareToPlay(kRate, kBlock); without->setNonRealtime(true); without->setPlayConfigDetails(2, 2, kRate, kBlock); without->prepareToPlay(kRate, kBlock);
            juce::AudioBuffer<float> four(4, kBlock), two(2, kBlock); juce::MidiBuffer m; std::vector<float> a, b; bool finite = true; uint64_t n = 0;
            for (int i = 0; i < (int)(4.0 * kRate / kBlock); ++i) {
                for (int k = 0; k < kBlock; ++k, ++n) {
                    const float s = 0.25f * (float)std::sin(2 * M_PI * 1000.0 * (double)n / kRate), key = 0.5f * (float)std::sin(2 * M_PI * 200.0 * (double)n / kRate);
                    four.setSample(0, k, s); four.setSample(1, k, s); four.setSample(2, k, key); four.setSample(3, k, -key); two.setSample(0, k, s); two.setSample(1, k, s);
                }
                withBus->processBlock(four, m); without->processBlock(two, m);
                for (int k = 0; k < kBlock; ++k) { finite = finite && std::isfinite(four.getSample(0, k)); a.push_back(four.getSample(0, k)); b.push_back(two.getSample(0, k)); }
            }
            const double ra = rms(a, (size_t)(2.5 * kRate), a.size()), rb = rms(b, (size_t)(2.5 * kRate), b.size());
            std::printf("  tone level with a loud sidechain connected %.4f, without the bus %.4f (the pedal is not in sidechain mode)\n", ra, rb);
            check(finite && ra > 0.0005, "processing with the sidechain connected gives a finite, present signal");
            check(std::fabs(ra - rb) < 0.02 * rb, "while the pedal is not in sidechain mode the sidechain changes nothing");
        }
    }

    std::printf("4. offline bounces\n");
    std::vector<float> take[3]; const int blocks[3] = {256, 4096, 512};
    for (int pass = 0; pass < 3; ++pass) {
        const int blk = blocks[pass]; const bool declared = pass < 2;   // the third does not say it is offline: it just runs as fast as it can
        auto p = load(fm, argv[1], blk); p->setPlayConfigDetails(2, 2, kRate, blk); if (declared) p->setNonRealtime(true); p->prepareToPlay(kRate, blk);
        Run r{*p, blk, false}; r.go(4.0); take[pass] = r.out;
        std::printf("  block %4d%s: %.2f s of audio in %.2f s of wall time; first-second rms %.4f, tail rms %.4f\n", blk, declared ? "" : " (not declared offline)", r.out.size() / kRate, r.wall,
                    rms(r.out, (size_t)(0.4 * kRate), (size_t)kRate), rms(r.out, r.out.size() - (size_t)kRate, r.out.size()));
    }
    double md = 0; { const size_t n = std::min(take[0].size(), take[1].size()); for (size_t i = 0; i < n; ++i) md = std::max(md, (double)std::fabs(take[0][i] - take[1][i])); }
    std::printf("  max difference between block 256 and block 4096: %.2e\n", md);
    for (int pass = 0; pass < 3; ++pass) check(std::fabs(rms(take[pass], (size_t)(0.4 * kRate), (size_t)kRate) - dryRms) > 0.15 * dryRms, pass == 2 ? "an undeclared offline render is processed from its first second" : "the offline render is processed from its first second");
    check(md < 1e-3, "bounce is independent of the block size (to 1e-3)");
    std::printf("%s\n", fails ? "SOME CHECKS FAILED" : "all checks passed");
    return fails ? 1 : 0;
}
