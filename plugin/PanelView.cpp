#include "PanelView.h"

#include "Processor.h"

#if JUCE_MAC
 #include <CoreGraphics/CoreGraphics.h>
#endif

namespace {

// Whether Option is physically down. JUCE's own answer on macOS only follows the key events the plugin window is sent, which a host window usually keeps for itself.
bool optionDown() {
#if JUCE_MAC
    return (CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState) & kCGEventFlagMaskAlternate) != 0;
#else
    return juce::ModifierKeys::getCurrentModifiersRealtime().isAltDown();
#endif
}

// The VU button is lit when the VU shows the output, unlit when it shows the input (or the gain reduction).
constexpr float kLampOn = 0.5f;                       // a PWM-dimmed lamp counts as lit above this brightness
// The VU button's lamp is off for input, half lit for gain reduction, fully lit for output (the firmware dims it to about 0, 0.2 and 0.9).
float vuLit(float lamp) { return lamp > 0.6f ? 1.f : lamp > 0.1f ? 0.5f : 0.f; }
const char* vuState(float lamp) { return lamp > 0.6f ? "output" : lamp > 0.1f ? "gain reduction" : "input"; }
// Holding VU and then pressing MODE switches the sidechain (found in the firmware, see the notes). The engine does the timing (Engine::requestVuModeCombo).

struct KnobBinding { const char* name; int knob; const char* title; };
constexpr KnobBinding kKnobs[] = {
    {"volume", sm::kVolume, "Volume"}, {"threshold", sm::kThreshold, "Threshold"}, {"inputGain", sm::kInputGain, "Input gain"},
    {"lowBand", sm::kLow, "Low band"}, {"midBand", sm::kMid, "Mid band"}, {"highBand", sm::kHigh, "High band"}};
struct SwitchBinding { const char* name; int button; const char* title; bool illuminated; };
constexpr SwitchBinding kSwitches[] = {
    {"vuButton", sm::kVu, "VU", true}, {"muteLow", sm::kMuteLow, "Mute low band", true}, {"muteMid", sm::kMuteMid, "Mute mid band", true},
    {"muteHigh", sm::kMuteHigh, "Mute high band", true}, {"mode", sm::kMode, "Mode", false}, {"bypass", sm::kBypass, "Bypass", false}, {"preset", sm::kPreset, "Preset", false}};
constexpr const char* kModeNames[3] = {"eq", "comp", "m/side"};   // engine mode order

const KnobBinding* knobFor(const juce::String& name) { for (auto& k : kKnobs) if (name == k.name) return &k; return nullptr; }
const SwitchBinding* switchFor(const juce::String& name) { for (auto& s : kSwitches) if (name == s.name) return &s; return nullptr; }

// The VU LEDs are named by their level; the firmware's meter lamps run from the lowest level up, on both sides.
int meterIndex(const juce::String& name) {
    static const int levels[7] = {-20, -10, -6, -3, 0, 3, 6};
    const int level = name.substring(3).getIntValue();
    for (int i = 0; i < 7; ++i) if (levels[i] == level) return i;
    return -1;
}

void drawFocusRing(juce::Graphics& g, juce::Point<float> centre, float radius) {
    g.setColour(juce::Colours::black.withAlpha(0.8f)); g.drawEllipse(centre.x - radius - 1, centre.y - radius - 1, (radius + 1) * 2, (radius + 1) * 2, 4.f);
    g.setColour(juce::Colour(0xffffd54a)); g.drawEllipse(centre.x - radius, centre.y - radius, radius * 2, radius * 2, 2.f);
}
constexpr float kMargin = 5.f;   // the input component reaches this far beyond the hit circle so that a focus ring fits

}  // namespace

// ---- knobs ------------------------------------------------------------------------------------------------------------------------------

struct PanelView::Knob : juce::Component {
    Knob(PanelView& o, const ui::Control& c, const KnobBinding& b) : owner(o), control(c), binding(b) {
        setBounds(juce::Rectangle<float>(c.centre.x - c.hitRadius - kMargin, c.centre.y - c.hitRadius - kMargin, (c.hitRadius + kMargin) * 2, (c.hitRadius + kMargin) * 2).toNearestInt());
        setWantsKeyboardFocus(true); setMouseCursor(juce::MouseCursor::UpDownResizeCursor); setTitle(binding.title);
    }
    int band() const { return binding.knob == sm::kLow ? 0 : binding.knob == sm::kMid ? 1 : binding.knob == sm::kHigh ? 2 : -1; }
    // Option held (at the start of a drag, or with the key) is the pedal's "VU held while turning the band knob": the knob then sets the band's sidechain amount.
    juce::AudioParameterFloat* param() const { return amount && band() >= 0 ? owner.processor_.sidechainAmount(band()) : owner.processor_.knob(binding.knob); }
    juce::Point<float> middle() const { return control.centre - getPosition().toFloat(); }
    bool hitTest(int x, int y) override { return juce::Point<float>((float)x, (float)y).getDistanceFrom(middle()) <= control.hitRadius; }

    void set(float v) { auto* p = param(); p->setValueNotifyingHost(juce::jlimit(0.f, 1.f, v)); }
    void nudge(float d) { auto* p = param(); p->beginChangeGesture(); set(p->get() + d); p->endChangeGesture(); }

    void mouseDown(const juce::MouseEvent& e) override { amount = e.mods.isAltDown() && band() >= 0; auto* p = param(); p->beginChangeGesture(); start = p->get(); owner.refresh(); }
    void mouseDrag(const juce::MouseEvent& e) override { set(start - (float)e.getDistanceFromDragStartY() * (e.mods.isShiftDown() ? 0.001f : 0.005f)); }   // up is more
    void mouseUp(const juce::MouseEvent&) override { param()->endChangeGesture(); amount = false; owner.refresh(); }
    void mouseDoubleClick(const juce::MouseEvent& e) override { amount = e.mods.isAltDown() && band() >= 0; auto* p = param(); p->beginChangeGesture(); p->setValueNotifyingHost(static_cast<juce::AudioProcessorParameter*>(p)->getDefaultValue()); p->endChangeGesture(); amount = false; owner.refresh(); }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override { amount = e.mods.isAltDown() && band() >= 0; nudge(w.deltaY * (e.mods.isShiftDown() ? 0.02f : 0.1f)); }
    bool keyPressed(const juce::KeyPress& k) override {
        amount = k.getModifiers().isAltDown() && band() >= 0;
        const float fine = k.getModifiers().isShiftDown() ? 0.1f : 1.f;
        if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::rightKey) { nudge(0.01f * fine); return true; }
        if (k.getKeyCode() == juce::KeyPress::downKey || k.getKeyCode() == juce::KeyPress::leftKey) { nudge(-0.01f * fine); return true; }
        if (k.getKeyCode() == juce::KeyPress::pageUpKey) { nudge(0.1f); return true; }
        if (k.getKeyCode() == juce::KeyPress::pageDownKey) { nudge(-0.1f); return true; }
        if (k.getKeyCode() == juce::KeyPress::homeKey) { auto* p = param(); p->beginChangeGesture(); set(0.f); p->endChangeGesture(); return true; }
        if (k.getKeyCode() == juce::KeyPress::endKey) { auto* p = param(); p->beginChangeGesture(); set(1.f); p->endChangeGesture(); return true; }
        return false;
    }
    void focusGained(FocusChangeType cause) override { ring = cause == focusChangedByTabKey; repaint(); }
    void focusLost(FocusChangeType) override { ring = false; repaint(); }
    void paint(juce::Graphics& g) override { if (ring) drawFocusRing(g, middle(), control.hitRadius + 1.5f); }

    struct Value : juce::AccessibilityValueInterface {
        explicit Value(Knob& k) : knob(k) {}
        bool isReadOnly() const override { return false; }
        double getCurrentValue() const override { return knob.param()->get() * 100.0; }
        juce::String getCurrentValueAsString() const override { auto* p = static_cast<juce::AudioProcessorParameter*>(knob.param()); return p->getText(p->getValue(), 16); }
        void setValue(double v) override { knob.nudge((float)(v / 100.0) - knob.param()->get()); }
        void setValueAsString(const juce::String& s) override { setValue(s.getDoubleValue()); }
        AccessibleValueRange getRange() const override { return {{0.0, 100.0}, 1.0}; }
        Knob& knob;
    };
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override {
        return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::slider, juce::AccessibilityActions(), juce::AccessibilityHandler::Interfaces{std::make_unique<Value>(*this)});
    }

    PanelView& owner; const ui::Control& control; KnobBinding binding;
    float start = 0; bool ring = false, amount = false;   // amount: this gesture sets the band's sidechain amount
};

// ---- buttons and footswitches ---------------------------------------------------------------------------------------------------------

struct PanelView::Switch : juce::Component {
    Switch(PanelView& o, int controlIndex, const ui::Control& c, const SwitchBinding& b) : owner(o), index(controlIndex), control(c), binding(b) {
        setBounds(juce::Rectangle<float>(c.centre.x - c.hitRadius - kMargin, c.centre.y - c.hitRadius - kMargin, (c.hitRadius + kMargin) * 2, (c.hitRadius + kMargin) * 2).toNearestInt());
        setWantsKeyboardFocus(true); setMouseCursor(juce::MouseCursor::PointingHandCursor); setTitle(binding.title);
    }
    juce::Point<float> middle() const { return control.centre - getPosition().toFloat(); }
    bool hitTest(int x, int y) override { return juce::Point<float>((float)x, (float)y).getDistanceFrom(middle()) <= control.hitRadius; }
    bool lit() const { return binding.illuminated && owner.model_.lit[(size_t)index] > 0.99f; }

    // The firmware sees a real press for as long as the button is held (a long press is a different command, so it matters).
    void press(bool down) { if (pressed == down) return; pressed = down; owner.processor_.button(binding.button, down); owner.refresh(); }
    void tap() { press(true); juce::Timer::callAfterDelay(100, [safe = juce::Component::SafePointer<Switch>(this)] { if (safe != nullptr) safe->press(false); }); }
    bool isVu() const { return binding.button == sm::kVu; }
    Switch* modeSwitch() const { return static_cast<Switch*>(owner.control("mode")); }

    // VU held, dragged over MODE and released there: the pedal's two-button command (hold VU, press MODE).
    bool overMode(const juce::MouseEvent& e) const {
        auto* mode = modeSwitch(); if (mode == nullptr) return false;
        const auto p = e.getEventRelativeTo(mode).getPosition();
        return mode->hitTest(p.x, p.y);
    }
    void startCombo() {
        pressed = false;
        if (!owner.optionVu_) owner.processor_.button(sm::kVu, false);                                          // the engine keeps VU held until the firmware counts it as long, then taps MODE
        owner.processor_.engine().requestVuModeCombo();                                   // the buttons are drawn pressed when the firmware's input is, not before
    }
    // Option held and a click on MODE is the same command as holding VU and pressing MODE.
    void mouseDown(const juce::MouseEvent& e) override { if (binding.button == sm::kMode && e.mods.isAltDown()) { startCombo(); viaCombo = true; } else press(true); }
    void mouseUp(const juce::MouseEvent& e) override {
        if (viaCombo) { viaCombo = false; return; }
        if (isVu() && pressed && overMode(e)) startCombo(); else press(false);
    }
    bool keyPressed(const juce::KeyPress& k) override {
        if (k == juce::KeyPress::returnKey) { tap(); return true; }
        if (isVu() && k.getTextCharacter() == 's') { press(true); startCombo(); return true; }   // the same command from the keyboard
        return k == juce::KeyPress::spaceKey;
    }
    bool keyStateChanged(bool) override { press(juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey)); return false; }
    void focusGained(FocusChangeType cause) override { ring = cause == focusChangedByTabKey; repaint(); }
    void focusLost(FocusChangeType) override { ring = false; press(false); repaint(); }
    void paint(juce::Graphics& g) override { if (ring) drawFocusRing(g, middle(), control.hitRadius + 1.5f); }

    struct Handler : juce::AccessibilityHandler {
        Handler(Switch& s) : juce::AccessibilityHandler(s, s.binding.illuminated ? juce::AccessibilityRole::toggleButton : juce::AccessibilityRole::button,
                                                         juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [&s] { s.tap(); })), sw(s) {}
        juce::AccessibleState getCurrentState() const override {
            auto state = juce::AccessibilityHandler::getCurrentState();
            if (!sw.binding.illuminated) return state;
            state = state.withCheckable();
            return sw.lit() ? state.withChecked() : state;
        }
        Switch& sw;
    };
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override { return std::make_unique<Handler>(*this); }

    PanelView& owner; int index; const ui::Control& control; SwitchBinding binding;
    bool pressed = false, ring = false, viaCombo = false;   // viaCombo: this click on MODE started the VU + MODE command
};

// ---- the panel ------------------------------------------------------------------------------------------------------------------------

PanelView::PanelView(MeisterProcessor& owner) : processor_(owner), painter_(ui::Assets::get()) {
    const auto& assets = ui::Assets::get();
    model_ = ui::Model::sample(assets);
    setInterceptsMouseClicks(false, true);
    setOpaque(true);
    setTitle("SCHMERZMEISTER panel");
    setFocusContainerType(FocusContainerType::focusContainer);
    inputOf_.assign(assets.controls().size(), -1);
    for (size_t i = 0; i < assets.controls().size(); ++i) {
        const auto& c = assets.controls()[i];
        std::unique_ptr<juce::Component> input;
        if (c.type == ui::Type::knob) { if (auto* b = knobFor(c.name)) input = std::make_unique<Knob>(*this, c, *b); else ui::fail("no parameter for knob " + c.name); }
        else if (c.type != ui::Type::led) { if (auto* b = switchFor(c.name)) input = std::make_unique<Switch>(*this, (int)i, c, *b); else ui::fail("no switch for button " + c.name); }
        else if (c.name.startsWith("vu") ? meterIndex(c.name) < 0 : !(c.name == "modeMSide" || c.name == "modeComp" || c.name == "modeEq" || c.name == "preset1" || c.name == "preset2" || c.name == "preset3" || c.name == "bypassLed"))
            ui::fail("no lamp for LED " + c.name);
        if (input != nullptr) { inputOf_[i] = (int)inputs_.size(); addAndMakeVisible(*input); inputs_.push_back(std::move(input)); }
    }
}

PanelView::~PanelView() { if (optionVu_) processor_.button(sm::kVu, false); }

// Option held over the panel holds the firmware's VU input, which is what makes VU the pedal's shift key; the panel then draws VU pressed because the firmware sees it so.
void PanelView::followOption(int forceOption) {
    if (forceOption >= 0) optionForced_ = forceOption;
    const bool want = optionForced_ >= 0 ? optionForced_ != 0 : optionDown() && getScreenBounds().contains(juce::Desktop::getMousePosition());
    if (want == optionVu_) return;
    optionVu_ = want;
    if (auto* vu = static_cast<Switch*>(control("vuButton"))) if (vu->pressed) return;   // the VU switch itself is being held: it owns the input
    processor_.button(sm::kVu, want);
}

juce::Component* PanelView::control(const juce::String& name) const {
    const int i = ui::Assets::get().indexOf(name);
    return i >= 0 && inputOf_[(size_t)i] >= 0 ? inputs_[(size_t)inputOf_[(size_t)i]].get() : nullptr;
}

double PanelView::pixelScale() const {
    const auto screen = getScreenBounds();
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(screen);
    const double scale = (screen.isEmpty() ? (double)kWidth : (double)screen.getWidth()) * (display != nullptr ? display->scale : 1.0) / ui::kDesignSize;
    return juce::jlimit(0.25, 8.0, scale);
}

void PanelView::buildModel(ui::Model& m) {
    const auto& assets = ui::Assets::get();
    const auto& controls = assets.controls();
    m.value.assign(controls.size(), 0.f); m.lit.assign(controls.size(), 0.f);
    m.showPointers = assets.showPointers(); m.glow = true;
    auto& engine = processor_.engine();
    const bool running = engine.running();
    const auto leds = engine.leds();
    // Option held is the pedal's "VU held": the VU button is drawn pressed and the band knobs show their sidechain amounts.
    const bool shift = optionDown();
    for (size_t i = 0; i < controls.size(); ++i) {
        const auto& c = controls[i];
        float& v = m.value[i];
        if (c.type == ui::Type::knob) {
            const auto* b = knobFor(c.name);
            const auto* kn = inputOf_[i] >= 0 ? static_cast<const Knob*>(inputs_[(size_t)inputOf_[i]].get()) : nullptr;
            const float position = b == nullptr ? 0.5f : kn != nullptr && (kn->amount || shift) && kn->band() >= 0 ? processor_.sidechainAmount(kn->band())->get() : processor_.knob(b->knob)->get();   // the pointer shows the amount while it is being set
            v = c.angleMin + (c.angleMax - c.angleMin) * position;
        } else if (c.type == ui::Type::led) {
            bool on = false;
            if (running) {
                if (c.name.startsWith("vuL")) on = leds.meterL[meterIndex(c.name)] > kLampOn;
                else if (c.name.startsWith("vuR")) on = leds.meterR[meterIndex(c.name)] > kLampOn;
                else if (c.name == "modeMSide") on = leds.mode[0] > kLampOn;
                else if (c.name == "modeComp") on = leds.mode[1] > kLampOn;
                else if (c.name == "modeEq") on = leds.mode[2] > kLampOn;
                else if (c.name == "preset1") on = leds.preset[0] > kLampOn;
                else if (c.name == "preset2") on = leds.preset[1] > kLampOn;
                else if (c.name == "preset3") on = leds.preset[2] > kLampOn;
                else if (c.name == "bypassLed") on = leds.engaged > kLampOn;
            } else if (c.name == "bypassLed") on = !processor_.bypassParameter()->get();   // until the firmware is up: what the parameter says
            v = on ? 1.f : 0.f;
        } else {
            const auto* b = switchFor(c.name);
            const auto* sw = inputOf_[i] >= 0 ? static_cast<const Switch*>(inputs_[(size_t)inputOf_[i]].get()) : nullptr;   // only switches have a pressed state
            float lit = 0.f;
            if (b != nullptr && b->illuminated) {
                if (b->button == sm::kVu) lit = running ? vuLit(leds.vu) : 0.f;
                else {
                    const int band = b->button - sm::kMuteLow;
                    const bool muted = running ? engine.muted(band) : processor_.muteParameter(band)->get();
                    lit = muted ? 0.5f : (!running || engine.compOn(band)) ? 1.f : 0.f;   // semi-dimmed = muted, fully lit = compressor on, off = compressor off
                }
            }
            v = b != nullptr && sw != nullptr && (running ? engine.pressed(b->button) : sw->pressed) ? 1.f : 0.f;   // pressed as the firmware sees its switch
            m.lit[i] = c.frames >= 4 ? lit : 0.f;
        }
    }
}

void PanelView::refresh() {
    followOption();
    ui::Model next = model_;
    buildModel(next);
    for (auto& input : inputs_) if (auto* k = dynamic_cast<Knob*>(input.get())) {   // the band knobs belong to the current mode
        juce::String title = k->binding.title;
        if (k->binding.knob == sm::kLow || k->binding.knob == sm::kMid || k->binding.knob == sm::kHigh) title << ", " << kModeNames[juce::jlimit(0, 2, processor_.engine().mode())];
        if (k->getTitle() != title) k->setTitle(title);
    }
    for (auto& input : inputs_) if (auto* s = dynamic_cast<Switch*>(input.get())) if (s->isVu()) {   // the VU button's state is in its name
        const juce::String title = juce::String("VU shows ") + vuState(processor_.engine().leds().vu);
        if (s->getTitle() != title) s->setTitle(title);
    }
    if (next.value != model_.value || next.lit != model_.lit) { model_ = next; repaint(); }
}

void PanelView::paint(juce::Graphics& g) { painter_.paint(g, model_, pixelScale()); }
