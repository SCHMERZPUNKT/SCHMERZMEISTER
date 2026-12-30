#include "engine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>

namespace sm {

// ---- resampler --------------------------------------------------------------------------------------------------------

void Resampler::init(double inRate, double outRate) {
    step_ = inRate / outRate;
    const double scale = std::max(1.0, step_);            // downsampling: the kernel stretches so it still low-passes at the new Nyquist
    half_ = (int)std::ceil(12.0 * scale); taps_ = 2 * half_;
    const double fc = 0.97 / scale;                       // cutoff in cycles per input sample times 2 (1 = input Nyquist)
    table_.assign((size_t)(kPhases + 1) * taps_, 0.f);
    for (int p = 0; p <= kPhases; p++) {
        const double frac = (double)p / kPhases; double sum = 0;
        for (int t = 0; t < taps_; t++) {
            const double x = (t - half_ + 1) - frac;      // distance from the output position, in input samples
            const double u = x / half_, w = std::fabs(u) < 1 ? 0.42 + 0.5 * std::cos(M_PI * u) + 0.08 * std::cos(2 * M_PI * u) : 0.0;
            const double a = M_PI * x * fc, s = std::fabs(a) < 1e-9 ? 1.0 : std::sin(a) / a;
            const double h = fc * s * w; table_[(size_t)p * taps_ + t] = (float)h; sum += h;
        }
        for (int t = 0; t < taps_; t++) table_[(size_t)p * taps_ + t] = (float)(table_[(size_t)p * taps_ + t] / sum);
    }
    for (auto& r : ring_) r.assign(kRing, 0.f);
    reset();
}
void Resampler::reset() { for (auto& r : ring_) std::fill(r.begin(), r.end(), 0.f); written_ = 0; pos_ = 0; }

int Resampler::process(const float* inL, const float* inR, int n, float* outL, float* outR, int maxOut) {
    for (int i = 0; i < n; i++) { ring_[0][(written_ + i) & (kRing - 1)] = inL[i]; ring_[1][(written_ + i) & (kRing - 1)] = inR[i]; }
    written_ += n;
    int produced = 0;
    while (produced < maxOut) {
        const int64_t base = (int64_t)std::floor(pos_);
        if (base + half_ >= (int64_t)written_) break;     // not enough look-ahead yet
        const double frac = pos_ - base; const double fp = frac * kPhases; const int p0 = (int)fp; const float lerp = (float)(fp - p0);
        const float* h0 = &table_[(size_t)p0 * taps_]; const float* h1 = h0 + taps_;
        float a = 0, b = 0;
        for (int t = 0; t < taps_; t++) {
            const int64_t idx = base - half_ + 1 + t; const float h = h0[t] + (h1[t] - h0[t]) * lerp;
            if (idx >= 0) { a += h * ring_[0][idx & (kRing - 1)]; b += h * ring_[1][idx & (kRing - 1)]; }
        }
        outL[produced] = a; outR[produced] = b; produced++; pos_ += step_;
    }
    return produced;
}

// ---- machine and controls ---------------------------------------------------------------------------------------------

namespace {
struct Pin { int port, pin; };
constexpr Pin kMeterL[7] = {{1, 7}, {1, 8}, {1, 9}, {0, 0}, {0, 2}, {0, 1}, {0, 3}};
constexpr Pin kMeterR[7] = {{1, 6}, {1, 5}, {1, 4}, {1, 3}, {0, 11}, {0, 10}, {0, 9}};
constexpr Pin kPresetLed[3] = {{0, 12}, {0, 15}, {3, 2}};        // slots 1, 2, 3: the PRESET switch (PA8) walks them; the pending slot blinks until BYPASS confirms
constexpr Pin kModeLed[3] = {{2, 0}, {2, 1}, {0, 5}};            // m/side, comp, eq: the MODE button (PB2) walks eq, comp, m/side; eq at start-up
constexpr Pin kMuteLed[3] = {{2, 10}, {2, 11}, {2, 12}};
constexpr Pin kEngagedLed = {2, 9}, kVuLed = {2, 2};
constexpr Pin kButtonPin[kButtons] = {{2, 8}, {0, 8}, {1, 2}, {2, 3}, {2, 13}, {2, 14}, {2, 15}};   // bypass PC8, preset PA8, mode PB2, vu PC3, mutes PC13-15; active low
constexpr int kBandKnob[3] = {kLow, kMid, kHigh};
constexpr int kBankRampMs = 60;
constexpr int kLongPressMs = 800;     // the firmware calls a press over about 700 ms a long one; VU held this long is not stepped when released
constexpr int kComboTapMs = 150;
// The firmware's working preset record (0x60 bytes, found in the disassembly: a preset is saved and recalled by copying it): per band, six words, of
// which the first three are the knob positions (0..1, as floats) of comp, eq and m/side. Band 0 starts at +4.
constexpr uint32_t kRecordBands = 0x10005484u, kRecordSidechainFlag = 0x100054dcu, kRecordAmount = 0x10005494u;   // per band (stride 0x18): the sidechain amount at +0x10 of the band's words (-1..+1), the expression amount at +0x14   // the flag word at +0x5c of the record: set by the VU + MODE command, which is sidechain mode (the manual)
constexpr int kRecordWord[3] = {1, 0, 2};   // engine mode (eq, comp, m/side) -> word in the band
constexpr int kBootMs = 2600, kSettleMs = 400;
constexpr uint16_t kRestAdc = 1900;       // where the knobs are when the firmware starts: it only acts on a knob that moves
constexpr int kFirmwareFrames = 350;      // 96 kHz frames of latency the firmware adds: tools/enginetest measures 542 in total with the 192-frame FIFO
}  // namespace

struct Engine::Machine {
    Mcu mcu;
    // host <-> 96 kHz
    Resampler up, down;
    std::vector<float> inL, inR, outL, outR;               // 96 kHz FIFOs (linear, compacted)
    int inCount = 0, outCount = 0;
    std::vector<float> upL, upR, dnL, dnR;                 // scratch: the up-sampled input (96 kHz) and the down-sampled output (host rate)
    float wet = 0.f;                                       // 1 = processed, 0 = dry (smoothed); starts dry and fades in when the wet path has real data
    int settle = 0;                                        // host samples until the wet path has real audio
    bool pass = false;                                     // host rate is 96 kHz: no resampling
    int holdMs[kButtons] = {};
    int autoHold[kButtons] = {}, syncCool[4] = {}, syncTries[4] = {};
    uint64_t halves = 0;
    Resampler upSc;                                        // the sidechain input to 96 kHz (mono, fed to both channels of the resampler)
    std::vector<float> scL, scR, scFifo;                   // scratch for the resampler's output, and the 96 kHz sidechain FIFO
    int scCount = 0; bool scLive = false;                  // samples in the FIFO; whether this block's sidechain is being fed
    int am = 0, amMs = 0, amBand = 0, amFrom = 0;          // setting a sidechain amount: 0 idle, 1 VU held waiting for the long press, 2 moving a band's knob, 3 let go and wait
    int downMs[kButtons] = {}, combo = 0, comboLeft = 0;   // ms each switch has been down; the VU + MODE sequence: 0 idle, 1 waiting for VU's long press, 2 MODE tapped
    int mode = 0, cand = 0, candCount = 0, ramp = 0;       // the pedal's mode (0 eq, 1 comp, 2 m/side), a mode lamp seen for candCount ms, ms left in the move to the new bank
    int known[3][3] = {};                                  // ADC value last driven for each bank: what the firmware has stored for it
    int rampFrom[3] = {};
};

Engine::Engine() { for (auto& l : lamp_) l.store(0.f); for (auto& k : knob_) k.store(0.5f); for (auto& b : bank_) for (auto& v : b) v.store(0.5f); for (auto& b : stored_) for (auto& v : b) v.store(0.5f); for (auto& v : want_) v.store(0.5f); for (auto& v : amountStored_) v.store(0.5f); for (auto& b : btn_) b.store(false); for (auto& b : down_) b.store(false); for (auto& m : wantMuted_) m.store(-1); }
Engine::~Engine() { stop(); }

int Engine::latencyFor(double hostRate) {
    const bool pass = std::fabs(hostRate - kRate) < 0.5;
    // The resampling kernels are centred (zero delay); what delays the signal is the silence in front of the output FIFO (192 frames plus
    // the down-sampler's look-ahead, so it never starves) and the firmware's own frames.
    const int downHalf = pass ? 0 : (int)std::ceil(12.0 * std::max(1.0, kRate / hostRate));
    return (int)std::ceil((kFirmwareFrames + 192 + downHalf) * hostRate / kRate);
}

bool Engine::looksLikeImage(const std::vector<uint8_t>& d) {
    if (d.size() < 0x10100 || d.size() > (1u << 20)) return false;
    auto w = [&](size_t o) { uint32_t v; std::memcpy(&v, &d[o], 4); return v; };
    auto ok = [&](size_t o) { const uint32_t sp = w(o), rs = w(o + 4); return (sp >> 20 == 0x200 || sp >> 16 == 0x1001) && (rs & 1) && (rs >> 24) == 0x08 && (rs & 0xFFFFFF) < d.size() + 0x100000; };
    return ok(0) && ok(0x10000);
}

Leds Engine::leds() const {
    Leds l; auto g = [&](int i) { return lamp_[i].load(std::memory_order_relaxed); };
    for (int i = 0; i < 7; i++) { l.meterL[i] = g(kLampMeterL + i); l.meterR[i] = g(kLampMeterR + i); }
    for (int i = 0; i < 3; i++) { l.preset[i] = g(kLampPreset + i); l.mode[i] = g(kLampMode + i); l.mute[i] = g(kLampMute + i); }
    l.engaged = g(kLampEngaged); l.vu = g(kLampVu);
    return l;
}
// Pin of each lamp, in the order of Engine::kLamp*.
static Pin lampPin(int i) {
    if (i < 7) return kMeterL[i]; if (i < 14) return kMeterR[i - 7]; if (i < 17) return kPresetLed[i - 14]; if (i < 20) return kModeLed[i - 17];
    if (i < 23) return kMuteLed[i - 20]; return i == 23 ? kEngagedLed : kVuLed;
}

int Engine::adcFor(int, float p) { return (int)std::lround(std::min(1.f, std::max(0.f, p)) * 4095.f); }   // linear: the manual puts the EQ knobs' 0 dB at noon

// One millisecond of the pedal's time: controls in, the machine for 96 frames, lamps out.
void Engine::applyControls(Machine& m) {
    uint16_t in[5] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
    const bool engaged = lamp_[kLampEngaged].load() > 0.5f;
    // Parameters that are switches: tap the footswitch until the lamp agrees (three tries, then leave it).
    auto sync = [&](int slot, std::atomic<int>& request, bool litWanted, bool lit, int button) {   // request < 0: nothing pending
        if (request.load() < 0) { m.syncTries[slot] = 0; return; }
        if (m.syncCool[slot] > 0) { m.syncCool[slot]--; return; }
        if (lit == litWanted) { request.store(-1); m.syncTries[slot] = 0; return; }
        if (m.syncTries[slot]++ >= 3) { request.store(-1); return; }
        m.autoHold[button] = 90; m.syncCool[slot] = 700;
    };
    sync(0, wantEngaged_, wantEngaged_.load() == 1, engaged, kBypass);
    if (engaged) for (int b = 0; b < 3; b++) sync(1 + b, wantMuted_[b], wantMuted_[b].load() == 0, !muted(b), kMuteLow + b);   // mutes do not work while bypassed
    if (wantCombo_.exchange(0) != 0 && m.combo == 0) m.combo = 1;
    if (m.combo == 1) {
        m.autoHold[kVu] = 2;                                                           // VU stays down whatever the user does
        if (m.downMs[kVu] >= kLongPressMs) { m.autoHold[kMode] = kComboTapMs; m.comboLeft = kComboTapMs; m.combo = 2; }
    } else if (m.combo == 2) {
        m.autoHold[kVu] = 2;
        if (--m.comboLeft <= 0) m.combo = 0;
    }
    {   // the sidechain amounts: only in sidechain mode, and not while the VU + MODE command runs
        auto pending = [&](int b) { return std::fabs(want_[b].load() - amountStored_[b].load()) > 0.012f; };
        const bool wanted = pending(0) || pending(1) || pending(2);
        if (m.am == 0 && wanted && sidechainMode_.load() && m.combo == 0 && engaged && !btn_[kVu].load()) { m.am = 1; m.amMs = 0; }
        if (m.am >= 1 && m.am <= 2) m.autoHold[kVu] = 2;
        if (m.am == 1 && m.downMs[kVu] >= kLongPressMs) {
            m.am = 2; m.amMs = 0; m.amBand = pending(0) ? 0 : pending(1) ? 1 : pending(2) ? 2 : -1;
            if (m.amBand >= 0) m.amFrom = m.known[m.mode][m.amBand]; else m.am = 3;
        } else if (m.am == 2) {
            if (++m.amMs >= 260) {                                                    // 100 ms of moving, the rest to let the firmware take it
                int next = -1; for (int b = 0; b < 3; b++) if (b != m.amBand && pending(b)) { next = b; break; }
                if (next >= 0) { m.amBand = next; m.amFrom = m.known[m.mode][next]; m.amMs = 0; } else { m.am = 3; m.amMs = 0; }
            }
        } else if (m.am == 3 && ++m.amMs >= 500) m.am = 0;                            // VU is up; the knob went back to its own value after 300 ms
    }
    for (int b = 0; b < kButtons; b++) {
        if (btn_[b].load()) m.holdMs[b] = 80;                  // a click is shorter than the firmware's switch scan
        const bool down = m.holdMs[b] > 0 || m.autoHold[b] > 0;
        if (m.holdMs[b] > 0 && !btn_[b].load()) m.holdMs[b]--;
        if (m.autoHold[b] > 0) m.autoHold[b]--;
        m.downMs[b] = down ? m.downMs[b] + 1 : 0;
        down_[b].store(down, std::memory_order_relaxed);
        if (down) in[kButtonPin[b].port] &= (uint16_t)~(1u << kButtonPin[b].pin);
    }
    for (int p = 0; p < 5; p++) m.mcu.setGpioIn(p, in[p]);
    if ((m.halves & 7) == 0) {   // what the firmware has stored; the banks not showing follow it (a preset recall changes them)
        for (int md = 0; md < 3; md++) for (int b = 0; b < 3; b++) {
            std::vector<uint8_t> raw; float f;
            if (!m.mcu.readMem(kRecordBands + 0x18u * (uint32_t)b + 4u * (uint32_t)kRecordWord[md], 4, raw)) continue;
            std::memcpy(&f, raw.data(), 4);
            if (!(f >= 0.f && f <= 1.f)) continue;
            stored_[md][b].store(f, std::memory_order_relaxed);
            if (md != m.mode) m.known[md][b] = adcFor(0, f);
        }
    }
    if ((m.halves & 7) == 0) { std::vector<uint8_t> raw; uint32_t f; if (m.mcu.readMem(kRecordSidechainFlag, 4, raw)) { std::memcpy(&f, raw.data(), 4); sidechainMode_.store(f == 1, std::memory_order_relaxed); } }
    if ((m.halves & 7) == 0) for (int b = 0; b < 3; b++) {
        std::vector<uint8_t> raw; float f;
        if (m.mcu.readMem(kRecordAmount + 0x18u * (uint32_t)b, 4, raw)) { std::memcpy(&f, raw.data(), 4); if (f >= -1.f && f <= 1.f) amountStored_[b].store((f + 1.f) * 0.5f, std::memory_order_relaxed); }
    }
    // Mode from the lamps (the firmware lights one): a change that holds for 25 ms is a mode switch.
    int lit = -1; float best = 0.03f; for (int i = 0; i < 3; i++) { const float v = lamp_[kLampMode + i].load(std::memory_order_relaxed); if (v > best) { best = v; lit = 2 - i; } }
    if (lit >= 0 && lit != m.mode) {
        if (lit == m.cand) ++m.candCount; else { m.cand = lit; m.candCount = 1; }
        if (m.candCount >= 25) { m.mode = lit; mode_.store(lit); m.ramp = kBankRampMs; for (int b = 0; b < 3; b++) m.rampFrom[b] = m.known[lit][b]; }
    } else m.candCount = 0;
    for (int k = 0; k < kKnobs; k++) m.mcu.setAdc(k, (uint16_t)adcFor(k, knob_[k].load()));
    for (int b = 0; b < 3; b++) {
        const int target = adcFor(kBandKnob[b], bank_[m.mode][b].load());
        const int v = m.ramp > 0 ? target + (int)std::lround((m.rampFrom[b] - target) * (double)m.ramp / kBankRampMs) : target;
        m.known[m.mode][b] = v;
        int drive = v;
        // The knob goes to the amount with VU held, and stays there until the firmware has surely seen VU let go (it still counts it as held for a moment, and would take the
        // knob going back as another amount).
        // The firmware only takes a knob that moves, so the knob always arrives from the far side of the target (a target equal to where the knob rests still has to be reached by a move).
        if ((m.am == 2 || (m.am == 3 && m.amMs < 300)) && b == m.amBand) {
            const int target = adcFor(kBandKnob[b], want_[b].load()), far = target < 2048 ? std::min(4095, target + 900) : std::max(0, target - 900);
            if (m.am == 3 || m.amMs >= 160) drive = target;
            else if (m.amMs < 80) drive = m.amFrom + (int)std::lround((far - m.amFrom) * (m.amMs / 80.0));
            else drive = far + (int)std::lround((target - far) * ((m.amMs - 80) / 80.0));
        }
        m.mcu.setAdc(kBandKnob[b], (uint16_t)drive);
    }
    if (m.ramp > 0) m.ramp--;
}

void Engine::prepare(double hostRate, int maxBlock) {
    hostRate_ = hostRate; chunk_ = std::max(64, std::min(maxBlock, 2048));
    upMax_ = (int)std::ceil(chunk_ * kRate / hostRate) + 16;
    latency_ = latencyFor(hostRate);
    dryL_.assign((size_t)std::max(1, latency_), 0.f); dryR_ = dryL_; dryPos_ = 0;
    delayedL_.assign((size_t)chunk_, 0.f); delayedR_ = delayedL_;
}

bool Engine::start(const std::vector<uint8_t>& image, const std::vector<uint8_t>& userFlash) {
    if (!looksLikeImage(image)) return false;
    auto m = std::make_unique<Machine>();
    if (!m->mcu.loadFlash(image)) return false;
    if (userFlash.size() == 3 * 0x4000u) for (int s = 1; s <= 3; s++) m->mcu.flashSetSector(s, &userFlash[(size_t)(s - 1) * 0x4000]);
    m->mcu.flashClearDirty();
    const double hostRate = hostRate_; m->pass = std::fabs(hostRate - kRate) < 0.5;
    if (!m->pass) { m->up.init(hostRate, kRate); m->down.init(kRate, hostRate); m->upSc.init(hostRate, kRate); }
    const int cap = 96 * 8 + upMax_ + 512;
    for (auto* v : {&m->inL, &m->inR, &m->outL, &m->outR}) v->assign((size_t)cap, 0.f);
    m->scL.assign((size_t)upMax_, 0.f); m->scR = m->scL; m->scFifo.assign((size_t)cap, 0.f);
    m->upL.assign((size_t)upMax_, 0.f); m->upR = m->upL; m->dnL.assign((size_t)chunk_, 0.f); m->dnR = m->dnL;
    // Output FIFO starts with silence so the host-rate side never starves between 96-frame blocks.
    const int downHalf = m->pass ? 0 : m->down.delayIn();
    const int preroll = 192 + downHalf;
    m->outCount = preroll;
    // latency, host samples: up filter + the firmware's own (96 frames in, 96 out plus its processing, kFirmwareFrames) + FIFO + down filter
    m->settle = latency_ + (int)(0.02 * hostRate);          // the wet path needs its latency to fill, then a fade

    // Boot: noise on both inputs while the JIT sees the audio path, knobs at rest. Then the first knob move (targets), then settle.
    uint32_t seed = 1; auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 8388608.0f - 1.0f; };
    m->mcu.audioIn = [&](float* l, float* r, int k) { for (int i = 0; i < k; i++) { l[i] = 0.05f * rnd(); r[i] = 0.05f * rnd(); } };
    m->mcu.setAdc(8, 0);                                   // the sidechain input at rest: silence (a unipolar signal, see the feed below)
    m->mcu.reset();
    for (int ms = 0; ms < kBootMs; ms++) { for (int k = 0; k < kKnobs; k++) m->mcu.setAdc(k, kRestAdc); m->mcu.run(Mcu::kTicksPerHalf); lampStep(*m); }
    // From here the machine pulls its input from the FIFO and pushes its output to the other.
    Machine* mp = m.get();
    m->mcu.audioIn = [mp](float* l, float* r, int k) {
        const int have = std::min(mp->inCount, k);
        std::memcpy(l, mp->inL.data(), (size_t)have * 4); std::memcpy(r, mp->inR.data(), (size_t)have * 4);
        for (int i = have; i < k; i++) l[i] = r[i] = 0.f;
        mp->inCount -= have; std::memmove(mp->inL.data(), mp->inL.data() + have, (size_t)mp->inCount * 4); std::memmove(mp->inR.data(), mp->inR.data() + have, (size_t)mp->inCount * 4);
    };
    m->mcu.adc2In = [this, mp](uint16_t* out, int k) -> bool {   // the sidechain feed; what is fed is always used up, but only heard while the firmware is in sidechain mode
        if (!mp->scLive) return false;
        const int used = std::min(mp->scCount, k);
        const bool heard = sidechainMode_.load(std::memory_order_relaxed);
        // The firmware scales the raw sample by 1/4096 and follows its absolute value (no bias removed), so the input is a unipolar signal with silence at 0 counts:
        // the sidechain is fed as |x|, full scale 4095 (the level the jack's front end gives is not known; 0 dBFS is taken as full scale).
        if (heard) { for (int i = 0; i < used; i++) out[i] = (uint16_t)std::min(4095, (int)std::lround(std::fabs(mp->scFifo[(size_t)i]) * 4095.f)); for (int i = used; i < k; i++) out[i] = 0; }
        if (used > 0) { mp->scCount -= used; std::memmove(mp->scFifo.data(), mp->scFifo.data() + used, (size_t)mp->scCount * 4); }
        return heard;
    };
    m->mcu.audioOut = [mp](const float* l, const float* r, int k) {
        if (mp->outCount + k > (int)mp->outL.size()) return;   // host stalled: drop rather than grow
        std::memcpy(mp->outL.data() + mp->outCount, l, (size_t)k * 4); std::memcpy(mp->outR.data() + mp->outCount, r, (size_t)k * 4); mp->outCount += k;
    };
    // The knob move: any change from the resting reading counts; make sure a target equal to the rest value still differs.
    for (int ms = 0; ms < kSettleMs; ms++) {
        for (int k = 0; k < kKnobs; k++) { int v = adcFor(k, knob_[k].load()); for (int b = 0; b < 3; b++) if (k == kBandKnob[b]) v = adcFor(k, bank_[0][b].load()); if (v == kRestAdc) v++; m->mcu.setAdc(k, (uint16_t)v); }
        m->mcu.run(Mcu::kTicksPerHalf); lampStep(*m);
    }
    // Visit comp and m/side once to give each bank its value (a sweep over the whole range gets past the firmware's pickup), then back to eq.
    // The output is thrown away below, so this is not heard.
    auto step = [&](const int* band, bool modeDown) {
        uint16_t in[5] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF}; if (modeDown) in[kButtonPin[kMode].port] &= (uint16_t)~(1u << kButtonPin[kMode].pin);
        for (int p = 0; p < 5; p++) m->mcu.setGpioIn(p, in[p]);
        for (int k = 0; k < kKnobs; k++) { int v = adcFor(k, knob_[k].load()); for (int b = 0; b < 3; b++) if (k == kBandKnob[b]) v = band[b]; m->mcu.setAdc(k, (uint16_t)v); }
        m->mcu.run(Mcu::kTicksPerHalf); lampStep(*m);
    };
    int cur[3]; for (int b = 0; b < 3; b++) cur[b] = adcFor(kBandKnob[b], bank_[0][b].load());
    for (int md = 1; md <= 3; md++) {
        for (int i = 0; i < 120; i++) step(cur, true);
        for (int i = 0; i < 350; i++) step(cur, false);
        if (md == 3) break;                                                           // back in eq
        int tgt[3]; for (int b = 0; b < 3; b++) tgt[b] = adcFor(kBandKnob[b], bank_[md][b].load());
        int v[3];
        for (int i = 0; i < 150; i++) { for (int b = 0; b < 3; b++) v[b] = i < 10 ? 0 : i < 50 ? (i - 10) * 4095 / 40 : tgt[b]; step(v, false); }
        for (int b = 0; b < 3; b++) { cur[b] = tgt[b]; m->known[md][b] = tgt[b]; }
    }
    for (int b = 0; b < 3; b++) { cur[b] = adcFor(kBandKnob[b], bank_[0][b].load()); m->known[0][b] = cur[b]; }
    for (int i = 0; i < 100; i++) step(cur, false);
    m->mode = 0; mode_.store(0);
    m->inCount = 0; m->outCount = preroll; std::fill(m->outL.begin(), m->outL.end(), 0.f); std::fill(m->outR.begin(), m->outR.end(), 0.f);
    running_.store(false, std::memory_order_release);
    { std::lock_guard<std::mutex> lk(swap_); machine_ = std::move(m); }
    running_.store(true, std::memory_order_release);
    return true;
}

void Engine::stop() { running_.store(false, std::memory_order_release); std::lock_guard<std::mutex> lk(swap_); machine_.reset(); }

std::vector<uint8_t> Engine::saveFlash() {
    std::lock_guard<std::mutex> lk(swap_);
    if (!machine_) return {};
    return std::vector<uint8_t>(machine_->mcu.flashData() + 0x4000, machine_->mcu.flashData() + 0x10000);
}

void Engine::run(Machine& m, int halves) {
    for (int i = 0; i < halves; i++) { applyControls(m); m.mcu.run(Mcu::kTicksPerHalf); lampStep(m); m.halves++; }
}

void Engine::lampStep(Machine& m) {
    float d[80]; m.mcu.sampleDuty(d);
    for (int i = 0; i < kLamps; i++) { const Pin p = lampPin(i); const float v = lamp_[i].load(std::memory_order_relaxed); lamp_[i].store(v + 0.1f * (d[p.port * 16 + p.pin] - v), std::memory_order_relaxed); }
    if (lamp_[kLampEngaged].load(std::memory_order_relaxed) > 0.5f) {   // a muted band's lamp is semi-dimmed; when bypassed every lamp is dim, so keep the last answer
        // measured: lit (about 1) = compressor on, semi-dimmed (about 0.2) = muted, off (0) = compressor off
        int muted = 0, comp = 0;
        for (int b = 0; b < 3; b++) { const float v = lamp_[kLampMute + b].load(std::memory_order_relaxed); muted |= (v > 0.08f && v < 0.6f) << b; comp |= (v >= 0.6f) << b; }
        mutedBits_.store(muted, std::memory_order_relaxed); compBits_.store(comp, std::memory_order_relaxed);
    }
}

void Engine::process(const float* inL, const float* inR, float* outL, float* outR, int n, const float* sidechain) {
    for (int done = 0; done < n; done += chunk_) {
        const int k = std::min(chunk_, n - done);
        processChunk(inL + done, inR + done, outL + done, outR + done, k, sidechain != nullptr ? sidechain + done : nullptr);
    }
}

void Engine::processChunk(const float* inL, const float* inR, float* outL, float* outR, int n, const float* sidechain) {
    // The host's input delayed by the latency: it is what the output is while the firmware is starting, and the relay-bypass path after.
    const int len = (int)dryL_.size();
    for (int i = 0; i < n; i++) {
        delayedL_[(size_t)i] = dryL_[(size_t)dryPos_]; delayedR_[(size_t)i] = dryR_[(size_t)dryPos_];
        dryL_[(size_t)dryPos_] = inL[i]; dryR_[(size_t)dryPos_] = inR[i]; if (++dryPos_ == len) dryPos_ = 0;
    }
    std::unique_lock<std::mutex> lk(swap_, std::try_to_lock);                  // a restart may be swapping the machine
    Machine* mp = machine_.get();
    if (!lk.owns_lock() || !running_.load(std::memory_order_acquire) || !mp) {
        std::memcpy(outL, delayedL_.data(), (size_t)n * 4); std::memcpy(outR, delayedR_.data(), (size_t)n * 4); return;
    }
    Machine& m = *mp;
    const auto t0 = std::chrono::steady_clock::now();
    // Wet path, in 96 kHz frames.
    float* ul = m.upL.data(); float* ur = m.upR.data(); int got;
    if (m.pass) { std::memcpy(ul, inL, (size_t)n * 4); std::memcpy(ur, inR, (size_t)n * 4); got = n; }
    else got = m.up.process(inL, inR, n, ul, ur, (int)m.upL.size());
    got = std::min(got, (int)m.inL.size() - m.inCount);
    std::memcpy(m.inL.data() + m.inCount, ul, (size_t)got * 4); std::memcpy(m.inR.data() + m.inCount, ur, (size_t)got * 4); m.inCount += got;
    m.scLive = sidechain != nullptr;                                            // the sidechain, resampled alongside the main input
    if (sidechain != nullptr) {
        int sgot;
        if (m.pass) { std::memcpy(m.scL.data(), sidechain, (size_t)n * 4); sgot = n; }
        else sgot = m.upSc.process(sidechain, sidechain, n, m.scL.data(), m.scR.data(), (int)m.scL.size());
        sgot = std::min(sgot, (int)m.scFifo.size() - m.scCount);
        std::memcpy(m.scFifo.data() + m.scCount, m.scL.data(), (size_t)sgot * 4); m.scCount += sgot;
    }
    run(m, m.inCount / 96);
    // Back to the host rate.
    float* dl = m.dnL.data(); float* dr = m.dnR.data(); int produced;
    if (m.pass) {
        produced = std::min(n, m.outCount);
        std::memcpy(dl, m.outL.data(), (size_t)produced * 4); std::memcpy(dr, m.outR.data(), (size_t)produced * 4);
        m.outCount -= produced; std::memmove(m.outL.data(), m.outL.data() + produced, (size_t)m.outCount * 4); std::memmove(m.outR.data(), m.outR.data() + produced, (size_t)m.outCount * 4);
    } else {
        produced = 0; int fed = 0;    // the down-sampler takes what it needs, in small chunks, until it has the n frames
        while (produced < n && fed < m.outCount) {
            const int chunk = std::min(m.outCount - fed, 64);
            produced += m.down.process(m.outL.data() + fed, m.outR.data() + fed, chunk, dl + produced, dr + produced, n - produced); fed += chunk;
        }
        m.outCount -= fed; std::memmove(m.outL.data(), m.outL.data() + fed, (size_t)m.outCount * 4); std::memmove(m.outR.data(), m.outR.data() + fed, (size_t)m.outCount * 4);
    }
    for (int i = produced; i < n; i++) dl[i] = dr[i] = 0.f;                // underrun: silence
    // Dry when the firmware is not up yet or the relay is bypassed; a short cross-fade either way.
    const bool engaged = this->engaged(); const float rate = (float)(1.0 / (0.002 * hostRate_));
    for (int i = 0; i < n; i++) {
        const float target = (m.settle <= 0 && engaged) ? 1.f : 0.f; if (m.settle > 0) m.settle--;   // sample by sample, so the hand-over does not depend on the block size
        if (m.wet < target) m.wet = std::min(target, m.wet + rate); else if (m.wet > target) m.wet = std::max(target, m.wet - rate);
        outL[i] = delayedL_[(size_t)i] * (1.f - m.wet) + dl[i] * m.wet; outR[i] = delayedR_[(size_t)i] * (1.f - m.wet) + dr[i] * m.wet;
    }
    const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), audio = n / hostRate_;
    load_.store(load_.load() * 0.95 + 0.05 * (dt / audio));
}

}  // namespace sm
