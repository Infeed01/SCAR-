#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "ScarEngine.h"
#include <cstring>
#include <string>

class ScarProcessor : public juce::AudioProcessor
{
public:
    ScarProcessor();
    ~ScarProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }   // code di Ghost Echo e Metal Fatigue

    // preset nell'interfaccia (come BOUNCE), non nei "programmi" dell'host
    struct Preset { juce::String name; std::vector<std::pair<juce::String, float>> values; };
    static const std::vector<Preset>& factoryPresets();
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "SCAR"; }
    void changeProgramName (int, const juce::String&) override {}
    void applyPreset (int index);
    int getPresetIndex() const { return presetIndex.load(); }
    static int numPresets() { return (int) factoryPresets().size(); }
    static juce::String presetName (int i) { return juce::isPositiveAndBelow (i, numPresets()) ? factoryPresets()[(size_t) i].name : juce::String(); }

    // Scar It: pattern casuale ma musicale; Clear: tutti gli step spenti (dall'interfaccia, con gesture)
    void scarIt (uint32_t seed);
    void clearSteps();

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static const juce::StringArray& scarNames();
    static float rateBeats (int index);

    // per l'interfaccia
    double getBpm() const { return bpmForUi.load(); }
    const scar::Engine& getEngine() const { return engine; }

    juce::AudioProcessorValueTreeState apvts;

private:
    float param (const char* id) const
    {
        for (const auto& [name, ptr] : cache) if (std::strcmp (name, id) == 0) return ptr->load();
        return apvts.getRawParameterValue (id)->load();
    }
    void setParam (const juce::String& id, float value);
    std::vector<std::pair<const char*, std::atomic<float>*>> cache;
    std::vector<std::string> cacheNames;
    std::array<std::atomic<float>*, 16> typeParams {}, probParams {};
    scar::Engine engine;
    double lastBpm = 140.0;
    std::atomic<int> presetIndex { 0 };
    std::atomic<double> bpmForUi { 140.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScarProcessor)
};
