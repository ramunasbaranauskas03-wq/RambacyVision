#pragma once
#include "EqDesign.h"
#include <atomic>

namespace rb::eq
{
struct BandP { bool on = false; int type = Bell; double f = 1000, g = 0, q = 1; int slope = 1, chan = Stereo; double duck = 0; };

}
#include "Refine.h"
namespace rb::eq
{
inline bool isGainType (int t) { return t == Bell || t == LowShelf || t == HighShelf || t == Tilt; }
inline double tau (double seconds, double fs) { return 1.0 - std::exp (-1.0 / (seconds * fs)); }

// how strongly a key signal is "in the way" of our own band, 0..1
inline double duckAmount (double keyPow, double ownPow)
{
    const double k = 10 * std::log10 (keyPow + 1e-14), o = 10 * std::log10 (ownPow + 1e-14);
    return std::clamp ((k + 54.0) / 18.0, 0.0, 1.0) * std::clamp ((k - o + 18.0) / 15.0, 0.0, 1.0);
}

// One EQ band: smooth parameters, exact (analog-matched) coefficients, optional keyed ducking.
// A band that does nothing is skipped completely -> the signal stays bit-identical.
class Band
{
public:
    static constexpr int kSub = 16;
    void prepare (double sampleRate) { fs = sampleRate; mix = 0; first = true; reset(); setRelease (0.09); }
    void reset() { for (auto& c : st) for (auto& s : c) s[0] = s[1] = 0; kEnv = oEnv = 0; for (auto& z : bz) z = 0; amount = 0; }
    void setTarget (const BandP& p) { t = p; }
    void setRefined (const Refined* r) { fine = r; }                                        // valid during the next process() call only
    void setRelease (double s) { rel = tau (s, fs); att = tau (0.002, fs); }
    bool idle() const { return mix <= 0 && ! wants(); }
    double duckNow() const { return cur.duck * amount; }

    void process (double* L, double* R, int n, const float* key, const float* own) noexcept
    {
        if (idle()) return;
        for (int p = 0; p < n; p += kSub) sub (L + p, R + p, std::min (kSub, n - p), key != nullptr ? key + p : nullptr, own != nullptr ? own + p : nullptr);
    }
private:
    bool wants() const { return t.on && (! isGainType (t.type) || t.g != 0 || (t.duck != 0 && t.type == Bell)); }

    void sub (double* L, double* R, int n, const float* key, const float* own) noexcept
    {
        const bool structural = t.type != cur.type || t.slope != cur.slope || t.chan != cur.chan;
        if (mix <= 0 && wants()) { cur = t; reset(); first = true; }                        // start clean from silence
        const double target = (wants() && ! (structural && mix > 0)) ? 1.0 : 0.0;

        bool moving = false;
        if (! first)
        {
            const double a = 1 - std::exp (-kSub / (0.012 * fs));
            auto go = [&] (double& v, double to, double eps) { if (v != to) { v += a * (to - v); if (std::abs (to - v) < eps) v = to; else moving = true; } };
            double lf = std::log (cur.f), lt = std::log (t.f), lq = std::log (cur.q), lqt = std::log (t.q);
            if (cur.f != t.f) { go (lf, lt, 1e-5); cur.f = lf == lt ? t.f : std::exp (lf); }
            if (cur.q != t.q) { go (lq, lqt, 1e-4); cur.q = lq == lqt ? t.q : std::exp (lq); }
            go (cur.g, t.g, 1e-3); go (cur.duck, t.duck, 1e-3);
        }
        const bool dyn = cur.duck != 0 && cur.type == Bell;
        if (dyn) detect (key, own, n);
        const double gain = cur.g + (dyn ? cur.duck * amount : 0.0);
        const bool precise = ! moving && ! dyn;

        const bool useFine = precise && fine != nullptr && fine->valid && fine->fs == fs && sameShape (fine->key, cur);
        Design next = d;
        const bool redo = useFine != lastFine || first || cur.f != lastF || cur.q != lastQ || std::abs (gain - lastG) > 1e-4 || precise != lastPrecise;
        if (redo) { next = design (cur.type, fs, cur.f, gain, cur.q, cur.slope, precise); lastF = cur.f; lastQ = cur.q; lastG = gain; lastPrecise = precise; lastFine = useFine;
            if (refinable (cur.type, cur.slope)) { if (useFine) next = fine->d; else spread (next); } }      // same section count with and without the correction
        if (first) { d = next; first = false; }
        const bool ramp = redo && next.n == d.n;
        const double mixStep = 1.0 / (0.004 * fs), inv = 1.0 / n;
        const int two = cur.chan == Stereo ? 2 : 1;

        for (int i = 0; i < n; ++i)
        {
            if (mix != target) mix = target > mix ? std::min (1.0, mix + mixStep) : std::max (0.0, mix - mixStep);
            double x[2];
            switch (cur.chan) { case Mid: x[0] = 0.5 * (L[i] + R[i]); break; case Side: x[0] = 0.5 * (L[i] - R[i]); break; case Left: x[0] = L[i]; break; case Right: x[0] = R[i]; break; default: x[0] = L[i]; x[1] = R[i]; }
            const double w = ramp ? (i + 1) * inv : 1.0;
            double y[2] { x[0], two == 2 ? x[1] : 0.0 };
            for (int k = 0; k < next.n; ++k)
            {
                Coefs c = next.s[(size_t) k];
                if (ramp && i + 1 < n) { const Coefs& o = d.s[(size_t) k]; c.b0 = o.b0 + w * (c.b0 - o.b0); c.b1 = o.b1 + w * (c.b1 - o.b1); c.b2 = o.b2 + w * (c.b2 - o.b2); c.a1 = o.a1 + w * (c.a1 - o.a1); c.a2 = o.a2 + w * (c.a2 - o.a2); }
                for (int ch = 0; ch < two; ++ch) { auto& z = st[ch][k]; const double v = c.b0 * y[ch] + z[0]; z[0] = c.b1 * y[ch] - c.a1 * v + z[1]; z[1] = c.b2 * y[ch] - c.a2 * v; y[ch] = v; }
            }
            const double e0 = mix * (y[0] - x[0]);
            switch (cur.chan)
            {
                case Mid: L[i] += e0; R[i] += e0; break;
                case Side: L[i] += e0; R[i] -= e0; break;
                case Left: L[i] += e0; break;
                case Right: R[i] += e0; break;
                default: L[i] += e0; R[i] += mix * (y[1] - x[1]);
            }
        }
        d = next;
    }

    static void spread (Design& x) { Design y; for (int k = 0; k < x.n; ++k) { y.s[(size_t) y.n++] = x.s[(size_t) k]; y.s[(size_t) y.n++] = Coefs {}; } x = y; }

    void detect (const float* key, const float* own, int n) noexcept
    {
        const double w = 2 * kPi * std::min (cur.f, fs * 0.45) / fs, q = std::clamp (cur.q, 0.7, 3.0), al = std::sin (w) / (2 * q), a0 = 1 + al;
        const double b0 = al / a0, a1 = -2 * std::cos (w) / a0, a2 = (1 - al) / a0;
        for (int i = 0; i < n; ++i)
        {
            const double k = key != nullptr ? key[i] : 0.0, o = own != nullptr ? own[i] : 0.0;
            const double ky = b0 * k + bz[0]; bz[0] = -a1 * ky + bz[1]; bz[1] = -b0 * k - a2 * ky;
            const double oy = b0 * o + bz[2]; bz[2] = -a1 * oy + bz[3]; bz[3] = -b0 * o - a2 * oy;
            const double kp = ky * ky * 2, op = oy * oy * 2;
            kEnv += (kp > kEnv ? att : rel) * (kp - kEnv); oEnv += (op > oEnv ? att : rel) * (op - oEnv);
        }
        amount += (1 - std::exp (-n / (0.0015 * fs))) * (duckAmount (kEnv, oEnv) - amount);
    }

    double fs = 48000, mix = 0, lastF = 0, lastQ = 0, lastG = 0, kEnv = 0, oEnv = 0, att = 0.01, rel = 0.001, amount = 0;
    bool first = true, lastPrecise = false, lastFine = false; const Refined* fine = nullptr;
    BandP t, cur; Design d;
    double st[2][8][2] {}, bz[4] {};
};

// Frequency-dependent stereo width. Only the SIDE signal is touched, so the mono sum never changes.
struct WidthP { double low = 1, mid = 1, high = 1, x1 = 200, x2 = 4000, monoBelow = 20; };
inline double widthDb (double w) { return 20 * std::log10 (std::max (w, 0.001)); }
inline void widthBands (const WidthP& p, BandP& lo, BandP& hi, BandP& cut)
{
    lo = { std::abs (p.low - p.mid) > 1e-6, LowShelf, p.x1, widthDb (p.low) - widthDb (p.mid), 0.7071, 3, Side, 0 };
    hi = { std::abs (p.high - p.mid) > 1e-6, HighShelf, p.x2, widthDb (p.high) - widthDb (p.mid), 0.7071, 3, Side, 0 };
    cut = { p.monoBelow > 20.5, LowCut, p.monoBelow, 0, 0.7071, 3, Side, 0 };
}
class Width
{
public:
    void prepare (double sr) { fs = sr; lo.prepare (sr); hi.prepare (sr); cut.prepare (sr); g = 1; }
    void set (const WidthP& p) { BandP a, b, c; widthBands (p, a, b, c); lo.setTarget (a); hi.setTarget (b); cut.setTarget (c); gt = p.mid; }
    void process (double* L, double* R, int n) noexcept
    {
        if (g != gt)
        {
            const double a = tau (0.01, fs);
            for (int i = 0; i < n; ++i) { g += a * (gt - g); const double e = (g - 1) * 0.5 * (L[i] - R[i]); L[i] += e; R[i] -= e; }
            if (std::abs (g - gt) < 1e-5) g = gt;
        }
        else if (g != 1) for (int i = 0; i < n; ++i) { const double e = (g - 1) * 0.5 * (L[i] - R[i]); L[i] += e; R[i] -= e; }
        lo.process (L, R, n, nullptr, nullptr); hi.process (L, R, n, nullptr, nullptr); cut.process (L, R, n, nullptr, nullptr);
    }
private:
    double fs = 48000, g = 1, gt = 1; Band lo, hi, cut;
};
}
