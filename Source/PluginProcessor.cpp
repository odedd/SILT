#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace silt;

SiltProcessor::SiltProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", params::createLayout())
{
    for (const auto& d : params::defs())
    {
        raw.push_back (apvts.getRawParameterValue (d.id));
        ranged.push_back (apvts.getParameter (d.id));
    }
    bypassRaw = apvts.getRawParameterValue (params::kBypassId);
    bypassParam = apvts.getParameter (params::kBypassId);

    loadFactoryPreset (0);
    slots[0] = slots[1] = captureValues();
    slotNames[0] = slotNames[1] = presetName;
    startTimerHz (20);
}

SiltProcessor::~SiltProcessor() { stopTimer(); }

//==============================================================================
bool SiltProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    const bool mono = out == juce::AudioChannelSet::mono(), stereo = out == juce::AudioChannelSet::stereo();
    if (! mono && ! stereo) return false;
    return in == out || (in == juce::AudioChannelSet::mono() && stereo);
}

void SiltProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    engineChannels = juce::jlimit (1, 2, getTotalNumOutputChannels());
    for (auto& s : scratch) s.assign ((size_t) juce::jmax (16, samplesPerBlock), 0.0);
    rebuildEngine();
}

void SiltProcessor::rebuildEngine()
{
    if (currentSampleRate <= 0.0) return;
    engine.setSettings (readSettings());
    engine.prepare (currentSampleRate, engineChannels.load(), quality.load());
    setLatencySamples (engine.getLatencySamples());
}

void SiltProcessor::setQualityFactor (int factor)
{
    factor = factor >= 8 ? 8 : 4;
    if (factor == quality.load()) return;
    suspendProcessing (true);
    quality = factor;
    rebuildEngine();
    suspendProcessing (false);
    stateChanged.sendChangeMessage();
}

Settings SiltProcessor::readSettings() const noexcept
{
    Settings s;
    const auto& table = params::defs();
    for (size_t i = 0; i < table.size(); ++i)
        table[i].set (s, (double) raw[i]->load (std::memory_order_relaxed));
    return s;
}

template <typename Float>
void SiltProcessor::run (juce::AudioBuffer<Float>& buffer, bool bypassed)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples(), nc = engineChannels.load();
    const int numIn = getTotalNumInputChannels();
    if (n == 0 || buffer.getNumChannels() < nc) return;

    Settings s = readSettings();
    s.hostBypass = bypassed || bypassRaw->load() >= 0.5f;
    engine.setSettings (s);

    bool playing = false;
    int64_t pos = 0;
    if (auto* ph = getPlayHead())
        if (auto p = ph->getPosition())
            if (auto t = p->getTimeInSamples())
            {
                playing = p->getIsPlaying();
                pos = *t;
            }

    const int cap = (int) scratch[0].size();
    for (int offset = 0; offset < n;)
    {
        const int len = juce::jmin (cap, n - offset);
        double* io[2] = { scratch[0].data(), scratch[1].data() };
        for (int c = 0; c < nc; ++c)
        {
            const Float* src = buffer.getReadPointer (c < numIn ? c : 0, offset);   // mono in -> both sides
            for (int i = 0; i < len; ++i) io[c][i] = (double) src[i];
        }
        engine.process (io, len, playing, pos + offset);
        for (int c = 0; c < nc; ++c)
        {
            Float* dst = buffer.getWritePointer (c, offset);
            for (int i = 0; i < len; ++i) dst[i] = (Float) io[c][i];
        }
        offset += len;
    }
    for (int c = nc; c < buffer.getNumChannels(); ++c)
        buffer.clear (c, 0, n);
}

void SiltProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&)          { run (b, false); }
void SiltProcessor::processBlock (juce::AudioBuffer<double>& b, juce::MidiBuffer&)         { run (b, false); }
void SiltProcessor::processBlockBypassed (juce::AudioBuffer<float>& b, juce::MidiBuffer&)  { run (b, true); }
void SiltProcessor::processBlockBypassed (juce::AudioBuffer<double>& b, juce::MidiBuffer&) { run (b, true); }

//==============================================================================
juce::RangedAudioParameter& SiltProcessor::param (const char* id) const
{
    auto* p = apvts.getParameter (id);
    jassert (p != nullptr);
    return *p;
}

const params::Def& SiltProcessor::def (const char* id) const
{
    for (const auto& d : params::defs())
        if (std::strcmp (d.id, id) == 0)
            return d;
    jassertfalse;
    return params::defs().front();
}

SiltProcessor::Values SiltProcessor::captureValues() const
{
    Values v (raw.size());
    for (size_t i = 0; i < raw.size(); ++i) v[i] = raw[i]->load();
    return v;
}

void SiltProcessor::applyValues (const Values& v)
{
    const auto& table = params::defs();
    for (size_t i = 0; i < table.size() && i < v.size(); ++i)
        if (table[i].inPreset)
            ranged[i]->setValueNotifyingHost (ranged[i]->convertTo0to1 (v[i]));
}

void SiltProcessor::applySettings (const Settings& s)
{
    const auto& table = params::defs();
    Values v (table.size());
    for (size_t i = 0; i < table.size(); ++i) v[i] = (float) table[i].get (s);
    applyValues (v);
}

const juce::String SiltProcessor::getProgramName (int i)
{
    const auto& p = factoryPresets();
    return juce::isPositiveAndBelow (i, (int) p.size()) ? juce::String (p[(size_t) i].name) : juce::String();
}

void SiltProcessor::loadFactoryPreset (int index)
{
    const auto& p = factoryPresets();
    if (! juce::isPositiveAndBelow (index, (int) p.size())) return;
    presetIndex = index;
    presetName = p[(size_t) index].name;
    applySettings (p[(size_t) index].settings);
    stateChanged.sendChangeMessage();
}

void SiltProcessor::stepPreset (int delta)
{
    const int n = (int) factoryPresets().size();
    loadFactoryPreset (((presetIndex < 0 ? (delta > 0 ? -1 : 0) : presetIndex) + delta + n) % n);
}

bool SiltProcessor::savePresetFile (const juce::File& file)
{
    juce::XmlElement xml ("SILTPreset");
    xml.setAttribute ("name", file.getFileNameWithoutExtension());
    xml.setAttribute ("revision", kModelRevision);
    const auto& table = params::defs();
    for (size_t i = 0; i < table.size(); ++i)
        if (table[i].inPreset)
            xml.setAttribute (table[i].id, (double) raw[i]->load());
    if (! xml.writeTo (file)) return false;
    presetName = file.getFileNameWithoutExtension();
    presetIndex = -1;
    stateChanged.sendChangeMessage();
    return true;
}

bool SiltProcessor::loadPresetFile (const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName ("SILTPreset")) return false;
    const auto& table = params::defs();
    Values v = captureValues();
    for (size_t i = 0; i < table.size(); ++i)
        if (table[i].inPreset && xml->hasAttribute (table[i].id))
            v[i] = (float) xml->getDoubleAttribute (table[i].id);
    applyValues (v);
    presetName = xml->getStringAttribute ("name", file.getFileNameWithoutExtension());
    presetIndex = -1;
    stateChanged.sendChangeMessage();
    return true;
}

void SiltProcessor::selectSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == activeSlot) return;
    slots[activeSlot] = captureValues();
    slotNames[activeSlot] = presetName;
    activeSlot = slot;
    applyValues (slots[slot]);
    presetName = slotNames[slot];
    stateChanged.sendChangeMessage();
}

void SiltProcessor::copySlot (int from, int to)
{
    slots[activeSlot] = captureValues();
    slotNames[activeSlot] = presetName;
    slots[to] = slots[from];
    slotNames[to] = slotNames[from];
    if (to == activeSlot)
    {
        applyValues (slots[to]);
        presetName = slotNames[to];
    }
    stateChanged.sendChangeMessage();
}

//==============================================================================
// Match: the engine measures once; when it lands, the gain becomes the parameter.
void SiltProcessor::timerCallback()
{
    const int state = engine.matchState.load();
    if (state == Engine::matchDone && lastMatchState != Engine::matchDone)
    {
        auto& p = param ("match");
        p.beginChangeGesture();
        p.setValueNotifyingHost (p.convertTo0to1 (juce::jlimit (-24.0f, 24.0f, engine.matchResultDb.load())));
        p.endChangeGesture();
    }
    lastMatchState = state;
}

//==============================================================================
void SiltProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    slots[activeSlot] = captureValues();
    slotNames[activeSlot] = presetName;

    juce::XmlElement root ("SILT");
    root.setAttribute ("revision", kModelRevision);
    root.setAttribute ("quality", quality.load());
    root.setAttribute ("uiScale", uiScaleIndex);
    root.setAttribute ("collapsed", (int) collapsedMask);
    root.setAttribute ("drawer", openDrawer);
    root.setAttribute ("render", renderOpen);
    root.setAttribute ("slot", activeSlot);
    root.setAttribute ("preset", presetName);
    root.setAttribute ("presetIndex", presetIndex);
    if (auto state = apvts.copyState().createXml())
        root.addChildElement (state.release());

    const auto& table = params::defs();
    for (int s = 0; s < 2; ++s)
    {
        auto* e = root.createNewChildElement (s == 0 ? "SlotA" : "SlotB");
        e->setAttribute ("name", slotNames[s]);
        for (size_t i = 0; i < table.size() && i < slots[s].size(); ++i)
            if (table[i].inPreset)
                e->setAttribute (table[i].id, (double) slots[s][i]);
    }
    copyXmlToBinary (root, dest);
}

void SiltProcessor::setStateInformation (const void* data, int size)
{
    const auto root = getXmlFromBinary (data, size);
    if (root == nullptr || ! root->hasTagName ("SILT")) return;

    if (auto* state = root->getChildByName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*state));

    uiScaleIndex = juce::jlimit (0, 2, root->getIntAttribute ("uiScale", 1));
    collapsedMask = (uint32_t) root->getIntAttribute ("collapsed", (int) collapsedMask);
    openDrawer = juce::jlimit (-1, kNumCards - 1, root->getIntAttribute ("drawer", -1));
    renderOpen = root->getBoolAttribute ("render", false);
    activeSlot = juce::jlimit (0, 1, root->getIntAttribute ("slot", 0));
    presetName = root->getStringAttribute ("preset", presetName);
    presetIndex = root->getIntAttribute ("presetIndex", -1);

    const auto& table = params::defs();
    for (int s = 0; s < 2; ++s)
    {
        slots[s] = captureValues();
        slotNames[s] = presetName;
        if (auto* e = root->getChildByName (s == 0 ? "SlotA" : "SlotB"))
        {
            slotNames[s] = e->getStringAttribute ("name", presetName);
            for (size_t i = 0; i < table.size(); ++i)
                if (e->hasAttribute (table[i].id))
                    slots[s][i] = (float) e->getDoubleAttribute (table[i].id);
        }
    }
    setQualityFactor (root->getIntAttribute ("quality", 4));
    stateChanged.sendChangeMessage();
}

juce::AudioProcessorEditor* SiltProcessor::createEditor() { return new SiltEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SiltProcessor(); }
