#include "PluginProcessor.h"
#include "PluginEditor.h"
using namespace rb;
using APVTS = juce::AudioProcessorValueTreeState;

APVTS::ParameterLayout VisionProcessor::layout()
{
    APVTS::ParameterLayout l;
    auto pid = [] (const juce::String& s) { return juce::ParameterID (s, 1); };
    auto fl = [&] (const juce::String& id, const juce::String& nm, float a, float b, float def, float centre, int dec, const juce::String& unit)
    {
        juce::NormalisableRange<float> r (a, b); if (centre > a && centre < b && centre != 0) r.setSkewForCentre (centre);
        l.add (std::make_unique<juce::AudioParameterFloat> (pid (id), nm, r, def, juce::AudioParameterFloatAttributes().withLabel (unit)
            .withStringFromValueFunction ([dec, unit, id] (float v, int) { if (id == "mono" && v <= 20.5f) return juce::String ("Off"); return (unit == "Hz" && v >= 1000 ? juce::String (v / 1000, 2) + " kHz" : juce::String (v, unit == "Hz" && v >= 100 ? 0 : dec) + (unit.isEmpty() ? "" : " " + unit)); })
            .withValueFromStringFunction ([unit] (const juce::String& s) { float v = s.getFloatValue(); if (unit == "Hz" && s.containsIgnoreCase ("k")) v *= 1000; return v; })));
    };
    auto ch = [&] (const juce::String& id, const juce::String& nm, const juce::StringArray& c, int def) { l.add (std::make_unique<juce::AudioParameterChoice> (pid (id), nm, c, def)); };
    auto bo = [&] (const juce::String& id, const juce::String& nm, bool def) { l.add (std::make_unique<juce::AudioParameterBool> (pid (id), nm, def)); };

    static const float f0[] { 30, 60, 120, 300, 800, 2500, 6000, 12000 };
    for (int i = 0; i < kBands; ++i)
    {
        const auto b = "b" + juce::String (i + 1) + "_", n = "Band " + juce::String (i + 1) + " ";
        bo (b + "on", n + "On", false);
        ch (b + "type", n + "Type", { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Notch", "Band Pass", "Tilt" }, 0);
        fl (b + "f", n + "Freq", 20, 20000, f0[i], 632.5f, 1, "Hz");
        fl (b + "g", n + "Gain", -24, 24, 0, 0, 2, "dB");
        fl (b + "q", n + "Q", 0.1f, 30, 1, 1.5f, 2, "");
        ch (b + "slope", n + "Slope", { "6", "12", "18", "24", "36", "48", "72", "96" }, 1);
        ch (b + "chan", n + "Channel", { "Stereo", "Mid", "Side", "Left", "Right" }, 0);
        fl (b + "duck", n + "Duck", -24, 0, 0, 0, 1, "dB");
    }
    bo ("eq_on", "EQ On", true);
    fl ("in", "Input", -24, 24, 0, 0, 2, "dB"); fl ("out", "Output", -24, 24, 0, 0, 2, "dB");
    ch ("mon", "Listen", { "Stereo", "Mono", "Side", "Left", "Right" }, 0);
    fl ("w_low", "Width Low", 0, 200, 100, 0, 0, "%"); fl ("w_mid", "Width Mid", 0, 200, 100, 0, 0, "%"); fl ("w_high", "Width High", 0, 200, 100, 0, 0, "%");
    fl ("mono", "Mono Below", 20, 500, 20, 110, 0, "Hz");
    fl ("x1", "Width Split Low", 80, 1000, 250, 250, 0, "Hz"); fl ("x2", "Width Split High", 1500, 12000, 4000, 4000, 0, "Hz");
    bo ("auto_on", "Auto Unmask", false);
    fl ("auto_depth", "Unmask Depth", 1, 18, 6, 0, 1, "dB"); fl ("auto_rel", "Unmask Release", 20, 400, 90, 110, 0, "ms");
    ch ("role", "Instrument", kRoles, 0);
    ch ("vu_ref", "VU Reference", { "-24", "-20", "-18", "-16", "-14", "-12", "-10", "-8", "-6" }, 4);
    ch ("vu_mode", "VU Mode", { "L / R", "M / S" }, 0);
    ch ("tilt", "Spectrum Tilt", { "0 dB", "3 dB", "4.5 dB" }, 2);
    ch ("speed", "Spectrum Speed", { "Slow", "Medium", "Fast" }, 1);
    return l;
}

VisionProcessor::VisionProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true).withOutput ("Output", juce::AudioChannelSet::stereo(), true).withInput ("Sidechain", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "VISION", layout())
{
    auto g = [this] (const juce::String& id) { return apvts.getRawParameterValue (id); };
    for (int i = 0; i < kBands; ++i) { const auto b = "b" + juce::String (i + 1) + "_"; bp[i] = { g (b + "on"), g (b + "type"), g (b + "f"), g (b + "g"), g (b + "q"), g (b + "slope"), g (b + "chan"), g (b + "duck") }; }
    eqOn = g ("eq_on"); inG = g ("in"); outG = g ("out"); mon = g ("mon"); vuRef = g ("vu_ref"); vuMode = g ("vu_mode"); autoOn = g ("auto_on"); autoDepthP = g ("auto_depth"); autoRel = g ("auto_rel");
    wl = g ("w_low"); wm = g ("w_mid"); wh = g ("w_high"); monoB = g ("mono"); x1 = g ("x1"); x2 = g ("x2"); roleP = g ("role"); speedP = g ("speed");
    slot = Hub::get().acquire (((juce::uint64) juce::Random::getSystemRandom().nextInt64() & 0x3fffffffffffffffULL) | 16);
    worker->addTimeSliceClient (this);
}

VisionProcessor::~VisionProcessor()
{
    if (strip != nullptr) { const juce::MessageManagerLock mm; strip.reset(); }
    worker->removeTimeSliceClient (this);
    Hub::get().release (slot);
}

bool VisionProcessor::isBusesLayoutSupported (const BusesLayout& b) const
{
    const auto o = b.getMainOutputChannelSet();
    if (o != b.getMainInputChannelSet() || (o != juce::AudioChannelSet::stereo() && o != juce::AudioChannelSet::mono())) return false;
    const auto sc = b.getChannelSet (true, 1);
    return sc.isDisabled() || sc == juce::AudioChannelSet::mono() || sc == juce::AudioChannelSet::stereo();
}

eq::BandP VisionProcessor::bandParams (int i) const
{
    auto& b = bp[i];
    return { b.on->load() > 0.5f, (int) b.type->load(), b.f->load(), b.g->load(), b.q->load(), (int) b.slope->load(), (int) b.chan->load(), b.duck->load() };
}
eq::WidthP VisionProcessor::widthParams() const { return { wl->load() * 0.01, wm->load() * 0.01, wh->load() * 0.01, x1->load(), x2->load(), monoB->load() }; }

void VisionProcessor::prepareToPlay (double rate, int)
{
    sr = rate;
    for (auto& b : band) b.prepare (rate);
    for (auto& b : autoBand) b.prepare (rate);
    width.prepare (rate); loud.prepare (rate); for (auto& v : vuM) v.prepare (rate);
    gIn = juce::Decibels::decibelsToGain ((double) inG->load(), -200.0); gOut = juce::Decibels::decibelsToGain ((double) outG->load(), -200.0);
    cLL = cRR = cLR = rl = rr = 0; pkL = pkR = 0;
    for (auto& s : seen) s = {};
}

// the "other" signal that EQ bands duck to: sidechain, one linked track, or the sum of all linked tracks
void VisionProcessor::fillKey (int n, const float* scL, const float* scR) noexcept
{
    std::fill (key, key + n, 0.0f);
    const auto src = keyUid.load();
    if (src == 1) { if (scL != nullptr) for (int i = 0; i < n; ++i) key[i] = 0.5f * (scL[i] + scR[i]); return; }
    auto& hub = Hub::get();
    for (int s = 0; s < Hub::kSlots; ++s)
    {
        auto& o = hub.slots[(size_t) s];
        if (! o.used.load (std::memory_order_acquire) || &o == slot) continue;
        const int role = o.role.load();
        if (src == 0 ? (role == kRoleMaster || role == kRoleReference) : o.uid.load() != src) continue;
        auto* r = o.ring.load(); if (r == nullptr) continue;
        const auto w = r->written.load (std::memory_order_acquire);
        auto& q = seen[s];
        if (w == q.pos) ++q.stale; else { q.stale = 0; q.pos = w; }
        if (q.stale > 2 || w < n) continue;                        // the other track stopped -> silence, not a frozen loop
        r->read (tmp, n, w);
        for (int i = 0; i < n; ++i) key[i] += tmp[i];
    }
}

void VisionProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals nd;
    auto main = getBusBuffer (buffer, true, 0);
    const int n = main.getNumSamples(), ch = main.getNumChannels();
    if (ch == 0 || n == 0) return;
    const float* scL = nullptr, *scR = nullptr; bool sc = false;
    if (getBusCount (true) > 1 && getBus (true, 1)->isEnabled())
    {
        auto s = getBusBuffer (buffer, true, 1);
        if (s.getNumChannels() > 0) { scL = s.getReadPointer (0); scR = s.getReadPointer (s.getNumChannels() > 1 ? 1 : 0); sc = s.getMagnitude (0, n) > 1e-6f; }
    }
    scPresent = sc;
    if (slot != nullptr) slot->role = (int) roleP->load();
    if (resetMeters.exchange (false)) loud.reset();

    float mr[kChunk];
    for (int p = 0; p < n; p += kChunk)
    {
        const int m = std::min (kChunk, n - p);
        float* L = main.getWritePointer (0, p); float* R = ch > 1 ? main.getWritePointer (1, p) : mr;
        if (ch < 2) std::copy (L, L + m, mr);
        processChunk (L, R, scL != nullptr ? scL + p : nullptr, scR != nullptr ? scR + p : nullptr, m);
    }
}

void VisionProcessor::processChunk (float* L, float* R, const float* scL, const float* scR, int n) noexcept
{
    const double rate = sr.load();
    for (int i = 0; i < n; ++i) { dl[i] = L[i]; dr[i] = R[i]; }
    auto gain = [&] (double& g, float db)
    {
        const double t = db == 0.0f ? 1.0 : std::pow (10.0, db / 20.0);
        if (g == t) { if (g != 1.0) for (int i = 0; i < n; ++i) { dl[i] *= g; dr[i] *= g; } return; }
        const double a = eq::tau (0.01, rate);
        for (int i = 0; i < n; ++i) { g += a * (t - g); dl[i] *= g; dr[i] *= g; }
        if (std::abs (g - t) < 1e-6) g = t;
    };
    gain (gIn, inG->load());
    for (int i = 0; i < n; ++i) own[i] = (float) (0.5 * (dl[i] + dr[i]));
    ring.pre.write (own, n);

    const bool on = eqOn->load() > 0.5f, au = autoOn->load() > 0.5f;
    bool needKey = au;
    eq::BandP p[kBands];
    for (int i = 0; i < kBands; ++i) { p[i] = bandParams (i); p[i].on = p[i].on && on; needKey |= p[i].on && p[i].duck != 0; }
    if (needKey) fillKey (n, scL, scR);
    const double rel = autoRel->load() * 0.001;
    if (isNonRealtime()) refineBands();                             // exports: fitted immediately, always identical
    if (fineSeq.load() != fineSeen) { const juce::SpinLock::ScopedTryLockType sl (fineLock); if (sl.isLocked()) { fineSeen = fineSeq.load(); for (int i = 0; i < kBands; ++i) fineAudio[i] = fineShared[i]; } }
    for (int i = 0; i < kBands; ++i)
    {
        band[i].setTarget (p[i]); band[i].setRefined (&fineAudio[i]); band[i].setRelease (rel); band[i].process (dl, dr, n, needKey ? key : nullptr, own);
        bandDuck[i].store ((float) (p[i].on ? band[i].duckNow() : 0.0), std::memory_order_relaxed);
    }
    for (int i = 0; i < kAuto; ++i)
    {
        const bool act = au && on && autos[i].on.load();
        autoBand[i].setTarget ({ act, eq::Bell, autos[i].f.load(), 0, 2.0, 1, eq::Stereo, -(double) autoDepthP->load() });
        autoBand[i].setRelease (rel); autoBand[i].process (dl, dr, n, needKey ? key : nullptr, own);
        autoDuck[i].store ((float) (act ? autoBand[i].duckNow() : 0.0), std::memory_order_relaxed);
    }
    width.set (widthParams()); width.process (dl, dr, n);
    gain (gOut, outG->load());
    for (int i = 0; i < n; ++i) { L[i] = (float) dl[i]; R[i] = (float) dr[i]; mono[i] = 0.5f * (L[i] + R[i]); }

    // ---- metering: always the processed stereo signal, independent of the listen mode ----
    ring.l.write (L, n); ring.r.write (R, n);
    if (slot != nullptr) if (auto* r = slot->ring.load()) r->write (mono, n);
    loud.process (L, R, n);
    const bool ms = vuMode->load() > 0.5f;
    const double ca = eq::tau (0.15, rate), ra = eq::tau (0.3, rate); const float pd = (float) std::exp (-1.0 / (0.6 * rate));
    for (int i = 0; i < n; ++i)
    {
        const double l = L[i], r = R[i];
        vuM[0].process (ms ? 0.5 * (l + r) : l); vuM[1].process (ms ? 0.5 * (l - r) : r);
        cLL += ca * (l * l - cLL); cRR += ca * (r * r - cRR); cLR += ca * (l * r - cLR);
        rl += ra * (l * l - rl); rr += ra * (r * r - rr);
        pkL = std::max (std::abs (L[i]), pkL * pd); pkR = std::max (std::abs (R[i]), pkR * pd);
    }
    const auto rx = std::memory_order_relaxed;
    vu[0].store (vuM[0].value(), rx); vu[1].store (vuM[1].value(), rx);
    const double den = std::sqrt (cLL * cRR);
    correlation.store (den > 1e-10 ? (float) std::clamp (cLR / den, -1.0, 1.0) : (cLL + cRR > 1e-9 ? 0.0f : 1.0f), rx);
    balance.store (cLL + cRR > 1e-9 ? (float) ((cRR - cLL) / (cLL + cRR)) : 0.0f, rx);
    rmsL.store ((float) std::sqrt (rl), rx); rmsR.store ((float) std::sqrt (rr), rx); peakL.store (pkL, rx); peakR.store (pkR, rx);
    mom.store (loud.momentary(), rx); sht.store (loud.shortTerm(), rx); integ.store (loud.integrated(), rx); lra.store (loud.range(), rx); tpMax.store (loud.truePeakMax(), rx);

    // ---- listen mode ----
    static const double M[5][4] { { 1, 0, 0, 1 }, { .5, .5, .5, .5 }, { .5, -.5, .5, -.5 }, { 1, 0, 1, 0 }, { 0, 1, 0, 1 } };
    const auto* t = M[juce::jlimit (0, 4, (int) mon->load())];
    if (m00 != t[0] || m01 != t[1] || m10 != t[2] || m11 != t[3])
    {
        const double a = eq::tau (0.004, rate);
        for (int i = 0; i < n; ++i)
        {
            m00 += a * (t[0] - m00); m01 += a * (t[1] - m01); m10 += a * (t[2] - m10); m11 += a * (t[3] - m11);
            const double l = L[i], r = R[i]; L[i] = (float) (m00 * l + m01 * r); R[i] = (float) (m10 * l + m11 * r);
        }
        if (std::abs (m00 - t[0]) + std::abs (m01 - t[1]) + std::abs (m10 - t[2]) + std::abs (m11 - t[3]) < 1e-6) { m00 = t[0]; m01 = t[1]; m10 = t[2]; m11 = t[3]; }
    }
    else if (t != M[0]) for (int i = 0; i < n; ++i) { const double l = L[i], r = R[i]; L[i] = (float) (m00 * l + m01 * r); R[i] = (float) (m10 * l + m11 * r); }
}

// =====================================================================================
//  analysis thread
// =====================================================================================
void VisionProcessor::refineBands()
{
    const double f = sr.load(); if (f != lastFitFs) { lastFitFs = f; for (auto& b : lastFit) b.type = -1; }
    for (int i = 0; i < kBands; ++i)
    {
        const auto b = bandParams (i); if (! b.on || b.duck != 0 || b.g == 0 || ! eq::refinable (b.type, b.slope) || eq::sameShape (b, lastFit[i])) continue;
        lastFit[i] = b; eq::Refined r; r.key = b; r.fs = f; r.valid = eq::refineDesign (b.type, f, b.f, b.g, b.q, b.slope, r.d);
        const juce::SpinLock::ScopedLockType sl (fineLock); fineShared[i] = r; ++fineSeq;
    }
}

int VisionProcessor::useTimeSlice()
{
    if (! isNonRealtime()) refineBands();
    const bool ed = editors.load() > 0, au = autoOn->load() > 0.5f;
    if (! ed && ! au) { lastT = 0; return 60; }
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double dt = lastT > 0 ? juce::jlimit (0.001, 0.25, now - lastT) : 0.03; lastT = now;
    if (! isNonRealtime()) analyse (dt);                            // exports keep the last learned conflict frequencies
    return ed ? 14 : 45;
}

void VisionProcessor::prepareAnalysis (double f)
{
    anFs = f; const int m = f > 150000 ? 2 : f > 75000 ? 1 : 0;
    fA = std::make_unique<DualFFT> (14 + m); fB = std::make_unique<DualFFT> (12 + m); fC = std::make_unique<DualFFT> (11 + m); fS = std::make_unique<DualFFT> (12 + m);
    bufA.assign ((size_t) fA->size(), 0.0f); bufB = bufA; ss.clear(); ps.clear();
}

void VisionProcessor::analyse (double dt)
{
    const juce::ScopedLock al (anLock);
    const double f = sr.load(); if (f != anFs) prepareAnalysis (f);
    clock += dt;
    const bool full = editors.load() > 0;
    auto& F = work;
    if (full)
    {
        const int N = fA->size();
        const auto end = ring.r.written.load (std::memory_order_acquire);
        ring.l.read (bufA.data(), N, end); ring.r.read (bufB.data(), N, end);
        fA->run (bufA.data(), bufB.data());
        fB->run (bufA.data() + N - fB->size(), bufB.data() + N - fB->size());
        fC->run (bufA.data() + N - fC->size(), bufB.data() + N - fC->size());

        // three resolutions, joined where each one is fine enough; total power stays exact
        auto power = [&] (double lo, double hi, double fc, int what)
        {
            auto one = [&] (DualFFT& t)
            {
                const double k = t.size() / f, c = fc * k, half = std::max (0.5 * (hi - lo) * k, 2.0);
                auto s = [&] (const std::vector<double>& v) { return DualFFT::band (v, c - half, c + half); };
                return what == 0 ? 0.5 * (s (t.pa) + s (t.pb)) : what == 1 ? s (t.pa) : what == 2 ? s (t.pb) : s (t.re);
            };
            auto fade = [&] (double x) { return std::clamp (0.5 + 2.0 * std::log2 (fc / x), 0.0, 1.0); };
            const double a = fade (650), b = fade (1700);
            if (a <= 0) return one (*fA);
            if (a < 1) return (1 - a) * one (*fA) + a * one (*fB);
            if (b <= 0) return one (*fB);
            if (b < 1) return (1 - b) * one (*fB) + b * one (*fC);
            return one (*fC);
        };
        static const double relDb[] { 14, 28, 60 }; const double fall = relDb[juce::jlimit (0, 2, (int) speedP->load())] * dt;
        const double w = std::pow (2.0, 1.0 / 18.0);                 // 1/9 octave
        for (int i = 0; i < kPts; ++i)
        {
            const double fc = xToF (i / (double) (kPts - 1));
            const float v = toDb (power (fc / w, fc * w, fc, 0));
            auto& y = F.line[(size_t) i]; y = v > y ? y + (float) ((1 - std::exp (-dt / 0.012)) * (v - y)) : std::max (v, y - (float) fall);
            auto& h = F.hold[(size_t) i]; auto& age = holdAge[(size_t) i];
            if (y >= h) { h = y; age = 0; } else if ((age += (float) dt) > 1.5f) h = std::max (y, h - (float) (12 * dt));
        }
        const double sa = 1 - std::exp (-dt / 0.25), sw = std::pow (kFMax / kFMin, 0.5 / kStrip);
        for (int i = 0; i < kStrip; ++i)
        {
            const double fc = xToF ((i + 0.5) / kStrip); const auto u = (size_t) i;
            sLL[u] += sa * (power (fc / sw, fc * sw, fc, 1) - sLL[u]); sRR[u] += sa * (power (fc / sw, fc * sw, fc, 2) - sRR[u]); sLR[u] += sa * (power (fc / sw, fc * sw, fc, 3) - sLR[u]);
            const double tot = sLL[u] + sRR[u], side = 0.5 * (tot - 2 * sLR[u]);
            F.side[u] = tot > 1e-11 ? (float) std::clamp (side / tot, 0.0, 1.0) : 0.0f;
            const double g = std::sqrt (sLL[u] * sRR[u]); F.corr[u] = g > 1e-12 ? (float) std::clamp (sLR[u] / g, -1.0, 1.0) : 1.0f;
            F.lev[u] = toDb (0.5 * tot);
        }
        double fl, dl_, fr, dr_; const bool a = fA->peak (fA->pa, f, fl, dl_), b = fA->peak (fA->pb, f, fr, dr_);
        F.hasPeak = a || b;
        if (a && (! b || dl_ >= dr_)) { F.peakF = fl; F.peakDb = dl_; } else if (b) { F.peakF = fr; F.peakDb = dr_; }
    }
    conflictPass (F, dt, full);
    const juce::ScopedLock sl (frameLock); shared = F;
}

// -------------------------------------------------------------------------------------
// Conflict = both tracks are loud in the same 1/3-octave band AT THE SAME TIME (85 ms window),
// relative to each one's own loudest band, and close enough in level to mask each other.
// A bass that already plays between the kicks is therefore not reported.
// -------------------------------------------------------------------------------------
void VisionProcessor::conflictPass (Frame& F, double dt, bool full)
{
    auto& hub = Hub::get(); const double f = sr.load();
    const int N = fS->size(); const double k = N / f;
    const bool master = (int) roleP->load() == kRoleMaster;
    auto bands = [&] (const std::vector<double>& p, std::array<float, kConfBands>& o, float& mx)
    {
        float m = -100; const double w = std::pow (2.0, 1.0 / 6.0);
        for (int i = 0; i < kConfBands; ++i)
        {
            const double fc = confF (i), half = std::max (0.5 * (fc * w - fc / w) * k, 1.5);
            o[(size_t) i] = toDb (DualFFT::band (p, fc * k - half, fc * k + half)); m = std::max (m, o[(size_t) i]);
        }
        mx = std::max (m, mx - (float) (3.0 * dt));
    };
    struct Src { juce::uint64 uid; Slot* s; SlotState* st; };
    std::vector<Src> list;
    std::vector<float> a ((size_t) N), b ((size_t) N);
    const auto key = keyUid.load();
    for (auto& s : hub.slots)
    {
        if (! s.used.load()) continue;
        const auto uid = s.uid.load(); const bool me = &s == slot; const int role = s.role.load();
        if (! me && (role == kRoleMaster || role == kRoleReference)) continue;
        if (master && me) continue;
        if (list.size() >= 14) break;
        auto* r = s.ring.load(); if (r == nullptr) continue;
        auto& st = ss[uid]; const auto w = r->written.load (std::memory_order_acquire);
        if (w != st.pos) { st.still = 0; st.pos = w; } else st.still += dt;
        st.live = st.still < 0.3 && w > N;
        if (st.live)
        {
            r->read (a.data(), N, w);
            if (me) ring.pre.read (b.data(), N, ring.pre.written.load (std::memory_order_acquire));
            fS->run (a.data(), me ? b.data() : nullptr);
            bands (fS->pa, st.db, st.mx);
            if (me) bands (fS->pb, st.dbPre, st.mxPre); else { st.dbPre = st.db; st.mxPre = st.mx; }
        }
        list.push_back ({ uid, &s, &st });
    }

    F.pairs.clear(); F.conf.fill (0);
    auto conflict = [] (float o, float om, float q, float qm)
    {
        if (o < -66 || q < -66) return 0.0f;
        const float ao = juce::jlimit (0.0f, 1.0f, (o - om + 14) / 10), aq = juce::jlimit (0.0f, 1.0f, (q - qm + 14) / 10);
        return ao * aq * juce::jlimit (0.0f, 1.0f, 1 - (std::abs (o - q) - 5) / 14);
    };
    const float up = (float) (1 - std::exp (-dt / 0.12)), dn = (float) (1 - std::exp (-dt / 1.6));
    for (size_t i = 0; i < list.size(); ++i)
        for (size_t j = i + 1; j < list.size(); ++j)
        {
            Src x = list[i], y = list[j];
            if (y.s == slot) std::swap (x, y);                      // x = this track when it takes part
            if (! master && x.s != slot) continue;
            const auto id = std::make_pair (x.uid, y.uid);
            auto& P = ps[id]; P.seen = clock;
            if (! x.st->live || ! y.st->live) continue;
            const bool playing = x.st->mxPre > -66 && y.st->mx > -66;
            std::vector<int> cand;
            for (int c = 0; c < kConfBands; ++c)
            {
                const auto u = (size_t) c;
                const float b0 = conflict (x.st->dbPre[u], x.st->mxPre, y.st->db[u], y.st->mx), a0 = conflict (x.st->db[u], x.st->mxPre, y.st->db[u], y.st->mx);
                auto step = [&] (float& v, float t) { v += (t > v ? up : dn) * (t - v); };
                if (playing) { step (P.before[u], b0); step (P.after[u], a0); } else { step (P.before[u], 0); step (P.after[u], 0); }
            }
            for (int c = 0; c < kConfBands; ++c)
            {
                const auto u = (size_t) c; const float v = P.before[u];
                if (v > 0.25f && (c == 0 || v >= P.before[u - 1]) && (c == kConfBands - 1 || v > P.before[u + 1])) cand.push_back (c);
            }
            std::sort (cand.begin(), cand.end(), [&] (int p, int q) { return P.before[(size_t) p] > P.before[(size_t) q]; });
            std::vector<int> keep; for (int c : cand) { bool ok = keep.size() < 3; for (int q : keep) ok &= std::abs (q - c) >= 4; if (ok) keep.push_back (c); }

            PairInfo info; info.a = x.uid; info.b = y.uid; info.own = x.s == slot;
            if (! keep.empty())
            {
                // exact position: strongest common energy in the high-resolution spectra of both tracks
                const int M = fA->size();
                if (info.own) ring.pre.read (bufA.data(), M, ring.pre.written.load (std::memory_order_acquire)); else x.s->ring.load()->read (bufA.data(), M, x.st->pos);
                y.s->ring.load()->read (bufB.data(), M, y.st->pos);
                fA->run (bufA.data(), bufB.data());
                std::map<int, double> ref;
                for (int c : keep)
                {
                    const double fc = confF (c), k2 = M / f; const int p0 = std::max (1, (int) (fc * k2 / 1.19)), p1 = (int) (fc * k2 * 1.19) + 1;
                    double num = 0, den = 0;
                    for (int q = p0; q <= p1; ++q) { const double w = fA->pa[(size_t) q] * fA->pb[(size_t) q]; const double ww = std::pow (w, 0.75); num += ww * q; den += ww; }
                    double fr = den > 0 ? num / den / k2 : fc;
                    for (auto& [oc, of] : P.refined) if (std::abs (oc - c) < 3) { fr = std::exp (std::log (of) + 0.12 * (std::log (fr) - std::log (of))); break; }
                    ref[c] = fr;
                    info.hits.push_back ({ fr, P.before[(size_t) c], P.after[(size_t) c] });
                }
                P.refined = ref;
            }
            else P.refined.clear();
            info.an = hub.nameOf (*x.s); info.bn = hub.nameOf (*y.s);
            const bool selected = info.own && (key == 0 || key == y.uid);
            if (selected || master) for (int c = 0; c < kConfBands; ++c) F.conf[(size_t) c] = std::max (F.conf[(size_t) c], P.before[(size_t) c]);
            if (! info.hits.empty()) F.pairs.push_back (std::move (info));
        }
    std::sort (F.pairs.begin(), F.pairs.end(), [] (const PairInfo& p, const PairInfo& q) { return p.worst() > q.worst(); });
    for (auto it = ps.begin(); it != ps.end();) it = clock - it->second.seen > 5 ? ps.erase (it) : std::next (it);

    // the compared track as a ghost curve
    if (full)
    {
        F.hasKey = false;
        for (auto& s : list) if (s.uid == key && s.st->live)
        {
            const int M = fA->size(); s.s->ring.load()->read (bufA.data(), M, s.st->pos); fA->run (bufA.data(), nullptr);
            const double k2 = M / f, w = std::pow (2.0, 1.0 / 12.0);
            for (int i = 0; i < kPts; ++i) { const double fc = xToF (i / (double) (kPts - 1)), half = std::max (0.5 * (fc * w - fc / w) * k2, 2.0); const float v = toDb (DualFFT::band (fA->pa, fc * k2 - half, fc * k2 + half)); auto& y = F.key[(size_t) i]; y += (float) (1 - std::exp (-dt / (v > y ? 0.02 : 0.2))) * (v - y); }
            F.hasKey = true;
        }
    }

    // auto-unmask: the three worst conflicts with the selected key steer the automatic bands
    if (autoOn->load() > 0.5f && ! master)
    {
        std::vector<Hit> h; for (auto& p : F.pairs) if (p.own && (key == 0 || key == p.b)) for (auto& q : p.hits) h.push_back (q);
        std::sort (h.begin(), h.end(), [] (const Hit& p, const Hit& q) { return p.before > q.before; });
        int used = 0;
        for (auto& q : h)
        {
            if (++used > kAuto) break;
            AutoSlot* t = nullptr;
            for (auto& s : autos) if (s.on.load() && std::abs (std::log2 (s.f.load() / q.f)) < 0.4) t = &s;
            if (t == nullptr) { for (auto& s : autos) if (! s.on.load()) { t = &s; break; } }
            if (t != nullptr) { t->f = q.f; t->lastSeen = clock; t->on = true; }
        }
        for (auto& s : autos) if (s.on.load() && clock - s.lastSeen > 6.0) s.on = false;
    }
}

int VisionProcessor::fixConflicts()
{
    const auto fr = frame(); const auto key = keyUid.load(); int done = 0;
    auto set = [this] (const juce::String& id, float v) { if (auto* p = apvts.getParameter (id)) { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (v)); p->endChangeGesture(); } };
    std::vector<double> placed;
    for (auto& p : fr.pairs)
    {
        if (! p.own || (key != 0 && key != p.b)) continue;
        for (auto& h : p.hits)
        {
            bool dup = false; for (double q : placed) dup |= std::abs (std::log2 (q / h.f)) < 0.35; if (dup) continue;
            int b = -1;
            for (int i = 0; i < kBands && b < 0; ++i) { const auto e = bandParams (i); if (e.on && e.duck < 0 && std::abs (std::log2 (e.f / h.f)) < 0.35) b = i; }
            for (int i = 0; i < kBands && b < 0; ++i) if (! bandParams (i).on) b = i;
            if (b < 0) return done;
            const auto n = "b" + juce::String (b + 1) + "_"; const bool fresh = ! bandParams (b).on;
            if (fresh) { set (n + "type", 0); set (n + "g", 0); set (n + "chan", 0); }
            set (n + "f", (float) h.f); set (n + "q", 2.0f); set (n + "duck", -(3.0f + 7.0f * h.before)); set (n + "on", 1);
            placed.push_back (h.f); ++done;
        }
    }
    return done;
}

void VisionProcessor::getStateInformation (juce::MemoryBlock& mb)
{
    auto s = apvts.copyState();
    s.setProperty ("uid", juce::String (myUid()), nullptr); s.setProperty ("key", juce::String (keyUid.load()), nullptr);
    for (int i = 0; i < kAuto; ++i) { s.setProperty ("a" + juce::String (i), autos[i].on.load(), nullptr); s.setProperty ("af" + juce::String (i), autos[i].f.load(), nullptr); }
    if (auto x = s.createXml()) copyXmlToBinary (*x, mb);
}
void VisionProcessor::setStateInformation (const void* d, int n)
{
    auto x = getXmlFromBinary (d, n); if (x == nullptr || ! x->hasTagName ("VISION")) return;
    auto s = juce::ValueTree::fromXml (*x);
    const auto u = (juce::uint64) s["uid"].toString().getLargeIntValue();
    if (u > 16 && slot != nullptr && ! Hub::get().taken (u, slot)) slot->uid = u;      // a duplicated track keeps its own identity
    keyUid = (juce::uint64) s["key"].toString().getLargeIntValue();
    for (int i = 0; i < kAuto; ++i) { autos[i].on = (bool) s.getProperty ("a" + juce::String (i), false); autos[i].f = (double) s.getProperty ("af" + juce::String (i), 100.0); autos[i].lastSeen = 0; }
    apvts.replaceState (s);
    const bool open = s.getProperty ("strip", false);               // the strip comes back with the project
    juce::MessageManager::callAsync ([w = juce::WeakReference<VisionProcessor> (this), open] { if (w != nullptr && w->stripOpen() != open) w->showStrip (open); });
    if (slot != nullptr) slot->role = (int) roleP->load();
}

juce::AudioProcessorEditor* VisionProcessor::createEditor() { return new VisionEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new VisionProcessor(); }
