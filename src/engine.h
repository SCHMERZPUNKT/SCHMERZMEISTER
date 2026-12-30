// The pedal as an audio engine: the emulated machine (mcu.h), its controls and lamps as found by probing
// (notes repo, SCHMERZMEISTER/findings-controls.md), and the glue between a host at any sample rate and the firmware's fixed 96 kHz.
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>
#include "mcu.h"

namespace sm {

// The six knobs, in the firmware's own ADC scan order (found by sweeping each channel).
enum Knob { kHigh, kVolume, kMid, kLow, kInputGain, kThreshold, kKnobs };
enum Button { kBypass, kPreset, kMode, kVu, kMuteLow, kMuteMid, kMuteHigh, kButtons };

// Lamp brightness 0..1: the firmware dims its lamps by PWM, so this is the time each pin was high (smoothed over about 10 ms).
// mode[]: 0 m/side, 1 comp, 2 eq (panel order). A muted band's lamp is semi-dimmed; the VU button's lamp is off / semi-lit / fully lit
// for input level / gain reduction / output level.
struct Leds {
    float meterL[7] = {}, meterR[7] = {}, preset[3] = {}, mode[3] = {}, mute[3] = {}, engaged = 0, vu = 0;
};

// Windowed-sinc resampler for two channels, arbitrary ratio. Not real-time safe to init; process() does not allocate.
class Resampler {
public:
    void init(double inRate, double outRate);
    void reset();
    // Pushes n input frames, then writes as many output frames as are ready (at most maxOut). Returns the count.
    int process(const float* inL, const float* inR, int n, float* outL, float* outR, int maxOut);
    int delayIn() const { return half_; }            // group delay in input frames
private:
    double step_ = 1, pos_ = 0;
    int half_ = 12, taps_ = 24;
    static constexpr int kPhases = 512, kRing = 1 << 14;
    std::vector<float> table_;                       // [kPhases + 1][taps_]
    std::vector<float> ring_[2];
    uint64_t written_ = 0;
};

class Engine {
public:
    static constexpr double kRate = 96000.0;
    Engine();
    ~Engine();

    // A published image has a vector table at its start and another where the application begins.
    static bool looksLikeImage(const std::vector<uint8_t>& image);

    // Call from prepareToPlay, before the audio runs: sets the host rate and block size and the dry delay line, so the audio is
    // time-aligned (and the latency right) from the first block, before the firmware is up.
    void prepare(double hostRate, int maxBlock);
    // Boots a machine from the image (about 2 s of wall time; not for the audio thread), then makes it current.
    // userFlash: sectors 1..3 as saved by saveFlash(), or empty.
    bool start(const std::vector<uint8_t>& image, const std::vector<uint8_t>& userFlash);
    void stop();
    bool running() const { return running_.load(std::memory_order_acquire); }
    std::vector<uint8_t> saveFlash();          // sectors 1..3 (the erased area the firmware keeps its settings in)

    // From any thread.
    // Knob position 0..1 as on the panel (the 12 bit reading is position x 4095).
    void setKnob(int k, float v01) { knob_[k].store(v01); }
    static int adcFor(int knob, float position);
    // The three band knobs have one value per mode, as the pedal's modes do (mode 0 eq, 1 comp, 2 m/side; band 0 low, 1 mid, 2 high). The
    // firmware only takes a band knob up once it reaches that mode's stored value, so on a mode change the engine moves the virtual knob to
    // the value it last set for the mode, then on to the new one. setKnob() is for the other three knobs.
    void setBank(int mode, int band, float v01) { bank_[mode][band].store(v01); }
    // What the firmware itself has stored for a bank (its working preset record in RAM, read every few ms): follows a preset recall.
    float stored(int mode, int band) const { return stored_[mode][band].load(std::memory_order_relaxed); }
    int mode() const { return mode_.load(std::memory_order_relaxed); }   // the pedal's current mode, from its lamps
    void setButton(int b, bool down) { btn_[b].store(down); }
    // Holding VU and pressing MODE is a command of its own (it toggles the sidechain; found in the firmware, see the notes). Call this when VU is being
    // or has just been released by the user: the engine keeps VU down until the firmware has seen it held for its long-press time (a shorter hold would
    // also step the VU mode when it is let go), taps MODE, then lets go of both. All in the firmware's own time, so it does not depend on the host.
    void requestVuModeCombo() { wantCombo_.store(1); }
    // One-shot requests: the engine taps the switch until the pedal agrees (three tries), then forgets the request.
    void wantEngaged(int v) { wantEngaged_.store(v); }               // 0 bypassed, 1 engaged
    void wantMuted(int band, int v) { wantMuted_[band].store(v); }   // 0 passing, 1 muted
    bool pressed(int button) const { return down_[button].load(std::memory_order_relaxed); }   // the firmware's switch input is held down right now
    bool compOn(int band) const { return compBits_.load(std::memory_order_relaxed) >> band & 1; }   // the band's compressor is enabled (lamp fully lit)
    bool muted(int band) const { return mutedBits_.load(std::memory_order_relaxed) >> band & 1; }   // as last seen while engaged: bypassed, every lamp but the preset's is dimmed
    static int latencyFor(double hostRate);                           // what latencySamples() will be, before the engine is up
    Leds leds() const;
    bool engaged() const { return lamp_[kLampEngaged].load(std::memory_order_relaxed) > 0.5f; }
    double cpuLoad() const { return load_.load(); }                  // wall time / audio time, smoothed
    int latencySamples() const { return latency_; }                  // at the host rate

    // Audio thread. in/out are stereo at the host rate; in-place use is fine. sidechain: the host's sidechain input as one channel (nullptr: none); it reaches the
    // firmware's expression / sidechain input jack, and only while the firmware is in sidechain mode (otherwise that input holds its constant, as a pedal at rest).
    void process(const float* inL, const float* inR, float* outL, float* outR, int n, const float* sidechain = nullptr);
    // The sidechain amount of each band (low, mid, high): the pedal's "VU held while turning the band knob". The firmware keeps it as -1..+1 (CCW to CW); here it is the knob
    // position 0..1, so 0.5 is none, below it ducks the band when the key is loud (down to about -20 dB) and above it boosts (up to +8 dB). The engine holds VU for the firmware's
    // long press (so VU does not step), moves that band's knob, lets go, and puts the knob back, in the firmware's own time. Only while the pedal is in sidechain mode (otherwise the
    // same gesture would set the expression pedal amount); until then it stays pending.
    void setSidechainAmount(int band, float v01) { want_[band].store(v01); }
    float storedSidechainAmount(int band) const { return amountStored_[band].load(std::memory_order_relaxed); }   // what the firmware has now (a preset recall changes it)
    bool sidechainMode() const { return sidechainMode_.load(std::memory_order_relaxed); }   // the VU + MODE command has switched the pedal to sidechain mode

private:
    struct Machine;
    void applyControls(Machine& m);
    void run(Machine& m, int halves);
    void lampStep(Machine& m);
    void processChunk(const float* inL, const float* inR, float* outL, float* outR, int n, const float* sidechain);
    std::unique_ptr<Machine> machine_;
    std::mutex swap_;
    std::atomic<bool> running_{false};
    std::atomic<float> knob_[kKnobs];
    std::atomic<float> bank_[3][3];
    std::atomic<int> mode_{0};
    std::atomic<bool> sidechainMode_{false};
    std::atomic<float> want_[3], amountStored_[3];
    std::atomic<float> stored_[3][3];
    std::atomic<bool> btn_[kButtons], down_[kButtons];   // btn_: what the user asks for; down_: what the firmware's pin shows (includes the engine's own presses)
    std::atomic<int> wantEngaged_{-1}, wantMuted_[3], wantCombo_{0};
    enum { kLampMeterL = 0, kLampMeterR = 7, kLampPreset = 14, kLampMode = 17, kLampMute = 20, kLampEngaged = 23, kLampVu = 24, kLamps = 25 };
    std::atomic<float> lamp_[kLamps];
    std::atomic<int> mutedBits_{0}, compBits_{7};   // compressors are on in the default preset
    std::atomic<double> load_{0};
    double hostRate_ = 96000;
    int latency_ = 0, chunk_ = 2048, upMax_ = 0;
    std::vector<float> dryL_, dryR_, delayedL_, delayedR_;   // the host's input delayed by the latency: the relay-bypass path, and the audio until the firmware is up
    int dryPos_ = 0;
};

}  // namespace sm
