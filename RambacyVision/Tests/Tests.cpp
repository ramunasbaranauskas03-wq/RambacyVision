#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <iostream>
#include <random>
using namespace rb;
static int fails = 0;
static void check (const char* n, double v, double lim, const char* unit) { const bool ok = std::abs (v) <= lim; if (! ok) ++fails; printf ("%-62s %12.6f %-6s limit %-8g %s\n", n, v, unit, lim, ok ? "PASS" : "FAIL"); }
static double FS = 48000; static const double PI = juce::MathConstants<double>::pi;
using Buf = juce::AudioBuffer<float>;
struct Inst
{
    VisionProcessor p; juce::MidiBuffer m;
    Inst() { p.setNonRealtime (true); p.enableAllBuses(); p.setPlayConfigDetails (4, 2, FS, 512); p.prepareToPlay (FS, 512); }
    void set (const juce::String& id, float v) { auto* q = p.apvts.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (v)); }
    template <class G> void run (int n, G g, Buf* out = nullptr) { static long t0 = 0; juce::ignoreUnused (t0); Buf b (4, 512); for (int i = 0; i < n; i += 512) { b.clear(); for (int k = 0; k < 512; ++k) { auto [l, r] = g (t++); b.setSample (0, k, (float) l); b.setSample (1, k, (float) r); } p.processBlock (b, m); if (out) for (int c = 0; c < 2; ++c) for (int k = 0; k < 512 && i + k < out->getNumSamples(); ++k) out->setSample (c, i + k, b.getSample (c, k)); } }
    long t = 0;
};
// ---- demo material ----
static double kick (double t, double bpm) { const double b = std::fmod (t, 60 / bpm), ph = 2 * PI * (52 * b + 110 * 0.03 * (1 - std::exp (-b / 0.03))); return 0.85 * std::sin (ph) * std::exp (-b / 0.16) + 0.25 * std::sin (2 * PI * 3100 * b) * std::exp (-b / 0.004); }
static double bass (double t, double bpm, bool off) { const double bt = 60 / bpm, p = std::fmod (t, bt); double e = off ? (p > bt * 0.5 ? std::exp (-(p - bt * 0.5) / 0.12) * std::min (1.0, (p - bt * 0.5) / 0.004) * std::min (1.0, (bt - p) / 0.01) : 0) : 0.8; double s = 0; for (int h = 1; h < 14; ++h) s += std::sin (2 * PI * 55 * h * t) / std::pow (h, 1.35); return 0.42 * e * s; }
static std::pair<double, double> synth (double t)
{
    static std::mt19937 r (3); static std::uniform_real_distribution<double> d (-1, 1); static double n1 = 0, n2 = 0, n3 = 0, n4 = 0; double l = 0, q = 0; int k = 0;
    for (double f : { 220., 261.63, 329.63, 440., 659.26, 880. }) { ++k; for (int h = 1; h < 12; ++h) { const double a = 0.05 / std::pow (h, 1.05) * (0.7 + 0.3 * std::sin (t * 1.7 + k + h)); l += a * std::sin (2 * PI * f * 1.002 * h * t + k); q += a * std::sin (2 * PI * f * 0.998 * h * t + k * 1.4); } }
    const double bp = std::fmod (t + 0.117, 60 / 126.0 / 2), en = std::exp (-bp / 0.05); const double a = d (r), b = d (r), c = d (r); const double hl = a * 0.7 + c * 0.7 - n1, hr = b * 0.7 + c * 0.7 - n2; n1 = a * 0.7 + c * 0.7; n2 = b * 0.7 + c * 0.7; juce::ignoreUnused (n3, n4);
    return { l + 0.05 * hl * en, q + 0.05 * hr * en };
}
static void shot (VisionProcessor& p, const char* file, std::function<void()> feed, int frames, float scale = 2)
{
    std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor()); 
    p.setNonRealtime (false); for (int i = 0; i < frames; ++i) { feed(); juce::MessageManager::getInstance()->runDispatchLoopUntil (14); }
    auto im = e->createComponentSnapshot (e->getLocalBounds(), true, scale); juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (file)); f.deleteFile(); juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (im, o);
}
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui; if (argc > 2) FS = atof (argv[2]); printf ("=== sample rate %.0f\n", FS); std::mt19937 rng (7); std::uniform_real_distribution<double> U (0, 1);
    puts ("--- EQ");
    {   // flat = bit identical
        Inst a; Buf o (2, 48000 / 512 * 512); std::vector<float> in; a.run (o.getNumSamples(), [&] (long) { const double l = U (rng) * 2 - 1, r = U (rng) * 2 - 1; in.push_back ((float) l); in.push_back ((float) r); return std::make_pair (l, r); }, &o);
        double d = 0; for (int i = 0; i < o.getNumSamples(); ++i) d = std::max ({ d, (double) std::abs (o.getSample (0, i) - in[(size_t) i * 2]), (double) std::abs (o.getSample (1, i) - in[(size_t) i * 2 + 1]) }); check ("Flat setting: difference between input and output", d, 0, "");
    }
    for (int type : { (int) eq::Bell, (int) eq::LowShelf, (int) eq::HighShelf })
    {
        double w1 = 0, w2 = 0, wn = 0; for (double f : { 30., 60., 120., 500., 1000., 3000., 6000., 10000., 14000. }) for (double g : { -12., -6., -3., 3., 6., 12. }) for (double q : { 0.5, 0.71, 1., 2., 5., 10. })
        { if (type != eq::Bell && q > 1.1) continue; auto d = eq::design (type, FS, f, g, q, 1); eq::refineDesign (type, FS, f, g, q, 1, d); for (int i = 0; i < 300; ++i) { const double x = xToF (i / 299.0), e = std::abs (eq::designMagDb (d, FS, x) - eq::analogMagDb (type, f, g, q, 1, x)); if (f <= 1000 && x < 10000) w1 = std::max (w1, e); w2 = std::max (w2, e); if (f <= 6000) wn = std::max (wn, e); } }
        const char* nm = type == eq::Bell ? "Bell" : type == eq::LowShelf ? "Low shelf" : "High shelf";
        check ((juce::String (nm) + " vs analog, bands to 1 kHz, 20 Hz-10 kHz, worst").toRawUTF8(), w1, 0.01, "dB"); check ((juce::String (nm) + " vs analog, bands to 6 kHz, 20 Hz-20 kHz, worst").toRawUTF8(), wn, 0.05, "dB"); check ((juce::String (nm) + " vs analog, bands to 14 kHz, 20 Hz-20 kHz, worst").toRawUTF8(), w2, 0.05, "dB");
    }
    { eq::Design d; const double t = juce::Time::getMillisecondCounterHiRes(); for (int i = 0; i < 200; ++i) eq::refineDesign (eq::Bell, FS, 100 + i * 80, 5, 1, 1, d); printf ("    one fit takes %.2f ms\n", (juce::Time::getMillisecondCounterHiRes() - t) / 200); }
    {   // measured through the running plugin
        double worst = 0; for (double f : { 41.2, 97.0, 440.0, 1000.0, 5000.0, 12000.0 }) { Inst a; a.set ("b1_f", (float) f); a.set ("b1_g", -7.5f); a.set ("b1_q", 2.3f); a.set ("b1_on", 1); double re = 0, im = 0; Buf o (2, 96256); a.run (o.getNumSamples(), [&] (long t) { const double s = 0.25 * std::sin (2 * PI * f * t / FS); return std::make_pair (s, s); }, &o); const int n = (int) std::round (std::floor (0.9 * f) * FS / f); for (int i = 0; i < n; ++i) { const int k = o.getNumSamples() - n + i; re += o.getSample (0, k) * std::cos (2 * PI * f * k / FS); im += o.getSample (0, k) * std::sin (2 * PI * f * k / FS); } const auto g = a.p.bandParams (0); worst = std::max (worst, std::abs (20 * std::log10 (2 * std::hypot (re, im) / n / 0.25) - g.g)); }
        check ("Bell -7.5 dB measured on real audio at centre, worst", worst, 0.01, "dB");
    }
    {   // width never changes the mono sum
        Inst a; a.set ("w_low", 20); a.set ("w_mid", 130); a.set ("w_high", 180); a.set ("mono", 120); Buf o (2, 48128); std::vector<double> m; a.run (o.getNumSamples(), [&] (long) { const float l = (float) (U (rng) - .5), r = (float) (U (rng) - .5); m.push_back (0.5 * ((double) l + r)); return std::make_pair ((double) l, (double) r); }, &o); double d = 0; for (int i = 0; i < o.getNumSamples(); ++i) d = std::max (d, std::abs (0.5 * ((double) o.getSample (0, i) + o.getSample (1, i)) - m[(size_t) i])); check ("Width + mono-below: change of the mono sum (peak)", 20 * std::log10 (d + 1e-15) < -130 ? 0 : d, 0, ""); printf ("    residual %.1f dBFS\n", 20 * std::log10 (d + 1e-15));
        for (double f : { 35.0, 900.0, 15000.0 }) { Inst b; b.set ("w_low", 20); b.set ("w_mid", 130); b.set ("w_high", 180); Buf q (2, 48128); b.run (q.getNumSamples(), [&] (long t) { const double s = 0.2 * std::sin (2 * PI * f * t / FS); return std::make_pair (s, -s); }, &q); printf ("    side gain %7.0f Hz: %.3f\n", f, q.getRMSLevel (0, 24064, 24064) / (0.2 / std::sqrt (2.0))); }
    }
    puts ("--- Spectrum");
    {
        double wf = 0, wc = 0, wl = 0, wb = 0; for (int k = 0; k < 40; ++k) { Inst a; ++a.p.editors; const double f = 25 * std::pow (18000 / 25., U (rng)), db = -3 - 50 * U (rng), A = std::pow (10, db / 20), ph = U (rng) * 6; a.run (70144, [&] (long t) { const double s = A * std::sin (2 * PI * f * t / FS + ph); return std::make_pair (s, s); }); for (int i = 0; i < 60; ++i) a.p.analyse (0.05); const auto r = a.p.frame(); wf = std::max (wf, std::abs (r.peakF - f)); wc = std::max (wc, std::abs (1200 * std::log2 (r.peakF / f))); wl = std::max (wl, std::abs (r.peakDb - db)); wb = std::max (wb, std::abs (*std::max_element (r.line.begin(), r.line.end()) - db)); --a.p.editors; }
        check ("Peak frequency, 40 random sines 25 Hz-18 kHz, worst", wf, 0.05, "Hz"); check ("Peak pitch, worst", wc, 1.0, "cent"); check ("Peak level, worst", wl, 0.02, "dB"); check ("Spectrum curve top vs true level, worst", wb, 0.05, "dB");
    }
    puts ("--- VU");
    {
        meter::Vu v; v.prepare (FS); double at = 0, mx = 0; for (int i = 0; i < 96000; ++i) { v.process (std::sin (2 * PI * 1000 * i / FS)); if (at == 0 && v.value() >= 0.99) at = i / FS; mx = std::max (mx, v.value()); } check ("VU rise to 99 %: deviation from 300 ms", at * 1000 - 300, 10, "ms"); check ("VU overshoot: deviation from 1.25 %", (mx - 1) * 100 - 1.25, 0.25, "%"); check ("VU steady reading of a 0 dBFS sine", 20 * std::log10 (v.value()), 0.02, "dB");
        meter::Vu q; q.prepare (FS); for (int i = 0; i < 96000; ++i) q.process (0.1 * std::sin (2 * PI * 50 * i / FS)); check ("VU 50 Hz sine at -20 dBFS", 20 * std::log10 (q.value()) + 20, 0.05, "dB");
    }
    puts ("--- Loudness (EBU Tech 3341 style signals)");
    {
        auto sine = [] (std::initializer_list<std::pair<double, double>> seg, double f = 1000) { auto m = std::make_unique<meter::LoudnessMeter>(); m->prepare (FS); long t = 0; std::vector<float> b (480); for (auto [db, sec] : seg) for (int i = 0; i < sec * 100; ++i) { for (auto& x : b) x = (float) (std::pow (10, db / 20) * std::sin (2 * PI * f * t++ / FS)); m->process (b.data(), b.data(), 480); } return m; };
        auto a = sine ({ { -23, 20 } }); check ("Stereo 1 kHz -23 dBFS: integrated", a->integrated() + 23, 0.1, "LU"); check ("   momentary", a->momentary() + 23, 0.1, "LU"); check ("   short-term", a->shortTerm() + 23, 0.1, "LU");
        auto b = sine ({ { -36, 10 }, { -23, 60 }, { -36, 10 } }); check ("Gating test -36/-23/-36: integrated", b->integrated() + 23, 0.1, "LU"); auto c = sine ({ { -72, 10 }, { -36, 10 }, { -23, 60 }, { -36, 10 }, { -72, 10 } }); check ("Gating test -72/-36/-23/-36/-72: integrated", c->integrated() + 23, 0.1, "LU");
        double wt = 0; for (double f : { 997., 6000., 12000., 15000., 18000. }) { meter::TruePeak t; t.prepare (FS); float m = 0; for (int i = 0; i < 48000; ++i) { const float s = (float) (0.5 * std::sin (2 * PI * f * i / FS + PI / 4) * std::min (1.0, i / 4800.0)); m = std::max (m, t.process (s, s)); } wt = std::max (wt, std::abs (20 * std::log10 (m / 0.5))); } check ("True peak to 18 kHz (45 deg phase), worst", wt, 0.1, "dB");
    }
    puts ("--- Kick / bass clash");
    auto scene = [] (bool off, bool au, float& before, float& after, double& f, bool fix)
    {
        Inst k, b; k.set ("role", 1); b.set ("role", 2); b.set ("auto_on", au); b.set ("auto_depth", 12); ++b.p.editors; before = after = 0; f = 0; float n = 0;
        for (int i = 0; i < 300; ++i) { if (fix && i == 150) printf ("    FIX button set %d band(s)\n", b.p.fixConflicts()); k.run (1536, [] (long t) { const double s = kick (t / FS, 126); return std::make_pair (s, s); }); b.run (1536, [off] (long t) { const double s = bass (t / FS, 126, off); return std::make_pair (s, s); }); b.p.analyse (0.032); if (i > 200) { const auto r = b.p.frame(); for (auto& q : r.pairs) if (! q.hits.empty()) { before += q.hits[0].before; after += q.hits[0].after; f = q.hits[0].f; } ++n; } }
        before /= n; after /= n; --b.p.editors;
    };
    { float b, a; double f; scene (false, false, b, a, f, false); printf ("    sustained bass over kick:      clash %.0f%% at %.2f Hz\n", b * 100, f); check ("Clash found on the 55 Hz bass note", f - 55, 2.5, "Hz"); if (b < 0.5) { ++fails; puts ("FAIL not detected"); }
      scene (false, true, b, a, f, false); printf ("    AUTO UNMASK 12 dB:             %.0f%% -> %.0f%%\n", b * 100, a * 100); if (a > b * 0.75) { ++fails; puts ("FAIL no improvement"); }
      scene (false, false, b, a, f, true); printf ("    after FIX THIS TRACK:          %.0f%% -> %.0f%%\n", b * 100, a * 100); if (a > b * 0.8) { ++fails; puts ("FAIL no improvement"); }
      scene (true, false, b, a, f, false); printf ("    bass between the kicks:        clash %.0f%%\n", b * 100); if (b > 0.3) { ++fails; puts ("FAIL false alarm"); } }
    {   // stability + speed under wild automation
        Inst a; for (int i = 0; i < kBands; ++i) a.set ("b" + juce::String (i + 1) + "_on", 1); double mx = 0; const double t0 = juce::Time::getMillisecondCounterHiRes(); Buf o (2, 512); for (int k = 0; k < 1500; ++k) { for (int i = 0; i < kBands; ++i) { const auto b = "b" + juce::String (i + 1) + "_"; a.set (b + "f", (float) xToF (U (rng))); a.set (b + "g", (float) (U (rng) * 24 - 12)); a.set (b + "q", (float) (0.3 + 6 * U (rng))); if (k % 40 == i) { a.set (b + "type", (float) (int) (U (rng) * 7.99)); a.set (b + "slope", (float) (int) (U (rng) * 7.99)); a.set (b + "chan", (float) (int) (U (rng) * 4.99)); } } a.run (512, [&] (long) { return std::make_pair (0.2 * (U (rng) - .5), 0.2 * (U (rng) - .5)); }, &o); mx = std::max (mx, (double) o.getMagnitude (0, 512)); } const double el = juce::Time::getMillisecondCounterHiRes() - t0; if (! (mx < 1000)) { ++fails; puts ("FAIL unstable"); } printf ("Wild automation, 8 bands: peak %.2f, CPU %.1f %% of real time\n", mx, el / (1500 * 512 / FS * 10));
        Inst s; for (int i = 0; i < kBands; ++i) { s.set ("b" + juce::String (i + 1) + "_g", 3); s.set ("b" + juce::String (i + 1) + "_on", 1); } const double t1 = juce::Time::getMillisecondCounterHiRes(); s.run (480000, [&] (long t) { const double q = 0.1 * std::sin (t * 0.05); return std::make_pair (q, q); }); printf ("Static, 8 bands: CPU %.2f %% of real time\n", (juce::Time::getMillisecondCounterHiRes() - t1) / 100);
    }
    {   // state round trip
        Inst a, b; a.set ("b3_g", 4.25f); a.set ("role", 2); a.p.keyUid = 1; juce::MemoryBlock m; a.p.getStateInformation (m); b.p.setStateInformation (m.getData(), (int) m.getSize()); if (std::abs (b.p.bandParams (2).g - 4.25) > 1e-4 || b.p.keyUid != 1 || b.p.myUid() == a.p.myUid()) { ++fails; puts ("FAIL state"); } else puts ("Save / recall, duplicated track keeps own identity: PASS");
    }
    {   // floating strip: opens, survives without an editor, comes back with the project at the same place, closes
        auto spin = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (120); }; juce::MemoryBlock m; Inst a; bool ok = a.p.stripComponent() == nullptr; a.p.showStrip (true); ok &= a.p.stripOpen() && a.p.editors == 1; a.p.stripComponent()->setBounds (40, 60, 900, 120); spin(); a.p.getStateInformation (m);
        { Inst b; b.p.setStateInformation (m.getData(), (int) m.getSize()); spin(); ok &= b.p.stripOpen() && b.p.stripComponent()->getBounds() == juce::Rectangle<int> (40, 60, 900, 120); }
        a.p.showStrip (false); ok &= a.p.editors == 0; Inst c; c.p.getStateInformation (m); { Inst d; d.p.setStateInformation (m.getData(), (int) m.getSize()); } spin(); if (! ok) ++fails; printf ("Strip opens, is recalled at the same place, closes: %s\n", ok ? "PASS" : "FAIL");
    }
    printf ("\n%d failure(s)\n", fails);
    if (argc > 1 && argv[1][0] == 's')
    {
        Inst k, b, s; k.set ("role", 1); b.set ("role", 2); s.set ("role", 9);
        b.set ("auto_on", 1); b.set ("auto_depth", 9); b.set ("b1_type", 3); b.set ("b1_f", 28); b.set ("b1_slope", 3); b.set ("b1_q", .71f); b.set ("b1_on", 1); b.set ("b3_f", 240); b.set ("b3_g", -3.5f); b.set ("b3_q", 1.3f); b.set ("b3_on", 1); b.set ("b5_f", 1100); b.set ("b5_g", 2.5f); b.set ("b5_on", 1); b.set ("mono", 120);
        auto feed = [&] { k.run (1024, [] (long t) { const double q = kick (t / FS, 126); return std::make_pair (q, q); }); b.run (1024, [] (long t) { const double q = bass (t / FS, 126, false); return std::make_pair (q, q); }); s.run (1024, [] (long t) { return synth (t / FS); }); };
        shot (b.p, "shot_bass.png", feed, 330);
        Inst m; m.set ("role", 15); auto mix = [&] { feed(); m.run (1024, [] (long t) { const double T = t / FS, q = 0.5 * kick (T, 126) + 0.35 * bass (T, 126, false); auto y = synth (T); return std::make_pair (q + 0.6 * y.first, q + 0.6 * y.second); }); };
        shot (m.p, "shot_master.png", mix, 330);
        m.p.showStrip (true); auto* st = m.p.stripComponent(); int no = 0;
        for (auto z : { juce::Rectangle<int> (0, 850, 1728, 150), { 0, 900, 1280, 100 }, { 100, 700, 760, 150 } }) { st->setBounds (z); for (int i = 0; i < 90; ++i) { mix(); juce::MessageManager::getInstance()->runDispatchLoopUntil (14); } auto im = st->createComponentSnapshot (st->getLocalBounds(), true, 2); juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile ("strip" + juce::String (no++) + ".png")); f.deleteFile(); juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (im, o); }
        m.p.showStrip (false); Inst e; shot (e.p, "shot_empty.png", [&] { e.run (1024, [] (long) { return std::make_pair (0., 0.); }); }, 20, 1);
    }
    return fails;
}
