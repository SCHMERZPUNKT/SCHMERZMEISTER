#include "PanelView.h"

#include "BarStyle.h"
#include "Processor.h"

namespace {
const juce::Colour kPanel(0xffd9dadd), kInk(0xff1b1c1f), kInkSoft(0xff4a4c52), kAmber(0xffffa21f), kRed(0xffff3b2f), kOrange(0xffff7a1f), kPurple(0xffb04bff);
juce::Font label(float size, bool bold = false, float spacing = 0.04f) { return juce::Font(bar::font(size, bold ? 2 : 0, spacing)); }
}  // namespace

PanelView::PanelView(MeisterProcessor& owner) : processor_(owner) {}

const std::vector<PanelView::Item>& PanelView::items() {
    static const std::vector<Item> v = {
        {Kind::Knob, sm::kVolume, 214, 128, 22, "VOLUME"}, {Kind::Knob, sm::kThreshold, 322, 128, 22, "THRESHOLD"}, {Kind::Knob, sm::kInputGain, 437, 128, 22, "INPUT GAIN"},
        {Kind::Knob, sm::kLow, 214, 215, 22, "LOW BAND"}, {Kind::Knob, sm::kMid, 322, 215, 22, "MID BAND"}, {Kind::Knob, sm::kHigh, 437, 215, 22, "HIGH BAND"},
        {Kind::Ring, sm::kVu, 105, 128, 27, "VU"}, {Kind::Dark, sm::kMode, 104, 305, 20, "MODE"},
        {Kind::Round, sm::kMuteLow, 214, 305, 22, "MUTE"}, {Kind::Round, sm::kMuteMid, 322, 305, 22, "MUTE"}, {Kind::Round, sm::kMuteHigh, 437, 305, 22, "MUTE"},
        {Kind::Foot, sm::kBypass, 75, 452, 36, "BYPASS"}, {Kind::Foot, sm::kPreset, 478, 452, 34, "PRESET"}};
    return v;
}

const PanelView::Item* PanelView::hit(juce::Point<int> p) const {
    for (auto& it : items()) if (p.toFloat().getDistanceFrom({it.x, it.y}) <= it.r + 6) return &it;
    return nullptr;
}

void PanelView::drawLamp(juce::Graphics& g, float x, float y, float level, juce::Colour c, float r) const {
    level = juce::jlimit(0.f, 1.f, level);
    g.setColour(juce::Colour(0xff6b4a2a).withAlpha(0.55f)); g.fillEllipse(x - r, y - r, r * 2, r * 2);   // the dark lens
    if (level > 0.03f) {
        g.setColour(c.withAlpha(0.28f * level)); g.fillEllipse(x - r * 2, y - r * 2, r * 4, r * 4);
        g.setGradientFill(juce::ColourGradient(c.brighter(0.6f).withAlpha(level), x - r * 0.3f, y - r * 0.3f, c.darker(0.2f).withAlpha(level), x + r, y + r, true));
        g.fillEllipse(x - r, y - r, r * 2, r * 2);
    }
    g.setColour(juce::Colours::black.withAlpha(0.45f)); g.drawEllipse(x - r, y - r, r * 2, r * 2, 0.8f);
}

void PanelView::paint(juce::Graphics& g) {
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xffe2e3e6), 0, 0, juce::Colour(0xffcfd0d4), 0, (float)kHeight, false));
    g.fillRect(getLocalBounds());
    g.setColour(juce::Colours::white.withAlpha(0.5f)); g.drawRect(getLocalBounds().reduced(6), 1);
    const auto leds = processor_.engine().leds();

    // VU lamps: seven per side, bottom of the scale towards the centre
    static const char* scale[7] = {"-20", "-10", "-6", "-3", "0", "+3", "+6"};
    for (int n = 0; n < 7; ++n) {
        const juce::Colour c = n == 6 ? kRed : n == 5 ? kOrange : kAmber;
        const float lx = 87 + (6 - n) * 26.3f, rx = 316 + n * 26.7f;
        drawLamp(g, lx, 80, leds.meterL[n], c); drawLamp(g, rx, 80, leds.meterR[n], c);
        g.setColour(kInkSoft); g.setFont(label(8.5f)); g.drawText(scale[n], juce::Rectangle<float>(lx - 14, 58, 28, 12), juce::Justification::centred);
        g.drawText(scale[n], juce::Rectangle<float>(rx - 14, 58, 28, 12), juce::Justification::centred);
    }
    g.setColour(kInk); g.setFont(label(10, true)); g.drawText("L", juce::Rectangle<float>(258, 72, 16, 16), juce::Justification::centred); g.drawText("R", juce::Rectangle<float>(292, 72, 16, 16), juce::Justification::centred);
    g.setColour(kInkSoft); g.setFont(label(8.5f)); g.drawText("dB", juce::Rectangle<float>(265, 56, 36, 12), juce::Justification::centred);
    g.setColour(kInk.withAlpha(0.35f)); g.drawLine(283, 70, 283, 90, 1.0f);

    // Mode lamps (top to bottom: m/side, comp, eq)
    static const char* modes[3] = {"m/side", "comp", "eq"};
    for (int i = 0; i < 3; ++i) {
        const float y = 211 + i * 27.f;
        drawLamp(g, 98, y, leds.mode[i], kAmber);
        g.setColour(kInk); g.setFont(label(10.5f, true)); g.drawText(modes[i], juce::Rectangle<float>(20, y - 8, 66, 16), juce::Justification::centredRight);
    }
    // Preset lamps
    for (int i = 0; i < 3; ++i) {
        const float x = 421 + i * 21.5f;
        drawLamp(g, x, 389, leds.preset[i], kAmber, 4.f);
        g.setColour(kInk); g.setFont(label(9.5f, true)); g.drawText(juce::String(i + 1), juce::Rectangle<float>(x - 8, 398, 16, 12), juce::Justification::centred);
    }
    drawLamp(g, 75, 403, leds.engaged, kPurple, 4.5f);

    // Controls
    for (auto& it : items()) {
        const juce::Point<float> c(it.x, it.y); const bool down = held_ == &it;
        if (it.kind == Kind::Knob) {
            auto* p = processor_.knob(it.index); const float v = p->get();
            g.setColour(kInkSoft);
            for (int t = 0; t <= 6; ++t) {      // scale ticks, 270 degrees
                const float a = juce::degreesToRadians(-135.f + 270.f * t / 6.f);
                g.drawLine(c.x + std::sin(a) * (it.r + 6), c.y - std::cos(a) * (it.r + 6), c.x + std::sin(a) * (it.r + 12), c.y - std::cos(a) * (it.r + 12), 1.2f);
            }
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff4a4c52), c.x - it.r * 0.5f, c.y - it.r * 0.6f, juce::Colour(0xff101114), c.x + it.r, c.y + it.r, true));
            g.fillEllipse(c.x - it.r, c.y - it.r, it.r * 2, it.r * 2);
            g.setColour(juce::Colours::white.withAlpha(0.12f)); g.drawEllipse(c.x - it.r + 0.5f, c.y - it.r + 0.5f, it.r * 2 - 1, it.r * 2 - 1, 1.f);
            const float a = juce::degreesToRadians(-135.f + 270.f * v);
            g.setColour(juce::Colours::white); g.drawLine(c.x + std::sin(a) * 5, c.y - std::cos(a) * 5, c.x + std::sin(a) * (it.r - 3), c.y - std::cos(a) * (it.r - 3), 2.4f);
            g.setColour(kInk); g.setFont(label(10.5f, true)); g.drawText(it.name, juce::Rectangle<float>(it.x - 55, it.y + 36, 110, 14), juce::Justification::centred);
        } else if (it.kind == Kind::Foot) {
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xfff4f4f6), c.x - it.r * 0.6f, c.y - it.r * 0.7f, juce::Colour(0xff9a9ca3), c.x + it.r, c.y + it.r, true));
            g.fillEllipse(c.x - it.r, c.y - it.r, it.r * 2, it.r * 2);
            g.setColour(kInk); g.drawEllipse(c.x - it.r, c.y - it.r, it.r * 2, it.r * 2, 3.f);
            g.setColour(juce::Colours::white.withAlpha(down ? 0.0f : 0.55f)); g.fillEllipse(c.x - it.r * 0.55f, c.y - it.r * 0.7f, it.r * 1.1f, it.r * 0.7f);
            if (down) { g.setColour(juce::Colours::black.withAlpha(0.25f)); g.fillEllipse(c.x - it.r, c.y - it.r, it.r * 2, it.r * 2); }
        } else {
            const bool dark = it.kind == Kind::Dark;
            g.setGradientFill(dark ? juce::ColourGradient(juce::Colour(0xff3a3b40), c.x - 8, c.y - 10, juce::Colour(0xff0e0f11), c.x + 14, c.y + 14, true)
                                   : juce::ColourGradient(juce::Colour(0xfffafafb), c.x - 8, c.y - 10, juce::Colour(0xffb6b8be), c.x + 14, c.y + 14, true));
            g.fillEllipse(c.x - it.r, c.y - it.r, it.r * 2, it.r * 2);
            g.setColour(dark ? juce::Colours::black : kInkSoft); g.drawEllipse(c.x - it.r, c.y - it.r, it.r * 2, it.r * 2, 2.f);
            if (it.kind == Kind::Ring) { g.setColour(kInkSoft.withAlpha(0.6f)); g.drawEllipse(c.x - it.r - 4, c.y - it.r - 4, it.r * 2 + 8, it.r * 2 + 8, 3.f); drawLamp(g, c.x, c.y, leds.vu, kAmber, 5.f); }
            if (it.kind == Kind::Round) drawLamp(g, c.x, c.y - it.r - 9, leds.mute[it.index - sm::kMuteLow], kAmber, 3.5f);
            if (down) { g.setColour(juce::Colours::black.withAlpha(0.22f)); g.fillEllipse(c.x - it.r, c.y - it.r, it.r * 2, it.r * 2); }
        }
    }

    // Marking text
    g.setColour(kInk);
    auto text = [&](const juce::String& s, float x, float y, float w, float size = 9.5f, bool bold = false) { g.setFont(label(size, bold)); g.drawText(s, juce::Rectangle<float>(x - w / 2, y - 7, w, 14), juce::Justification::centred); };
    g.setColour(kInkSoft);
    text("-inf", 188, 154, 30, 8.5f); text("+10 dB", 244, 154, 40, 8.5f); text("-10 dB", 291, 154, 40, 8.5f); text("+10 dB", 353, 154, 40, 8.5f); text("0 dB", 404, 154, 30, 8.5f); text("+10 dB", 470, 154, 40, 8.5f);
    g.setColour(kInk); text("VU  IN / OUT", 105, 170, 110, 10, true);
    text("MODE", 104, 345, 80, 10.5f, true); g.setColour(kInkSoft); text("sidechain enable", 104, 359, 110, 8.5f); text("hold to reset", 104, 371, 110, 8.5f);
    for (auto& it : items()) if (it.kind == Kind::Round) { g.setColour(kInk); text("MUTE", it.x, 345, 60, 10.5f, true); g.setColour(kInkSoft); text("hold to enable", it.x, 359, 90, 8.5f); }
    g.setColour(kInk); text("BYPASS", 75, 498, 80, 12, true); g.setColour(kInkSoft); text("also confirms preset load", 75, 513, 130, 8.5f);
    g.setColour(kInk); text("PRESET", 478, 498, 80, 12, true); g.setColour(kInkSoft); text("hold to save", 478, 513, 110, 8.5f);
    // our own mark
    g.setColour(kInk); g.setFont(label(20, true, 0.18f)); g.drawText("SCHMERZMEISTER", juce::Rectangle<float>(140, 436, 280, 28), juce::Justification::centred);
    g.setColour(kInkSoft); g.setFont(label(8.5f, false, 0.4f)); g.drawText("24 BIT / 96 KHZ", juce::Rectangle<float>(140, 414, 280, 12), juce::Justification::centred);
}

void PanelView::refresh() {
    const auto l = processor_.engine().leds();
    std::uint32_t bits = 2166136261u;   // a hash of the lamps at 16 brightness steps
    auto add = [&](float v) { bits = (bits ^ (std::uint32_t)juce::jlimit(0, 15, juce::roundToInt(v * 15.f))) * 16777619u; };
    for (float v : l.meterL) add(v); for (float v : l.meterR) add(v); for (float v : l.preset) add(v); for (float v : l.mode) add(v); for (float v : l.mute) add(v); add(l.engaged); add(l.vu);
    if (bits != seen_) { seen_ = bits; repaint(); }
}

void PanelView::mouseDown(const juce::MouseEvent& e) {
    held_ = hit(e.getPosition());
    if (!held_) return;
    if (held_->kind == Kind::Knob) { auto* p = processor_.knob(held_->index); p->beginChangeGesture(); dragStart_ = p->get(); dragY_ = e.getPosition().y; }
    else processor_.button(held_->index, true);
    repaint();
}

void PanelView::mouseDrag(const juce::MouseEvent& e) {
    if (!held_ || held_->kind != Kind::Knob) return;
    auto* p = processor_.knob(held_->index);
    p->setValueNotifyingHost(juce::jlimit(0.f, 1.f, dragStart_ + (float)(dragY_ - e.getPosition().y) / (e.mods.isShiftDown() ? 800.f : 200.f)));
    repaint();
}

void PanelView::mouseUp(const juce::MouseEvent&) {
    if (!held_) return;
    if (held_->kind == Kind::Knob) processor_.knob(held_->index)->endChangeGesture(); else processor_.button(held_->index, false);
    held_ = nullptr; repaint();
}

void PanelView::mouseDoubleClick(const juce::MouseEvent& e) {
    if (auto* it = hit(e.getPosition())) if (it->kind == Kind::Knob) { auto* p = processor_.knob(it->index); p->beginChangeGesture(); p->setValueNotifyingHost(MeisterProcessor::knobDefault(it->index)); p->endChangeGesture(); repaint(); }
}

void PanelView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) {
    if (auto* it = hit(e.getPosition())) if (it->kind == Kind::Knob) { auto* p = processor_.knob(it->index); p->setValueNotifyingHost(juce::jlimit(0.f, 1.f, p->get() + w.deltaY * 0.1f)); repaint(); }
}
