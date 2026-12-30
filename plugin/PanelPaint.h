#pragma once

#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "UiAssets.h"

namespace ui {

// What is shown, per control (same order as Assets::controls()): a knob's angle in degrees (0 = up, clockwise positive), a button's or
// footswitch's pressed state (0 or 1), an LED's 0 or 1. lit: how lit an illuminated button is, 0 to 1 (the sheet has an off and an on frame;
// in between, the two are cross-faded, which is how the VU button shows its half-lit state).
struct Model {
    std::vector<float> value, lit;
    bool showPointers = true, glow = true;
    static Model sample(const Assets& assets);   // the manifest's sample state (what the reference picture shows)
};

// Draws the panel in design units (560 x 560), in the design's order: backdrop, enclosure, LED glow, knobs (lower row first), buttons,
// footswitches, LEDs, knob pointers, the printed graphics. The enclosure and the print do not change, so they are kept as images at the
// pixel size they are drawn at.
class PanelPainter {
public:
    explicit PanelPainter(const Assets& assets) : assets_(assets) {}
    // pixelScale: device pixels per design unit (the sprite sheets are 2x, so 2 draws every sprite 1:1).
    void paint(juce::Graphics& g, const Model& model, double pixelScale);

private:
    void rebuild(int pixels);
    const Assets& assets_;
    int cachedPixels_ = 0;
    juce::Image enclosure_, print_;
};

}  // namespace ui
