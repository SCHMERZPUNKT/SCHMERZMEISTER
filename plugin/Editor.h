#pragma once

#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "BarStyle.h"
#include "PanelView.h"

class MeisterProcessor;

// The whole editor is laid out in design units (a bar above the panel) and scaled to the window, as in the other SCHMERZPUNKT plugins.
class MeisterEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit MeisterEditor(MeisterProcessor& owner);
    ~MeisterEditor() override;
    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    static constexpr int kBarHeight = 30, kDesignWidth = PanelView::kWidth, kDesignHeight = kBarHeight + PanelView::kHeight;
    void timerCallback() override;
    // Added above the panel so that the panel does not take the bar's clicks.
    struct Bar : juce::Component { void paint(juce::Graphics& g) override; };
    MeisterProcessor& processor_;
    juce::Component root_;
    Bar bar_;
    juce::Label status_, version_;
    bar::Button firmware_{"firmware"};
    std::unique_ptr<juce::FileChooser> chooser_;
    PanelView panel_;
};
