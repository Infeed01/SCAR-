// Test del plugin completo senza DAW: preset, Scar It, stato, ponte web, mono/stereo, trasporto.
#include "../Source/PluginProcessor.h"
#include "../Source/UiBridge.h"
#include <cstdio>

static int fails = 0;
static void check (bool ok, const char* what) { std::printf ("%s %s\n", ok ? "OK  " : "FAIL", what); if (! ok) ++fails; }
static float v (ScarProcessor& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }
static void setP (ScarProcessor& p, const char* id, float val) { auto* par = p.apvts.getParameter (id); par->setValueNotifyingHost (par->convertTo0to1 (val)); }

// host finto con il trasporto che va a 140 BPM
struct Head : juce::AudioPlayHead
{
    double ppq = 0; bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo i; i.setBpm (140.0); i.setIsPlaying (playing); i.setPpqPosition (ppq); i.setPpqPositionOfLastBarStart (std::floor (ppq / 4) * 4);
        return i;
    }
};

// 2 s di kick a 140 BPM; ritorna la differenza massima fra uscita e ingresso
static double renderDiff (ScarProcessor& p, int channels, bool playing = true)
{
    const double sr = 48000; const int B = 480, N = B * 200, beat = (int) (sr * 60 / 140);
    Head head; head.playing = playing; p.setPlayHead (&head);
    p.setPlayConfigDetails (channels, channels, sr, B);
    p.prepareToPlay (sr, B);
    juce::AudioBuffer<float> buf (channels, B); juce::MidiBuffer m;
    double ph = 0, worst = 0;
    for (int s = 0; s < N; s += B)
    {
        head.ppq = s * 140.0 / 60.0 / sr;
        std::vector<float> in ((size_t) B);
        for (int i = 0; i < B; ++i)
        {
            const int k = (s + i) % beat; const double t = k / sr;
            ph += 2 * juce::MathConstants<double>::pi * (48 + 260 * std::exp (-t * 45)) / sr;
            in[(size_t) i] = (float) (0.8 * std::sin (ph) * std::exp (-t * 8));
            for (int c = 0; c < channels; ++c) buf.setSample (c, i, in[(size_t) i]);
        }
        p.processBlock (buf, m);
        for (int i = 0; i < B; ++i)
        {
            if (! std::isfinite (buf.getSample (0, i))) return 1e9;
            worst = std::max (worst, (double) std::abs (buf.getSample (0, i) - in[(size_t) i]));
        }
    }
    p.setPlayHead (nullptr);
    return worst;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    {
        ScarProcessor p;
        check (p.getPresetIndex() == 0 && (int) v (p, "t4") == 1 && (int) v (p, "t16") == 3, "si apre sul preset INFEED Scar (Burn sul 4, Rewind sul 16)");
        check (renderDiff (p, 2) > 0.05, "INFEED Scar cambia il suono a tempo");
    }
    {
        ScarProcessor p; p.applyPreset (ScarProcessor::numPresets() - 1);
        check (ScarProcessor::presetName (p.getPresetIndex()) == "Init", "preset Init");
        check (renderDiff (p, 2) == 0.0, "Init (nessuna cicatrice): il suono passa identico");
    }
    {
        ScarProcessor p;
        for (int i = 0; i < ScarProcessor::numPresets(); ++i)
        {
            p.applyPreset (i);
            const double d = renderDiff (p, 2);
            check (d < 4.0, ("preset " + ScarProcessor::presetName (i) + ": suona senza esplodere").toRawUTF8());
        }
    }
    {
        ScarProcessor p; p.scarIt (12345);
        int n = 0; for (int i = 1; i <= 16; ++i) n += (int) v (p, ("t" + juce::String (i)).toRawUTF8()) != 0;
        check (n >= 4 && n <= 8, "Scar It scrive da 4 a 8 cicatrici");
        p.clearSteps();
        n = 0; for (int i = 1; i <= 16; ++i) n += (int) v (p, ("t" + juce::String (i)).toRawUTF8()) != 0;
        check (n == 0, "Clear spegne tutti gli step");
    }
    {
        ScarProcessor a; a.applyPreset (3); setP (a, "wear", 42); setP (a, "t2", 7); setP (a, "p2", 33);
        juce::MemoryBlock mb; a.getStateInformation (mb);
        ScarProcessor b; b.applyPreset (6); b.setStateInformation (mb.getData(), (int) mb.getSize());
        check (std::abs (v (b, "wear") - 42) < 0.2f && (int) v (b, "t2") == 7 && std::abs (v (b, "p2") - 33) < 0.6f && b.getPresetIndex() == 3,
               "salvataggio e ricarica del progetto");
    }
    {
        ScarProcessor p;
        check (renderDiff (p, 1) > 0.05, "funziona in mono");
        check (renderDiff (p, 2, false) > 0.05, "a trasporto fermo il sequencer gira lo stesso");
    }
    {
        ScarProcessor p; UiBridge br (p);
        const auto init = br.makeInit();
        check (init["params"].size() == (int) p.getParameters().size() && init["presets"].size() == ScarProcessor::numPresets(), "ponte web: init con parametri e preset");
        renderDiff (p, 2);
        const auto tick = br.makeTick();
        check (tick["fired"].size() == 16 && tick["sp"].size() > 0, "ponte web: tick con step, cicatrici e scope");
        auto* o = new juce::DynamicObject(); o->setProperty ("t", "set"); o->setProperty ("id", "wear"); o->setProperty ("n", 0.5);
        br.handle (juce::var (o));
        check (std::abs (v (p, "wear") - 50) < 0.1f, "ponte web: set di un parametro");
        auto* o2 = new juce::DynamicObject(); o2->setProperty ("t", "set"); o2->setProperty ("id", "wear"); o2->setProperty ("n", "boom");
        br.handle (juce::var (o2));
        check (std::abs (v (p, "wear") - 50) < 0.1f, "ponte web: messaggio malformato ignorato");
        auto* o3 = new juce::DynamicObject(); o3->setProperty ("t", "scarit"); o3->setProperty ("seed", 777);
        br.handle (juce::var (o3));
        auto* o4 = new juce::DynamicObject(); o4->setProperty ("t", "preset"); o4->setProperty ("i", 4);
        br.handle (juce::var (o4));
        check (p.getPresetIndex() == 4 && (int) v (p, "t3") == 7, "ponte web: Scar It e cambio preset");
    }
    std::printf (fails == 0 ? "TUTTO OK\n" : "%d TEST FALLITI\n", fails);
    return fails == 0 ? 0 : 1;
}
