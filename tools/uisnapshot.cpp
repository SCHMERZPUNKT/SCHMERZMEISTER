// Opens the editor off screen and writes it as a PNG. uisnapshot <out.png> [seconds] [dB of the tone] [action ...]
//   action: click:x,y:holdMs   a click on the panel (design units 0..560), through the panel's own mouse handlers
//           drag:x,y:dy        a drag on a panel knob
//           set:id=value       a host parameter
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "Editor.h"
#include "Processor.h"

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: uisnapshot out.png [seconds] [dB] [actions]\n"); return 2; }
    juce::ScopedJuceInitialiser_GUI init;
    MeisterProcessor processor;
    processor.setPlayConfigDetails(2, 2, 48000, 512);
    processor.prepareToPlay(48000, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    editor->setVisible(true);
    const double seconds = argc > 2 ? std::atof(argv[2]) : 5.0, amp = std::pow(10.0, (argc > 3 ? std::atof(argv[3]) : -12.0) / 20);
    juce::Component* panel = editor->getChildComponent(0)->getChildComponent(0);   // root_ -> panel_
    uint64_t n = 0; juce::AudioBuffer<float> audio(2, 512); juce::MidiBuffer midi;
    auto pump = [&](double s) {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        while ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0 < s) {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            for (int k = 0; k < 512; ++k, ++n) { const float v = (float)(amp * std::sin(2 * M_PI * 1000.0 * (double)n / 48000.0)); audio.setSample(0, k, v); audio.setSample(1, k, v); }
            processor.processBlock(audio, midi);
            juce::Thread::sleep(8);
        }
    };
    auto ev = [&](juce::Point<float> p, bool drag) { return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys(), 1.0f, 0.f, 0.f, 0.f, 0.f, panel, panel, juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), 1, drag); };
    pump(seconds);
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i]; int x = 0, y = 0, v = 0; char id[32];
        if (std::sscanf(a.c_str(), "click:%d,%d:%d", &x, &y, &v) == 3) { panel->mouseDown(ev({(float)x, (float)y}, false)); pump(v / 1000.0); panel->mouseUp(ev({(float)x, (float)y}, true)); pump(1.2); { const auto q = processor.engine().leds(); std::printf("clicked (%d,%d) for %d ms -> mode lamps (m/side,comp,eq) %.2f %.2f %.2f, preset %.2f %.2f %.2f\n", x, y, v, q.mode[0], q.mode[1], q.mode[2], q.preset[0], q.preset[1], q.preset[2]); } }
        else if (std::sscanf(a.c_str(), "drag:%d,%d:%d", &x, &y, &v) == 3) { panel->mouseDown(ev({(float)x, (float)y}, false)); for (int s = 1; s <= 10; ++s) { panel->mouseDrag(ev({(float)x, (float)(y + v * s / 10)}, true)); pump(0.05); } panel->mouseUp(ev({(float)x, (float)(y + v)}, true)); pump(0.8); std::printf("dragged (%d,%d) by %d\n", x, y, v); }
        else if (a.rfind("set:", 0) == 0 && std::sscanf(a.c_str() + 4, "%31[^=]=%d", id, &v) == 2) { for (auto* p : processor.getParameters()) if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(p)) if (w->paramID == id) p->setValueNotifyingHost(v / 100.f); pump(1.5); std::printf("set %s = %d %%\n", id, v); }
    }
    pump(0.3);
    const auto l = processor.engine().leds();
    int lit = 0; for (int i = 0; i < 7; i++) lit += (l.meterL[i] > 0.5f) * 10 + (l.meterR[i] > 0.5f);
    std::printf("status: %s\nlamps: meter lit L/R=%d/%d engaged=%.2f mode(m/side,comp,eq)=%.2f %.2f %.2f preset=%.2f %.2f %.2f mute=%.2f %.2f %.2f vu=%.2f\n", processor.statusText().toRawUTF8(), lit / 10, lit % 10, l.engaged, l.mode[0], l.mode[1], l.mode[2], l.preset[0], l.preset[1], l.preset[2], l.mute[0], l.mute[1], l.mute[2], l.vu);
    const juce::Image image = editor->createComponentSnapshot(editor->getLocalBounds());
    juce::File file(argv[1]); file.deleteFile();
    if (auto stream = file.createOutputStream()) { juce::PNGImageFormat png; png.writeImageToStream(image, *stream); }
    std::printf("wrote %s (%d x %d)\n", argv[1], image.getWidth(), image.getHeight());
    editor.reset();
    return 0;
}
