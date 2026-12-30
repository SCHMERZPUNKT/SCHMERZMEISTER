#include "mcu.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace sm {

static constexpr uint32_t kFlashBase = 0x08000000, kFlashSize = 1u << 20;
static constexpr uint32_t kSramBase = 0x20000000, kSramSize = 192u << 10;
static constexpr uint32_t kCcmBase = 0x10000000, kCcmSize = 64u << 10;
static constexpr uint32_t kExcReturn = 0xFFFFFFE0;   // fetches here are exception returns

const char* periphName(uint32_t a) {
    static char buf[48];
    struct B { uint32_t base, size; const char* name; };
    static const B t[] = {
        {0x40000000, 0x400, "TIM2"}, {0x40000400, 0x400, "TIM3"}, {0x40000800, 0x400, "TIM4"}, {0x40000C00, 0x400, "TIM5"},
        {0x40001000, 0x400, "TIM6"}, {0x40001400, 0x400, "TIM7"}, {0x40002800, 0x400, "RTC"}, {0x40002C00, 0x400, "WWDG"},
        {0x40003000, 0x400, "IWDG"}, {0x40003800, 0x400, "SPI2/I2S2"}, {0x40003C00, 0x400, "SPI3/I2S3"},
        {0x40004400, 0x400, "USART2"}, {0x40005400, 0x400, "I2C1"}, {0x40005800, 0x400, "I2C2"}, {0x40005C00, 0x400, "I2C3"},
        {0x40007000, 0x400, "PWR"}, {0x40007400, 0x400, "DAC"}, {0x40010000, 0x400, "TIM1"}, {0x40011000, 0x400, "USART1"},
        {0x40012000, 0x100, "ADC1"}, {0x40012100, 0x100, "ADC2"}, {0x40012300, 0x100, "ADC common"},
        {0x40013000, 0x400, "SPI1"}, {0x40013400, 0x400, "SPI4"}, {0x40013800, 0x400, "SYSCFG"}, {0x40013C00, 0x400, "EXTI"},
        {0x40014000, 0x400, "TIM9"}, {0x40015000, 0x400, "SPI5"}, {0x40015400, 0x400, "SPI6"},
        {0x40020000, 0x400, "GPIOA"}, {0x40020400, 0x400, "GPIOB"}, {0x40020800, 0x400, "GPIOC"}, {0x40020C00, 0x400, "GPIOD"},
        {0x40021000, 0x400, "GPIOE"}, {0x40023000, 0x400, "CRC"}, {0x40023800, 0x400, "RCC"}, {0x40023C00, 0x400, "FLASH"},
        {0x40026000, 0x400, "DMA1"}, {0x40026400, 0x400, "DMA2"}, {0xE000E010, 0x10, "SysTick"}, {0xE000E100, 0x300, "NVIC"},
        {0xE000ED00, 0x100, "SCB"}, {0xE000EF30, 0x20, "FPU"}, {0xE0001000, 0x100, "DWT"}, {0xE0042000, 0x100, "DBGMCU"},
    };
    for (auto& b : t) if (a >= b.base && a < b.base + b.size) { std::snprintf(buf, sizeof buf, "%s+%02x", b.name, a - b.base); return buf; }
    std::snprintf(buf, sizeof buf, "%08x", a); return buf;
}

Mcu::Mcu() : flash_(kFlashSize, 0xFF), sram_(kSramSize), ccm_(kCcmSize) {
    Dynarmic::A32::UserConfig c;
    c.callbacks = this;
    c.arch_version = Dynarmic::A32::ArchVersion::v8;   // v8 is a superset of what the M4F runs; the FPSCR patch (patches/) removes the vector LEN/STRIDE it does not have
    c.define_unpredictable_behaviour = true;
    c.hook_hint_instructions = true;                   // WFI/WFE reach ExceptionRaised so idle can be fast-forwarded
    c.code_cache_size = 32u << 20;
#if defined(__aarch64__) || defined(__arm64__)
    c.optimizations &= ~Dynarmic::OptimizationFlag::GetSetElimination;  // same workaround as the other projects
#endif
    pages_ = std::make_unique<std::array<uint8_t*, Dynarmic::A32::UserConfig::NUM_PAGE_TABLE_ENTRIES>>();
    pages_->fill(nullptr);
    c.page_table = pages_.get();
    c.detect_misaligned_access_via_page_table = 16 | 32 | 64;                   // accesses that straddle a page go through the callbacks
    c.only_detect_misalignment_via_page_table_on_page_boundary = true;
    jit = std::make_unique<Dynarmic::A32::Jit>(c);
    mapPages();
}

// Flash (reads and plain stores), SRAM and CCM are reached directly by the JIT; everything else, including the bit-band aliases
// and all peripherals, goes through the callbacks. The alias at address 0 follows SYSCFG_MEMRMP.
void Mcu::mapPages() {
    auto& t = *pages_; constexpr uint32_t kPg = 1u << Dynarmic::A32::UserConfig::PAGE_BITS;
    for (uint32_t o = 0; o < kFlashSize; o += kPg) {
        t[(kFlashBase + o) >> 12] = &flash_[o];
        t[o >> 12] = remap_ == 3 ? (o < kSramSize ? &sram_[o] : nullptr) : &flash_[o];
    }
    for (uint32_t o = 0; o < kSramSize; o += kPg) t[(kSramBase + o) >> 12] = &sram_[o];
    for (uint32_t o = 0; o < kCcmSize; o += kPg) t[(kCcmBase + o) >> 12] = &ccm_[o];
}

// Called when the flash controller finishes a programming sequence: stores that went straight to the flash array are found by comparison.
void Mcu::scanFlash() {
    if (shadow_.size() != flash_.size()) shadow_ = flash_;
    for (int s = 0; s < 12; s++) {
        const uint32_t a = flashSectorStart(s), n = flashSectorSize(s);
        if (std::memcmp(&flash_[a], &shadow_[a], n) != 0) { flashDirty_ |= 1u << s; std::memcpy(&shadow_[a], &flash_[a], n); }
    }
}

bool Mcu::loadFlash(const std::vector<uint8_t>& image) {
    if (image.size() > kFlashSize) return false;
    std::copy(image.begin(), image.end(), flash_.begin()); shadow_ = flash_;
    return true;
}

void Mcu::reset() {
    uint32_t sp, pc; std::memcpy(&sp, &flash_[0], 4); std::memcpy(&pc, &flash_[4], 4);
    jit->Regs().fill(0); jit->ExtRegs().fill(0);
    jit->Regs()[13] = sp; msp_ = sp; jit->Regs()[15] = pc & ~1u;
    jit->SetCpsr(0x30);                       // user mode, Thumb
    jit->SetFpscr(0);
    jit->ClearCache();
}

uint8_t* Mcu::mem(uint32_t a, uint32_t size) {
    if (a < kFlashSize) {                                                                      // boot alias, or SRAM after SYSCFG_MEMRMP=3
        if (remap_ == 3) return a + size <= kSramSize ? &sram_[a] : nullptr;
        return a + size <= kFlashSize ? &flash_[a] : nullptr;
    }
    if (a >= kFlashBase && a - kFlashBase + size <= kFlashSize) return &flash_[a - kFlashBase];
    if (a >= kSramBase && a - kSramBase + size <= kSramSize) return &sram_[a - kSramBase];
    if (a >= kCcmBase && a - kCcmBase + size <= kCcmSize) return &ccm_[a - kCcmBase];
    return nullptr;
}

std::optional<uint32_t> Mcu::MemoryReadCode(uint32_t a) {
    if (a >= kExcReturn) return 0xBE00BE00u;    // bkpt: exception return marker
    uint8_t* p = mem(a, 4);
    if (!p) { if (uint8_t* q = mem(a, 2)) { uint32_t v = 0; std::memcpy(&v, q, 2); return v; } return std::nullopt; }
    uint32_t v; std::memcpy(&v, p, 4); return v;
}

uint32_t Mcu::rd(uint32_t a, int size) {
    if (uint8_t* p = mem(a, size)) { uint32_t v = 0; std::memcpy(&v, p, size); return v; }
    if (a >= 0x22000000 && a < 0x24000000) { uint32_t o = a - 0x22000000; return (rd(kSramBase + (o >> 5), 1) >> ((o >> 2) & 7)) & 1; }
    if (a >= 0x42000000 && a < 0x44000000) { uint32_t o = a - 0x42000000; return (rd(0x40000000 + (o >> 5), 1) >> ((o >> 2) & 7)) & 1; }
    if ((a >= 0x40000000 && a < 0x60000000) || a >= 0xE0000000) {
        uint32_t v = periphRead(a & ~3u);
        return size == 4 ? v : (v >> ((a & 3) * 8)) & (size == 2 ? 0xFFFF : 0xFF);
    }
    char b[64]; std::snprintf(b, sizeof b, "read of unmapped %08x (size %d)", a, size); stop(b); return 0;
}

int Mcu::flashSectorOf(uint32_t o) { return o < 0x10000 ? (int)(o >> 14) : o < 0x20000 ? 4 : 5 + (int)((o - 0x20000) >> 17); }
uint32_t Mcu::flashSectorStart(int s) { return s < 4 ? s * 0x4000u : s == 4 ? 0x10000u : 0x20000u + (s - 5) * 0x20000u; }
uint32_t Mcu::flashSectorSize(int s) { return s < 4 ? 0x4000u : s == 4 ? 0x10000u : 0x20000u; }

bool Mcu::flashProgram(uint32_t off, int size, uint32_t v) {
    if ((flashCr_ & 0x80000000u) || !(flashCr_ & 1) || off + size > kFlashSize) return false;
    for (int i = 0; i < size; i++) flash_[off + i] &= (uint8_t)(v >> (8 * i));       // programming can only clear bits
    flashDirty_ |= 1u << flashSectorOf(off); flashSr_ |= 1; return true;
}
void Mcu::flashControl(uint32_t v) {
    if (flashCr_ & 0x80000000u) { flashCr_ = (flashCr_ & ~0x80000000u) | (v & 0x80000000u); return; }   // locked: only LOCK is writable
    if (v & 0x80000000u) { flashCr_ = v; scanFlash(); return; }                                          // locking ends any sequence
    const bool wasProgram = flashCr_ & 1; flashCr_ = v;
    if (wasProgram && !(v & 1)) scanFlash();
    if ((v & 0x10002) == 0x10002) {                                                 // SER + STRT: erase sector SNB
        int s = (v >> 3) & 15;
        if (s < 12) { std::fill(flash_.begin() + flashSectorStart(s), flash_.begin() + flashSectorStart(s) + flashSectorSize(s), 0xFF); flashDirty_ |= 1u << s; flashSr_ |= 1; std::memcpy(&shadow_[flashSectorStart(s)], &flash_[flashSectorStart(s)], flashSectorSize(s)); jit->ClearCache(); }
        flashCr_ &= ~0x10000u;
    }
}

void Mcu::wr(uint32_t a, int size, uint32_t v) {
    if (uint8_t* p = mem(a, size)) {
        if (p >= flash_.data() && p < flash_.data() + flash_.size()) {
            if (flashProgram((uint32_t)(p - flash_.data()), size, v)) return;
            char b[80]; std::snprintf(b, sizeof b, "flash write while locked or not programming: %08x (value %08x, size %d)", a, v, size); stop(b); return;
        }
        std::memcpy(p, &v, size); return;
    }
    if (a >= 0x22000000 && a < 0x24000000) { uint32_t o = a - 0x22000000, t = kSramBase + (o >> 5), bit = (o >> 2) & 7;
        wr(t, 1, (rd(t, 1) & ~(1u << bit)) | ((v & 1) << bit)); return; }
    if (a >= 0x42000000 && a < 0x44000000) { uint32_t o = a - 0x42000000, t = 0x40000000 + (o >> 5), bit = (o >> 2) & 7;
        uint32_t cur = periphRead(t & ~3u) >> ((t & 3) * 8); cur = (cur & ~(1u << bit)) | ((v & 1) << bit);
        uint32_t full = periphRead(t & ~3u); full = (full & ~(0xFFu << ((t & 3) * 8))) | ((cur & 0xFF) << ((t & 3) * 8));
        periphWrite(t & ~3u, full); return; }
    if ((a >= 0x40000000 && a < 0x60000000) || a >= 0xE0000000) {
        if (size == 4) periphWrite(a, v);
        else { uint32_t cur = regs_.count(a & ~3u) ? regs_[a & ~3u] : 0, sh = (a & 3) * 8, m = (size == 2 ? 0xFFFFu : 0xFFu) << sh;
               periphWrite(a & ~3u, (cur & ~m) | ((v << sh) & m)); }
        return;
    }
    char b[64]; std::snprintf(b, sizeof b, "write to unmapped %08x", a); stop(b);
}

// Register-level model: a plain register file, plus the status bits real hardware raises by itself.
uint16_t Mcu::gpioModer(int port) const {
    auto it = regs_.find(0x40020000 + port * 0x400); uint32_t m = it == regs_.end() ? 0 : it->second; uint16_t out = 0;
    for (int i = 0; i < 16; i++) if (((m >> (2 * i)) & 3) == 1) out |= 1u << i;
    return out;
}

void Mcu::sampleDuty(float* out) {
    const uint64_t span = std::max<uint64_t>(1, total_ - highSince_);
    for (int p = 0; p < 5; p++) for (int i = 0; i < 16; i++) {
        uint64_t acc = highAcc_[p * 16 + i] + ((odr_[p] >> i & 1) ? total_ - std::max(highSince_, portLast_[p]) : 0);
        out[p * 16 + i] = (float)std::min(1.0, (double)acc / (double)span); highAcc_[p * 16 + i] = 0;
    }
    highSince_ = total_;
}

void Mcu::gpioChanged(int port, uint16_t n) {
    { const uint64_t dt = total_ - std::max(highSince_, portLast_[port]); for (int i = 0; i < 16; i++) if (odr_[port] >> i & 1) highAcc_[port * 16 + i] += dt; portLast_[port] = total_; }   // time spent high since the last change
    if (track_) {
        uint64_t dt = total_ - ledLast_; ledTime_ += dt;
        uint16_t out[5]; for (int p = 0; p < 5; p++) out[p] = gpioModer(p);
        for (int pa = 0; pa < 5; pa++) for (int a = 0; a < 16; a++) if ((odr_[pa] >> a & 1) && (out[pa] >> a & 1))
            for (int pb = 0; pb < 5; pb++) for (int b = 0; b < 16; b++) if (!(odr_[pb] >> b & 1) && (out[pb] >> b & 1)) duty_[pa * 16 + a][pb * 16 + b] += dt;
    }
    if (track_) for (int i = 0; i < 16; i++) if (((odr_[port] ^ n) >> i) & 1) tog_[port * 16 + i]++;
    ledLast_ = total_; odr_[port] = n;
}

uint32_t Mcu::periphRead(uint32_t a) {
    uint32_t v = regs_.count(a) ? regs_[a] : 0;
    if (a >= 0xE000E100 && a < 0xE000E200) { v = 0; for (int i = 0; i < 32; i++) v |= (uint32_t)enabled_[16 + (a - 0xE000E100) / 4 * 32 + i] << i; }
    else if (a >= 0xE000E180 && a < 0xE000E200) { /* unreachable: ICER shares ISER view above */ }
    else if (a >= 0xE000E200 && a < 0xE000E300) { v = 0; for (int i = 0; i < 32; i++) v |= (uint32_t)pending_[16 + (a - 0xE000E200) / 4 * 32 + i] << i; }
    if (a >= 0x40005400 && a < 0x40005C00 + 0x400 && (a & 0x3FF) < 0x30) v = i2cRead(((a - 0x40005400) >> 10), a & 0x3FF);
    switch (a) {
        case 0x40026000: v = dma1Lisr_; break;
        case 0x40026400: v = dma2Lisr_; break;
        case 0xE0001000: v = dwtCtrl_; break;
        case 0xE0001004: v = (uint32_t)((int64_t)total_ + dwtOff_); break;       // cycle counter: one tick per instruction
        case 0x40023000: v = crc_; break;
        case 0xE000E010: v = stCtrl_ | (stCount_ ? 1u << 16 : 0); stCount_ = false; break;
        case 0xE000E014: v = stLoad_; break;
        case 0xE000E018: v = stVal_; break;
        case 0xE000ED04: v = ((pending_[15] ? 1u << 26 : 0) | (pending_[14] ? 1u << 28 : 0)) | (active_.empty() ? 0 : active_.back().exc); break;
        case 0x40023800: v |= ((v & 1) << 1) | ((v >> 16 & 1) << 17) | ((v >> 24 & 1) << 25) | ((v >> 26 & 1) << 27); break;  // RCC_CR ready flags
        case 0x40023808: v = (v & ~0xCu) | ((v & 3) << 2); break;                                                            // RCC_CFGR SWS follows SW
        case 0x40007004: v |= 1u << 14; break;                                                                               // PWR_CSR VOSRDY
        case 0x40023C0C: v = flashSr_; break;                                                                                // FLASH_SR: never busy, EOP after an operation
        case 0x40023C10: v = flashCr_; break;
        default:
            if (a >= 0x40020000 && a < 0x40021400 && (a & 0x3FF) == 0x10) {   // GPIO IDR: outputs read back ODR, inputs read the host's level
                int p = (a - 0x40020000) >> 10; uint32_t mo = gpioModer(p); v = (odr_[p] & mo) | (gpioIn_[p] & ~mo & 0xFFFF);
            }
    }
    auto& s = stats_[a]; if (!s.reads && !s.writes) s.firstPc = pc();
    s.reads++; s.lastRead = v; note(a, v, false);
    if (a == spinAddr_) { if (++spinCount_ == 200000) { char b[96]; std::snprintf(b, sizeof b, "stuck polling %s (=%08x) at pc %08x", periphName(a), v, pc()); stop(b); } }
    else { spinAddr_ = a; spinCount_ = 0; }
    if (verbose) std::fprintf(stderr, "  R %-18s -> %08x   pc=%08x\n", periphName(a), v, pc());
    return v;
}

void Mcu::periphWrite(uint32_t a, uint32_t v) {
    auto& s = stats_[a]; if (!s.reads && !s.writes) s.firstPc = pc();
    s.writes++; s.lastWrite = v; spinAddr_ = ~0u; note(a, v, true);
    if (verbose) std::fprintf(stderr, "  W %-18s <- %08x   pc=%08x\n", periphName(a), v, pc());
    if (a == 0x40013800) { remap_ = v & 3; mapPages(); jit->ClearCache(); }   // MEMRMP: code at 0 may now come from SRAM
    if (a >= 0xE000E100 && a < 0xE000E200) {                       // ISER / ICER (write 1 to set / clear)
        uint32_t base = 16 + ((a - 0xE000E100) & 0x7F) / 4 * 32; bool set = a < 0xE000E180;
        for (int i = 0; i < 32; i++) if (v >> i & 1) enabled_[base + i] = set;
        return;
    }
    if (a >= 0xE000E200 && a < 0xE000E300) {                       // ISPR / ICPR
        uint32_t base = 16 + ((a - 0xE000E200) & 0x7F) / 4 * 32; bool set = a < 0xE000E280;
        for (int i = 0; i < 32; i++) if (v >> i & 1) pending_[base + i] = set;
        return;
    }
    if (a >= 0x40020000 && a < 0x40021400 && ((a & 0x3FF) == 0x18 || (a & 0x3FF) == 0x14)) {   // GPIO BSRR / ODR
        int p = (a - 0x40020000) >> 10; uint16_t o = odr_[p];
        if ((a & 0x3FF) == 0x18) o = (uint16_t)((o & ~(v >> 16)) | (v & 0xFFFF)); else o = (uint16_t)v;
        gpioChanged(p, o); regs_[(a & ~0x3FFu) | 0x14] = o; return;
    }
    if (a >= 0x40005400 && a < 0x40005C00 + 0x400 && (a & 0x3FF) < 0x30) { i2cWrite(((a - 0x40005400) >> 10), a & 0x3FF, v); regs_[a] = (a & 0x3FF) == 0 ? v & ~0x300u : v; return; }  // START/STOP self-clear
    switch (a) {
        case 0x40023C04:                                                           // FLASH_KEYR: two-key unlock
            if (flashKeyState_ == 0 && v == 0x45670123u) flashKeyState_ = 1;
            else if (flashKeyState_ == 1 && v == 0xCDEF89ABu) { flashCr_ &= ~0x80000000u; flashKeyState_ = 0; } else flashKeyState_ = 0;
            return;
        case 0x40023C0C: flashSr_ &= ~v; return;                                   // write 1 to clear EOP etc.
        case 0x40023C10: flashControl(v); return;
        case 0x40026008: dma1Lisr_ &= ~v; return;      // LIFCR: write 1 to clear
        case 0x40026408: dma2Lisr_ &= ~v; return;
        case 0xE0001000: dwtCtrl_ = v; break;
        case 0xE0001004: dwtOff_ = (int64_t)v - (int64_t)total_; return;
        case 0x40023000:                                                           // CRC_DR: poly 04C11DB7, MSB first, no reflection
            crc_ ^= v; for (int i = 0; i < 32; i++) crc_ = (crc_ & 0x80000000u) ? (crc_ << 1) ^ 0x04C11DB7u : crc_ << 1; return;
        case 0x40023008: if (v & 1) crc_ = 0xFFFFFFFF; break;
        case 0xE000E010: stCtrl_ = v & 7; return;
        case 0xE000E014: stLoad_ = v & 0xFFFFFF; return;
        case 0xE000E018: stVal_ = 0; stCount_ = false; return;                       // any write clears
        case 0xE000ED04: if (v >> 28 & 1) pending_.set(14); if (v >> 27 & 1) pending_.reset(14);
                         if (v >> 26 & 1) pending_.set(15); if (v >> 25 & 1) pending_.reset(15); return;
        default: break;
    }
    regs_[a] = v;
}

void Mcu::recent(FILE* f) const {
    std::fprintf(f, "last peripheral accesses (oldest first):\n");
    for (uint32_t i = ringPos_ > 48 ? ringPos_ - 48 : 0; i < ringPos_; i++) { auto& x = ring_[i % 48];
        std::fprintf(f, "  %c %-16s %08x  pc=%08x\n", x.write ? 'W' : 'R', periphName(x.addr), x.val, x.pc); }
}

void Mcu::dumpPeripherals(FILE* f) const {
    std::fprintf(f, "%-20s %10s %10s  %-9s %-9s  first pc\n", "register", "reads", "writes", "last rd", "last wr");
    for (auto& [a, s] : stats_)
        std::fprintf(f, "%-20s %10llu %10llu  %08x  %08x   %08x\n", periphName(a), (unsigned long long)s.reads, (unsigned long long)s.writes, s.lastRead, s.lastWrite, s.firstPc);
}

// MSR/MRS/CPS: instructions the M profile has and the A-profile JIT does not translate.
bool Mcu::emulateM(uint32_t pc) {
    uint8_t* p = mem(pc, 4); if (!p) return false;
    uint16_t h1, h2; std::memcpy(&h1, p, 2); std::memcpy(&h2, p + 2, 2);
    auto& r = jit->Regs();
    if ((h1 & 0xFFE8) == 0xB660) {   // CPSIE/CPSID i/f (16-bit)
        bool dis = h1 & 0x10; if (h1 & 2) primask_ = dis; if (h1 & 1) faultmask_ = dis;
        r[15] = pc + 2; return true;
    }
    uint32_t sysm = h2 & 0xFF;
    auto getsp = [&](uint32_t id) -> uint32_t {
        switch (id) { case 8: return msp_; case 9: return psp_; case 16: return primask_; case 17: case 18: return basepri_;
                      case 19: return faultmask_; case 20: return control_; default: return 0; } };
    if ((h1 & 0xFFF0) == 0xF380 && (h2 & 0xFF00) == 0x8800) {       // MSR sysm, Rn
        uint32_t v = r[h1 & 0xF];
        switch (sysm) { case 8: msp_ = v; r[13] = v; break; case 9: psp_ = v; break; case 16: primask_ = v & 1; break;
                        case 17: basepri_ = v & 0xFF; break; case 18: if (v && (!basepri_ || (v & 0xFF) < basepri_)) basepri_ = v & 0xFF; break;
                        case 19: faultmask_ = v & 1; break; case 20: control_ = v & 3; break; default: break; }
        r[15] = pc + 4; return true;
    }
    if (h1 == 0xF3EF && (h2 & 0xF000) == 0x8000) {                  // MRS Rd, sysm
        uint32_t rd_ = (h2 >> 8) & 0xF; r[rd_] = sysm == 8 ? r[13] : getsp(sysm);
        r[15] = pc + 4; return true;
    }
    return false;
}

void Mcu::InterpreterFallback(uint32_t pc, size_t) {
    if (emulateM(pc)) { traps_++; jit->HaltExecution(); stopReason_.clear(); retry_ = true; return; }
    char b[96]; std::snprintf(b, sizeof b, "unsupported instruction at %08x: %08x", pc, rd(pc, 4)); stop(b);
}
void Mcu::CallSVC(uint32_t swi) { char b[48]; std::snprintf(b, sizeof b, "SVC %u at %08x", swi, pc()); stop(b); }
void Mcu::ExceptionRaised(uint32_t pc, Dynarmic::A32::Exception e) {
    using E = Dynarmic::A32::Exception;
    if (e == E::Breakpoint && pc >= kExcReturn) { returnFromException(pc | 1); retry_ = true; jit->HaltExecution(); return; }
    if (e == E::WaitForInterrupt || e == E::WaitForEvent || e == E::SendEvent || e == E::SendEventLocal || e == E::Yield ||
        e == E::PreloadData || e == E::PreloadDataWithIntentToWrite || e == E::PreloadInstruction) {
        // hints: skip. WFI will need the interrupt model; the spike just reports it.
        jit->Regs()[15] = pc + (rd(pc, 2) >> 11 >= 0x1D ? 4 : 2); retry_ = true;
        if (e == E::WaitForInterrupt || e == E::WaitForEvent) idle_ = true;   // WFE treated as WFI: sleep until the next event
        jit->HaltExecution(); return;
    }
    if ((e == E::UndefinedInstruction || e == E::UnpredictableInstruction) && emulateM(pc)) { traps_++; retry_ = true; jit->HaltExecution(); return; }
    char b[96]; std::snprintf(b, sizeof b, "CPU exception %d at %08x: %08x", (int)e, pc, rd(pc, 4)); stop(b);
}

uint32_t Mcu::priorityOf(int exc) const {
    if (exc == 1 || exc == 2 || exc == 3) return 0;      // reset, NMI, HardFault (fixed; reset/NMI negative in hardware)
    uint32_t addr, sh;
    if (exc >= 16) { addr = 0xE000E400 + (exc - 16) / 4 * 4; sh = ((exc - 16) & 3) * 8; }
    else { addr = 0xE000ED18 + (exc - 4) / 4 * 4; sh = ((exc - 4) & 3) * 8; }
    auto it = regs_.find(addr);
    return it == regs_.end() ? 0 : (it->second >> sh) & 0xF0;   // 4 implemented priority bits (STM32)
}
uint32_t Mcu::groupOf(uint32_t pri) const {
    auto it = regs_.find(0xE000ED0C); uint32_t pg = it == regs_.end() ? 0 : (it->second >> 8) & 7;
    return pri >> (pg + 1);
}

void Mcu::advanceTime(uint64_t dt) {
    if (!i2sRunning_ && (cfg(0x40026058) & 1) && (cfg(0x4000341c) & 0x400)) { i2sRunning_ = true; i2sNext_ = total_ + kTicksPerHalf; adc2Next_ = total_ + kTicksPerHalf / 2; }
    if (i2sRunning_) {
        while (total_ >= i2sNext_) { i2sBoundary(); i2sNext_ += kTicksPerHalf; }
        if (cfg(0x40026440) & 1) while (total_ >= adc2Next_) { adc2Boundary(); adc2Next_ += kTicksPerHalf / 2; }
    }
    if (!(stCtrl_ & 1) || !dt) return;
    uint64_t period = (uint64_t)stLoad_ + 1;
    if (stVal_ == 0) stVal_ = stLoad_;
    uint64_t left = dt;
    while (left >= stVal_ && stVal_ > 0) {   // underflow: counter reaches zero
        left -= stVal_; stVal_ = 0; stCount_ = true; if (stCtrl_ & 2) pending_.set(15);
        stVal_ = stLoad_; if (!left) break; if (period == 1) break;
        if (left < period) { stVal_ = stLoad_ - (uint32_t)(left > 0 ? left - 1 : 0); left = 0; break; }
        left -= 1;   // the reload tick
    }
    if (left && left < stVal_) stVal_ -= (uint32_t)left;
}

void Mcu::serviceInterrupts() {
    if (primask_) return;
    for (;;) {
        int best = -1; uint32_t bp = 0x100;
        for (int e = 11; e < 256; e++) {
            if (!pending_[e]) continue;
            if (e >= 16 && !enabled_[e]) continue;
            if (e != 11 && e != 14 && e != 15 && e < 16) continue;
            uint32_t p = priorityOf(e);
            if (p < bp) { bp = p; best = e; }
        }
        if (best < 0) return;
        if (basepri_ && bp >= basepri_) return;
        if (!active_.empty() && groupOf(bp) >= groupOf(active_.back().pri)) return;
        pending_.reset(best); irqs_++;
        enterException(best);
    }
}

void Mcu::enterException(int exc) {
    auto& r = jit->Regs(); auto& x = jit->ExtRegs();
    const bool fromThread = active_.empty();
    const bool fromPsp = fromThread && (control_ & 2);
    uint32_t sp = r[13];
    uint32_t cps = jit->Cpsr();
    sp -= 0x68; const bool aligned = sp & 4; if (aligned) sp -= 4;
    auto put = [&](int i, uint32_t v) { wr(sp + 4 * i, 4, v); };
    put(0, r[0]); put(1, r[1]); put(2, r[2]); put(3, r[3]); put(4, r[12]); put(5, r[14]); put(6, r[15]);
    put(7, (cps & 0xF80F0000u) | (1u << 24) | ((uint32_t)aligned << 9) | (active_.empty() ? 0 : (uint32_t)active_.back().exc));
    for (int i = 0; i < 16; i++) put(8 + i, x[i]);
    put(24, jit->Fpscr()); put(25, 0);
    if (fromPsp) { psp_ = sp; r[13] = msp_; } else { msp_ = sp; r[13] = sp; }
    r[14] = fromThread ? (fromPsp ? 0xFFFFFFED : 0xFFFFFFE9) : 0xFFFFFFE1;
    uint32_t vt = regs_.count(0xE000ED08) ? regs_[0xE000ED08] : 0;
    r[15] = rd(vt + 4 * exc, 4) & ~1u;
    active_.push_back({exc, priorityOf(exc)});
    jit->SetCpsr(0x30 | (cps & 0xF80F0000u));
}

void Mcu::returnFromException(uint32_t excret) {
    auto& r = jit->Regs(); auto& x = jit->ExtRegs();
    if (active_.empty()) { stop("exception return with no active exception"); return; }
    const bool toPsp = (excret & 0xF) == 0xD, toHandler = (excret & 0xF) == 0x1;
    uint32_t sp = toPsp ? psp_ : r[13];
    auto get = [&](int i) { return rd(sp + 4 * i, 4); };
    r[0] = get(0); r[1] = get(1); r[2] = get(2); r[3] = get(3); r[12] = get(4); r[14] = get(5);
    uint32_t pc = get(6), xpsr = get(7);
    const bool ext = !(excret & 0x10);
    if (ext) { for (int i = 0; i < 16; i++) x[i] = get(8 + i); jit->SetFpscr(get(24)); }
    uint32_t nsp = sp + (ext ? 0x68 : 0x20) + ((xpsr >> 9 & 1) ? 4 : 0);
    active_.pop_back();
    if (toPsp) { psp_ = nsp; r[13] = nsp; pspActive_ = true; }
    else { r[13] = nsp; if (!toHandler) msp_ = nsp; }
    jit->SetCpsr(0x30 | (xpsr & 0xF80F0000u));
    r[15] = pc & ~1u;
}

// I2C master with one always-ACKing slave per bus. Enough for the firmware's status polling; the bytes are logged.
uint32_t Mcu::i2cRead(int n, uint32_t off) {
    auto& b = i2c_[n];
    switch (off) {
        case 0x14: return b.sr1 | (b.cr1 & 0x100 ? 0 : 0) | ((b.cr1 & 1) ? 0x84 : 0) | (b.read ? 0x40 : 0);   // TXE|BTF always, RXNE when reading
        case 0x18: { b.sr1 &= ~2u; return b.busy ? 0x3 | (b.read ? 0 : 4) : 0; }                                          // MSL|BUSY, TRA; clears ADDR
        case 0x10: return 0;
        default: return regs_.count(0x40005400 + n * 0x400 + off) ? regs_[0x40005400 + n * 0x400 + off] : 0;
    }
}
void Mcu::i2cWrite(int n, uint32_t off, uint32_t v) {
    auto& b = i2c_[n]; char t[32];
    if (off == 0) {
        b.cr1 = v;
        if (v & 0x100) { b.sr1 |= 1; b.addrPhase = true; b.busy = true; if (b.line.empty()) b.line.clear(); }                                      // START -> SB
        if (v & 0x200) { if (!b.line.empty()) { i2cLog_.push_back("I2C" + std::to_string(n + 1) + " " + b.line); b.line.clear(); } b.sr1 = 0; b.read = false; b.addrPhase = false; b.busy = false; }  // STOP
    } else if (off == 0x10) {
        if (b.addrPhase) { b.addrPhase = false; b.sr1 = (b.sr1 & ~1u) | 2; b.read = v & 1; b.addr = v >> 1;
            std::snprintf(t, sizeof t, "addr %02x %c:", v >> 1, v & 1 ? 'R' : 'W'); b.line += t; }
        else { std::snprintf(t, sizeof t, " %02x", v & 0xFF); b.line += t; }
    }
}

static int32_t toS24(float x) { x = x > 1.f ? 1.f : x < -1.f ? -1.f : x; return (int32_t)(x * 8388607.f); }

// One half of the circular I2S buffers (96 frames, 1 ms) is complete: the input DMA has filled its half with fresh
// samples, and the output DMA has finished sending the matching half of the transmit buffer.
void Mcu::i2sBoundary() {
    const int half = (int)(halves_ & 1), frames = 96;
    uint32_t rxBase = cfg(0x4002605C + 8) ? cfg(0x40026064) : cfg(0x40026064), txBase = cfg(0x4002607C);
    rxBase += half * frames * 8; txBase += half * frames * 8;                 // 4 halfwords per frame = 8 bytes
    float l[96] = {}, r[96] = {};
    if (audioOut) {
        for (int i = 0; i < frames; i++) {
            auto s = [&](int ch) { uint32_t o = txBase + i * 8 + ch * 4; int32_t v = (int32_t)((rd(o, 2) << 16) | (rd(o + 2, 2) & 0xFF00)); return (float)(v >> 8) / 8388608.f; };
            l[i] = s(0); r[i] = s(1);
        }
        audioOut(l, r, frames);
    }
    if (audioIn) audioIn(l, r, frames); else { std::fill(l, l + frames, 0.f); std::fill(r, r + frames, 0.f); }
    for (int i = 0; i < frames; i++) {
        for (int ch = 0; ch < 2; ch++) {
            int32_t s = toS24(ch ? r[i] : l[i]) << 8;                          // 24 bit left-justified in the 32 bit slot
            uint32_t o = rxBase + i * 8 + ch * 4; wr(o, 2, (uint32_t)s >> 16); wr(o + 2, 2, (uint32_t)s & 0xFFFF);
        }
    }
    // stream 3 flags: first half done -> HTIF3 (bit 26), second half done -> TCIF3 (bit 27)
    const uint32_t cr = cfg(0x40026058);
    if (half == 0) { dma1Lisr_ |= 1u << 26; if (cr & 8) pending_.set(16 + 14); }
    else           { dma1Lisr_ |= 1u << 27; if (cr & 16) pending_.set(16 + 14); }
    halves_++;
}

// DMA2 stream 2: the 96 kHz ADC2 stream into a 96-halfword circular buffer: half- and full-transfer every 0.5 ms.
void Mcu::adc2Boundary() {
    const uint32_t cr = cfg(0x40026440), base = cfg(0x4002644C), n = cfg(0x40026444) & 0xFFFF ? cfg(0x40026444) & 0xFFFF : 96;
    bool second = adc2Count_ & 1;
    uint32_t off = second ? n / 2 : 0;
    const uint32_t half = n / 2;
    uint16_t s[256]; const bool fed = adc2In && half <= 256 && adc2In(s, (int)half);
    if (fed) { for (uint32_t i = 0; i < half; i++) wr(base + 2 * (off + i), 2, s[i]); }
    else for (uint32_t i = 0; i < half; i++) wr(base + 2 * (off + i), 2, adc_[8]);   // channel 8: a constant
    if (!second) { dma2Lisr_ |= 1u << 20; if (cr & 8) pending_.set(16 + 58); }
    else         { dma2Lisr_ |= 1u << 21; if (cr & 16) pending_.set(16 + 58); }
    adc2Count_++;
}

void Mcu::dmaAdc() {
    // DMA2 stream 0 reading ADC1: fills the destination with the host's knob values (circular scan, 16-bit).
    auto g = [&](uint32_t a) { auto it = regs_.find(a); return it == regs_.end() ? 0u : it->second; };
    if (!(g(0x40026410) & 1) || g(0x40026418) != 0x4001204C) return;
    uint32_t n = g(0x40026414) & 0xFFFF, dst = g(0x4002641C);
    if (!n) n = 6;
    for (uint32_t i = 0; i < n; i++) wr(dst + 2 * i, 2, adc_[i]);
}

std::string Mcu::run(uint64_t maxTicks) {
    uint64_t end = total_ + maxTicks; stopReason_.clear();
    while (total_ < end && stopReason_.empty()) {
        serviceInterrupts();
        uint64_t budget = std::min<uint64_t>(end - total_, 20000);
        if ((stCtrl_ & 1) && stVal_) budget = std::min<uint64_t>(budget, stVal_ + 1ull);
        if (i2sRunning_) { uint64_t nx = std::min(i2sNext_, adc2Next_); if (nx > total_) budget = std::min<uint64_t>(budget, nx - total_); }
        ticks_ = std::max<uint64_t>(budget, 1);
        retry_ = false;
        uint64_t before = total_;
        dmaAdc();
        jit->Run(); jit->ClearHalt();
        uint64_t dt = total_ - before;
        if (idle_) {   // WFI: nothing to do until the next event; jump to the next SysTick
            uint64_t skip = (stCtrl_ & 1) ? (uint64_t)stVal_ + 1 : 20000; if (i2sRunning_ && std::min(i2sNext_, adc2Next_) > total_) skip = std::min(skip, std::min(i2sNext_, adc2Next_) - total_);
            total_ += skip; dt += skip; idleTotal_ += skip; idle_ = false;
        }
        advanceTime(dt);
    }
    return stopReason_;
}

}  // namespace sm
