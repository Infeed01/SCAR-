#include "PluginProcessor.h"
#if ! SCAR_NO_WEBVIEW
 #include "WebEditor.h"
#endif

using namespace juce;

const StringArray& ScarProcessor::scarNames()
{
    static const StringArray n { "-", "Burn", "Splice Cut", "Rewind Grab", "Voltage Sag", "Ghost Echo", "Crowd Clip", "Metal Fatigue" };
    return n;
}

float ScarProcessor::rateBeats (int i)
{
    static const float b[] = { 0.125f, 0.25f, 0.5f, 1.0f };
    return b[jlimit (0, 3, i)];
}

AudioProcessorValueTreeState::ParameterLayout ScarProcessor::createLayout()
{
    using F = AudioParameterFloat;
    using A = AudioParameterFloatAttributes;
    using C = AudioParameterChoice;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;
    auto pct = A().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return String ((int) std::round (v)) + " %"; });
    auto ms = A().withLabel ("ms").withStringFromValueFunction ([] (float v, int) { return String ((int) std::round (v)) + " ms"; });
    auto db = A().withLabel ("dB").withStringFromValueFunction ([] (float v, int) { return (v > 0.05f ? "+" : "") + String (v, 1) + " dB"; });
    auto pr = [] (float lo, float hi) { return NormalisableRange<float> (lo, hi, 0.1f); };

    // sequencer
    p.push_back (std::make_unique<C> (ParameterID { "rate", 1 }, "Rate", StringArray { "1/32", "1/16", "1/8", "1/4" }, 1));
    for (int i = 1; i <= 16; ++i)
        p.push_back (std::make_unique<C> (ParameterID { "t" + String (i), 1 }, "Step " + String (i) + " Scar", scarNames(), 0));
    for (int i = 1; i <= 16; ++i)
        p.push_back (std::make_unique<F> (ParameterID { "p" + String (i), 1 }, "Step " + String (i) + " Chance", NormalisableRange<float> (0.0f, 100.0f, 1.0f), 100.0f, pct));
    // cicatrici: intensità
    p.push_back (std::make_unique<F> (ParameterID { "burn", 1 },   "Burn",          pr (0, 100), 55.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "splice", 1 }, "Splice Cut",    pr (0, 100), 55.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "rewind", 1 }, "Rewind Grab",   pr (0, 100), 55.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "sag", 1 },    "Voltage Sag",   pr (0, 100), 55.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "ghost", 1 },  "Ghost Echo",    pr (0, 100), 50.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "crowd", 1 },  "Crowd Clip",    pr (0, 100), 50.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "metal", 1 },  "Metal Fatigue", pr (0, 100), 50.0f, pct));
    p.push_back (std::make_unique<C> (ParameterID { "key", 1 }, "Key", StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 5));
    // usura
    p.push_back (std::make_unique<F> (ParameterID { "wear", 1 }, "Wear", pr (0, 100), 0.0f, pct));
    p.push_back (std::make_unique<C> (ParameterID { "wearBuild", 1 }, "Wear Build", StringArray { "Manual", "4 Bars", "8 Bars", "16 Bars", "32 Bars" }, 0));
    p.push_back (std::make_unique<F> (ParameterID { "variation", 1 }, "Variation", pr (0, 100), 30.0f, pct));
    // kick guard
    p.push_back (std::make_unique<C> (ParameterID { "guard", 1 }, "Kick Guard", StringArray { "Off", "Protect Hits", "Only Hits" }, 0));
    {
        NormalisableRange<float> r (10.0f, 250.0f, 1.0f); r.setSkewForCentre (60.0f);
        p.push_back (std::make_unique<F> (ParameterID { "guardTime", 1 }, "Guard Time", r, 60.0f, ms));
    }
    p.push_back (std::make_unique<F> (ParameterID { "sensitivity", 1 }, "Sensitivity", pr (0, 100), 50.0f, pct));
    p.push_back (std::make_unique<C> (ParameterID { "subLock", 1 }, "Sub Lock", StringArray { "Off", "60 Hz", "90 Hz", "120 Hz" }, 0));
    // uscita
    p.push_back (std::make_unique<F> (ParameterID { "mix", 1 }, "Mix", pr (0, 100), 100.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "output", 1 }, "Output", pr (-24, 12), 0.0f, db));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "freeze", 1 }, "Freeze", false));
    return { p.begin(), p.end() };
}

ScarProcessor::ScarProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SCAR", createLayout())
{
    for (int i = 0; i < 16; ++i)
    {
        typeParams[(size_t) i] = apvts.getRawParameterValue ("t" + String (i + 1));
        probParams[(size_t) i] = apvts.getRawParameterValue ("p" + String (i + 1));
    }
    for (auto* prm : getParameters())
        if (auto* r = dynamic_cast<RangedAudioParameter*> (prm)) cacheNames.push_back (r->paramID.toStdString());
    for (auto& n : cacheNames) cache.emplace_back (n.c_str(), apvts.getRawParameterValue (n));
    applyPreset (0);   // si parte dal preset INFEED Scar (i default dei parametri lo rispecchiano)
}

bool ScarProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    if (out != AudioChannelSet::mono() && out != AudioChannelSet::stereo()) return false;
    return l.getMainInputChannelSet() == out;
}

void ScarProcessor::prepareToPlay (double sampleRate, int)
{
    engine.prepare (sampleRate, jmax (1, getTotalNumOutputChannels()));
    setLatencySamples (0);   // tutto causale: nessuna latenza
}

void ScarProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;
    for (int c = getTotalNumInputChannels(); c < getTotalNumOutputChannels(); ++c) buffer.clear (c, 0, buffer.getNumSamples());

    bool ppqValid = false;
    double ppqNow = 0.0;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm()) lastBpm = *bpm;
            if (auto ppq = pos->getPpqPosition(); ppq && pos->getIsPlaying()) { ppqValid = true; ppqNow = *ppq; }
        }
    bpmForUi.store (lastBpm);

    static constexpr const char* amountIds[] = { nullptr, "burn", "splice", "rewind", "sag", "ghost", "crowd", "metal" };
    static constexpr float subHz[] = { 0.0f, 60.0f, 90.0f, 120.0f };
    static constexpr int buildBars[] = { 0, 4, 8, 16, 32 };

    scar::Params p;
    p.bpm        = (float) lastBpm;
    p.ppqValid   = ppqValid;
    p.ppqAtBlock = ppqNow;
    p.rateBeats  = rateBeats ((int) param ("rate"));
    for (int i = 0; i < 16; ++i)
    {
        p.type[(size_t) i] = jlimit (0, (int) scar::kNumTypes - 1, (int) std::lround (typeParams[(size_t) i]->load()));
        p.prob[(size_t) i] = probParams[(size_t) i]->load() * 0.01f;
    }
    for (int t = 1; t < scar::kNumTypes; ++t) p.amount[(size_t) t] = param (amountIds[t]) * 0.01f;
    p.keyHz       = (float) (130.8128 * std::pow (2.0, (int) param ("key") / 12.0));   // ottava 3 (F = 174.6 Hz), come BOUNCE
    p.wear        = param ("wear") * 0.01f;
    p.wearBars    = buildBars[jlimit (0, 4, (int) param ("wearBuild"))];
    p.variation   = param ("variation") * 0.01f;
    p.guardMode   = jlimit (0, 2, (int) param ("guard"));
    p.guardMs     = param ("guardTime");
    p.sensitivity = param ("sensitivity") * 0.01f;
    p.subLockHz   = subHz[jlimit (0, 3, (int) param ("subLock"))];
    p.mix         = param ("mix") * 0.01f;
    p.outDb       = param ("output");
    p.freeze      = param ("freeze") > 0.5f;
    engine.setParams (p);
    engine.process (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), buffer.getNumSamples());
}

// ---------------------------------------------------------------- stato
static constexpr int kStateVersion = 1;

void ScarProcessor::getStateInformation (MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", kStateVersion, nullptr);
    state.setProperty ("preset", presetIndex.load(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void ScarProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto tree = ValueTree::fromXml (*xml);
    // i parametri che un progetto vecchio non ha tornano al default: ogni progetto si riapre uguale
    for (auto* prm : getParameters())
        if (auto* r = dynamic_cast<RangedAudioParameter*> (prm))
        {
            bool found = false;
            for (const auto& child : tree)
                if (child.hasType ("PARAM") && child.getProperty ("id").toString() == r->paramID) { found = true; break; }
            if (! found)
            {
                ValueTree pv ("PARAM");
                pv.setProperty ("id", r->paramID, nullptr);
                pv.setProperty ("value", r->convertFrom0to1 (r->getDefaultValue()), nullptr);
                tree.appendChild (pv, nullptr);
            }
        }
    presetIndex.store (jlimit (0, numPresets() - 1, (int) tree.getProperty ("preset", 0)));
    apvts.replaceState (tree);
}

AudioProcessorEditor* ScarProcessor::createEditor()
{
   #if SCAR_NO_WEBVIEW
    return new GenericAudioProcessorEditor (*this);   // test e piattaforme senza WebView
   #else
    return new WebEditor (*this);
   #endif
}

// ---------------------------------------------------------------- preset di fabbrica
// Pattern scritto come 16 lettere: . = niente, B Burn, S Splice Cut, R Rewind Grab, V Voltage Sag,
// G Ghost Echo, C Crowd Clip, M Metal Fatigue. Le probabilità diverse da 100% vanno in "chance".
namespace
{
    using Values = std::vector<std::pair<String, float>>;
    Values pattern (const char* steps, std::initializer_list<std::pair<int, float>> chance = {})
    {
        Values v;
        for (int i = 0; i < 16; ++i)
        {
            const char ch = steps[i];
            const int t = ch == 'B' ? 1 : ch == 'S' ? 2 : ch == 'R' ? 3 : ch == 'V' ? 4 : ch == 'G' ? 5 : ch == 'C' ? 6 : ch == 'M' ? 7 : 0;
            v.push_back ({ "t" + String (i + 1), (float) t });
            float pr = 100.0f;
            for (const auto& [step, c] : chance) if (step == i + 1) pr = c;
            v.push_back ({ "p" + String (i + 1), pr });
        }
        return v;
    }
    Values with (Values a, std::initializer_list<std::pair<const char*, float>> b)
    {
        // valori di base di ogni preset, poi quelli specifici
        Values base { { "rate", 1 }, { "burn", 55 }, { "splice", 55 }, { "rewind", 55 }, { "sag", 55 }, { "ghost", 50 }, { "crowd", 50 }, { "metal", 50 },
                      { "key", 5 }, { "wear", 0 }, { "wearBuild", 0 }, { "variation", 30 }, { "guard", 0 }, { "guardTime", 60 }, { "sensitivity", 50 },
                      { "subLock", 0 }, { "mix", 100 }, { "output", 0 }, { "freeze", 0 } };
        for (const auto& [id, v] : b)
            for (auto& [bid, bv] : base) if (bid == id) bv = v;
        a.insert (a.end(), base.begin(), base.end());
        return a;
    }
}

const std::vector<ScarProcessor::Preset>& ScarProcessor::factoryPresets()
{
    static const std::vector<Preset> presets {
        { "INFEED Scar",    with (pattern ("...B...G..SC..MR", { { 8, 70 }, { 12, 50 }, { 15, 60 } }), {}) },
        { "Clean Punch",    with (pattern ("..B.S.G...B.V.R.", { { 7, 60 }, { 13, 50 } }), { { "guard", 1 }, { "subLock", 2 }, { "burn", 45 }, { "sag", 40 } }) },
        { "Tape Graveyard", with (pattern ("..S...R..V..S.RR", { { 3, 70 }, { 13, 60 }, { 16, 50 } }), { { "wear", 70 }, { "wearBuild", 3 }, { "rewind", 70 }, { "splice", 65 } }) },
        { "Rave Damage",    with (pattern ("..C...B...C.B.CC", { { 11, 70 }, { 13, 50 }, { 15, 60 } }), { { "guard", 1 }, { "subLock", 2 }, { "crowd", 75 }, { "burn", 70 } }) },
        { "Iron Room",      with (pattern ("..M...G...M...GM", { { 7, 60 }, { 15, 70 } }), { { "guard", 1 }, { "metal", 70 }, { "ghost", 60 } }) },
        { "Hard Break",     with (pattern ("...........S.RVR", { { 12, 70 } }), { { "wear", 80 }, { "wearBuild", 2 }, { "rewind", 80 }, { "sag", 70 } }) },
        { "Init",           with (pattern ("................"), {}) } };
    return presets;
}

void ScarProcessor::setParam (const String& id, float value)
{
    if (auto* par = apvts.getParameter (id))
    {
        par->beginChangeGesture();
        par->setValueNotifyingHost (par->convertTo0to1 (value));
        par->endChangeGesture();
    }
}

void ScarProcessor::applyPreset (int index)
{
    const auto& all = factoryPresets();
    if (index < 0 || index >= (int) all.size()) return;
    presetIndex.store (index);
    for (const auto& [id, value] : all[(size_t) index].values) setParam (id, value);
}

void ScarProcessor::scarIt (uint32_t seed)
{
    const auto pt = scar::scarIt (seed);
    for (int i = 0; i < 16; ++i)
    {
        setParam ("t" + String (i + 1), (float) pt.type[(size_t) i]);
        setParam ("p" + String (i + 1), std::round (pt.prob[(size_t) i] * 100.0f));
    }
}

void ScarProcessor::clearSteps()
{
    for (int i = 0; i < 16; ++i) setParam ("t" + String (i + 1), 0.0f);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ScarProcessor(); }
