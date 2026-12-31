#pragma once
#include "PluginProcessor.h"
#include "Look.h"

class VisionEditor : public juce::AudioProcessorEditor
{
public:
    explicit VisionEditor (VisionProcessor&);
    ~VisionEditor() override;
    void paint (juce::Graphics& g) override { g.fillAll (rb::ui::bg); }
    void resized() override;
    static constexpr int W = 1240, H = 760;
private:
    struct Content;
    VisionProcessor& proc;
    rb::ui::Laf laf;
    std::unique_ptr<Content> content;
    juce::TooltipWindow tips { this, 600 };
};
