#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Hub.h"
#include "EqEngine.h"
#include <vector>
#include <complex>
#include <map>

namespace rb
{
constexpr double kFMin = 20.0, kFMax = 20000.0;
inline double xToF (double x) { return kFMin * std::pow (kFMax / kFMin, x); }
inline double fToX (double f) { return std::log (f / kFMin) / std::log (kFMax / kFMin); }
inline float toDb (double p) { return (float) (10.0 * std::log10 (p + 1e-15)); }

// ---- two real signals, one complex FFT, exactly calibrated: a full-scale sine integrates to 1.0 (0 dB) ----
class DualFFT
{
    juce::dsp::FFT fft; int N; double norm = 1;
    std::vector<float> win; std::vector<std::complex<float>> in, out;
public:
    std::vector<double> pa, pb, re;
    explicit DualFFT (int order) : fft (order), N (1 << order), win ((size_t) N), in ((size_t) N), out ((size_t) N), pa ((size_t) N / 2 + 1), pb ((size_t) N / 2 + 1), re ((size_t) N / 2 + 1)
    {
        double s2 = 0;
        for (int i = 0; i < N; ++i) { const double w = 0.5 - 0.5 * std::cos (2 * juce::MathConstants<double>::pi * i / N); win[(size_t) i] = (float) w; s2 += w * w; }
        norm = 4.0 / (N * s2);
    }
    void run (const float* a, const float* b)
    {
        for (int i = 0; i < N; ++i) in[(size_t) i] = { a[i] * win[(size_t) i], b != nullptr ? b[i] * win[(size_t) i] : 0.0f };
        fft.perform (in.data(), out.data(), false);
        for (int k = 0; k <= N / 2; ++k)
        {
            const std::complex<double> z = out[(size_t) k], c = std::conj (std::complex<double> (out[(size_t) ((N - k) & (N - 1))]));
            const auto A = 0.5 * (z + c), B = std::complex<double> (0, -0.5) * (z - c);
            pa[(size_t) k] = std::norm (A) * norm; pb[(size_t) k] = std::norm (B) * norm; re[(size_t) k] = (A * std::conj (B)).real() * norm;
        }
    }
    int size() const { return N; }
    // power between two frequencies given in bins (fractional edges)
    static double band (const std::vector<double>& p, double b0, double b1)
    {
        b0 = std::max (0.5, b0 + 0.5); b1 = std::min ((double) p.size() - 1e-6, b1 + 0.5);     // bin k covers [k, k+1) in this shifted space
        if (b1 <= b0) return 0;
        const int i0 = (int) b0, i1 = (int) b1;
        if (i0 == i1) return p[(size_t) i0] * (b1 - b0);
        double s = p[(size_t) i0] * (i0 + 1 - b0) + p[(size_t) i1] * (b1 - i1);
        for (int i = i0 + 1; i < i1; ++i) s += p[(size_t) i];
        return s;
    }

    // exact frequency / level of the strongest partial (closed-form Hann interpolation)
    bool peak (const std::vector<double>& p, double fs, double& f, double& db) const
    {
        const int a = std::max (2, (int) (18.0 * N / fs)), b = std::min ((int) p.size() - 2, (int) (20500.0 * N / fs));
        int k = a; for (int i = a; i < b; ++i) if (p[(size_t) i] > p[(size_t) k]) k = i;
        if (p[(size_t) k] < 1e-12) return false;
        const int s = p[(size_t) k + 1] > p[(size_t) k - 1] ? 1 : -1;
        const double r = std::sqrt (p[(size_t) (k + s)] / p[(size_t) k]), d = std::clamp ((2 * r - 1) / (r + 1), 0.0, 0.5);
        const double pd = juce::MathConstants<double>::pi * d, sinc = d < 1e-9 ? 1.0 : std::sin (pd) / pd;
        // |X| = A/2 * N/2 * sinc(d) / (1 - d^2)
        const double X = std::sqrt (p[(size_t) k] / norm);
        f = (k + s * d) * fs / N; db = 20 * std::log10 (4.0 * X / N * (1 - d * d) / sinc + 1e-15);
        return true;
    }
};

struct Hit { double f = 0; float before = 0, after = 0; };
struct PairInfo { juce::uint64 a = 0, b = 0; juce::String an, bn; std::vector<Hit> hits; bool own = false; float worst() const { float w = 0; for (auto& h : hits) w = std::max (w, h.before); return w; } };

constexpr int kPts = 480, kStrip = 44, kConfBands = 55;
struct Frame
{
    std::array<float, kPts> line, hold, key;                  // dB
    std::array<float, kConfBands> conf {};                    // conflict per band for this track, 0..1
    std::array<float, kStrip> side {}, corr {}, lev {};       // side share 0..1, correlation -1..1, level dB
    double peakF = 0, peakDb = -120; bool hasPeak = false, hasKey = false;
    std::vector<PairInfo> pairs;
    Frame() { line.fill (-120); hold.fill (-120); key.fill (-120); }
};
inline double confF (int i) { return 28.0 * std::pow (2.0, i / 6.0); }
}
