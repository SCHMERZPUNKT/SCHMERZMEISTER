// A small Cortex-M4F machine on Dynarmic: flash, SRAM, CCM, a logging peripheral file, and the M-profile pieces
// (special registers, CPS, exception entry/return) that an A-profile JIT does not have. Spike quality.
#pragma once
#include <dynarmic/interface/A32/a32.h>
#include <dynarmic/interface/A32/config.h>
#include <cstdint>
#include <functional>
#include <array>
#include <bitset>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sm {

struct RegStat { uint64_t reads = 0, writes = 0; uint32_t lastRead = 0, lastWrite = 0, firstPc = 0; };

class Mcu final : public Dynarmic::A32::UserCallbacks {
public:
    Mcu();
    // Loads a raw flash image at 0x08000000 (also visible at 0 like BOOT0=low). Returns false if it does not fit.
    bool loadFlash(const std::vector<uint8_t>& image);
    void reset();                       // SP and PC from the vector table at 0x08000000
    // Runs up to maxTicks instruction ticks. Returns a reason when it stopped early, empty otherwise.
    std::string run(uint64_t maxTicks);
    uint32_t pc() const { return jit->Regs()[15]; }
    uint32_t fpscr() const { return jit->Fpscr(); }
    uint64_t ticks() const { return total_; }
    void dumpPeripherals(FILE* f) const;
    bool verbose = false;
    void raiseIrq(int irq) { pending_.set(16 + irq); }           // a peripheral asserts its interrupt line
    void setAdc(int ch, uint16_t v) { if (ch >= 0 && ch < 16) adc_[ch] = v; }   // host-side knob / expression value (12 bit)
    // Audio: the I2S2 full-duplex DMA pair. in() must provide n stereo frames, out() receives n frames the DAC would have played.
    std::function<void(float* l, float* r, int n)> audioIn;
    // The 96 kHz ADC2 stream (the expression / sidechain input jack, 12 bit, silence at 2048): called for n samples every half millisecond. Unset or false: the constant from setAdc(8).
    std::function<bool(uint16_t* out, int n)> adc2In;   // return false to leave the constant
    std::function<void(const float* l, const float* r, int n)> audioOut;
    uint64_t idleTicks() const { return idleTotal_; }
    uint64_t halfBuffers() const { return halves_; }
    static constexpr uint64_t kTicksPerHalf = 165888;   // 96 frames at 96 kHz on a 165.888 MHz core
    // GPIO: inputs are driven by the host (default all high = pulled up, switches open); outputs are tracked for LED inference.
    void setGpioIn(int port, uint16_t v) { gpioIn_[port] = v; }
    uint16_t gpioOdr(int port) const { return odr_[port]; }
    uint16_t gpioModer(int port) const;                      // bit per pin: 1 = output
    void trackLeds(bool on) { track_ = on; ledTime_ = 0; for (auto& t : tog_) t = 0; for (auto& r : duty_) r.fill(0); }
    // Time (in ticks) that pin a (port*16+pin) was high while pin b was low, since trackLeds(true).
    uint64_t duty(int a, int b) const { return duty_[a][b]; }
    uint64_t toggles(int pin) const { return tog_[pin]; }
    // Lamps are dimmed by PWM: the fraction of the time since the last call that a pin was high (0..1), for all 80 pins; restarts the interval.
    void sampleDuty(float* out80);
    uint64_t ledTime() const { return ledTime_; }
    // Flash: programming and sector erase as on an STM32F4 (writes are AND-ed in, erase sets 0xFF). Sectors the firmware changed
    // are reported so a host can keep them (saved presets).
    static int flashSectorOf(uint32_t off);
    static uint32_t flashSectorStart(int s);
    static uint32_t flashSectorSize(int s);
    uint32_t flashDirtyMask() const { return flashDirty_; }
    void flashClearDirty() { flashDirty_ = 0; }
    const uint8_t* flashData() const { return flash_.data(); }
    void flashSetSector(int s, const uint8_t* data) { std::copy(data, data + flashSectorSize(s), flash_.begin() + flashSectorStart(s)); shadow_ = flash_; }
    void recent(FILE* f) const;
    bool readMem(uint32_t a, uint32_t n, std::vector<uint8_t>& out) { for (uint32_t i = 0; i < n; i++) { auto* p = mem(a + i, 1); if (!p) return false; out.push_back(*p); } return true; }
    uint32_t reg(int i) const { return jit->Regs()[i]; }
    const std::vector<std::string>& i2cLog() const { return i2cLog_; }
    uint64_t trapCount() const { return traps_; }
    uint64_t irqCount() const { return irqs_; }

    // UserCallbacks
    uint8_t MemoryRead8(uint32_t a) override { return rd(a, 1); }
    uint16_t MemoryRead16(uint32_t a) override { return rd(a, 2); }
    uint32_t MemoryRead32(uint32_t a) override { return rd(a, 4); }
    uint64_t MemoryRead64(uint32_t a) override { return rd(a, 4) | (uint64_t)rd(a + 4, 4) << 32; }
    void MemoryWrite8(uint32_t a, uint8_t v) override { wr(a, 1, v); }
    void MemoryWrite16(uint32_t a, uint16_t v) override { wr(a, 2, v); }
    void MemoryWrite32(uint32_t a, uint32_t v) override { wr(a, 4, v); }
    void MemoryWrite64(uint32_t a, uint64_t v) override { wr(a, 4, (uint32_t)v); wr(a + 4, 4, (uint32_t)(v >> 32)); }
    std::optional<uint32_t> MemoryReadCode(uint32_t a) override;
    void InterpreterFallback(uint32_t pc, size_t n) override;
    void CallSVC(uint32_t swi) override;
    void ExceptionRaised(uint32_t pc, Dynarmic::A32::Exception e) override;
    void AddTicks(uint64_t t) override { ticks_ = ticks_ > t ? ticks_ - t : 0; total_ += t; }
    uint64_t GetTicksRemaining() override { return ticks_; }

private:
    uint8_t* mem(uint32_t a, uint32_t size);     // host pointer for flash/SRAM/CCM, or null
    uint32_t rd(uint32_t a, int size);
    void wr(uint32_t a, int size, uint32_t v);
    uint32_t periphRead(uint32_t a);
    void periphWrite(uint32_t a, uint32_t v);
    bool emulateM(uint32_t pc);                  // MSR/MRS/CPS; false if not one of them
    // M-profile exception model
    void advanceTime(uint64_t dt);
    void serviceInterrupts();
    void enterException(int exc);
    void returnFromException(uint32_t excret);
    uint32_t priorityOf(int exc) const;
    uint32_t groupOf(uint32_t pri) const;
    void dmaAdc();
    void i2sBoundary();
    void adc2Boundary();
    uint32_t cfg(uint32_t a) const { auto it = regs_.find(a); return it == regs_.end() ? 0u : it->second; }
    void stop(const std::string& why) { stopReason_ = why; jit->HaltExecution(); }

    std::unique_ptr<std::array<uint8_t*, Dynarmic::A32::UserConfig::NUM_PAGE_TABLE_ENTRIES>> pages_;   // direct access for flash, SRAM, CCM
    std::vector<uint8_t> shadow_;                // flash as last seen by the controller, to find what a programming sequence changed
    void mapPages(); void scanFlash();
    std::unique_ptr<Dynarmic::A32::Jit> jit;
    std::vector<uint8_t> flash_, sram_, ccm_;
    std::map<uint32_t, uint32_t> regs_;          // peripheral register file
    std::map<uint32_t, RegStat> stats_;
    uint64_t ticks_ = 0, total_ = 0;
    std::string stopReason_;
    uint32_t primask_ = 0, basepri_ = 0, faultmask_ = 0, control_ = 0, psp_ = 0, msp_ = 0;
    uint32_t spinAddr_ = ~0u; uint64_t spinCount_ = 0; bool retry_ = false; uint32_t remap_ = 0;
    struct Active { int exc; uint32_t pri; };
    std::vector<Active> active_;
    std::bitset<256> pending_, enabled_;
    uint32_t stLoad_ = 0, stVal_ = 0, stCtrl_ = 0; bool stCount_ = false;
    bool idle_ = false, pspActive_ = false;
    uint64_t traps_ = 0, irqs_ = 0, halves_ = 0, i2sNext_ = 0, adc2Next_ = 0, adc2Count_ = 0; bool i2sRunning_ = false; uint64_t idleTotal_ = 0;
    uint32_t dma1Lisr_ = 0, dma2Lisr_ = 0;
    uint16_t gpioIn_[5] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF}, odr_[5] = {0, 0, 0, 0, 0};
    bool track_ = false; uint64_t ledTime_ = 0, ledLast_ = 0; std::array<std::array<uint64_t, 80>, 80> duty_{};
    uint64_t tog_[80] = {}; uint64_t highAcc_[80] = {}, highSince_ = 0, portLast_[5] = {};
    uint32_t flashKeyState_ = 0, flashCr_ = 0x80000000u, flashSr_ = 0, flashDirty_ = 0;
    bool flashProgram(uint32_t off, int size, uint32_t v);
    void flashControl(uint32_t v);
    void gpioChanged(int port, uint16_t newOdr);
    // DWT cycle counter, CRC unit, I2C slaves that ACK everything and log what they are sent
    uint32_t dwtCtrl_ = 0; int64_t dwtOff_ = 0; uint32_t crc_ = 0xFFFFFFFF;
    struct I2c { uint32_t sr1 = 0, cr1 = 0; bool busy = false, addrPhase = false, read = false, tx = false; uint32_t addr = 0; std::string line; } i2c_[3];
    std::vector<std::string> i2cLog_;
    struct Acc { uint32_t addr, val, pc; bool write; }; Acc ring_[48]; uint32_t ringPos_ = 0;
    void note(uint32_t a, uint32_t v, bool w) { ring_[ringPos_++ % 48] = {a, v, pc(), w}; }
    uint32_t i2cRead(int n, uint32_t off); void i2cWrite(int n, uint32_t off, uint32_t v);
    uint16_t adc_[16] = {2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048};
};

const char* periphName(uint32_t addr);

}  // namespace sm
