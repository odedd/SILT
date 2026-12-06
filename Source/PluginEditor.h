#pragma once
#include "PluginProcessor.h"

// The window. All artwork is the generated raster skin in design/assets; this
// class only scales the logical layout (75 / 100 / 150 %) and hosts the strip.
class SiltEditor final : public juce::AudioProcessorEditor
{
public:
    explicit SiltEditor (SiltProcessor&);
    ~SiltEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override {}

    void layoutChanged();   // called by the strip when its logical size or scale changes

private:
    SiltProcessor& proc;
    std::unique_ptr<juce::Component> strip;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SiltEditor)
};
