#pragma once

#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "PanelPaint.h"
#include "engine.h"

class MeisterProcessor;

// The pedal's top face from the design: the artwork is painted here, in one component, so that the sprites (which carry their shadows and
// overlap) are never clipped by a control's bounds. Input goes to small transparent components on top, one per control, hit-tested as
// circles from the manifest. Everything shown is what the firmware or the parameters say.
class PanelView : public juce::Component {
public:
    static constexpr int kWidth = 560, kHeight = 560;
    explicit PanelView(MeisterProcessor& owner);
    ~PanelView() override;
    void paint(juce::Graphics& g) override;
    void followOption(int forceOption = -1);          // Option held over the panel holds the firmware's VU input (forceOption 0 or 1: for tests)
    void refresh();                                   // from the 30 Hz timer: repaints only if something that is shown has changed

    // The input component of a control by its manifest name (for tests); nullptr if it has none.
    juce::Component* control(const juce::String& name) const;

    struct Knob;
    struct Switch;

private:
    friend struct Knob;
    friend struct Switch;
    void buildModel(ui::Model& model);
    double pixelScale() const;
    MeisterProcessor& processor_;
    ui::PanelPainter painter_;
    ui::Model model_;
    std::vector<std::unique_ptr<juce::Component>> inputs_;
    int optionForced_ = -1;                           // tests: stands in for the key
    bool optionVu_ = false;                           // Option is down over the panel, so the firmware's VU input is held (the pedal's shift)
    std::vector<int> inputOf_;                        // control index -> inputs_ index, or -1
};
