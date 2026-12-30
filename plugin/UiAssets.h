#pragma once

#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

// The editor's artwork and where everything goes, read from the design's manifest (Resources/ui/manifest.json, embedded). Nothing about the
// layout is hardcoded: positions, sprite cells, frames and pointer geometry all come from the manifest. Parsed and decoded once.
namespace ui {

constexpr float kDesignSize = 560.f;   // the manifest's design units

enum class Type { knob, button, footswitch, led };

struct Control {
    juce::String name, label;
    Type type = Type::knob;
    int sheet = -1, row = 0, frames = 1, defaultFrame = 0, ledColour = -1;
    juce::Point<float> centre, draw, cell;     // design units
    juce::Point<int> cellPx;                   // PNG pixels
    float hitRadius = 0;
    bool pointer = false;
    juce::Point<float> pivot;                  // knobs: pointer pivot
    float innerRadius = 0, outerRadius = 0, pointerWidth = 0, angleMin = -145, angleMax = 145, defaultAngle = 0;
    juce::Colour pointerColour;
};

struct Glow { float alpha = 0, solidRadius = 0, fadeRadius = 0; std::vector<juce::Colour> colours; };

class Assets {
public:
    static const Assets& get();                            // loaded on first use
    bool ok() const { return ok_; }
    const std::vector<Control>& controls() const { return controls_; }
    int indexOf(const juce::String& name) const;           // -1 if there is no such control
    const juce::Image& sheet(int i) const { return sheets_[(size_t)i]; }
    const juce::Image& enclosure() const { return enclosure_; }
    juce::Drawable* printSvg() const { return printSvg_.get(); }
    const juce::Image& printPng() const { return printPng_; }
    bool showPointers() const { return showPointers_; }
    const Glow& glow() const { return glow_; }

private:
    Assets();
    bool ok_ = true;
    std::vector<Control> controls_;
    std::vector<juce::Image> sheets_;
    juce::Image enclosure_, printPng_;
    std::unique_ptr<juce::Drawable> printSvg_;
    bool showPointers_ = true;
    Glow glow_;
};

// A missing file, control or frame is a programming error in the shipped resources: it asserts and says what, and the editor draws what it can.
void fail(const juce::String& message);

}  // namespace ui
