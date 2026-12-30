#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "engine.h"

class MeisterProcessor;

// The pedal's top face, laid out like the hardware: the VU lamps, six knobs, three mode lamps, the mode and meter buttons, three mute
// buttons, two footswitches and the preset lamps. All artwork is drawn here; the lamps show what the firmware's pins say.
class PanelView : public juce::Component {
public:
    static constexpr int kWidth = 560, kHeight = 560;
    explicit PanelView(MeisterProcessor& owner);
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    void refresh();  // repaints when a lamp has changed

private:
    enum class Kind { Knob, Round, Dark, Ring, Foot };
    struct Item { Kind kind; int index; float x, y, r; const char* name; };   // index: sm::Knob or sm::Button
    static const std::vector<Item>& items();
    const Item* hit(juce::Point<int> p) const;
    void drawLamp(juce::Graphics& g, float x, float y, float level, juce::Colour colour, float r = 4.5f) const;
    MeisterProcessor& processor_;
    const Item* held_ = nullptr;
    float dragStart_ = 0;
    int dragY_ = 0;
    std::uint32_t seen_ = ~0u;
};
