#pragma once

#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "BarStyle.h"
#include "PanelView.h"

class MeisterProcessor;

// The whole editor is laid out in design units (the top bar above the 560 x 560 panel) and scaled to the window, as in the other SCHMERZPUNKT
// plugins. 75 % to 200 %, fixed aspect ratio; the size is kept in the plugin state.
class MeisterEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit MeisterEditor(MeisterProcessor& owner);
    ~MeisterEditor() override;
    void paint(juce::Graphics& g) override;
    void resized() override;
    PanelView& panel() { return panel_; }

    static constexpr int kBarHeight = 30, kDesignWidth = PanelView::kWidth, kDesignHeight = kBarHeight + PanelView::kHeight;

private:
    void timerCallback() override;
    // Added above the panel so that the panel does not take the bar's clicks.
    struct Bar : juce::Component { void paint(juce::Graphics& g) override; };
    MeisterProcessor& processor_;
    juce::Component root_;
    Bar bar_;
    juce::Label status_, latency_, version_;
    bar::Button firmware_{"firmware"};
    std::unique_ptr<juce::FileChooser> chooser_;
    PanelView panel_;
    bool ready_ = false;
};
