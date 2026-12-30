#include "Editor.h"

#include "Processor.h"

void MeisterEditor::Bar::paint(juce::Graphics& g) {
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff1d1d1f), 0, 0, juce::Colour(0xff161618), 0, (float)getHeight(), false));
    g.fillRect(getLocalBounds());
    g.setColour(juce::Colours::black.withAlpha(0.6f)); g.fillRect(0, getHeight() - 1, getWidth(), 1);
    g.setColour(bar::kInk); g.setFont(juce::Font(bar::font(15, 2, 0.16f)));
    g.drawText("SCHMERZMEISTER", juce::Rectangle<int>(14, 0, 190, getHeight()), juce::Justification::centredLeft);
}

MeisterEditor::MeisterEditor(MeisterProcessor& owner) : AudioProcessorEditor(&owner), processor_(owner), panel_(owner) {
    addAndMakeVisible(root_);
    root_.addAndMakeVisible(panel_);
    root_.addAndMakeVisible(bar_);  // last: on top of the panel
    version_.setText("v" SM_VERSION, juce::dontSendNotification);
    version_.setFont(juce::Font(bar::font(11, 0, 0.04f))); version_.setColour(juce::Label::textColourId, bar::kFaint); version_.setJustificationType(juce::Justification::centredRight);
    status_.setFont(juce::Font(bar::font(12, 0, 0.02f))); status_.setColour(juce::Label::textColourId, bar::kDim); status_.setJustificationType(juce::Justification::centredRight);
    firmware_.draw = [](juce::Graphics& g, juce::Rectangle<float> r, bool over, bool, bool) { bar::drawPillButton(g, r, "FIRMWARE", bar::font(10.5f, 2, 0.14f), over, false); };
    firmware_.setTooltip("Choose the firmware image file, or the folder that has it. Nothing of it is kept in the plugin.");
    firmware_.onClick = [this] {
        chooser_ = std::make_unique<juce::FileChooser>("Firmware image or the folder that has it", processor_.firmware());
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                              [this](const juce::FileChooser& c) { if (c.getResult() != juce::File()) processor_.setFirmware(c.getResult()); });
    };
    for (juce::Component* c : std::initializer_list<juce::Component*>{&version_, &status_, &firmware_}) bar_.addAndMakeVisible(*c);
    setResizable(true, true);
    setResizeLimits(kDesignWidth / 2, kDesignHeight / 2, kDesignWidth * 2, kDesignHeight * 2);
    getConstrainer()->setFixedAspectRatio((double)kDesignWidth / kDesignHeight);
    setSize(kDesignWidth * 3 / 4 * 4 / 3, kDesignHeight * 3 / 4 * 4 / 3);
    startTimerHz(30);
}

MeisterEditor::~MeisterEditor() { stopTimer(); }

void MeisterEditor::paint(juce::Graphics& g) { g.fillAll(juce::Colour(0xff14161c)); }

void MeisterEditor::resized() {
    root_.setBounds(0, 0, kDesignWidth, kDesignHeight);
    root_.setTransform(juce::AffineTransform::scale((float)getWidth() / kDesignWidth));
    bar_.setBounds(0, 0, kDesignWidth, kBarHeight);
    auto row = bar_.getLocalBounds().reduced(8, 4);
    row.removeFromLeft(190 + 14);
    firmware_.setBounds(row.removeFromRight(juce::roundToInt(bar::textWidth(bar::font(10.5f, 2, 0.14f), "FIRMWARE")) + 24));
    row.removeFromRight(10);
    version_.setBounds(row.removeFromRight(juce::roundToInt(bar::textWidth(bar::font(11, 0, 0.04f), "v00.0.00")) + 12));
    row.removeFromRight(2);
    status_.setBounds(row);
    panel_.setBounds(0, kBarHeight, PanelView::kWidth, PanelView::kHeight);
}

void MeisterEditor::timerCallback() {
    panel_.refresh();
    status_.setText(processor_.statusText(), juce::dontSendNotification);
}
