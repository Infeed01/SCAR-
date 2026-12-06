#pragma once
#include "PluginProcessor.h"

// Ponte tra il processore e l'interfaccia web (come BOUNCE e FORGE KICK): messaggi "init" e "tick" verso
// la pagina, messaggi "ui" dalla pagina. Non dipende dal WebView, quindi si prova anche nei test da console.
class UiBridge
{
public:
    explicit UiBridge (ScarProcessor& p) : proc (p)
    {
        for (auto* prm : proc.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm)) params.push_back (r);
        lastSent.assign (params.size(), -1.0f);
    }
    ~UiBridge()
    {
        for (auto& id : open) if (auto* r = proc.apvts.getParameter (id)) r->endChangeGesture();
    }

    juce::var makeInit()
    {
        auto* o = new juce::DynamicObject();
        juce::Array<juce::var> list;
        for (size_t i = 0; i < params.size(); ++i)
        {
            auto& r = *params[i];
            auto* p = new juce::DynamicObject();
            const auto& rg = r.getNormalisableRange();
            p->setProperty ("id", r.getParameterID());
            p->setProperty ("name", r.getName (64));
            p->setProperty ("min", rg.start);
            p->setProperty ("max", rg.end);
            p->setProperty ("def", r.getDefaultValue());
            p->setProperty ("n", r.getValue());
            p->setProperty ("v", r.convertFrom0to1 (r.getValue()));
            p->setProperty ("text", r.getCurrentValueAsText());
            if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (&r))
            {
                p->setProperty ("type", "choice");
                juce::Array<juce::var> ch;
                for (auto& s : c->choices) ch.add (s);
                p->setProperty ("choices", ch);
            }
            else if (dynamic_cast<juce::AudioParameterBool*> (&r) != nullptr) p->setProperty ("type", "bool");
            else p->setProperty ("type", "float");
            list.add (juce::var (p));
            lastSent[i] = r.getValue();
        }
        o->setProperty ("params", list);
        juce::Array<juce::var> pre;
        for (int i = 0; i < ScarProcessor::numPresets(); ++i) pre.add (ScarProcessor::presetName (i));
        o->setProperty ("presets", pre);
        o->setProperty ("program", proc.getPresetIndex());
        o->setProperty ("version", JucePlugin_VersionString);
        scopeRead = proc.getEngine().scopeWrite.load() - scar::Engine::kScopeBins;
        return juce::var (o);
    }

    juce::var makeTick()
    {
        const auto& e = proc.getEngine();
        auto* o = new juce::DynamicObject();
        auto* changed = new juce::DynamicObject();
        bool any = false;
        for (size_t i = 0; i < params.size(); ++i)
        {
            auto& r = *params[i];
            const float n = r.getValue();
            if (std::abs (n - lastSent[i]) > 1.0e-6f)
            {
                lastSent[i] = n;
                changed->setProperty (r.getParameterID(), juce::Array<juce::var> { n, r.convertFrom0to1 (n), r.getCurrentValueAsText() });
                any = true;
            }
        }
        if (any) o->setProperty ("p", juce::var (changed)); else delete changed;
        o->setProperty ("bpm", std::round (proc.getBpm() * 100.0) / 100.0);
        o->setProperty ("step", e.currentStep());
        o->setProperty ("scar", e.currentScar());
        o->setProperty ("wear", std::round (e.effectiveWear() * 1000.0f) / 1000.0);
        o->setProperty ("hits", (int) e.totalHits());
        o->setProperty ("program", proc.getPresetIndex());
        juce::Array<juce::var> fired;
        for (auto& f : e.fired) fired.add (f.load());
        o->setProperty ("fired", fired);
        // scope: solo le barre nuove (picco, cicatrice) dall'ultimo tick
        const int w = e.scopeWrite.load (std::memory_order_acquire);
        if (w - scopeRead > scar::Engine::kScopeBins || w < scopeRead) scopeRead = w - scar::Engine::kScopeBins;
        juce::Array<juce::var> pk, kind;
        for (; scopeRead < w; ++scopeRead)
        {
            const auto j = (size_t) (scopeRead & (scar::Engine::kScopeBins - 1));
            pk.add (std::round (e.scopePeak[j].load (std::memory_order_relaxed) * 1000.0f) / 1000.0);
            kind.add (e.scopeKind[j].load (std::memory_order_relaxed));
        }
        if (! pk.isEmpty()) { o->setProperty ("sp", pk); o->setProperty ("sk", kind); }
        return juce::var (o);
    }

    void handle (const juce::var& msg)
    {
        const auto t = msg.getProperty ("t", "").toString();
        const auto id = msg.getProperty ("id", "").toString();
        auto* r = id.isNotEmpty() ? proc.apvts.getParameter (id) : nullptr;
        if (t == "begin" && r != nullptr) { if (! open.contains (id)) { open.add (id); r->beginChangeGesture(); } }
        else if (t == "end" && r != nullptr) { if (open.contains (id)) { open.removeString (id); r->endChangeGesture(); } }
        else if (t == "set" && r != nullptr)
        {
            const auto nv = msg.getProperty ("n", juce::var());
            if (! (nv.isDouble() || nv.isInt() || nv.isInt64()) || ! std::isfinite ((double) nv)) return;   // messaggio malformato: ignorato
            const float n = juce::jlimit (0.0f, 1.0f, (float) (double) nv);
            if (! open.contains (id)) { r->beginChangeGesture(); r->setValueNotifyingHost (n); r->endChangeGesture(); }
            else r->setValueNotifyingHost (n);
        }
        else if (t == "setText" && r != nullptr)
        {
            const float n = r->getValueForText (msg.getProperty ("text", "").toString().retainCharacters ("0123456789.,-+kK"));
            r->beginChangeGesture(); r->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, n)); r->endChangeGesture();
        }
        else if (t == "preset")
        {
            const int i = (int) msg.getProperty ("i", 0);
            if (juce::isPositiveAndBelow (i, ScarProcessor::numPresets())) proc.applyPreset (i);
        }
        else if (t == "scarit")
        {
            const auto s = msg.getProperty ("seed", 0);
            const uint32_t seed = (s.isInt() || s.isInt64() || s.isDouble()) && std::isfinite ((double) s) ? (uint32_t) (int64_t) (double) s : 1u;
            proc.scarIt (seed == 0 ? 1u : seed);
        }
        else if (t == "clear") proc.clearSteps();
    }

private:
    ScarProcessor& proc;
    std::vector<juce::RangedAudioParameter*> params;
    std::vector<float> lastSent;
    juce::StringArray open;
    int scopeRead = 0;
};
