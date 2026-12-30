// mpreset image.bin: preset save and recall as on the pedal. Sets the low knob high, saves it to a slot (hold PRESET, tap slot, hold PRESET),
// moves the knob low, recalls the slot (tap PRESET to pick, tap BYPASS to confirm) and compares 100 Hz tone level at each stage.
#include "mcu.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>
int main(int, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> img((std::istreambuf_iterator<char>(f)), {});
    sm::Mcu m; m.loadFlash(img);
    uint64_t sn = 0; double acc = 0; uint64_t cnt = 0;
    m.audioIn = [&](float* l, float* r, int k) { for (int i = 0; i < k; i++, sn++) l[i] = r[i] = 0.1f * (float)std::sin(2 * M_PI * 100.0 * sn / 96000.0); };
    m.audioOut = [&](const float* l, const float*, int k) { for (int i = 0; i < k; i++) { acc += l[i] * l[i]; cnt++; } };
    for (int i = 0; i < 6; i++) m.setAdc(i, 1900);
    m.reset();
    int ms = 0; uint16_t held[5];
    auto run = [&](int dur, int port = -1, int pin = 0) { for (int i = 0; i < dur; i++, ms++) { for (int p = 0; p < 5; p++) held[p] = 0xFFFF; if (port >= 0) held[port] &= (uint16_t)~(1u << pin); for (int p = 0; p < 5; p++) m.setGpioIn(p, held[p]); m.run(sm::Mcu::kTicksPerHalf); } };
    auto level = [&](const char* tag) { acc = 0; cnt = 0; run(800); std::printf("%-28s rms %.1f dB  (preset lamps A12 %d A15 %d D2 %d)\n", tag, 20 * std::log10(std::sqrt(acc / cnt) + 1e-9), m.gpioOdr(0) >> 12 & 1, m.gpioOdr(0) >> 15 & 1, m.gpioOdr(3) >> 2 & 1); };
    auto tap = [&](int port, int pin) { run(150, port, pin); run(500); };
    const int PA = 0, PC = 2;
    run(3000); level("boot");
    m.setAdc(3, 3600); run(1500); level("low knob high");
    m.flashClearDirty();
    run(2600, PA, 8); run(500); std::printf("after first hold, dirty mask %x\n", m.flashDirtyMask());
    tap(PA, 8); tap(PA, 8); level("slot chosen (tapped twice)");
    run(2600, PA, 8); run(2500); std::printf("after second hold, dirty mask %x\n", m.flashDirtyMask());
    m.setAdc(3, 300); run(1500); level("low knob low");
    tap(PA, 8); tap(PA, 8); tap(PA, 8); level("preset tapped x3 (pending)");
    tap(PC, 8); run(1500); level("bypass tapped (load)");
}
