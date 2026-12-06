#pragma once
// SCAR - motore (Fase 1)
// C++ puro, nessuna dipendenza da JUCE: si testa offline e si usa identico nel plugin.
//
// Un sequencer a 16 step sincronizzato col progetto. Ogni step può avere una "cicatrice" (un difetto
// analogico che dura uno step) con una probabilità. Catena per ogni campione:
//   ingresso -> (Sub Lock: il sub resta pulito e in fase) -> cicatrice dello step -> Usura (invecchiamento)
//   -> + sub -> Mix con il dry -> Output.
// Latenza zero: tutti gli effetti sono causali, quelli "a nastro" leggono dal passato.
// Con tutti gli step spenti, Usura 0 e Sub Lock Off l'uscita è identica all'ingresso.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace scar
{
constexpr double kPi = 3.14159265358979323846;

enum Type : int { None = 0, Burn, Splice, Rewind, Sag, Ghost, Crowd, Metal, kNumTypes };

inline bool isAdditive (int t) noexcept { return t == Ghost || t == Metal; }   // lasciano una coda, si sommano

struct Params
{
    float  bpm        = 140.0f;
    bool   ppqValid   = false;    // trasporto attivo
    double ppqAtBlock = 0.0;      // posizione (in quarti) del primo campione del blocco
    float  rateBeats  = 0.25f;    // durata di uno step in quarti (0.25 = 1/16)
    std::array<int, 16>   type {};      // cicatrice di ogni step (0 = niente)
    std::array<float, 16> prob {};      // probabilità 0..1
    std::array<float, kNumTypes> amount {};   // intensità di ogni cicatrice 0..1 (indice = Type)
    float  keyHz      = 174.61f;  // nota del Metal Fatigue (default F)
    float  wear       = 0.0f;     // Usura 0..1
    int    wearBars   = 0;        // 0 = manuale, altrimenti cresce da 0 a Wear in N battute e ricomincia
    int    guardMode  = 0;        // 0 Off, 1 Protect Hits (il punch resta pulito), 2 Only Hits
    float  guardMs    = 60.0f;
    float  sensitivity = 0.5f;
    float  subLockHz  = 0.0f;     // 0 = off
    float  variation  = 0.3f;     // differenza casuale tra una cicatrice e l'altra
    float  mix        = 1.0f;
    float  outDb      = 0.0f;
    bool   freeze     = false;    // ripete la cicatrice del momento a ogni step
};

// ------------------------------------------------------------------ blocchi DSP
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    inline double run (double x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0; }
    void setHP (double sr, double fc, double q)
    {
        const double w = 2.0 * kPi * fc / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q), a0 = 1.0 + al;
        b0 = (1.0 + c) / 2.0 / a0; b1 = -(1.0 + c) / a0; b2 = b0; a1 = -2.0 * c / a0; a2 = (1.0 - al) / a0;
    }
    void setLP (double sr, double fc, double q)
    {
        const double w = 2.0 * kPi * fc / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q), a0 = 1.0 + al;
        b0 = (1.0 - c) / 2.0 / a0; b1 = (1.0 - c) / a0; b2 = b0; a1 = -2.0 * c / a0; a2 = (1.0 - al) / a0;
    }
};

// filtro a variabili di stato (TPT): stabile con la frequenza che cambia a ogni campione
struct Svf
{
    double ic1 = 0, ic2 = 0, bp = 0, hp = 0;
    void reset() noexcept { ic1 = ic2 = bp = hp = 0; }
    static double gFor (double sr, double fc) noexcept { return std::tan (kPi * std::clamp (fc, 10.0, sr * 0.45) / sr); }
    inline double run (double x, double g, double k) noexcept   // ritorna il passa basso
    {
        const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const double v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0 * v1 - ic1; ic2 = 2.0 * v2 - ic2;
        bp = v1; hp = x - k * v1 - v2;
        return v2;
    }
};

// tanh con anti-aliasing (ADAA del primo ordine): saturazione pulita senza oversampling né latenza
struct TanhAA
{
    double x1 = 0;
    void reset() noexcept { x1 = 0; }
    static inline double F (double x) noexcept { const double a = std::abs (x); return a + std::log1p (std::exp (-2.0 * a)) - 0.69314718055994531; }   // log cosh
    inline double run (double x) noexcept
    {
        const double d = x - x1;
        const double y = std::abs (d) < 1.0e-5 ? std::tanh (0.5 * (x + x1)) : (F (x) - F (x1)) / d;
        x1 = x;
        return y;
    }
};

// clip "duro" con ADAA: l'impianto al limite
struct ClipAA
{
    double x1 = 0;
    void reset() noexcept { x1 = 0; }
    static inline double F (double x) noexcept { const double a = std::abs (x); return a <= 1.0 ? 0.5 * x * x : a - 0.5; }
    inline double run (double x) noexcept
    {
        const double d = x - x1;
        const double y = std::abs (d) < 1.0e-6 ? std::clamp (0.5 * (x + x1), -1.0, 1.0) : (F (x) - F (x1)) / d;
        x1 = x;
        return y;
    }
};

inline double smoothstep (double e0, double e1, double x) noexcept
{
    const double t = std::clamp ((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
inline double dbToGain (double db) noexcept { return std::pow (10.0, db / 20.0); }

// ------------------------------------------------------------------ rilevatore di colpo (da BOUNCE/FORGE KICK)
struct HitDetector
{
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        aF = coef (0.3); rF = coef (20.0); vR = coef (40.0);
        refractory = (int) (0.07 * sr);
        hp[0].setHP (sr, 150.0, 0.70710678); hp[1].setHP (sr, 1500.0, 0.70710678);
        reset();
    }
    void reset()
    {
        for (auto& b : env) b = 0;
        for (auto& b : valley) b = 0;
        hp[0].reset(); hp[1].reset();
        since = 1 << 30;
    }
    void setSensitivity (float s)
    {
        thrScale = std::pow (10.0, (0.5 - s) * 2.0);
        ratioScale = 1.0 + (0.5 - s) * 0.8;
    }
    bool process (double mono, double peak) noexcept
    {
        const double in[3] = { peak, std::abs (hp[0].run (mono)), std::abs (hp[1].run (mono)) };
        bool above[3] {};
        for (int b = 0; b < 3; ++b)
        {
            const double x = in[b];
            env[b] = x > env[b] ? aF * (env[b] - x) + x : rF * (env[b] - x) + x;
            valley[b] = env[b] < valley[b] ? env[b] : vR * (valley[b] - env[b]) + env[b];
            const double t = thr[b] * thrScale;
            above[b] = env[b] > t && env[b] > valley[b] * ratio[b] * ratioScale + t * 0.2;
        }
        lastFull = std::max (0.0, env[0] - valley[0]);   // di quanto sale il colpo sopra quello che c'era prima
        if (since < (1 << 30)) ++since;
        if ((above[1] || above[2]) && since > refractory) { since = 0; return true; }
        return false;
    }
    double sr = 48000.0, lastFull = 0;
    int since = 1 << 30, refractory = 3360;
private:
    double coef (double ms) const { return std::exp (-1.0 / (sr * ms * 0.001)); }
    Biquad hp[2];
    double env[3] {}, valley[3] {};
    static constexpr double thr[3] = { 0.05, 0.02, 0.01 }, ratio[3] = { 2.2, 3.0, 5.0 };
    double aF = 0, rF = 0, vR = 0, thrScale = 1, ratioScale = 1;
};

// ------------------------------------------------------------------ motore
class Engine
{
public:
    static constexpr int kMaxCh = 2, kScopeBins = 512;

    void prepare (double sampleRate, int numChannels)
    {
        sr = sampleRate;
        nch = std::clamp (numChannels, 1, kMaxCh);
        // nastro: 6 s di passato (il Rewind più lungo a 30 BPM arriva a ~3.5 s)
        ringSize = 1;
        while (ringSize < (int) (sr * 6.0)) ringSize <<= 1;
        mask = ringSize - 1;
        for (auto& r : ring) r.assign ((size_t) ringSize, 0.0f);
        echoSize = 1;
        while (echoSize < (int) (sr * 2.6)) echoSize <<= 1;
        for (auto& e : echo) e.assign ((size_t) echoSize, 0.0f);
        det.prepare (sr);
        det.setSensitivity (p.sensitivity);
        scopeBin = std::max (1, (int) (sr * 0.005));   // 5 ms per barra dello scope
        reset();
    }

    void reset()
    {
        for (auto& r : ring) std::fill (r.begin(), r.end(), 0.0f);
        for (auto& e : echo) std::fill (e.begin(), e.end(), 0.0f);
        for (auto& c : chs) c = Channel {};
        det.reset();
        now = 0; curStepAbs = INT64_MIN; freeQ = 0; lastQ = 0;
        cur = Instance {}; frozen = Instance {}; haveFrozen = false;
        guardCount = 0; guardEnv = 0; hitRef = 0; pending = -1; pendingMax = 0; wearSm = 0; mixSm = p.mix; outSm = dbToGain (p.outDb);
        crowdEnv = 0; ghostLevel = 0; ghostFb = 0; ghostPh = 0; metalLevel = 0;
        rng = 0x9e3779b9u;
        for (auto& f : fired) f.store (0);
        scopeAcc = 0; scopeCount = 0; scopeType = 0; scopeWrite.store (0);
        hits = 0;
        lastSubHz = -1.0f;   // i coefficienti del Sub Lock si ricalcolano al prossimo blocco
        for (auto& ch : chs) ch.ghostHp.setHP (sr, 380.0, 0.7071);
        setMetal (p.keyHz, 0.5);
    }

    void setParams (const Params& np)
    {
        if (np.sensitivity != p.sensitivity) det.setSensitivity (np.sensitivity);
        p = np;
        p.bpm = std::clamp (p.bpm, 30.0f, 400.0f);
        p.rateBeats = std::clamp (p.rateBeats, 0.0625f, 1.0f);
    }

    void process (float* const* io, int numCh, int n) noexcept
    {
        const int c = std::min (numCh, nch);
        if (c <= 0 || n <= 0) return;
        const double beatsPerSample = p.bpm / 60.0 / sr;
        const double outTarget = dbToGain (p.outDb);
        const double smooth = std::exp (-1.0 / (sr * 0.02));
        const double wearSmooth = std::exp (-1.0 / (sr * 0.08));
        const double guardAtt = std::exp (-1.0 / (sr * 0.0003)), guardRel = std::exp (-1.0 / (sr * 0.004));
        const int guardSamples = (int) (p.guardMs * 0.001 * sr);
        const double hitRefDecay = std::exp (-1.0 / (sr * 3.0));   // il riferimento dei kick scende in ~3 s
        const int confirmSamples = std::max (1, (int) (0.002 * sr));
        // Sub Lock: passa basso Linkwitz-Riley di 4° ordine, il resto è la differenza (ricostruzione perfetta)
        if (p.subLockHz != lastSubHz)
        {
            lastSubHz = p.subLockHz;
            if (lastSubHz > 0) for (auto& ch : chs) { ch.sub1.setLP (sr, lastSubHz, 0.70710678); ch.sub2.setLP (sr, lastSubHz, 0.70710678); }
        }
        const bool subOn = lastSubHz > 0;

        for (int i = 0; i < n; ++i)
        {
            // ---- tempo: posizione in quarti (dall'host, o un orologio interno a trasporto fermo)
            double q;
            if (p.ppqValid) { q = p.ppqAtBlock + i * beatsPerSample; freeQ = q; }
            else { q = freeQ; freeQ += beatsPerSample; }
            lastQ = q;
            const int64_t stepAbs = (int64_t) std::floor (q / p.rateBeats + 1.0e-9);
            if (stepAbs != curStepAbs) onStep (stepAbs);

            // ---- Usura: manuale, o cresce lungo N battute e ricomincia
            double w = p.wear;
            if (p.wearBars > 0)
            {
                const double span = 4.0 * p.wearBars, ph = q / span - std::floor (q / span);
                w *= ph;
            }
            wearSm = w + wearSmooth * (wearSm - w);
            mixSm = p.mix + smooth * (mixSm - p.mix);
            outSm = outTarget + smooth * (outSm - outTarget);

            // ---- ingresso, rilevamento dei colpi (Kick Guard)
            double x[kMaxCh] {}, sub[kMaxCh] {}, r[kMaxCh] {};
            double mono = 0, peak = 0;
            for (int k = 0; k < c; ++k)
            {
                float v = io[k][i];
                if (! std::isfinite (v)) v = 0.0f;
                x[k] = v; mono += v; peak = std::max (peak, std::abs ((double) v));
                if (subOn) { sub[k] = chs[k].sub2.run (chs[k].sub1.run (x[k])); r[k] = x[k] - sub[k]; }
                else r[k] = x[k];
                ring[(size_t) k][(size_t) (now & mask)] = (float) r[k];
            }
            // un colpo vale solo se sale quanto i kick recenti (si controlla dopo 2 ms): hat e rumore non contano.
            // Protect Hits protegge subito (e lascia perdere se era un falso allarme), Only Hits aspetta la conferma.
            if (det.process (mono / c, peak) && pending < 0)
            {
                pending = confirmSamples; pendingMax = 0;
                if (p.guardMode == 1) guardCount = guardSamples;
            }
            if (pending >= 0)
            {
                pendingMax = std::max (pendingMax, det.lastFull);
                if (pending-- == 0)
                {
                    pending = -1;
                    if (pendingMax >= 0.3 * hitRef)
                    {
                        hitRef = std::max (hitRef, pendingMax); ++hits;
                        guardCount = std::max (0, guardSamples - (p.guardMode == 1 ? confirmSamples : 0));
                    }
                    else { det.since = det.refractory + 1; if (p.guardMode == 1) guardCount = 0; }
                }
            }
            hitRef *= hitRefDecay;
            const double gT = guardCount > 0 ? 1.0 : 0.0;
            if (guardCount > 0) --guardCount;
            guardEnv = gT + (gT > guardEnv ? guardAtt : guardRel) * (guardEnv - gT);
            const double guardMul = p.guardMode == 1 ? 1.0 - guardEnv : p.guardMode == 2 ? guardEnv : 1.0;

            // ---- cicatrice dello step
            double y[kMaxCh] {};
            renderScar (r, y, c, guardMul);

            // ---- Usura, sub, mix, uscita
            const double wv = wearSm;
            double agedG = 0, agedK = 0, wGain = 1, wNorm = 1;
            if (wv > 1.0e-6)
            {
                agedG = Svf::gFor (sr, 20000.0 * std::pow (0.22, wv));
                agedK = 1.2;
                wGain = dbToGain (wv * 14.0);
                wNorm = 1.0 / std::tanh (wGain);
            }
            double outPeak = 0;
            for (int k = 0; k < c; ++k)
            {
                double s = y[k];
                if (wv > 1.0e-6)
                {
                    const double aged = chs[k].wearLp.run (chs[k].wearSat.run (s * wGain) * wNorm * 0.9, agedG, agedK);
                    s += wv * (aged - s);
                }
                else { chs[k].wearSat.x1 = 0; chs[k].wearLp.reset(); }
                const double out = (subOn ? sub[k] : 0.0) + s;
                const double fin = (x[k] + mixSm * (out - x[k])) * outSm;
                io[k][i] = (float) fin;
                outPeak = std::max (outPeak, std::abs (fin));
            }
            for (int k = c; k < numCh; ++k) io[k][i] = io[0][i];

            // ---- scope per l'interfaccia (picco e cicatrice ogni 5 ms)
            scopeAcc = std::max (scopeAcc, outPeak);
            if (cur.active) scopeType = std::max (scopeType, cur.type);
            if (++scopeCount >= scopeBin)
            {
                const int wpos = scopeWrite.load (std::memory_order_relaxed);
                scopePeak[(size_t) (wpos & (kScopeBins - 1))].store ((float) scopeAcc, std::memory_order_relaxed);
                scopeKind[(size_t) (wpos & (kScopeBins - 1))].store (scopeType, std::memory_order_relaxed);
                scopeWrite.store (wpos + 1, std::memory_order_release);
                scopeAcc = 0; scopeCount = 0; scopeType = 0;
            }
            ++now;
        }
    }

    // ---- per l'interfaccia (lettura senza lock da un altro thread)
    int currentStep() const noexcept { return stepShown.load(); }
    int currentScar() const noexcept { return scarShown.load(); }
    float effectiveWear() const noexcept { return (float) wearSm; }
    int64_t totalHits() const noexcept { return hits; }
    std::array<std::atomic<int>, 16> fired {};               // ultima cicatrice uscita su ogni step (0 = niente)
    std::array<std::atomic<float>, kScopeBins> scopePeak {};
    std::array<std::atomic<int>, kScopeBins> scopeKind {};
    std::atomic<int> scopeWrite { 0 };

    // per i test
    const Params& params() const noexcept { return p; }

private:
    // stato di una cicatrice in corso (resta uguale per tutto lo step; Freeze la ripete identica)
    struct Instance
    {
        bool active = false;
        int type = 0;
        int64_t t = 0, len = 1;
        double amt = 0.5;
        double acc = 0;          // posizione di lettura integrata (nastro)
        double cents = 0;        // Splice: stonatura
        int64_t gap = 0;         // Splice: buco
        uint32_t seed = 1;
    };

    struct Channel
    {
        Biquad sub1, sub2;
        TanhAA burnSat, sagSat, wearSat, ghostSat, metalSat;
        ClipAA crowdClip;
        Svf burnLp, sagLp, wearLp, ghostLp;
        Biquad ghostHp, metalHp;
        std::array<Svf, 4> modes;
        double clickPh = 0;
    };

    uint32_t rnd() noexcept { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
    double rnd01() noexcept { return (rnd() & 0xffffff) / 16777216.0; }

    void onStep (int64_t stepAbs)
    {
        curStepAbs = stepAbs;
        const int idx = (int) (((stepAbs % 16) + 16) % 16);
        stepShown.store (idx);
        const int64_t len = std::max<int64_t> (16, (int64_t) std::llround (p.rateBeats * 60.0 / p.bpm * sr));
        // Usura: anche le cicatrici escono più spesso
        const double wBoost = wearSm * 0.6;

        if (p.freeze && haveFrozen)
        {
            cur = frozen; cur.t = 0; cur.len = len; cur.acc = 0; cur.active = true;
        }
        else
        {
            cur.active = false;
            const int ty = p.type[(size_t) idx];
            if (ty > 0 && ty < kNumTypes)
            {
                const double pr = p.prob[(size_t) idx];
                if (pr > 0.0 && rnd01() < pr + (1.0 - pr) * wBoost) startInstance (ty, len);
            }
            if (cur.active) { frozen = cur; haveFrozen = true; }
        }
        fired[(size_t) idx].store (cur.active ? cur.type : 0);
        scarShown.store (cur.active ? cur.type : 0);
    }

    void startInstance (int ty, int64_t len)
    {
        cur = Instance {};
        cur.active = true; cur.type = ty; cur.len = len; cur.t = 0;
        const double v = p.variation;
        cur.amt = std::clamp ((double) p.amount[(size_t) ty] * (1.0 + v * (rnd01() - 0.5) * 0.7), 0.0, 1.0);
        // l'Usura spinge tutte le cicatrici
        cur.amt = std::clamp (cur.amt * (1.0 + 0.6 * wearSm), 0.0, 1.0);
        cur.seed = rnd();
        if (ty == Splice)
        {
            cur.gap = (int64_t) ((2.0 + 12.0 * cur.amt) * 0.001 * sr * (0.8 + 0.4 * rnd01()));
            cur.gap = std::min (cur.gap, len / 2);
            double c = -(8.0 + 70.0 * cur.amt) * (0.75 + 0.5 * rnd01());
            // ogni tanto il pezzo dopo il taglio sale invece di scendere (ma resta sempre nel passato)
            if (rnd01() < 0.25)
            {
                const double maxUp = 1200.0 * std::log2 (1.0 + 0.8 * (double) cur.gap / (double) std::max<int64_t> (1, len - cur.gap));
                c = std::min (-c * 0.5, maxUp);
            }
            cur.cents = c;
        }
        else if (ty == Ghost)
        {
            ghostLevel = 0.8 + 1.6 * cur.amt;
            ghostFb = 0.25 + 0.5 * cur.amt;
        }
        else if (ty == Metal)
        {
            metalLevel = 0.5 + 1.0 * cur.amt;
            setMetal (p.keyHz, cur.amt);
        }
    }

    // risonatore metallico intonato: modi di una barra libera (inarmonici, come lamiera)
    void setMetal (double keyHz, double amt)
    {
        static constexpr double ratio[4] = { 1.0, 2.756, 5.404, 8.933 };
        const double t60 = 0.12 + 1.3 * amt;
        for (int k = 0; k < kMaxCh; ++k)
        {
            chs[k].metalHp.setHP (sr, 180.0, 0.7071);
            for (int m = 0; m < 4; ++m)
            {
                const double f = std::min (keyHz * ratio[m] * (k == 0 ? 1.0 : 1.0035), sr * 0.4);
                const double bw = 6.9078 / (kPi * t60 * (1.0 + m * 0.6));   // ln(1000) / (pi T60): i modi alti muoiono prima
                metalG[k][m] = Svf::gFor (sr, f);
                metalK[k][m] = std::max (bw / f, 0.0005);
            }
        }
    }

    // lettura dal nastro con interpolazione di Hermite (lag in campioni dal campione attuale)
    inline double tape (int k, double lag) const noexcept
    {
        lag = std::clamp (lag, 0.0, (double) (ringSize - 8));
        const double pos = (double) now - lag;
        const int64_t i0 = (int64_t) std::floor (pos);
        const double f = pos - (double) i0;
        const auto& b = ring[(size_t) k];
        auto at = [&] (int64_t j) { return (double) b[(size_t) (j & mask)]; };
        if (lag < 2.0) return at (i0) + f * (at (i0 + 1) - at (i0));   // vicino al presente: lineare
        const double xm = at (i0 - 1), x0 = at (i0), x1 = at (i0 + 1), x2 = at (i0 + 2);
        const double c1 = 0.5 * (x1 - xm), c2 = xm - 2.5 * x0 + 2.0 * x1 - 0.5 * x2, c3 = 0.5 * (x2 - xm) + 1.5 * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }

    void renderScar (const double* r, double* y, int c, double guardMul) noexcept
    {
        for (int k = 0; k < c; ++k) y[k] = r[k];
        double feedGhost = 0, feedMetal = 0;   // quanto ingresso entra nelle code (Ghost/Metal)

        if (cur.active)
        {
            const double t = (double) cur.t, L = (double) cur.len, a = cur.amt;
            // porta: entra in 1.5 ms, esce negli ultimi 4 ms dello step (niente click)
            const double rin = std::max (1.0, sr * 0.0015), rout = std::max (1.0, sr * 0.004);
            const double gate = std::min ({ 1.0, (t + 1.0) / rin, std::max (0.0, (L - t) / rout) }) * guardMul;
            const double u = t / L;

            switch (cur.type)
            {
                case Burn:
                {
                    // il nastro si scalda: la saturazione sale, le alte se ne vanno, poi si raffredda
                    const double h = smoothstep (0.0, 0.18, u) * (1.0 - smoothstep (0.65, 1.0, u));
                    const double gl = dbToGain (h * (6.0 + 26.0 * a)), bias = 0.18 * h * a;
                    const double norm = 1.0 / std::tanh (std::max (1.0, gl));
                    const double lg = Svf::gFor (sr, 18000.0 * std::pow (0.12, h * (0.35 + 0.65 * a)));
                    for (int k = 0; k < c; ++k)
                    {
                        const double s = (chs[k].burnSat.run (r[k] * gl + bias) - std::tanh (bias)) * norm;
                        const double fx = chs[k].burnLp.run (s, lg, 1.1);
                        y[k] = r[k] + gate * (fx - r[k]);
                    }
                    break;
                }
                case Splice:
                {
                    // taglio di nastro fatto male: un buco di pochi ms, un tic, poi il pezzo riparte stonato
                    const double rate = std::pow (2.0, cur.cents / 1200.0), gapS = (double) cur.gap;
                    double lag, amp;
                    if (t < gapS) { lag = 0; amp = 0; }
                    else
                    {
                        lag = std::max (0.0, t - rate * (t - gapS));
                        amp = std::min (1.0, (t - gapS) / std::max (1.0, sr * 0.0007));
                    }
                    const double tickT = t - gapS, tick = (tickT >= 0 && tickT < sr * 0.0012)
                        ? 0.11 * a * std::sin (2.0 * kPi * 3100.0 * tickT / sr) * std::exp (-tickT / (sr * 0.0003)) : 0.0;
                    for (int k = 0; k < c; ++k)
                    {
                        const double fx = tape (k, lag) * amp + tick;
                        y[k] = r[k] + gate * (fx - r[k]);
                    }
                    break;
                }
                case Rewind:
                {
                    // la bobina viene afferrata: si ferma e riavvolge accelerando, all'indietro sul colpo appena passato
                    const double sMax = 0.6 + 3.2 * a;
                    const double v = 1.0 - (1.0 + sMax) * std::pow (u, 1.6);
                    cur.acc += v;
                    const double lag = t + 1.0 - cur.acc;
                    const double dull = Svf::gFor (sr, 16000.0 / (1.0 + 0.5 * std::abs (std::min (0.0, v))));
                    for (int k = 0; k < c; ++k)
                    {
                        const double fx = chs[k].sagLp.run (tape (k, lag), dull, 1.4);
                        y[k] = r[k] + gate * (fx - r[k]);
                    }
                    break;
                }
                case Sag:
                {
                    // l'alimentatore cede: volume e pitch crollano di colpo e risalgono piano
                    const double e = smoothstep (0.0, 0.08, u) * (1.0 - smoothstep (0.25, 1.0, u) * 0.85);
                    const double depth = 0.06 + 0.44 * a;
                    cur.acc += 1.0 - depth * e;
                    const double lag = t + 1.0 - cur.acc;
                    const double gain = 1.0 - (0.25 + 0.55 * a) * e;
                    const double lg = Svf::gFor (sr, 17000.0 * std::pow (0.08, e * (0.4 + 0.6 * a)));
                    for (int k = 0; k < c; ++k)
                    {
                        const double s = chs[k].sagLp.run (tape (k, lag), lg, 1.3);
                        const double fx = chs[k].sagSat.run (s * (1.0 + 1.5 * e)) / (1.0 + 0.6 * e) * gain;
                        y[k] = r[k] + gate * (fx - r[k]);
                    }
                    break;
                }
                case Crowd:
                {
                    // impianto da rave al limite: limiter che pompa e cono che rompe, solo per questo step
                    const double gIn = dbToGain (8.0 + 22.0 * a);
                    double pk = 0;
                    for (int k = 0; k < c; ++k) pk = std::max (pk, std::abs (r[k]) * gIn);
                    const double att = std::exp (-1.0 / (sr * 0.0006)), rel = std::exp (-1.0 / (sr * (0.04 + 0.08 * a)));
                    crowdEnv = pk + (pk > crowdEnv ? att : rel) * (crowdEnv - pk);
                    const double gr = std::min (1.0, 0.55 / std::max (1.0e-9, crowdEnv));
                    for (int k = 0; k < c; ++k)
                    {
                        const double fx = chs[k].crowdClip.run (r[k] * gIn * gr * 1.7) * 0.9;
                        y[k] = r[k] + gate * (fx - r[k]);
                    }
                    break;
                }
                case Ghost: feedGhost = gate; break;
                case Metal: feedMetal = gate; break;
                default: break;
            }
            if (++cur.t >= cur.len) cur.active = false;
        }
        else crowdEnv *= 0.999;

        // ---- code: Ghost Echo (sempre attivo: la coda continua dopo lo step)
        if (ghostLevel > 1.0e-4)
        {
            const double beat = 60.0 / p.bpm * sr;
            ghostPh += 0.7 / sr; if (ghostPh > 1.0) ghostPh -= 1.0;
            const double wow = std::sin (2.0 * kPi * ghostPh) * 0.0007 * sr;
            const double hg = Svf::gFor (sr, 2600.0);
            for (int k = 0; k < c; ++k)
            {
                const double d = std::clamp (0.75 * beat + wow + (k == 1 ? 0.007 * sr : 0.0), 4.0, (double) (echoSize - 8));
                const double pos = (double) now - d;
                const int64_t i0 = (int64_t) std::floor (pos);
                const double f = pos - (double) i0;
                const auto& eb = echo[(size_t) k];
                const double e0 = eb[(size_t) (i0 & (echoSize - 1))], e1 = eb[(size_t) ((i0 + 1) & (echoSize - 1))];
                const double rd = e0 + f * (e1 - e0);
                const double band = chs[k].ghostLp.run (chs[k].ghostHp.run (rd), hg, 1.2);
                const double dirty = chs[k].ghostSat.run (band * 1.8) / 1.8;
                echo[(size_t) k][(size_t) (now & (echoSize - 1))] = (float) (r[k] * feedGhost + dirty * ghostFb);
                y[k] += dirty * ghostLevel * (p.guardMode == 1 ? (1.0 - guardEnv * 0.7) : 1.0);
            }
        }
        // ---- code: Metal Fatigue (la lamiera vibra e si spegne da sola)
        if (metalLevel > 1.0e-4)
        {
            static constexpr double mg[4] = { 1.0, 0.75, 0.5, 0.32 };
            for (int k = 0; k < c; ++k)
            {
                const double in = chs[k].metalHp.run (r[k]) * feedMetal;
                double s = 0;
                for (int m = 0; m < 4; ++m)
                {
                    chs[k].modes[(size_t) m].run (in, metalG[k][m], metalK[k][m]);
                    s += mg[m] * chs[k].modes[(size_t) m].bp * metalK[k][m];
                }
                y[k] += chs[k].metalSat.run (s * 320.0) * 0.32 * metalLevel;
            }
        }
    }

    Params p;
    double sr = 48000.0;
    int nch = 2;
    std::array<std::vector<float>, kMaxCh> ring, echo;
    int ringSize = 1, echoSize = 1;
    int64_t mask = 0, now = 0, curStepAbs = INT64_MIN;
    double freeQ = 0, lastQ = 0;
    std::array<Channel, kMaxCh> chs;
    double metalG[kMaxCh][4] {}, metalK[kMaxCh][4] {};
    Instance cur, frozen;
    bool haveFrozen = false;
    HitDetector det;
    int guardCount = 0;
    double hitRef = 0, pendingMax = 0;
    int pending = -1;
    double guardEnv = 0, wearSm = 0, mixSm = 1, outSm = 1, crowdEnv = 0;
    double ghostLevel = 0, ghostFb = 0, ghostPh = 0, metalLevel = 0;
    float lastSubHz = -1.0f;
    uint32_t rng = 0x9e3779b9u;
    int64_t hits = 0;
    std::atomic<int> stepShown { -1 }, scarShown { 0 };
    int scopeBin = 240, scopeCount = 0, scopeType = 0;
    double scopeAcc = 0;
};

// ------------------------------------------------------------------ Scar It
// Genera un pattern casuale ma musicale: il primo colpo della battuta di solito resta pulito, le
// cicatrici cadono sui levare e sulla fine della battuta, dove una rottura suona come un fill.
struct Pattern { std::array<int, 16> type {}; std::array<float, 16> prob {}; };

inline Pattern scarIt (uint32_t seed)
{
    uint32_t s = seed ? seed : 0x1234567u;
    auto rnd = [&]() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (s & 0xffffff) / 16777216.0; };
    Pattern pt;
    // peso di ogni posizione (16esimi): levare e fine battuta più probabili, il battere quasi mai
    static constexpr double w[16] = { 0.04, 0.25, 0.45, 0.6, 0.12, 0.3, 0.5, 0.65, 0.1, 0.3, 0.5, 0.6, 0.15, 0.45, 0.7, 0.85 };
    const int want = 4 + (int) (rnd() * 5.0);   // 4..8 cicatrici
    int placed = 0;
    for (int guard = 0; placed < want && guard < 400; ++guard)
    {
        const int i = (int) (rnd() * 16.0) & 15;
        if (pt.type[(size_t) i] != 0 || rnd() > w[i]) continue;
        // che cicatrice: fine battuta = rotture di nastro (fill), levare = code e colore, il resto = sporco
        static constexpr int endBar[] = { Rewind, Splice, Sag, Rewind, Crowd };
        static constexpr int offb[]   = { Ghost, Metal, Burn, Ghost, Splice };
        static constexpr int other[]  = { Burn, Crowd, Splice, Sag, Metal };
        const int pick = (int) (rnd() * 5.0) % 5;
        pt.type[(size_t) i] = i >= 13 ? endBar[pick] : (i % 4 == 2) ? offb[pick] : other[pick];
        pt.prob[(size_t) i] = rnd() < 0.6 ? 1.0f : (float) (0.35 + 0.45 * rnd());
        ++placed;
    }
    for (int i = 0; i < 16; ++i) if (pt.type[(size_t) i] == 0) pt.prob[(size_t) i] = 1.0f;
    return pt;
}
} // namespace scar
