#pragma once
#include "Parameters.h"
#include "Presets.h"
#include "dsp/Engine.h"

class SiltProcessor final : public juce::AudioProcessor,
                            private juce::Timer
{
public:
    static constexpr int kModelRevision = 1;   // bump when the sound changes; old sessions keep theirs
    enum { kNumCards = 9 };                    // INPUT, the seven modules, OUTPUT

    SiltProcessor();
    ~SiltProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "SILT"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.05; }

    int getNumPrograms() override { return (int) silt::factoryPresets().size(); }
    int getCurrentProgram() override { return juce::jmax (0, presetIndex); }
    void setCurrentProgram (int i) override { loadFactoryPreset (i); }
    const juce::String getProgramName (int i) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==========================================================================
    juce::AudioProcessorValueTreeState apvts;
    silt::Engine engine;

    silt::Settings readSettings() const noexcept;      // the base (stored) values
    juce::RangedAudioParameter& param (const char* id) const;
    const silt::params::Def& def (const char* id) const;
    bool isMono() const noexcept { return engineChannels.load() == 1; }

    // presets and A/B
    void loadFactoryPreset (int index);
    void stepPreset (int delta);
    juce::String getPresetName() const { return presetName; }
    bool savePresetFile (const juce::File&);
    bool loadPresetFile (const juce::File&);
    int getActiveSlot() const noexcept { return activeSlot; }
    void selectSlot (int slot);
    void copySlot (int from, int to);

    // per-instance setup (not parameters)
    int getQualityFactor() const noexcept { return quality.load(); }
    void setQualityFactor (int factor);
    void startMatch() { engine.startMatch(); }

    // editor layout, saved with the session
    int uiScaleIndex = 1;                 // 75 / 100 / 150 %
    uint32_t collapsedMask = 0b000110001; // compact default: INPUT, SQUASH, CRUSH folded to tabs
    int openDrawer = -1;
    bool renderOpen = false;

    juce::ChangeBroadcaster stateChanged;   // preset name, slot, quality, layout

private:
    using Values = std::vector<float>;      // one raw value per table entry

    void timerCallback() override;
    template <typename Float> void run (juce::AudioBuffer<Float>&, bool bypassed);
    Values captureValues() const;
    void applyValues (const Values&);
    void applySettings (const silt::Settings&);
    void rebuildEngine();

    std::vector<std::atomic<float>*> raw;
    std::vector<juce::RangedAudioParameter*> ranged;
    std::atomic<float>* bypassRaw = nullptr;
    juce::RangedAudioParameter* bypassParam = nullptr;

    std::atomic<int> quality { 4 }, engineChannels { 2 };
    double currentSampleRate = 0.0;
    std::vector<double> scratch[2];
    int64_t freeClock = 0;

    Values slots[2];
    juce::String slotNames[2];
    int activeSlot = 0;
    int presetIndex = 0;
    juce::String presetName;
    int lastMatchState = silt::Engine::matchIdle;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SiltProcessor)
};
