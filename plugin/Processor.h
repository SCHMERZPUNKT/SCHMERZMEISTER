#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <thread>

#include <juce_audio_processors/juce_audio_processors.h>

#include "engine.h"

// The plugin: the emulated pedal (sm::Engine) as a stereo effect. Audio runs through the firmware at its own 96 kHz, resampled to the
// host rate; the knobs are host parameters, the footswitches and buttons are on the panel. The firmware image is supplied by the user
// (a file, or a folder: the newest valid image in it is used); nothing of the manufacturer's is inside the plugin.
class MeisterProcessor : public juce::AudioProcessor, private juce::AudioProcessorParameter::Listener, private juce::Timer {
public:
    MeisterProcessor();
    ~MeisterProcessor() override;

    // Knob parameters are the knob's position 0..1 as on the panel, in sm::Knob order. Defaults follow the manual: EQ at noon (0 dB), input
    // gain fully counter-clockwise (0 dB), threshold at noon, volume at about 4 o'clock.
    struct KnobInfo { const char* id; const char* name; float initial; };
    static constexpr std::array<KnobInfo, sm::kKnobs> kKnobs = {{
        {"high", "High band", 0.5f}, {"volume", "Volume", 0.8f}, {"mid", "Mid band", 0.5f},
        {"low", "Low band", 0.5f}, {"gain", "Input gain", 0.0f}, {"threshold", "Threshold", 0.5f}}};

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    // Stereo in and out; the sidechain input (the pedal's expression / sidechain jack) may be off, mono or stereo.
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        const auto side = l.getChannelSet(true, 1);
        return l.getMainInputChannelSet() == juce::AudioChannelSet::stereo() && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            && (side.isDisabled() || side == juce::AudioChannelSet::mono() || side == juce::AudioChannelSet::stereo());
    }
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    // For the editor.
    sm::Engine& engine() { return engine_; }
    // A knob as the panel shows it: the three band knobs are the current mode's value (the parameters are eq_*, comp_* and ms_* for the nine).
    juce::AudioParameterFloat* knob(int k) {
        for (int b = 0; b < 3; ++b) if (k == kBandKnob[b]) return bank_[(size_t)engine_.mode()][(size_t)b];
        return knobs_[(size_t)k];
    }
    static constexpr int kBandKnob[3] = {sm::kLow, sm::kMid, sm::kHigh};
    static float knobDefault(int k) { return kKnobs[(size_t)k].initial; }
    // The sidechain amount of a band (0 low, 1 mid, 2 high): the knob position 0..1 of the pedal's "VU held while turning the band knob"; 0.5 is none, below ducks the
    // band when the sidechain is loud, above boosts it. It reaches the firmware only while the pedal is in sidechain mode (VU + MODE).
    juce::AudioParameterFloat* sidechainAmount(int band) { return sc_[(size_t)band]; }
    juce::AudioParameterBool* bypassParameter() { return bypass_; }
    juce::AudioParameterBool* muteParameter(int band) { return mutes_[(size_t)band]; }
    void button(int b, bool down);                  // a panel button or footswitch; the firmware sees it as a real press
    juce::File firmware() const;                    // the chosen file or folder (a global setting); empty: the default folder
    void setFirmware(const juce::File& fileOrFolder);
    juce::String statusText() const;
    juce::String latencyText() const;
    int editorWidth() const { return editorWidth_.load(); }          // the editor's size is kept with the project
    void setEditorWidth(int w) { editorWidth_.store(w); }

private:
    void parameterValueChanged(int index, float) override;
    void parameterGestureChanged(int, bool) override {}
    void timerCallback() override;                  // 10 Hz, message thread: parameters follow the firmware's switches
    void startEngine(bool wait);                    // not for the audio thread
    std::vector<uint8_t> findImage() const;
    void requestSwitches();

    juce::ApplicationProperties settings_;
    sm::Engine engine_;
    std::array<juce::AudioParameterFloat*, sm::kKnobs> knobs_{};   // the six knobs; the band knobs here are the eq bank
    juce::AudioParameterFloat* bank_[3][3] = {};                     // [mode eq, comp, m/side][band low, mid, high]; mode 0 is the same objects as knobs_
    std::array<juce::AudioParameterFloat*, 3> sc_{};
    float seenAmount_[3] = {};
    juce::AudioParameterBool* bypass_ = nullptr;
    std::array<juce::AudioParameterBool*, 3> mutes_{};
    float seenStored_[3][3] = {};                   // the firmware's stored bank values at the last look (message thread)
    bool haveSeen_ = false;
    std::atomic<int> editorWidth_{0};
    std::atomic<std::uint32_t> lastChange_{0};      // millisecond counter at the last parameter or button event
    std::atomic<bool> switchDirty_{false}, sawRunning_{false};
    std::vector<float> scMono_;
    std::vector<std::uint8_t> userFlash_;           // settings the firmware saved in its flash, kept with the project
    std::thread starter_;
    std::atomic<bool> failed_{false};
    double rate_ = 48000;
    int block_ = 512;
    // For noticing a bounce from a host that does not say it is offline.
    std::chrono::steady_clock::time_point lastCall_{};
    double gapAverage_ = 1e9;
    int calls_ = 0;
    bool looksOffline_ = false;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MeisterProcessor)
};
