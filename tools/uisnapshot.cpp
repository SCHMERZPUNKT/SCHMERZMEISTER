// Opens the editor off screen and writes it as a PNG. uisnapshot <out.png> [seconds] [dB of the tone] [action ...]
//   action: press:name:holdMs  a press on a panel control (manifest name, e.g. mode, preset, muteLow, vuButton), held that long, through its own mouse handlers
//           drag:name:dy       a drag on a panel knob by dy pixels (negative = up = more)
//           key:name:key       a key on a control (space, up, down)
//           set:id=value       a host parameter (percent)
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <map>
#include <string>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "Editor.h"
#include "Processor.h"

namespace {
// Counts what a host would see from the editor: gestures and value changes per parameter.
struct Watch : juce::AudioProcessorParameter::Listener {
    std::map<int, int> begun, ended, changed;
    void parameterValueChanged(int i, float) override { ++changed[i]; }
    void parameterGestureChanged(int i, bool starting) override { ++(starting ? begun : ended)[i]; }
};
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: uisnapshot out.png [seconds] [dB] [actions]\n"); return 2; }
    juce::ScopedJuceInitialiser_GUI init;
    MeisterProcessor processor;
    processor.setPlayConfigDetails(2, 2, 48000, 512);
    processor.prepareToPlay(48000, 512);
    Watch watch; for (auto* p : processor.getParameters()) p->addListener(&watch);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    editor->setVisible(true);
    const double seconds = argc > 2 ? std::atof(argv[2]) : 5.0, amp = std::pow(10.0, (argc > 3 ? std::atof(argv[3]) : -12.0) / 20);
    auto& panel = static_cast<MeisterEditor*>(editor.get())->panel();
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
    bool altDown = false; juce::Point<float> downPos;   // where the mouse went down, for the drag distance of the later events
    auto ev = [&](juce::Component* c, juce::Point<float> p, bool drag) { return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p, altDown ? juce::ModifierKeys(juce::ModifierKeys::altModifier) : juce::ModifierKeys(), 1.0f, 0.f, 0.f, 0.f, 0.f, c, c, juce::Time::getCurrentTime(), drag ? downPos : p, juce::Time::getCurrentTime(), 1, drag); };
    pump(seconds);
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i]; int v = 0; char id[32], name[32];
        if (std::sscanf(a.c_str(), "press:%31[^:]:%d", name, &v) == 2) {
            auto* c = panel.control(name); if (!c) { std::printf("no control %s\n", name); continue; }
            const juce::Point<float> mid((float)c->getWidth() / 2, (float)c->getHeight() / 2);
            downPos = mid; c->mouseDown(ev(c, mid, false)); pump(v / 1000.0); c->mouseUp(ev(c, mid, true)); pump(1.2);
            const auto q = processor.engine().leds();
            std::printf("pressed %s for %d ms -> mode lamps (m/side,comp,eq) %.2f %.2f %.2f, preset %.2f %.2f %.2f\n", name, v, q.mode[0], q.mode[1], q.mode[2], q.preset[0], q.preset[1], q.preset[2]);
        } else if (std::sscanf(a.c_str(), "drag:%31[^:]:%d", name, &v) == 2) {
            auto* c = panel.control(name); if (!c) { std::printf("no control %s\n", name); continue; }
            const juce::Point<float> mid((float)c->getWidth() / 2, (float)c->getHeight() / 2);
            downPos = mid; c->mouseDown(ev(c, mid, false)); for (int s = 1; s <= 10; ++s) { c->mouseDrag(ev(c, {mid.x, mid.y + (float)(v * s / 10)}, true)); pump(0.05); } c->mouseUp(ev(c, {mid.x, mid.y + (float)v}, true)); pump(0.8);
            std::printf("dragged %s by %d\n", name, v);
        } else if (std::sscanf(a.c_str(), "vucombo:%d", &v) == 1) {   // mouse down on VU, held, dragged over MODE and released there
            auto* vu = panel.control("vuButton"); auto* mode = panel.control("mode"); if (!vu || !mode) continue;
            const juce::Point<float> from((float)vu->getWidth() / 2, (float)vu->getHeight() / 2), over = vu->getLocalPoint(mode, juce::Point<float>((float)mode->getWidth() / 2, (float)mode->getHeight() / 2));
            downPos = from; vu->mouseDown(ev(vu, from, false)); pump(v / 1000.0);
            for (int s = 1; s <= 8; ++s) { vu->mouseDrag(ev(vu, from + (over - from) * (s / 8.f), true)); pump(0.03); }
            vu->mouseUp(ev(vu, over, true)); pump(2.5);
            const auto q = processor.engine().leds(); std::printf("VU held %d ms, dragged to MODE, released -> vu lamp %.2f, mode lamps (m/side,comp,eq) %.2f %.2f %.2f\n", v, q.vu, q.mode[0], q.mode[1], q.mode[2]);
        } else if (std::sscanf(a.c_str(), "altmode:%d", &v) == 1) {   // Option held and a click on MODE: the VU + MODE command; prints what the firmware's VU and MODE inputs do meanwhile
            auto* mode = panel.control("mode"); if (!mode) continue;
            const juce::Point<float> mid((float)mode->getWidth() / 2, (float)mode->getHeight() / 2);
            auto& e = processor.engine(); const bool before = e.sidechainMode();
            altDown = true; downPos = mid; mode->mouseDown(ev(mode, mid, false)); pump(v / 1000.0); mode->mouseUp(ev(mode, mid, true)); altDown = false;
            std::printf("Option + click on MODE (held %d ms):  firmware inputs seen down (VU, MODE) at 0.2 s intervals:", v);
            for (int k = 0; k < 12; ++k) { pump(0.2); std::printf(" %d%d", (int)e.pressed(sm::kVu), (int)e.pressed(sm::kMode)); }
            std::printf("\n  sidechain mode %d -> %d\n", (int)before, (int)e.sidechainMode());
        } else if (std::sscanf(a.c_str(), "optkey:%d", &v) == 1) {   // the Option key down (1) or up (0) over the panel: the firmware's VU input follows, and the panel draws what the firmware sees
            panel.followOption(v); pump(0.3); auto& e = processor.engine();
            std::printf("Option %s: firmware VU input down %d, MODE down %d, VU lamp %.2f\n", v ? "down" : "up", (int)e.pressed(sm::kVu), (int)e.pressed(sm::kMode), e.leds().vu);
        } else if (std::sscanf(a.c_str(), "focus:%31s", name) == 1) {
            auto* c = panel.control(name); if (!c) { std::printf("no control %s\n", name); continue; }
            c->focusGained(juce::Component::focusChangedByTabKey); pump(0.3); std::printf("focus ring on %s\n", name);
        } else if (std::sscanf(a.c_str(), "dbl:%31s", name) == 1) {
            auto* c = panel.control(name); if (!c) { std::printf("no control %s\n", name); continue; }
            const juce::Point<float> mid((float)c->getWidth() / 2, (float)c->getHeight() / 2);
            c->mouseDoubleClick(ev(c, mid, false)); pump(0.5); std::printf("double-clicked %s\n", name);
        } else if (std::sscanf(a.c_str(), "wheel:%31[^:]:%d", name, &v) == 2) {
            auto* c = panel.control(name); if (!c) { std::printf("no control %s\n", name); continue; }
            juce::MouseWheelDetails w{}; w.deltaY = v / 100.f; const juce::Point<float> mid((float)c->getWidth() / 2, (float)c->getHeight() / 2);
            c->mouseWheelMove(ev(c, mid, false), w); pump(0.5); std::printf("wheel %s %d\n", name, v);
        } else if (std::sscanf(a.c_str(), "size:%d", &v) == 1) {
            editor->setSize(v, juce::roundToInt(v * 590.0 / 560.0)); pump(0.3); std::printf("editor resized to %d x %d\n", editor->getWidth(), editor->getHeight());
        } else if (std::sscanf(a.c_str(), "adrag:%31[^:]:%d", name, &v) == 2) {   // a drag with Option held: the band's sidechain amount
            auto* c = panel.control(name); if (!c) { std::printf("no control %s\n", name); continue; }
            const juce::Point<float> mid((float)c->getWidth() / 2, (float)c->getHeight() / 2);
            altDown = true; downPos = mid; c->mouseDown(ev(c, mid, false)); for (int s = 1; s <= 10; ++s) { c->mouseDrag(ev(c, {mid.x, mid.y + (float)(v * s / 10)}, true)); pump(0.05); } c->mouseUp(ev(c, {mid.x, mid.y + (float)v}, true)); altDown = false; pump(0.8);
            std::printf("option-dragged %s by %d\n", name, v);
        } else if (std::sscanf(a.c_str(), "key:%31[^:]:%31s", name, id) == 2) {
            auto* c = panel.control(name); if (!c) { std::printf("no control %s\n", name); continue; }
            const juce::String k(id); const int code = k == "space" ? juce::KeyPress::spaceKey : k == "up" ? juce::KeyPress::upKey : k == "down" ? juce::KeyPress::downKey : juce::KeyPress::returnKey;
            c->keyPressed(juce::KeyPress(code)); pump(0.5); std::printf("key %s on %s\n", id, name);
        } else if (a.rfind("set:", 0) == 0 && std::sscanf(a.c_str() + 4, "%31[^=]=%d", id, &v) == 2) { for (auto* p : processor.getParameters()) if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(p)) if (w->paramID == id) p->setValueNotifyingHost(v / 100.f); pump(1.5); std::printf("set %s = %d %%\n", id, v); }
    }
    pump(0.3);
    const auto l = processor.engine().leds();
    int lit = 0; for (int i = 0; i < 7; i++) lit += (l.meterL[i] > 0.5f) * 10 + (l.meterR[i] > 0.5f);
    std::printf("status: %s\nlamps: meter lit L/R=%d/%d engaged=%.2f mode(m/side,comp,eq)=%.2f %.2f %.2f preset=%.2f %.2f %.2f mute=%.2f %.2f %.2f vu=%.2f\n", processor.statusText().toRawUTF8(), lit / 10, lit % 10, l.engaged, l.mode[0], l.mode[1], l.mode[2], l.preset[0], l.preset[1], l.preset[2], l.mute[0], l.mute[1], l.mute[2], l.vu);
    const juce::Image image = editor->createComponentSnapshot(editor->getLocalBounds());
    {   // what assistive technology would be told (handlers exist only for components with a native window)
        editor->addToDesktop(juce::ComponentPeer::windowIsTemporary); editor->setVisible(true); pump(0.3);
        for (const char* n : {"volume", "threshold", "inputGain", "lowBand", "midBand", "highBand", "vuButton", "muteLow", "muteMid", "muteHigh", "mode", "bypass", "preset"}) {
            auto* c = panel.control(n); auto* h = c ? c->getAccessibilityHandler() : nullptr;
            if (!h) { std::printf("accessibility: %s has no handler\n", n); continue; }
            const auto* value = h->getValueInterface();
            std::printf("accessibility: %-10s name \"%s\"%s%s%s, focusable %d\n", n, c->getTitle().toRawUTF8(), value ? ", value " : "", value ? value->getCurrentValueAsString().toRawUTF8() : "",
                        h->getCurrentState().isCheckable() ? (h->getCurrentState().isChecked() ? ", checked" : ", unchecked") : "", (int)c->getWantsKeyboardFocus());
        }
    }
    for (const char* id : {"sc_low", "sc_mid", "sc_high", "low", "mid", "high"}) for (auto* q : processor.getParameters()) if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(q)) if (w->paramID == id) std::printf("param %s = %.3f (%s)\n", id, q->getValue(), q->getText(q->getValue(), 20).toRawUTF8());
    {   // what the host saw
        int begun = 0, ended = 0, changes = 0; for (auto& [i, n] : watch.begun) begun += n; for (auto& [i, n] : watch.ended) ended += n; for (auto& [i, n] : watch.changed) changes += n;
        std::printf("host saw: %d gestures begun, %d ended, %d value changes\n", begun, ended, changes);
        // state: save, restore into a second processor, compare every parameter and the editor size
        juce::MemoryBlock state; processor.getStateInformation(state);
        MeisterProcessor other; other.setStateInformation(state.getData(), (int)state.getSize());
        int differ = 0; for (int i = 0; i < processor.getParameters().size(); ++i) if (std::abs(processor.getParameters()[i]->getValue() - other.getParameters()[i]->getValue()) > 1e-6f) ++differ;
        std::unique_ptr<juce::AudioProcessorEditor> again(other.createEditor());
        std::printf("state: %d bytes, %d parameters differ after restore, restored editor %d x %d (was %d x %d)\n", (int)state.getSize(), differ, again->getWidth(), again->getHeight(), editor->getWidth(), editor->getHeight());
    }
    juce::File file(argv[1]); file.deleteFile();
    if (auto stream = file.createOutputStream()) { juce::PNGImageFormat png; png.writeImageToStream(image, *stream); }
    std::printf("wrote %s (%d x %d)\n", argv[1], image.getWidth(), image.getHeight());
    editor.reset();
    for (auto* p : processor.getParameters()) p->removeListener(&watch);
    {   // opening and closing the editor, repeatedly, with the processor running
        for (int i = 0; i < 60; ++i) { std::unique_ptr<juce::AudioProcessorEditor> e(processor.createEditor()); e->setVisible(true); pump(0.03); if (i % 7 == 0) e->setSize(700, 737); }
        std::printf("opened and closed the editor 60 times\n");
    }
    return 0;
}
