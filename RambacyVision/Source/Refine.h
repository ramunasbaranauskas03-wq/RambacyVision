#pragma once
#include "EqDesign.h"
#include <vector>

// =====================================================================================
// "Zero-cramp" refinement: the matched biquad gets one extra correction section and all nine
// numbers are fitted (Levenberg-Marquardt, analytic Jacobian) to the analog curve up to 20 kHz.
// Runs off the audio thread; falls back to the plain matched filter if a fit is not strictly better.
// =====================================================================================
namespace rb::eq
{
inline bool refinable (int type, int) { return type == Bell || type == LowShelf || type == HighShelf; }

inline bool refineDesign (int type, double fs, double f, double g, double q, int slope, Design& out)
{
    if (! refinable (type, slope)) return false;
    f = std::clamp (f, 5.0, fs * 0.4999);
    const int stages = type == Bell || slopeOrder (slope) <= 2 ? 1 : 2;
    const int fitSlope = stages == 2 ? 1 : slope; const double gs = g / stages;
    const Coefs c0 = design (type, fs, f, gs, q, fitSlope, false).s[0];
    constexpr int N = 110, P = 9; const double top = std::max (20000.0, fs * 0.4167), K = 20 / std::log (10.0);
    static thread_local std::complex<double> z[N], z2[N]; static thread_local double T[N], r[N], J[N][P];
    for (int i = 0; i < N; ++i)
    {   // half the points log-spaced, half linear towards the top, where warping lives
        const double x = i < N / 2 ? 20 * std::pow (top / 20, i / (N / 2 - 1.0)) : top * (i - N / 2 + 1) / (N / 2.0), w = 2 * kPi * x / fs;
        z[i] = std::polar (1.0, -w); z2[i] = z[i] * z[i]; T[i] = analogMagDb (type, f, gs, q, fitSlope, x);
    }
    std::array<double, P> p { 20 * std::log10 (std::abs (c0.b0)), c0.b1 / c0.b0, c0.b2 / c0.b0, c0.a1, c0.a2, 0.3, 0.31, 0.8, 0.81 };
    auto eval = [&] (const std::array<double, P>& v, bool jac)
    {
        double s = 0, t[4]; for (int k = 0; k < 4; ++k) t[k] = std::tanh (v[(size_t) (5 + k)]);
        for (int i = 0; i < N; ++i)
        {
            const auto B = 1.0 + v[1] * z[i] + v[2] * z2[i], A = 1.0 + v[3] * z[i] + v[4] * z2[i];
            const std::complex<double> e[4] { 1.0 + t[0] * z[i], 1.0 + t[1] * z[i], 1.0 + t[2] * z[i], 1.0 + t[3] * z[i] };
            r[i] = v[0] + 0.5 * K * std::log (std::norm (B) * std::norm (e[0]) * std::norm (e[2]) / (std::norm (A) * std::norm (e[1]) * std::norm (e[3]))) - T[i]; s += r[i] * r[i];
            if (jac) { J[i][0] = 1; J[i][1] = K * (z[i] / B).real(); J[i][2] = K * (z2[i] / B).real(); J[i][3] = -K * (z[i] / A).real(); J[i][4] = -K * (z2[i] / A).real(); for (int k = 0; k < 4; ++k) J[i][5 + k] = (k & 1 ? -K : K) * (1 - t[k] * t[k]) * (z[i] / e[k]).real(); }
        }
        return s;
    };
    double cost = eval (p, true), lam = 1e-3;
    for (int it = 0; it < 90 && cost > 1e-9; ++it)
    {
        double M[P][P + 1]; for (int a = 0; a < P; ++a) { for (int b = 0; b < P; ++b) { double s = 0; for (int i = 0; i < N; ++i) s += J[i][a] * J[i][b]; M[a][b] = s; } double s = 0; for (int i = 0; i < N; ++i) s -= J[i][a] * r[i]; M[a][P] = s; }
        for (int a = 0; a < P; ++a) M[a][a] *= 1 + lam, M[a][a] += 1e-12;
        for (int a = 0; a < P; ++a) { int pv = a; for (int b = a + 1; b < P; ++b) if (std::abs (M[b][a]) > std::abs (M[pv][a])) pv = b; if (pv != a) for (int c = 0; c <= P; ++c) std::swap (M[a][c], M[pv][c]); if (std::abs (M[a][a]) < 1e-300) return false; for (int b = 0; b < P; ++b) if (b != a) { const double m = M[b][a] / M[a][a]; for (int c = a; c <= P; ++c) M[b][c] -= m * M[a][c]; } }
        auto n = p; for (int a = 0; a < P; ++a) n[(size_t) a] += M[a][P] / M[a][a];
        auto inside = [] (double b1, double b2) { return std::abs (b2) < 1 && std::abs (b1) < 1 + b2; };
        const bool ok = inside (n[1], n[2]) && inside (n[3], n[4]) && std::abs (n[5]) < 9 && std::abs (n[6]) < 9 && std::abs (n[7]) < 9 && std::abs (n[8]) < 9;
        const double c = ok ? eval (n, false) : 1e300;
        if (c < cost) { const bool done = cost - c < 1e-7 * cost; p = n; cost = eval (p, true); lam = std::max (1e-12, lam * 0.2); if (done) break; } else { lam *= 6; if (lam > 1e12) break; eval (p, true); }
    }
    double t[4]; for (int k = 0; k < 4; ++k) t[k] = std::tanh (p[(size_t) (5 + k)]);
    const double b0 = std::pow (10.0, p[0] / 20);
    Coefs a { b0, b0 * p[1], b0 * p[2], p[3], p[4] }, b { 1, t[0] + t[2], t[0] * t[2], t[1] + t[3], t[1] * t[3] };
    Design d; for (int s = 0; s < stages; ++s) { d.s[(size_t) d.n++] = a; d.s[(size_t) d.n++] = b; }
    auto worst = [&] (const Design& x) { double m = 0; for (int i = 0; i < N; ++i) { const double w = -std::arg (z[i]); double v = 1; for (int k = 0; k < x.n; ++k) v *= magnitude (x.s[(size_t) k], w); m = std::max (m, std::abs (20 * std::log10 (v) - stages * T[i])); } return m; };
    if (! (worst (d) < worst (design (type, fs, f, g, q, slope, true)))) return false;
    out = d; return true;
}

struct Refined { BandP key; double fs = 0; Design d; bool valid = false; };
inline bool sameShape (const BandP& a, const BandP& b) { return a.type == b.type && a.f == b.f && a.g == b.g && a.q == b.q && a.slope == b.slope; }
}
