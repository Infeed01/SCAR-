#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"
#include "UiBridge.h"

// Interfaccia grafica di SCAR: pagina HTML (cartella ui/) dentro un WebView, come FORGE KICK.
class WebEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit WebEditor (ScarProcessor&);
    ~WebEditor() override;
    void resized() override { web.setBounds (getLocalBounds()); }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff111112)); }

    static constexpr int baseW = 1472, baseH = 800;

private:
    void timerCallback() override;
    std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);

    ScarProcessor& proc;
    UiBridge bridge;
    bool ready = false;
    juce::WebBrowserComponent web;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WebEditor)
};
