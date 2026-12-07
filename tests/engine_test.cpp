// Test offline del motore SCAR: loop di kick sintetici, controlli automatici e WAV di prova per ogni cicatrice.
// clang++ -std=c++17 -O2 -o /tmp/et tests/engine_test.cpp && /tmp/et /tmp/scar
#include "../Source/ScarEngine.h"
#include <chrono>
#include <cstdio>
#include <random>
#include <string>

static const double SR = 48000.0, BPM = 140.0;
static int fails = 0;
static void check (bool ok, const std::string& what) { std::printf ("%s %s\n", ok ? "OK  " : "FAIL", what.c_str()); if (! ok) ++fails; }

static void writeWav (const std::string& path, const std::vector<float>& L, const std::vector<float>& R)
{
    FILE* f = std::fopen (path.c_str(), "wb");
    if (! f) return;
    const uint32_t n = (uint32_t) L.size(), data = n * 2 * 4;
    auto u32 = [&] (uint32_t v) { std::fwrite (&v, 4, 1, f); };
    auto u16 = [&] (uint16_t v) { std::fwrite (&v, 2, 1, f); };
    std::fwrite ("RIFF", 1, 4, f); u32 (36 + data); std::fwrite ("WAVEfmt ", 1, 8, f);
    u32 (16); u16 (3); u16 (2); u32 ((uint32_t) SR); u32 ((uint32_t) SR * 8); u16 (8); u16 (32);
    std::fwrite ("data", 1, 4, f); u32 (data);
    for (uint32_t i = 0; i < n; ++i) { std::fwrite (&L[i], 4, 1, f); std::fwrite (&R[i], 4, 1, f); }
    std::fclose (f);
}

// loop hardtechno sintetico: kick a ogni quarto (punch + corpo + coda distorta) e un hat in levare
struct Loop { std::vector<float> L, R; std::vector<int64_t> onsets; };
static Loop makeLoop (int bars)
{
    Loop lp;
    const int beat = (int) std::llround (SR * 60.0 / BPM);
    const size_t N = (size_t) (beat * 4 * bars);
    lp.L.assign (N, 0.0f); lp.R.assign (N, 0.0f);
    std::mt19937 rng (7); std::normal_distribution<double> nd (0, 1);
    for (int b = 0; b < bars * 4; ++b)
    {
        const int64_t at = (int64_t) b * beat;
        lp.onsets.push_back (at);
        double ph = 0;
        for (int i = 0; i < beat && at + i < (int64_t) N; ++i)
        {
            const double t = i / SR;
            const double f = 46.0 + 300.0 * std::exp (-t * 40.0) + 1200.0 * std::exp (-t * 500.0);
            ph += 2 * scar::kPi * f / SR;
            double env = std::exp (-t / 0.16); if (t < 0.0005) env *= t / 0.0005;
            const double y = std::tanh (std::sin (ph) * env * 4.0) / std::tanh (4.0) * 0.8;
            lp.L[(size_t) (at + i)] += (float) y; lp.R[(size_t) (at + i)] += (float) y;
        }
        // hat in levare
        const int64_t h = at + beat / 2;
        double hp = 0, prev = 0;
        for (int i = 0; i < (int) (SR * 0.05) && h + i < (int64_t) N; ++i)
        {
            const double nz = nd (rng); hp = nz - prev; prev = nz;
            const float v = (float) (hp * 0.06 * std::exp (-i / (SR * 0.012)));
            lp.L[(size_t) (h + i)] += v; lp.R[(size_t) (h + i)] += v * 0.8f;
        }
    }
    return lp;
}

// passa il loop nel motore a blocchi, con la posizione dell'host come in Ableton
static void render (scar::Engine& e, scar::Params p, const Loop& in, std::vector<float>& L, std::vector<float>& R, int block = 512, bool transport = true)
{
    L = in.L; R = in.R;
    e.prepare (SR, 2);
    const double bps = BPM / 60.0 / SR;
    for (size_t s = 0; s < L.size(); s += (size_t) block)
    {
        const int n = (int) std::min<size_t> ((size_t) block, L.size() - s);
        p.bpm = (float) BPM; p.ppqValid = transport; p.ppqAtBlock = s * bps;
        e.setParams (p);
        float* io[2] = { L.data() + s, R.data() + s };
        e.process (io, 2, n);
    }
}

static scar::Params base()
{
    scar::Params p;
    p.prob.fill (1.0f);
    for (int t = 1; t < scar::kNumTypes; ++t) p.amount[(size_t) t] = 0.6f;
    p.variation = 0.0f;
    return p;
}

static double maxDiff (const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to)
{
    double m = 0;
    for (size_t i = from; i < std::min (to, a.size()); ++i) m = std::max (m, (double) std::abs (a[i] - b[i]));
    return m;
}

static const char* names[] = { "none", "burn", "splice", "rewind", "sag", "ghost", "crowd", "metal" };

int main (int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : "/tmp/scar";
    std::system (("mkdir -p " + dir).c_str());
    const Loop loop = makeLoop (8);
    const double stepS = SR * 60.0 / BPM / 4.0;
    scar::Engine e;
    std::vector<float> L, R;

    // 1) tutto spento = segnale identico
    {
        render (e, base(), loop, L, R);
        check (maxDiff (L, loop.L, 0, L.size()) == 0.0 && maxDiff (R, loop.R, 0, R.size()) == 0.0, "senza cicatrici l'uscita è identica all'ingresso (bit per bit)");
        auto p = base(); p.subLockHz = 90;
        render (e, p, loop, L, R);
        check (maxDiff (L, loop.L, 0, L.size()) < 1.0e-6, "Sub Lock da solo non cambia niente (ricostruzione perfetta)");
    }

    // 2) ogni cicatrice da sola sul 4° sedicesimo: cambia lo step giusto, il resto resta intatto
    for (int ty = 1; ty < scar::kNumTypes; ++ty)
    {
        auto p = base(); p.type[3] = ty; p.type[7] = ty; p.type[11] = ty; p.type[15] = ty;
        render (e, p, loop, L, R);
        writeWav (dir + "/scar_" + std::to_string (ty) + "_" + names[ty] + ".wav", L, R);
        bool finite = true; double pk = 0;
        for (size_t i = 0; i < L.size(); ++i) { finite &= std::isfinite (L[i]) && std::isfinite (R[i]); pk = std::max (pk, (double) std::abs (L[i])); }
        // Ghost e Metal lasciano una coda: si guarda anche il quarto dopo lo step
        const double inStep = maxDiff (L, loop.L, (size_t) (3 * stepS), (size_t) ((scar::isAdditive (ty) ? 8 : 4) * stepS));
        // prima del 4° step (sedicesimi 1-3) nessun cambiamento
        const double before = maxDiff (L, loop.L, 0, (size_t) (3 * stepS));
        bool outsideClean = true;
        if (! scar::isAdditive (ty))
            for (int b = 0; b < 32; ++b)   // fra uno step con cicatrice e il successivo (dopo la porta) il segnale è intatto
            {
                const size_t s0 = (size_t) ((4 * b + 0) * stepS + 2), s1 = (size_t) ((4 * b + 3) * stepS - 2);
                outsideClean &= maxDiff (L, loop.L, s0 + 0, s1) < 1.0e-6;
            }
        std::printf ("     %-7s picco %.2f, differenza nello step %.3f\n", names[ty], pk, inStep);
        check (finite && pk < 1.6, std::string (names[ty]) + ": niente NaN e livello sotto controllo");
        check (inStep > 0.02 && before == 0.0, std::string (names[ty]) + ": suona solo sul suo step");
        check (outsideClean, std::string (names[ty]) + ": fuori dagli step il segnale è intatto");
    }

    // 3) Kick Guard: Protect Hits lascia pulito il punch
    {
        auto p = base(); for (int i = 0; i < 16; ++i) p.type[(size_t) i] = scar::Crowd;
        p.guardMode = 1; p.guardMs = 60;
        render (e, p, loop, L, R);
        double worst = 0;
        for (size_t b = 4; b < loop.onsets.size(); ++b)
        {
            const size_t on = (size_t) loop.onsets[b];
            worst = std::max (worst, maxDiff (L, loop.L, on + (size_t) (SR * 0.003), on + (size_t) (SR * 0.050)));
        }
        std::printf ("     Protect Hits: differenza massima sul punch %.4f\n", worst);
        check (worst < 0.02, "Kick Guard Protect Hits: il punch resta pulito");
        p.guardMode = 2;
        render (e, p, loop, L, R);
        double between = 0;
        for (size_t b = 4; b + 1 < loop.onsets.size(); ++b)
            between = std::max (between, maxDiff (L, loop.L, (size_t) loop.onsets[b] + (size_t) (SR * 0.090), (size_t) loop.onsets[b + 1] - 10));
        check (between < 0.01, "Kick Guard Only Hits: fra un colpo e l'altro niente cicatrici");
    }

    // 4) Freeze: la cicatrice del momento si ripete su ogni step
    {
        auto p = base(); p.type[2] = scar::Splice; p.freeze = true;
        render (e, p, loop, L, R);
        int changed = 0;
        for (int s = 3; s < 60; ++s) if (maxDiff (L, loop.L, (size_t) (s * stepS + 100), (size_t) ((s + 1) * stepS - 300)) > 0.01) ++changed;
        check (changed >= 55, "Freeze ripete la cicatrice su ogni step (" + std::to_string (changed) + "/57)");
    }

    // 5) Usura che cresce in 4 battute: la prima battuta quasi pulita, l'ultima rovinata
    {
        auto p = base(); p.wear = 1.0f; p.wearBars = 4;
        render (e, p, loop, L, R);
        const double bar = 16.0 * stepS;
        const double d0 = maxDiff (L, loop.L, (size_t) (0.05 * bar), (size_t) (0.25 * bar)), d3 = maxDiff (L, loop.L, (size_t) (3.5 * bar), (size_t) (3.95 * bar));
        std::printf ("     Usura: differenza inizio %.3f, fine %.3f\n", d0, d3);
        check (d0 < 0.06 && d3 > 0.15, "Wear Build: parte pulito e si rovina battuta dopo battuta");
        writeWav (dir + "/wear_build.wav", L, R);
    }

    // 6) Scar It: pattern musicali
    {
        int downbeats = 0, totalOk = 0;
        for (uint32_t s = 1; s <= 500; ++s)
        {
            const auto pt = scar::scarIt (s * 2654435761u);
            int n = 0; for (int t : pt.type) n += t != 0;
            totalOk += (n >= 4 && n <= 8);
            downbeats += pt.type[0] != 0;
        }
        check (totalOk == 500, "Scar It: sempre da 4 a 8 cicatrici");
        check (downbeats < 25, "Scar It: il primo colpo della battuta resta quasi sempre pulito (" + std::to_string (downbeats) + "/500)");
        auto p = base(); const auto pt = scar::scarIt (42);
        p.type = pt.type; p.prob = pt.prob; p.variation = 0.3f;
        render (e, p, loop, L, R);
        writeWav (dir + "/scar_it.wav", L, R);
    }

    // 7) trasporto fermo: l'orologio interno manda avanti il sequencer
    {
        auto p = base(); p.type[3] = scar::Burn;
        render (e, p, loop, L, R, 256, false);
        check (maxDiff (L, loop.L, 0, L.size()) > 0.02, "a trasporto fermo il sequencer gira lo stesso");
    }

    // 8) blocchi di dimensione strana e mono
    {
        auto p = base(); p.type[5] = scar::Rewind; p.type[9] = scar::Ghost;
        std::vector<float> L2, R2;
        render (e, p, loop, L, R, 512);
        render (e, p, loop, L2, R2, 37);
        check (maxDiff (L, L2, 0, L.size()) < 1.0e-6, "il risultato non dipende dalla dimensione del blocco");
        std::vector<float> M = loop.L;
        e.prepare (SR, 1); p.ppqValid = true;
        for (size_t s = 0; s < M.size(); s += 512) { p.ppqAtBlock = s * BPM / 60.0 / SR; e.setParams (p); float* io[1] = { M.data() + s }; e.process (io, 1, (int) std::min<size_t> (512, M.size() - s)); }
        check (maxDiff (M, L, 0, M.size()) < 1.0e-6, "mono uguale al canale sinistro dello stereo");
    }

    // 9) fuzz: parametri e ingressi estremi
    {
        std::mt19937 rng (99); std::uniform_real_distribution<float> U (0, 1);
        bool ok = true; double pk = 0;
        for (int round = 0; round < 40; ++round)
        {
            scar::Params p;
            for (int i = 0; i < 16; ++i) { p.type[(size_t) i] = (int) (U (rng) * 8) % 8; p.prob[(size_t) i] = U (rng); }
            for (auto& a : p.amount) a = U (rng);
            p.wear = U (rng); p.wearBars = (int) (U (rng) * 3) * 8; p.guardMode = (int) (U (rng) * 3) % 3; p.subLockHz = U (rng) < 0.5 ? 0 : 60 + U (rng) * 60;
            p.variation = U (rng); p.freeze = U (rng) < 0.2; p.rateBeats = std::array<float, 4> { 0.125f, 0.25f, 0.5f, 1.0f }[(size_t) (round % 4)];
            p.mix = U (rng); p.outDb = -12 + U (rng) * 24; p.keyHz = 40 + U (rng) * 900;
            std::vector<float> A ((size_t) (SR * 2)), B ((size_t) (SR * 2));
            for (size_t i = 0; i < A.size(); ++i) { A[i] = (U (rng) - 0.5f) * (round % 5 == 0 ? 8.0f : 1.0f); B[i] = A[i]; }
            if (round % 7 == 0) { A[1000] = NAN; A[2000] = INFINITY; }
            e.prepare (SR, 2);
            const float bpms[] = { 30, 90, 140, 175, 400 };
            for (size_t s = 0; s < A.size(); s += 300)
            {
                p.bpm = bpms[round % 5]; p.ppqValid = round % 3 != 0; p.ppqAtBlock = (round % 6 == 1 && s > 40000) ? 8.0 : s * p.bpm / 60.0 / SR;   // anche salti di loop
                e.setParams (p);
                float* io[2] = { A.data() + s, B.data() + s };
                e.process (io, 2, (int) std::min<size_t> (300, A.size() - s));
            }
            for (size_t i = 0; i < A.size(); ++i) { ok &= std::isfinite (A[i]) && std::isfinite (B[i]); pk = std::max (pk, (double) std::abs (A[i])); }
        }
        std::printf ("     fuzz: picco massimo %.2f\n", pk);
        check (ok && pk < 40.0, "fuzz: niente NaN/Inf con parametri e ingressi estremi");
    }

    // 10) CPU
    {
        auto p = base(); const auto pt = scar::scarIt (7); p.type = pt.type; p.wear = 0.7f; p.subLockHz = 90; p.guardMode = 1;
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 4; ++k) render (e, p, loop, L, R);
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        const double audio = 4.0 * loop.L.size() / SR;
        std::printf ("     CPU: %.1f s di audio in %.3f s (%.0fx tempo reale)\n", audio, secs, audio / secs);
        check (audio / secs > 20.0, "CPU leggera (almeno 20x il tempo reale anche sulle macchine di GitHub)");
    }

    std::printf (fails == 0 ? "TUTTO OK\n" : "%d TEST FALLITI\n", fails);
    return fails == 0 ? 0 : 1;
}
