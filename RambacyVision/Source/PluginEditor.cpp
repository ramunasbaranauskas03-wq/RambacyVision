#include "PluginEditor.h"
using namespace rb;
using namespace rb::ui;
using R = juce::Rectangle<float>;
using J = juce::Justification;

static juce::String fText (double f) { return f >= 1000 ? juce::String (f / 1000, 2) + " kHz" : juce::String (f, f < 100 ? 2 : 1) + " Hz"; }
static juce::String note (double f)
{
    static const char* nn[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const double m = 69 + 12 * std::log2 (f / 440.0); const int n = (int) std::floor (m + 0.5), c = (int) std::round ((m - n) * 100);
    return juce::String (nn[((n % 12) + 12) % 12]) + juce::String (n / 12 - 2) + " " + (c >= 0 ? "+" : "") + juce::String (c) + "c";       // C-2 .. like Ableton (C3 = 60)
}
static juce::String dbText (double v, double floor = -119) { return v <= floor ? "-inf" : juce::String (v, 2); }

// =====================================================================================
//  LED spectrum + EQ
// =====================================================================================
class Display : public juce::Component
{
public:
    Display (VisionProcessor& p, bool small = false) : compact (small), proc (p) { setWantsKeyboardFocus (false); if (small) setInterceptsMouseClicks (false, false); }
    const bool compact;
    int sel = 0; std::function<void (int)> onSelect;
    static constexpr int kCols = 92; static constexpr float kBot = -84, kEqR = 18; float top() const { return tilt > 0 ? -12.0f : 0.0f; }

    R plot() const { return getLocalBounds().toFloat().reduced (10, 8).withTrimmedBottom (18).withTrimmedRight (26).withTrimmedLeft (22); }
    float X (double f) const { auto r = plot(); return r.getX() + (float) fToX (f) * r.getWidth(); }
    double F (float x) const { auto r = plot(); return xToF (juce::jlimit (0.0f, 1.0f, (x - r.getX()) / r.getWidth())); }
    float yEq (double db) const { auto r = plot(); return r.getCentreY() - (float) (db / kEqR) * r.getHeight() * 0.5f; }
    double gEq (float y) const { auto r = plot(); return (r.getCentreY() - y) / (r.getHeight() * 0.5f) * kEqR; }
    float ySp (float db) const { auto r = plot(); return r.getY() + r.getHeight() * juce::jlimit (0.0f, 1.0f, (top() - db) / (top() - kBot)); }

    void update (const Frame& f) { fr = f; tilt = tiltDb(); repaint(); }

    void paint (juce::Graphics& g) override
    {
        const auto full = getLocalBounds().toFloat(); g.setColour (juce::Colours::black); g.fillRoundedRectangle (full, 6);
        const auto r = plot(); const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (lit.isNull() || std::abs (scale - imgScale) > 0.01f) makeGrid (r, scale);

        // grid
        for (double f : { 30., 40., 50., 60., 70., 80., 90., 100., 200., 300., 400., 500., 600., 700., 800., 900., 1000., 2000., 3000., 4000., 5000., 6000., 7000., 8000., 9000., 10000. })
        { const bool major = f == 100 || f == 1000 || f == 10000; g.setColour (juce::Colours::white.withAlpha (major ? 0.13f : 0.05f)); g.fillRect (X (f), r.getY(), 1.0f, r.getHeight()); }
        for (auto [f, t] : std::initializer_list<std::pair<double, const char*>> { { 20, "20" }, { 50, "50" }, { 100, "100" }, { 200, "200" }, { 500, "500" }, { 1000, "1k" }, { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" }, { 20000, "20k" } })
            text (g, t, R (40, 14).withCentre ({ X (f), r.getBottom() + 11 }), 10, dim, J::centred);
        for (int d = -12 + (int) top(); d >= -72; d -= 12) { g.setColour (juce::Colours::white.withAlpha (0.05f)); g.fillRect (r.getX(), ySp ((float) d), r.getWidth(), 1.0f); text (g, juce::String (d), R (2, ySp ((float) d) - 7, 26, 14), 9.5f, faint.brighter (0.25f), J::centredRight); }
        bool eqUsed = ! compact; for (int i = 0; i < kBands; ++i) eqUsed |= proc.bandParams (i).on;
        if (eqUsed) for (int d = -12; d <= 12; d += 6) text (g, (d > 0 ? "+" : "") + juce::String (d), R (r.getRight() + 3, yEq (d) - 7, 26, 14), 9.5f, amber.withAlpha (0.65f));

        // LED columns: hold = dim, live = lit, conflict = red
        const float cw = r.getWidth() / kCols;
        for (int c = 0; c < kCols; ++c)
        {
            float v = -120, h = -120; const int a = c * (kPts - 1) / kCols, b = (c + 1) * (kPts - 1) / kCols;
            for (int i = a; i <= b; ++i) { v = std::max (v, tl (fr.line[(size_t) i], i)); h = std::max (h, tl (fr.hold[(size_t) i], i)); }
            const double fc = xToF ((c + 0.5) / kCols); const int cb = juce::roundToInt (6 * std::log2 (fc / 28.0));
            const float con = cb >= 0 && cb < kConfBands ? fr.conf[(size_t) cb] : 0;
            column (g, off, r, c, cw, h, 1.0f); column (g, lit, r, c, cw, v, 1.0f);
            if (con > 0.12f) column (g, hot, r, c, cw, v, juce::jlimit (0.0f, 1.0f, con * 1.3f));
        }
        // contour (the white line of the reference) and the compared track
        { juce::Graphics::ScopedSaveState ss (g); g.reduceClipRegion (r.toNearestInt());
          if (fr.hasKey) { auto k = curve (fr.key); g.setColour (cyan.withAlpha (0.9f)); g.strokePath (k, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved)); }
          auto p = curve (fr.line); g.setColour (juce::Colours::white.withAlpha (0.16f)); g.strokePath (p, juce::PathStrokeType (5, juce::PathStrokeType::curved)); g.setColour (C (0xfff4f6e6)); g.strokePath (p, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved)); }

        paintEq (g, r); paintConflicts (g, r); paintReadout (g, r);
        g.setColour (edge); g.drawRoundedRectangle (full.reduced (0.5f), 6, 1);
    }

    void mouseMove (const juce::MouseEvent& e) override { hover = e.position; const int h = hit (e.position); if (h != hot_) { hot_ = h; setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::CrosshairCursor); } }
    void mouseExit (const juce::MouseEvent&) override { hover = { -1, -1 }; hot_ = -1; }
    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = hit (e.position); if (drag < 0) return;
        select (drag); if (e.mods.isPopupMenu()) { menu (drag); drag = -1; return; }
        const auto b = proc.bandParams (drag); start = { (float) fToX (b.f), (float) b.g }; for (auto n : { "f", "g", "duck" }) par (drag, n)->beginChangeGesture(); startDuck = (float) b.duck;
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag < 0) return; hover = e.position; const auto r = plot(); const float k = e.mods.isShiftDown() ? 0.15f : 1.0f; const auto d = e.getOffsetFromDragStart().toFloat() * k;
        const auto b = proc.bandParams (drag);
        if (e.mods.isAltDown()) { setP (drag, "duck", juce::jlimit (-24.0f, 0.0f, startDuck - d.y / (r.getHeight() * 0.5f) * kEqR)); return; }
        setP (drag, "f", (float) xToF (start.x + d.x / r.getWidth()));
        if (eq::isGainType (b.type)) { float g = start.y - d.y / (r.getHeight() * 0.5f) * kEqR; if (std::abs (g) < 0.15f && ! e.mods.isShiftDown()) g = 0; setP (drag, "g", juce::jlimit (-24.0f, 24.0f, g)); }
    }
    void mouseUp (const juce::MouseEvent&) override { if (drag >= 0) for (auto n : { "f", "g", "duck" }) par (drag, n)->endChangeGesture(); drag = -1; }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int h = hit (e.position); if (h >= 0) { gest (h, "on", 0); return; }
        if (! plot().contains (e.position)) return;
        for (int i = 0; i < kBands; ++i) if (! proc.bandParams (i).on)
        {
            const double f = F (e.position.x), g = gEq (e.position.y); const int type = f < 35 ? eq::LowCut : f > 14000 ? eq::HighShelf : eq::Bell;
            gest (i, "type", (float) type); gest (i, "f", (float) f); gest (i, "g", type == eq::LowCut ? 0 : (float) juce::jlimit (-18.0, 18.0, g)); gest (i, "q", type == eq::Bell ? 1.0f : 0.71f); gest (i, "slope", type == eq::LowCut ? 3 : 1); gest (i, "chan", 0); gest (i, "duck", 0); gest (i, "on", 1);
            select (i); return;
        }
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override { const int h = hit (e.position) >= 0 ? hit (e.position) : (proc.bandParams (sel).on ? sel : -1); if (h >= 0) gest (h, "q", (float) juce::jlimit (0.1, 30.0, proc.bandParams (h).q * std::exp (w.deltaY * 1.5))); }

    juce::RangedAudioParameter* par (int b, const char* n) const { return proc.apvts.getParameter ("b" + juce::String (b + 1) + "_" + n); }
    void setP (int b, const char* n, float v) { auto* p = par (b, n); p->setValueNotifyingHost (p->convertTo0to1 (v)); }
    void gest (int b, const char* n, float v) { auto* p = par (b, n); p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (v)); p->endChangeGesture(); }
    void select (int i) { sel = i; if (onSelect) onSelect (i); }

private:
    float tiltDb() const { static const float t[] { 0, 3, 4.5f }; return t[juce::jlimit (0, 2, (int) proc.apvts.getRawParameterValue ("tilt")->load())]; }
    float tl (float v, int i) const { return v <= -119 ? v : v + tilt * (float) std::log2 (xToF (i / (double) (kPts - 1)) / 1000.0); }

    void makeGrid (R r, float s)
    {
        imgScale = s; const int w = juce::roundToInt (r.getWidth() * s), h = juce::roundToInt (r.getHeight() * s);
        auto mk = [&] (C top, C mid, C bot)
        {
            juce::Image im (juce::Image::ARGB, w, h, true); juce::Graphics g (im); g.addTransform (juce::AffineTransform::scale (s));
            juce::ColourGradient gr (top, 0, 0, bot, 0, r.getHeight(), false); gr.addColour (0.45, mid); g.setGradientFill (gr);
            const float cw = r.getWidth() / kCols; juce::RectangleList<float> l; l.ensureStorageAllocated (kCols * 90);
            for (int c = 0; c < kCols; ++c) for (float y = r.getHeight() - 3.4f; y > -1; y -= 4.6f) l.addWithoutMerging ({ c * cw + 0.7f, y, cw - 1.5f, 3.3f });
            g.fillRectList (l); return im;
        };
        lit = mk (C (0xffe9f56a), C (0xffa9bb38), C (0xff4c5718)); off = mk (C (0xff2f3516), C (0xff262b12), C (0xff1a1d0d)); hot = mk (C (0xffff6a50), C (0xfff03a2c), C (0xff8c1a14));
    }
    void column (juce::Graphics& g, const juce::Image& im, R r, int c, float cw, float db, float alpha) const
    {
        const float step = 4.6f; const float hgt = std::floor ((r.getBottom() - ySp (db)) / step) * step; if (hgt < step) return;
        juce::Graphics::ScopedSaveState ss (g); g.setOpacity (alpha);
        g.reduceClipRegion (juce::Rectangle<float> (r.getX() + c * cw, r.getBottom() - hgt - 0.6f, cw, hgt + 1).getSmallestIntegerContainer());
        g.setOpacity (alpha); g.drawImageTransformed (im, juce::AffineTransform::scale (1 / imgScale).translated (r.getX(), r.getY()));
    }
    juce::Path curve (const std::array<float, kPts>& d) const
    {
        const auto r = plot(); juce::Path p; 
        for (int i = 0; i < kPts; ++i) { const float x = r.getX() + r.getWidth() * i / (float) (kPts - 1), y = ySp (tl (d[(size_t) i], i)); if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y); }
        return p;
    }
    static C chanCol (int c) { return c == eq::Side ? cyan : c == eq::Mid ? C (0xffff8a5c) : c == eq::Stereo ? amber : C (0xffd59bff); }

    void paintEq (juce::Graphics& g, R r)
    {
        const double sr = proc.fs(); const bool on = proc.apvts.getRawParameterValue ("eq_on")->load() > 0.5f; const float al = on ? 1.0f : 0.3f;
        g.setColour (amber.withAlpha (0.28f * al)); g.fillRect (r.getX(), yEq (0), r.getWidth(), 1.0f);
        constexpr int N = 400; bool any = false, side = false; static thread_local std::array<double, N> st, sd, live; st.fill (0); sd.fill (0); live.fill (0);
        juce::Graphics::ScopedSaveState ss (g); g.reduceClipRegion (r.toNearestInt());
        auto add = [&] (std::array<double, N>& a, const eq::BandP& b, double gain, bool precise) { const auto d = eq::design (b.type, sr, b.f, gain, b.q, b.slope, precise); for (int i = 0; i < N; ++i) a[(size_t) i] += eq::designMagDb (d, sr, xToF (i / (double) (N - 1))); return d; };
        auto path = [&] (auto fn) { juce::Path p; for (int i = 0; i < N; ++i) { const float x = r.getX() + r.getWidth() * i / (float) (N - 1), y = juce::jlimit (r.getY() - 20, r.getBottom() + 20, yEq (fn (i))); i == 0 ? p.startNewSubPath (x, y) : p.lineTo (x, y); } return p; };
        bool ducking = false;
        for (int i = 0; i < kBands; ++i)
        {
            const auto b = proc.bandParams (i); if (! b.on) continue; any = true;
            std::array<double, N> one {}; const auto d = add (one, b, b.g, true);
            for (int k = 0; k < N; ++k) { if (b.chan == eq::Side) sd[(size_t) k] += one[(size_t) k]; else { st[(size_t) k] += one[(size_t) k]; if (b.chan == eq::Stereo) sd[(size_t) k] += one[(size_t) k]; } }
            if (b.chan != eq::Stereo) side = true;
            if (i == sel && ! compact) { auto p = path ([&] (int k) { return one[(size_t) k]; }); auto q = p; q.lineTo (r.getRight(), yEq (0)); q.lineTo (r.getX(), yEq (0)); q.closeSubPath(); g.setColour (chanCol (b.chan).withAlpha (0.16f * al)); g.fillPath (q); }
            if (b.duck < 0 && b.type == eq::Bell)
            {   // reach of the ducking (dashed) and where it is right now (red)
                std::array<double, N> m {}; add (m, b, b.g + b.duck, false); auto p = path ([&] (int k) { return m[(size_t) k]; }); juce::Path ds; const float dash[] { 4, 4 }; juce::PathStrokeType (1).createDashedStroke (ds, p, dash, 2); g.setColour (red.withAlpha (0.6f * al)); g.fillPath (ds);
                const float now = proc.bandDuck[i].load(); if (now < -0.05f) { ducking = true; eq::BandP z = b; std::array<double, N> a {}; add (a, z, b.g + now, false); for (int k = 0; k < N; ++k) live[(size_t) k] += a[(size_t) k] - one[(size_t) k]; }
            }
            juce::ignoreUnused (d);
        }
        for (int i = 0; i < kAuto; ++i) if (proc.autoDepth() < 0 && proc.autos[i].on.load())
        {
            eq::BandP b { true, eq::Bell, proc.autos[i].f.load(), 0, 2.0 }; std::array<double, N> m {}; add (m, b, proc.autoDepth(), false);
            auto p = path ([&] (int k) { return m[(size_t) k]; }); juce::Path ds; const float dash[] { 2, 4 }; juce::PathStrokeType (1).createDashedStroke (ds, p, dash, 2); g.setColour (red.withAlpha (0.55f * al)); g.fillPath (ds);
            const float now = proc.autoDuck[i].load(); if (now < -0.05f) { ducking = true; add (live, b, now, false); }
        }
        if (ducking) { auto p = path ([&] (int k) { return st[(size_t) k] + live[(size_t) k]; }); auto q = p; for (int k = N - 1; k >= 0; --k) q.lineTo (r.getX() + r.getWidth() * k / (float) (N - 1), yEq (st[(size_t) k])); q.closeSubPath(); g.setColour (red.withAlpha (0.35f)); g.fillPath (q); g.setColour (red); g.strokePath (p, juce::PathStrokeType (1.5f)); }
        if (any)
        {
            if (side) { auto p = path ([&] (int k) { return sd[(size_t) k]; }); g.setColour (cyan.withAlpha (0.8f * al)); g.strokePath (p, juce::PathStrokeType (1.5f)); }
            auto p = path ([&] (int k) { return st[(size_t) k]; }); g.setColour (juce::Colours::black.withAlpha (0.5f)); g.strokePath (p, juce::PathStrokeType (4.5f)); g.setColour (amber.withMultipliedAlpha (al)); g.strokePath (p, juce::PathStrokeType (2.2f));
        }
        else if (! compact) { const R b = R (290, 24).withCentre ({ r.getCentreX(), r.getY() + 20 }); g.setColour (juce::Colours::black.withAlpha (0.65f)); g.fillRoundedRectangle (b, 4); text (g, "Double-click to add an EQ band", b, 12, ink, J::centred); }
        if (compact) return;
        for (int i = 0; i < kBands; ++i)
        {
            const auto b = proc.bandParams (i); if (! b.on) continue; const auto c = pos (b); const float rad = i == sel ? 10.5f : 9.0f; const auto k = chanCol (b.chan);
            const R e = R (rad * 2, rad * 2).withCentre (c); g.setColour (juce::Colours::black.withAlpha (0.55f)); g.fillEllipse (e.expanded (2)); g.setColour (i == sel || i == hot_ ? k : k.darker (0.5f)); g.fillEllipse (e); if (i == sel) { g.setColour (juce::Colours::white); g.drawEllipse (e, 1.5f); }
            text (g, juce::String (i + 1), e, 11, C (0xff15150f), J::centred, true);
        }
    }
    void paintConflicts (juce::Graphics& g, R r)
    {
        int n = 0; std::vector<float> used;
        for (auto& p : fr.pairs) for (auto& h : p.hits)
        {
            const auto key = proc.keyUid.load(); if (p.own && key != 0 && key != p.b) continue;
            if (++n > 4) return; const float x = X (h.f); bool near = false; for (float u : used) near |= std::abs (u - x) < 74; if (near) continue; used.push_back (x);
            const float a = juce::jlimit (0.35f, 1.0f, h.before); g.setGradientFill (juce::ColourGradient (red.withAlpha (0.75f * a), 0, r.getY() + 20, red.withAlpha (0.05f), 0, r.getBottom(), false)); g.fillRect (x - 0.75f, r.getY() + 34, 1.5f, r.getHeight() - 34);
            const R t = R (72, 30).withCentre ({ juce::jlimit (r.getX() + 36, r.getRight() - 36, x), r.getY() + 19 }); g.setColour (C (0xe0240a08)); g.fillRoundedRectangle (t, 4); g.setColour (red.withAlpha (a)); g.drawRoundedRectangle (t, 4, 1);
            text (g, fText (h.f), t.withHeight (16), 10.5f, juce::Colours::white, J::centred, true); text (g, juce::String (juce::roundToInt (h.before * 100)) + "% clash", t.withTrimmedTop (14).withHeight (14), 9.5f, C (0xffffa79f), J::centred);
        }
    }
    void paintReadout (juce::Graphics& g, R r)
    {
        juce::String s; C c = ink;
        if (drag >= 0 || hot_ >= 0) { const int i = drag >= 0 ? drag : hot_; const auto b = proc.bandParams (i); s = "Band " + juce::String (i + 1) + "   " + fText (b.f) + "   " + note (b.f) + (eq::isGainType (b.type) ? "   " + juce::String (b.g, 2) + " dB" : juce::String()) + "   Q " + juce::String (b.q, 2); c = amber; }
        else if (r.contains (hover)) { const double f = F (hover.x); const int i = juce::jlimit (0, kPts - 1, (int) std::round (fToX (f) * (kPts - 1))); s = fText (f) + "   " + note (f) + "   " + dbText (fr.line[(size_t) i]) + " dB"; g.setColour (juce::Colours::white.withAlpha (0.18f)); g.fillRect (hover.x, r.getY(), 1.0f, r.getHeight()); }
        else if (fr.hasPeak && fr.peakDb > -90) s = "Peak   " + fText (fr.peakF) + "   " + note (fr.peakF) + "   " + dbText (fr.peakDb) + " dB";
        if (s.isEmpty()) return;
        const float w = juce::GlyphArrangement::getStringWidth (font (11.5f, true), s) + 22; const R b (r.getRight() - w - (compact ? 0 : 6), compact ? r.getY() - 4 : r.getBottom() - 27, w, compact ? 17 : 21);
        g.setColour (juce::Colours::black.withAlpha (0.78f)); g.fillRoundedRectangle (b, 4); text (g, s, b, 11.5f, c, J::centred, true);
    }
    juce::Point<float> pos (const eq::BandP& b) const { return { X (b.f), juce::jlimit (plot().getY() + 8, plot().getBottom() - 8, yEq (eq::isGainType (b.type) ? (b.type == eq::Bell ? b.g : b.type == eq::Tilt ? 0.0 : b.g * 0.5) : 0)) }; }
    int hit (juce::Point<float> p) const { int best = -1; float d = 14; for (int i = 0; i < kBands; ++i) { const auto b = proc.bandParams (i); if (! b.on) continue; const float q = pos (b).getDistanceFrom (p); if (q < d) { d = q; best = i; } } return best; }
    void menu (int i)
    {
        juce::PopupMenu m, t, c; const auto b = proc.bandParams (i); int k = 0; for (auto& s : par (i, "type")->getAllValueStrings()) { t.addItem (100 + k, s, true, b.type == k); ++k; } k = 0; for (auto& s : par (i, "chan")->getAllValueStrings()) { c.addItem (200 + k, s, true, b.chan == k); ++k; }
        m.addSubMenu ("Type", t); m.addSubMenu ("Channel", c); m.addSeparator(); m.addItem (1, "Remove band");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [sp = juce::Component::SafePointer<Display> (this), i] (int r) { if (sp == nullptr || r == 0) return; if (r == 1) sp->gest (i, "on", 0); else if (r < 200) sp->gest (i, "type", (float) (r - 100)); else sp->gest (i, "chan", (float) (r - 200)); });
    }
    VisionProcessor& proc; Frame fr; float tilt = 4.5f, imgScale = 0, startDuck = 0; juce::Image lit, off, hot; juce::Point<float> hover { -1, -1 }, start; int hot_ = -1, drag = -1;
};

// =====================================================================================
//  stereo field per frequency, same frequency axis as the display
// =====================================================================================
class FieldStrip : public juce::Component
{
public:
    FieldStrip (VisionProcessor& p) : proc (p) {}
    void update (const Frame& f) { fr = f; repaint(); }
    void paint (juce::Graphics& g) override
    {
        const auto full = getLocalBounds().toFloat(); g.setColour (juce::Colours::black); g.fillRoundedRectangle (full, 6);
        auto r = full.withTrimmedLeft (32).withTrimmedRight (36).reduced (0, 8); const float cw = r.getWidth() / kStrip, cy = r.getCentreY();
        text (g, "WIDE", { 4, r.getY() - 3, 27, 12 }, 8.5f, dim, J::centredRight); text (g, "MONO", { 2, cy - 6, 29, 12 }, 8.5f, dim, J::centredRight);
        const auto w = proc.widthParams();
        if (w.monoBelow > 20.5) { g.setColour (cyan.withAlpha (0.12f)); g.fillRect (r.getX(), r.getY() - 4, (float) fToX (w.monoBelow) * r.getWidth(), r.getHeight() + 8); }
        for (int i = 0; i < kStrip; ++i)
        {
            const auto u = (size_t) i; const float x = r.getX() + i * cw, lev = juce::jlimit (0.0f, 1.0f, (fr.lev[u] + 4.5f * (float) std::log2 (xToF ((i + 0.5) / kStrip) / 1000) + 78) / 40);
            const int n = 7, k = juce::roundToInt (std::sqrt (fr.side[u]) * n * 1.15f); const C col = fr.corr[u] < -0.05f ? red : fr.corr[u] < 0.3f ? cyan : lime;
            for (int s = 0; s <= n; ++s) { const bool on = s <= k && lev > 0.02f; const float dy = s * (r.getHeight() * 0.5f - 1.5f) / n; g.setColour (on ? col.withAlpha (0.35f + 0.65f * lev) : C (0xff1a1c14)); g.fillRect (x + 1, cy - dy - 1.1f, cw - 2, 2.2f); if (s > 0) g.fillRect (x + 1, cy + dy - 1.1f, cw - 2, 2.2f); }
        }
        g.setColour (cyan.withAlpha (0.5f)); for (double f : { w.x1, w.x2 }) { const float x = r.getX() + (float) fToX (f) * r.getWidth(); for (float y = r.getY() - 4; y < r.getBottom() + 4; y += 5) g.fillRect (x, y, 1.0f, 2.5f); }
        g.setColour (edge); g.drawRoundedRectangle (full.reduced (0.5f), 6, 1);
    }
private:
    VisionProcessor& proc; Frame fr;
};

// =====================================================================================
//  VU meter — black face, yellow needle, linear-in-voltage scale
// =====================================================================================
class VuMeter : public juce::Component
{
public:
    VuMeter (VisionProcessor& p, int c) : proc (p), ch (c) { setInterceptsMouseClicks (false, false); }
    void tick()
    {
        const double ref = std::pow (10.0, refDb() / 20.0); v = proc.vu[ch].load() / ref; const float pk = (ch == 0 ? proc.peakL : proc.peakR).load();
        if (pk >= 0.9999f) clip = 60; else if (clip > 0) --clip;
        repaint();
    }
    double refDb() const { static const double r[] { -24, -20, -18, -16, -14, -12, -10, -8, -6 }; return r[juce::jlimit (0, 8, (int) proc.apvts.getRawParameterValue ("vu_ref")->load())]; }
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat(); const float s = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (face.isNull() || std::abs (s - fs) > 0.01f) { fs = s; face = juce::Image (juce::Image::ARGB, juce::roundToInt (r.getWidth() * s), juce::roundToInt (r.getHeight() * s), true); juce::Graphics q (face); q.addTransform (juce::AffineTransform::scale (s)); paintFace (q, r); }
        g.drawImageTransformed (face, juce::AffineTransform::scale (1 / fs));
        // needle
        const auto piv = pivot (r); const float a = ang ((float) juce::jlimit (0.0, 1.52, v)), len = rad (r) + 9;
        juce::Path clipP; clipP.addRoundedRectangle (r.reduced (3), 5); juce::Graphics::ScopedSaveState ss (g); g.reduceClipRegion (clipP);
        auto tip = piv.getPointOnCircumference (len, a), base = piv.getPointOnCircumference (rad (r) * 0.36f, a);
        g.setColour (juce::Colours::black.withAlpha (0.55f)); g.drawLine ({ base.translated (3, 3), tip.translated (3, 3) }, 2.4f);
        g.setColour (needle.withAlpha (0.18f)); g.drawLine ({ base, tip }, 6); g.setColour (needle); g.drawLine ({ base, tip }, 1.9f);
        // glass
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.10f), r.getX(), r.getY(), juce::Colours::transparentWhite, r.getX() + r.getWidth() * 0.35f, r.getY() + r.getHeight() * 0.62f, false)); juce::Path gl; gl.startNewSubPath (r.getX(), r.getY()); gl.lineTo (r.getRight(), r.getY()); gl.lineTo (r.getX(), r.getY() + r.getHeight() * 0.7f); gl.closeSubPath(); g.fillPath (gl);
        const R led = R (7, 7).withCentre ({ r.getRight() - 15, r.getBottom() - 15 }); g.setColour (clip > 0 ? red : C (0xff3a1512)); g.fillEllipse (led); if (clip > 0) { g.setColour (red.withAlpha (0.3f)); g.fillEllipse (led.expanded (4)); }
        const bool ms = proc.apvts.getRawParameterValue ("vu_mode")->load() > 0.5f; text (g, ms ? (ch ? "SIDE" : "MID") : (ch ? "RIGHT" : "LEFT"), { r.getX() + 11, r.getBottom() - 23, 50, 16 }, 9.5f, dim, J::centredLeft, true);
        const double vd = 20 * std::log10 (std::max (1e-6, v)); text (g, vd < -60 ? "-inf" : (vd > 0 ? "+" : "") + juce::String (vd, 1), { r.getRight() - 74, r.getBottom() - 23, 48, 16 }, 10.5f, vd > 0 ? red.brighter (0.2f) : ink, J::centredRight, true);
    }
private:
    static juce::Point<float> pivot (R r) { return { r.getCentreX(), r.getY() + r.getHeight() * 1.06f }; }
    static float rad (R r) { return r.getHeight() * 0.74f; }
    static float ang (float volts) { return -0.80f + 1.60f * volts / 1.41254f; }                      // 0 VU = 1.0, +3 VU = 1.4125
    static void paintFace (juce::Graphics& g, R r)
    {
        g.setGradientFill (juce::ColourGradient (C (0xff34352f), 0, r.getY(), C (0xff0a0a08), 0, r.getBottom(), false)); g.fillRoundedRectangle (r, 7);
        const auto in = r.reduced (3); g.setGradientFill (juce::ColourGradient (C (0xff2b2b24), in.getCentreX(), in.getY() + in.getHeight() * 0.35f, C (0xff0c0c0a), in.getX(), in.getBottom(), true)); g.fillRoundedRectangle (in, 5);
        g.setGradientFill (juce::ColourGradient (needle.withAlpha (0.10f), in.getCentreX(), in.getBottom(), needle.withAlpha (0.0f), in.getCentreX(), in.getY() + 10, true)); g.fillRoundedRectangle (in, 5);
        const auto p = pivot (r); const float R0 = rad (r); auto V = [] (float db) { return std::pow (10.0f, db / 20); };
        juce::Path a; a.addCentredArc (p.x, p.y, R0, R0, 0, ang (V (-20)), ang (1), true); g.setColour (C (0xfff0f1e6)); g.strokePath (a, juce::PathStrokeType (1.6f));
        juce::Path b; b.addCentredArc (p.x, p.y, R0, R0, 0, ang (1), ang (V (3)), true); g.setColour (red); g.strokePath (b, juce::PathStrokeType (3.2f));
        auto tick = [&] (float db, float len, bool lab, bool hotZone) { const float t = ang (V (db)); g.setColour (hotZone ? red : C (0xfff0f1e6)); g.drawLine ({ p.getPointOnCircumference (R0, t), p.getPointOnCircumference (R0 + len, t) }, 1.3f); if (lab) { const auto q = p.getPointOnCircumference (R0 + len + 8, t); text (g, (db > 0 ? "+" : "") + juce::String (std::abs ((int) db)), R (24, 12).withCentre (q), 9.5f, hotZone ? red.brighter (0.15f) : C (0xfff0f1e6), J::centred, true); } };
        for (float d : { -20.f, -10.f, -7.f, -5.f, -3.f, -2.f, -1.f, 0.f }) tick (d, 6, true, false); for (float d : { 1.f, 2.f, 3.f }) tick (d, 6, true, true); for (float d : { -15.f, -8.f, -6.f, -4.f, -2.5f, -1.5f, -0.5f }) tick (d, 3, false, false);
        text (g, "VU", R (60, 22).withCentre ({ r.getCentreX(), r.getY() + r.getHeight() * 0.62f }), 16, C (0xfff0f1e6), J::centred, true);
        g.setColour (C (0xff45473d)); g.drawRoundedRectangle (r.reduced (0.6f), 7, 1.2f); g.setColour (juce::Colours::black); g.drawRoundedRectangle (in, 5, 1);
    }
    VisionProcessor& proc; int ch, clip = 0; double v = 0; juce::Image face; float fs = 0;
};

// goniometer: up = mono, sideways = stereo, below the 45° lines = out of phase
class Gonio : public juce::Component
{
public:
    Gonio (VisionProcessor& p) : proc (p) { setInterceptsMouseClicks (false, false); }
    void tick()
    {
        const int n = 1400; float l[1400], r[1400]; const auto e = proc.ring.r.written.load(); proc.ring.l.read (l, n, e); proc.ring.r.read (r, n, e);
        const float px = 2; const int S = (int) (getWidth() * px); if (S < 10) return; if (im.isNull() || im.getWidth() != S) im = juce::Image (juce::Image::ARGB, S, S, true);
        im.multiplyAllAlphas (0.80f); if (e != last)
        {
            float pk = 0; for (int i = 0; i < n; ++i) pk = std::max (pk, std::max (std::abs (l[i]), std::abs (r[i]))); env = std::max (pk, env * 0.985f); const float k = 0.92f * S * 0.5f / std::max (0.02f, env);
            juce::Image::BitmapData d (im, juce::Image::BitmapData::readWrite); const auto c = needle.getPixelARGB();
            for (int i = 0; i < n; ++i) { const int x = (int) (S * 0.5f + (r[i] - l[i]) * 0.7071f * k * 0.7071f * 1.35f), y = (int) (S * 0.5f - (r[i] + l[i]) * 0.7071f * k * 0.7071f * 1.35f); if (x > 0 && y > 0 && x < S - 1 && y < S - 1) for (int q = 0; q < 2; ++q) for (int w = 0; w < 2; ++w) ((juce::PixelARGB*) d.getPixelPointer (x + q, y + w))->set (c); }
        }
        last = e; repaint();
    }
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat(); g.setColour (juce::Colours::black); g.fillRoundedRectangle (r, 6); const auto c = r.getCentre(); const float h = r.getWidth() * 0.44f;
        g.setColour (juce::Colours::white.withAlpha (0.12f)); juce::Path d; d.addQuadrilateral (c.x, c.y - h, c.x + h, c.y, c.x, c.y + h, c.x - h, c.y); g.strokePath (d, juce::PathStrokeType (1)); g.drawLine (c.x - h / 2, c.y - h / 2, c.x + h / 2, c.y + h / 2, 1); g.drawLine (c.x + h / 2, c.y - h / 2, c.x - h / 2, c.y + h / 2, 1); g.setColour (juce::Colours::white.withAlpha (0.06f)); g.drawLine (c.x, c.y - h, c.x, c.y + h, 1); g.drawLine (c.x - h, c.y, c.x + h, c.y, 1);
        g.setOpacity (1.0f); if (! im.isNull()) g.drawImage (im, r);
        text (g, "L", { c.x - h / 2 - 20, c.y - h / 2 - 18, 14, 14 }, 10.5f, dim, J::centred, true); text (g, "R", { c.x + h / 2 + 6, c.y - h / 2 - 18, 14, 14 }, 10.5f, dim, J::centred, true); text (g, "M", { c.x + 4, r.getY() + 5, 14, 13 }, 10, faint.brighter (0.4f)); text (g, "S", { r.getRight() - 16, c.y - 16, 12, 13 }, 10, faint.brighter (0.4f));
        g.setColour (edge); g.drawRoundedRectangle (r.reduced (0.5f), 6, 1);
    }
private:
    VisionProcessor& proc; juce::Image im; float env = 0.1f; juce::int64 last = 0;
};

class CorrBar : public juce::Component
{
public:
    CorrBar (VisionProcessor& p) : proc (p) { setInterceptsMouseClicks (false, false); }
    void tick() { c += 0.3f * (proc.correlation.load() - c); lo = std::min (c, lo + 0.003f); repaint(); }
    void paint (juce::Graphics& g) override
    {
        const auto full = getLocalBounds().toFloat(); drawPanel (g, full); auto r = full.reduced (12, 0); text (g, "PHASE", r.removeFromLeft (46), 9.5f, dim, J::centredLeft, true); text (g, (c > 0 ? "+" : "") + juce::String (c, 2), r.removeFromRight (42), 12, c < 0 ? red : ink, J::centredRight, true); r.reduce (10, 0); text (g, "-1", r.removeFromLeft (14), 9.5f, dim); text (g, "+1", r.removeFromRight (16), 9.5f, dim, J::centredRight);
        r = r.withSizeKeepingCentre (r.getWidth() - 6, 9); const int n = 41; const float w = r.getWidth() / n; const int at = juce::roundToInt ((c + 1) * 0.5f * (n - 1)), mn = juce::roundToInt ((lo + 1) * 0.5f * (n - 1));
        for (int i = 0; i < n; ++i) { const bool neg = i < n / 2; const bool on = neg ? i >= at : i <= at && i >= n / 2; const C k = neg ? red : i < n / 2 + 6 ? cyan : lime; g.setColour (i == at ? juce::Colours::white : on || i == n / 2 ? k : i == mn ? k.withAlpha (0.55f) : C (0xff23251e)); g.fillRect (r.getX() + i * w + 0.7f, r.getY(), w - 1.4f, r.getHeight()); }
    }
private:
    VisionProcessor& proc; float c = 1, lo = 1;
};

class Loud : public juce::Component, public juce::SettableTooltipClient
{
public:
    Loud (VisionProcessor& p) : proc (p) { setTooltip ("Click to reset"); }
    void mouseUp (const juce::MouseEvent&) override { proc.resetMeters = true; }
    void paint (juce::Graphics& g) override
    {
        auto full = getLocalBounds().toFloat(); drawPanel (g, full); auto r = full.reduced (12, 9);
        auto lv = [] (float v) { return v <= -70 ? juce::String ("-inf") : juce::String (v, 1); };
        auto h = r.removeFromTop (48); text (g, "INTEGRATED LUFS", h.removeFromTop (13), 9.5f, dim, J::centredLeft, true); text (g, lv (proc.integ.load()), h, 29, lime, J::centredLeft, true); r.removeFromTop (5);
        auto row = [&] (const char* n, juce::String v, C c) { auto q = r.removeFromTop (18.4f); text (g, n, q, 11, dim); text (g, v, q, 12, c, J::centredRight, true); };
        const float tp = juce::Decibels::gainToDecibels (proc.tpMax.load(), -120.0f), rm = juce::Decibels::gainToDecibels (std::sqrt (0.5f * (proc.rmsL.load() * proc.rmsL.load() + proc.rmsR.load() * proc.rmsR.load())), -120.0f);
        row ("Short-term", lv (proc.sht.load()), ink); row ("Momentary", lv (proc.mom.load()), ink); row ("Range LU", juce::String (std::max (0.0f, proc.lra.load()), 1), ink); row ("RMS dB", dbText (rm), ink); row ("True peak dBTP", dbText (tp), tp > -0.1f ? red : tp > -1 ? amber : ink);
        const float b = proc.balance.load(); row ("Balance", std::abs (b) < 0.005f ? "Centre" : (b > 0 ? "R " : "L ") + juce::String (std::abs (b) * 100, 0) + "%", ink);
    }
private:
    VisionProcessor& proc;
};

class ConflictList : public juce::Component
{
public:
    ConflictList (VisionProcessor& p) : proc (p) {}
    void update (const Frame& f) { fr = f.pairs; int n = 0; for (auto& s : Hub::get().slots) n += s.used.load() ? 1 : 0; linked = n - 1; repaint(); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat(); g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillRoundedRectangle (r, 4); r.reduce (10, 5);
        if (fr.empty())
        {
            const bool alone = linked < 1; auto q = r.withSizeKeepingCentre (r.getWidth(), 38);
            text (g, alone ? "No other tracks linked yet" : "No clashes right now", q.removeFromTop (19), 12.5f, alone ? ink : lime, J::centred, true);
            text (g, alone ? "Put Rambacy Vision on kick, bass and other tracks" : juce::String (linked) + (linked == 1 ? " other track" : " other tracks") + " being compared", q, 11, dim, J::centred); return;
        }
        int n = 0; for (auto& p : fr) for (auto& h : p.hits)
        {
            if (n++ >= 5) return; auto q = r.removeFromTop (25); g.setColour (edge); g.fillRect (q.getX(), q.getBottom() - 1, q.getWidth(), 1.0f);
            text (g, p.an + " x " + p.bn, q.removeFromLeft (142), 11.5f, ink, J::centredLeft, true); text (g, fText (h.f), q.removeFromLeft (66), 11.5f, amber, J::centredRight, true);
            auto b = q.removeFromRight (140); const float a = proc.fs() > 0 && p.own ? h.after : h.before; const auto col = a > 0.6f ? red : a > 0.35f ? amber : lime;
            text (g, juce::String (juce::roundToInt (h.before * 100)) + (p.own ? "%  >  " + juce::String (juce::roundToInt (a * 100)) + "%" : "%"), b.removeFromRight (82), 11, col, J::centredRight, true);
            b = b.withTrimmedLeft (4).withSizeKeepingCentre (b.getWidth() - 4, 5); g.setColour (C (0xff2a2c25)); g.fillRect (b); g.setColour (red.withAlpha (0.35f)); g.fillRect (b.withWidth (b.getWidth() * h.before)); g.setColour (col); g.fillRect (b.withWidth (b.getWidth() * a));
        }
    }
private:
    VisionProcessor& proc; std::vector<PairInfo> fr; int linked = 0;
};

// =====================================================================================
struct VisionEditor::Content : juce::Component, private juce::Timer
{
    VisionProcessor& p; Display disp; FieldStrip strip; VuMeter vl, vr; Gonio gon; CorrBar corr; Loud loud; ConflictList list;
    std::vector<std::unique_ptr<Btn>> btns; std::vector<std::unique_ptr<Knob>> knobs; Knob *kF, *kG, *kQ, *kD; Btn* bandBtn[kBands]; Btn *bType, *bChan, *bSlope; int tickN = 0; juce::String msg; int msgT = 0;

    juce::RangedAudioParameter* par (const juce::String& id) { return p.apvts.getParameter (id); }
    juce::String sel (const char* n) const { return "b" + juce::String (disp.sel + 1) + "_" + n; }
    Btn* btn (const juce::String& t, juce::Rectangle<int> r, C c = lime) { btns.push_back (std::make_unique<Btn> (t, c)); auto* b = btns.back().get(); addAndMakeVisible (b); b->setBounds (r); return b; }
    Knob* knob (const juce::String& id, const juce::String& n, juce::Rectangle<int> r, C c = lime, bool bip = false) { knobs.push_back (std::make_unique<Knob> (p.apvts, id, n, c, bip)); auto* k = knobs.back().get(); addAndMakeVisible (k); k->setBounds (r); return k; }
    Btn* choice (std::function<juce::String()> id, juce::Rectangle<int> r, std::function<juce::String (juce::String)> fmt = {})
    {
        auto* b = btn ("", r); b->left = true; b->poll(); b->dynamicText = [this, id, fmt] { auto s = par (id())->getCurrentValueAsText(); return fmt ? fmt (s) : s; };
        b->onClick = [this, b, id] { juce::PopupMenu m; auto* q = par (id()); const auto v = q->getAllValueStrings(); const int cur = juce::roundToInt (q->convertFrom0to1 (q->getValue())); for (int i = 0; i < v.size(); ++i) m.addItem (i + 1, v[i], true, i == cur);
            m.setLookAndFeel (&getLookAndFeel()); m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (b), [q] (int k) { if (k > 0) { q->beginChangeGesture(); q->setValueNotifyingHost (q->convertTo0to1 ((float) (k - 1))); q->endChangeGesture(); } }); };
        return b;
    }

    explicit Content (VisionProcessor& q) : p (q), disp (q), strip (q), vl (q, 0), vr (q, 1), gon (q), corr (q), loud (q), list (q)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &disp, &strip, &vl, &vr, &gon, &corr, &loud, &list }) addAndMakeVisible (c);
        disp.setBounds (14, 54, 812, 446); strip.setBounds (14, 506, 812, 62); vl.setBounds (838, 54, 190, 134); vr.setBounds (1036, 54, 190, 134);
        gon.setBounds (838, 226, 190, 190); loud.setBounds (1036, 226, 190, 190); corr.setBounds (838, 423, 388, 30); list.setBounds (850, 526, 364, 134);

        // header
        auto* role = choice ([] { return juce::String ("role"); }, { 330, 12, 150, 26 }); role->setTooltip ("What is on this track?");
        int x = 560; const char* mn[] { "STEREO", "MONO", "SIDE", "LEFT", "RIGHT" };
        for (int i = 0; i < 5; ++i) { auto* b = btn (mn[i], { x, 12, 62, 26 }, i == 0 ? lime : amber); x += 65; auto* m = par ("mon"); b->isOn = [m, i] { return juce::roundToInt (m->convertFrom0to1 (m->getValue())) == i; }; b->poll(); b->onClick = [m, i] { m->beginChangeGesture(); m->setValueNotifyingHost (m->convertTo0to1 ((float) i)); m->endChangeGesture(); }; }
        btn ("EQ ON", { 892, 12, 56, 26 })->attach (par ("eq_on"));
        auto* st = btn ("STRIP", { 954, 12, 62, 26 }, lime); st->setTooltip ("Floating monitor strip that stays on top of Ableton"); st->isOn = [this] { return p.stripOpen(); }; st->poll();
        st->onClick = [this] { p.showStrip (! p.stripOpen()); };
        choice ([] { return juce::String ("tilt"); }, { 1022, 12, 112, 26 }, [] (juce::String s) { return "Tilt " + s; }); choice ([] { return juce::String ("speed"); }, { 1140, 12, 86, 26 });
        choice ([] { return juce::String ("vu_ref"); }, { 838, 194, 190, 26 }, [] (juce::String s) { return "0 VU = " + s + " dBFS"; }); choice ([] { return juce::String ("vu_mode"); }, { 1036, 194, 94, 26 });
        btn ("RESET", { 1136, 194, 90, 26 })->onClick = [this] { p.resetMeters = true; };

        // band panel
        for (int i = 0; i < kBands; ++i)
        {
            auto* b = bandBtn[i] = btn (juce::String (i + 1), { 26 + i * 33, 584, 29, 24 }, amber); b->isOn = [this, i] { return p.bandParams (i).on; }; b->poll();
            b->onClick = [this, i] { if (disp.sel == i || ! p.bandParams (i).on) disp.gest (i, "on", p.bandParams (i).on ? 0.0f : 1.0f); disp.select (i); }; b->setTooltip ("Click to select, click again to switch off");
        }
        bType = choice ([this] { return sel ("type"); }, { 300, 584, 104, 24 }); bChan = choice ([this] { return sel ("chan"); }, { 410, 584, 82, 24 }); 
        bSlope = choice ([this] { return sel ("slope"); }, { 26, 654, 94, 24 }, [] (juce::String s) { return s + " dB/oct"; });
        kF = knob (sel ("f"), "FREQ", { 128, 620, 88, 118 }, amber); kG = knob (sel ("g"), "GAIN", { 220, 620, 88, 118 }, amber, true); kQ = knob (sel ("q"), "Q", { 312, 620, 88, 118 }, amber); kD = knob (sel ("duck"), "DUCK", { 404, 620, 88, 118 }, red, true);
        disp.onSelect = [this] (int) { kF->setParam (sel ("f")); kG->setParam (sel ("g")); kQ->setParam (sel ("q")); kD->setParam (sel ("duck")); repaint(); };

        // stereo field
        const char* wi[] { "mono", "w_low", "w_mid", "w_high" }; const char* wn[] { "MONO <", "LOW", "MID", "HIGH" };
        for (int i = 0; i < 4; ++i) knob (wi[i], wn[i], { 518 + i * 60, 606, 58, 84 }, cyan, i > 0);
        knob ("in", "INPUT", { 764, 584, 52, 78 }, lime, true); knob ("out", "OUTPUT", { 764, 664, 52, 78 }, lime, true);
        auto small = [&] (const char* id, const juce::String& nm, juce::Rectangle<int> r) { auto* b = btn ("", r); auto* q = par (id); b->dynamicText = [q, nm] { return nm + " " + q->getCurrentValueAsText(); }; b->poll(); b->onClick = [this, q, b, id] { juce::PopupMenu m; const bool lo = juce::String (id) == "x1"; const std::vector<int> v = lo ? std::vector<int> { 100, 150, 200, 250, 350, 500, 800 } : std::vector<int> { 2000, 3000, 4000, 5000, 6000, 8000, 10000 }; for (int f : v) m.addItem (f, f >= 1000 ? juce::String (f / 1000) + " kHz" : juce::String (f) + " Hz"); m.setLookAndFeel (&getLookAndFeel()); m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (b), [q] (int k) { if (k > 0) { q->beginChangeGesture(); q->setValueNotifyingHost (q->convertTo0to1 ((float) k)); q->endChangeGesture(); } }); }; };
        small ("x1", "Low |", { 520, 704, 112, 24 }); small ("x2", "High |", { 640, 704, 116, 24 });

        // conflicts
        auto* key = btn ("", { 986, 492, 228, 26 }); key->left = true; key->poll(); key->dynamicText = [this] { return keyName(); }; key->onClick = [this, key] { keyMenu (key); };
        auto* fix = btn ("FIX THIS TRACK", { 850, 670, 124, 28 }, red); fix->setTooltip ("Adds EQ bands that duck only while the other track is playing there"); fix->isOn = [this] { return hasOwn; }; fix->poll();
        fix->onClick = [this] { const int n = p.fixConflicts(); msg = n > 0 ? juce::String (n) + (n == 1 ? " ducking band set" : " ducking bands set") : juce::String ("Nothing to fix right now"); msgT = 180; repaint(); };
        auto* au = btn ("AUTO UNMASK", { 850, 704, 124, 28 }, lime); au->attach (par ("auto_on")); au->setTooltip ("Follows the clashes by itself. Put it on the track that should give way, for example the bass");
        knob ("auto_depth", "DEPTH", { 988, 664, 70, 76 }, red); knob ("auto_rel", "RELEASE", { 1064, 664, 70, 76 }, red);
        startTimerHz (60);
    }
    bool hasOwn = false;
    juce::String keyName() const { const auto k = p.keyUid.load(); if (k == 0) return "All linked tracks"; if (k == 1) return p.scPresent.load() ? "Sidechain input" : "Sidechain (no signal)"; for (auto& s : Hub::get().slots) if (s.used.load() && s.uid.load() == k) return Hub::get().nameOf (s); return "Track not found"; }
    void keyMenu (juce::Component* t)
    {
        juce::PopupMenu m; const auto k = p.keyUid.load(); m.addItem (1, "All linked tracks", true, k == 0); m.addItem (2, "Sidechain input", true, k == 1); m.addSeparator(); std::vector<juce::uint64> ids;
        for (auto& s : Hub::get().slots) if (s.used.load() && s.uid.load() != p.myUid()) { ids.push_back (s.uid.load()); m.addItem (9 + (int) ids.size(), Hub::get().nameOf (s), true, k == ids.back()); }
        m.setLookAndFeel (&getLookAndFeel()); m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (t), [this, ids, sp = juce::Component::SafePointer<Content> (this)] (int r) { if (sp == nullptr || r == 0) return; p.keyUid = r == 1 ? 0 : r == 2 ? 1 : ids[(size_t) (r - 10)]; for (auto& a : p.autos) a.on = false; p.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true)); });
    }
    void timerCallback() override { step(); }
    void step()
    {
        const auto f = p.frame(); disp.update (f); if (++tickN % 2 == 0) { strip.update (f); gon.tick(); } if (tickN % 6 == 0) { list.update (f); loud.repaint(); }
        vl.tick(); vr.tick(); corr.tick(); hasOwn = false; for (auto& q : f.pairs) hasOwn |= q.own;
        const auto b = p.bandParams (disp.sel); kG->setEnabled (eq::isGainType (b.type)); kD->setEnabled (b.type == eq::Bell); bSlope->setEnabled (b.type >= eq::LowShelf && b.type <= eq::HighCut);
        if (msgT > 0 && --msgT == 0) repaint (1140, 664, 90, 80);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (bg); g.setFont (font (17, true).withExtraKerningFactor (0.16f)); g.setColour (ink); g.drawText ("RAMBACY", R (16, 10, 140, 30), J::centredLeft, false); g.setFont (font (17).withExtraKerningFactor (0.16f)); g.setColour (lime); g.drawText ("VISION", R (137, 10, 110, 30), J::centredLeft, false);
        text (g, "This track", { 250, 12, 74, 26 }, 11, dim, J::centredRight); text (g, "Listen", { 490, 12, 62, 26 }, 11, dim, J::centredRight);
        drawPanel (g, { 14, 574, 490, 174 }); drawPanel (g, { 510, 574, 316, 174 }); drawPanel (g, { 838, 460, 388, 288 });
        text (g, "STEREO FIELD", { 524, 582, 200, 18 }, 10.5f, cyan, J::centredLeft, true); text (g, "TRACK CLASHES", { 850, 468, 200, 18 }, 10.5f, red.brighter (0.15f), J::centredLeft, true); text (g, "Compare this track with", { 850, 492, 134, 26 }, 11.5f, dim);
        const auto b = p.bandParams (disp.sel); text (g, "Band " + juce::String (disp.sel + 1), { 26, 626, 94, 20 }, 13, b.on ? amber : dim, J::centredLeft, true);
        g.setColour (juce::Colours::white); g.fillRect (26 + disp.sel * 33, 610, 29, 2);
        if (msgT > 0) { g.setColour (ink); g.setFont (font (11, true)); g.drawFittedText (msg, { 1140, 668, 78, 64 }, J::centred, 3); }
    }
};

VisionEditor::VisionEditor (VisionProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    setLookAndFeel (&laf); ++proc.editors; content = std::make_unique<Content> (p); addAndMakeVisible (*content); content->setSize (W, H);
    setResizable (true, true); getConstrainer()->setFixedAspectRatio ((double) W / H); setResizeLimits (W * 6 / 10, H * 6 / 10, W * 2, H * 2);
    const int w = juce::jlimit (W * 6 / 10, W * 2, (int) proc.apvts.state.getProperty ("w", W)); setSize (w, w * H / W);
}
VisionEditor::~VisionEditor() { content.reset(); --proc.editors; setLookAndFeel (nullptr); }
void VisionEditor::resized() { content->setTransform (juce::AffineTransform::scale ((float) getWidth() / W)); proc.apvts.state.setProperty ("w", getWidth(), nullptr); }

// =====================================================================================
//  Monitor strip — a borderless always-on-top bar, laid out at 150 px height and scaled as a whole.
//  Never takes the keyboard, so the space bar still starts and stops Ableton.
// =====================================================================================
namespace
{
class Numbers : public juce::Component
{
public:
    Numbers (VisionProcessor& p) : proc (p) { setInterceptsMouseClicks (false, false); }
    void tick() { c += 0.3f * (proc.correlation.load() - c); if (++n % 6 == 0) repaint(); else repaint (0, getHeight() - 28, getWidth(), 28); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat(); drawPanel (g, r); r = r.reduced (11, 7);
        auto lv = [] (float v) { return v <= -70 ? juce::String ("-inf") : juce::String (v, 1); };
        auto ph = r.removeFromBottom (18); auto l = r.removeFromLeft (92); r.removeFromLeft (10);
        text (g, "INTEGRATED", l.removeFromTop (14), 9.5f, dim, J::centredLeft, true); text (g, lv (proc.integ.load()), l.removeFromTop (38), 29, lime, J::centredLeft, true); text (g, "LUFS", l.removeFromTop (14), 9.5f, dim, J::centredLeft, true);
        const float tp = juce::Decibels::gainToDecibels (proc.tpMax.load(), -120.0f);
        auto row = [&] (const char* a, const juce::String& b, C k) { auto q = r.removeFromTop (24); text (g, a, q, 11, dim); text (g, b, q, 14, k, J::centredRight, true); };
        row ("Short", lv (proc.sht.load()), ink); row ("Moment", lv (proc.mom.load()), ink); row ("Peak dBTP", tp < -119 ? "-inf" : juce::String (tp, 1), tp > -0.1f ? red : tp > -1 ? amber : ink);
        text (g, "PHASE", ph.removeFromLeft (42), 9.5f, dim, J::centredLeft, true); text (g, (c > 0 ? "+" : "") + juce::String (c, 2), ph.removeFromRight (40), 12, c < 0 ? red : ink, J::centredRight, true);
        ph = ph.reduced (4, 0).withSizeKeepingCentre (ph.getWidth() - 8, 7); const int k = 25; const float w = ph.getWidth() / k; const int at = juce::roundToInt ((c + 1) * 0.5f * (k - 1));
        for (int i = 0; i < k; ++i) { const bool on = i < k / 2 ? i >= at : i <= at; g.setColour (i == at ? juce::Colours::white : on ? (i < k / 2 ? red : i < k / 2 + 4 ? cyan : lime) : C (0xff23251e)); g.fillRect (ph.getX() + i * w + 0.6f, ph.getY(), w - 1.2f, ph.getHeight()); }
    }
private:
    VisionProcessor& proc; float c = 1; int n = 0;
};

class MiniClash : public juce::Component
{
public:
    MiniClash() { setInterceptsMouseClicks (false, false); }
    void update (const Frame& f) { fr = f.pairs; linked = -1; for (auto& s : Hub::get().slots) linked += s.used.load() ? 1 : 0; repaint(); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat(); drawPanel (g, r); r = r.reduced (11, 8); text (g, "TRACK CLASHES", r.removeFromTop (16), 9.5f, red.brighter (0.15f), J::centredLeft, true); r.removeFromTop (2);
        if (fr.empty()) { auto q = r.withSizeKeepingCentre (r.getWidth(), 36); text (g, linked < 1 ? "No linked tracks" : "All clear", q.removeFromTop (19), 13, linked < 1 ? ink : lime, J::centred, true); text (g, linked < 1 ? "Add Vision to other tracks" : juce::String (linked) + (linked == 1 ? " track compared" : " tracks compared"), q, 10.5f, dim, J::centred); return; }
        int n = 0; for (auto& p : fr) for (auto& h : p.hits)
        {
            if (n++ >= 3) return; auto q = r.removeFromTop (34); const float a = p.own ? h.after : h.before; const auto col = a > 0.6f ? red : a > 0.35f ? amber : lime;
            auto t = q.removeFromTop (19); text (g, fText (h.f), t.removeFromRight (62), 11, amber, J::centredRight, true); text (g, p.an + " x " + p.bn, t, 11.5f, ink, J::centredLeft, true);
            text (g, juce::String (juce::roundToInt (a * 100)) + "%", q.removeFromRight (36).withHeight (11), 10.5f, col, J::centredRight, true); auto b = q.withHeight (5).translated (0, 3); g.setColour (C (0xff2a2c25)); g.fillRect (b); g.setColour (red.withAlpha (0.35f)); g.fillRect (b.withWidth (b.getWidth() * h.before)); g.setColour (col); g.fillRect (b.withWidth (b.getWidth() * a));
        }
    }
private:
    std::vector<PairInfo> fr; int linked = 0;
};

class Strip : public juce::Component, private juce::Timer
{
public:
    static constexpr int LH = 150, kMinH = 84, kMaxH = 340, kMinW = 420;
    explicit Strip (VisionProcessor& q) : p (q), disp (q, true), vl (q, 0), vr (q, 1), gon (q), num (q), menuB ("..."), closeB ("X"), border (this, &limits)
    {
        setLookAndFeel (&laf); ++p.editors; setOpaque (true); addAndMakeVisible (body); body.setInterceptsMouseClicks (false, true);
        for (auto* c : std::initializer_list<juce::Component*> { &disp, &vl, &vr, &gon, &num, &clash, &menuB, &closeB }) body.addAndMakeVisible (c);
        menuB.onClick = [this] { menu(); }; menuB.setTooltip ("Position, size and what to show");
        closeB.onClick = [w = juce::WeakReference<VisionProcessor> (&p)] { juce::MessageManager::callAsync ([w] { if (w != nullptr) w->showStrip (false); }); };
        limits.setSizeLimits (kMinW, kMinH, 8000, kMaxH); addAndMakeVisible (border); border.setBorderThickness (juce::BorderSize<int> (5));
        auto& s = p.apvts.state; shown = (int) s.getProperty ("stripShow", 31);
        juce::Rectangle<int> b ((int) s.getProperty ("stripX", 0), (int) s.getProperty ("stripY", 0), (int) s.getProperty ("stripW", 0), (int) s.getProperty ("stripH", 0));
        bool visible = false; for (auto& d : juce::Desktop::getInstance().getDisplays().displays) { const auto i = d.userArea.getIntersection (b); visible |= i.getWidth() > 120 && i.getHeight() > 40; }
        if (visible) setBounds (b); else dock (true, LH);           // first time, or that screen is not connected any more
        addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresKeyPresses | juce::ComponentPeer::windowHasDropShadow);
        setAlwaysOnTop (true); setVisible (true); ready = true; save(); startTimerHz (60);
    }
    ~Strip() override { stopTimer(); --p.editors; setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (bg); g.setColour (edge.brighter (0.25f)); g.drawRect (getLocalBounds());
        const float s = getHeight() / (float) LH; g.addTransform (juce::AffineTransform::scale (s));
        g.setColour (faint); for (int i = 0; i < 6; ++i) for (int x = 0; x < 2; ++x) g.fillEllipse (13.0f + x * 6, 68.0f + i * 7, 2.6f, 2.6f);          // grip
    }
    void resized() override
    {
        const float s = getHeight() / (float) LH; const int W = (int) (getWidth() / s); body.setTransform (juce::AffineTransform::scale (s)); body.setBounds (0, 0, W, LH); border.setBounds (getLocalBounds());
        closeB.setBounds (7, 8, 22, 20); menuB.setBounds (7, 34, 22, 20);
        // sections, most important first; what does not fit is left out so nothing gets squeezed
        struct Item { juce::Component* c; int bit, w; }; const Item order[] { { &vl, 2, 190 }, { &vr, 2, 190 }, { &num, 8, 236 }, { &gon, 4, 138 }, { &clash, 16, 200 } };
        const bool spec = (shown & 1) != 0; int room = W - 36 - 6 - (spec ? 250 : 0); std::vector<juce::Component*> on;
        for (auto& i : order) { bool ok = (shown & i.bit) != 0 && room >= i.w + 6; if (i.c == &vr) ok &= std::find (on.begin(), on.end(), (juce::Component*) &vl) != on.end(); if (ok) { on.push_back (i.c); room -= i.w + 6; } i.c->setVisible (ok); }
        disp.setVisible (spec); int x = 36; if (spec) { const int w = 250 + room; disp.setBounds (x, 6, w, 138); x += w + 6; }
        for (auto* c : { (juce::Component*) &clash, (juce::Component*) &vl, (juce::Component*) &vr, (juce::Component*) &gon, (juce::Component*) &num }) for (auto& i : order) if (i.c == c && c->isVisible()) { c->setBounds (x, 6, i.w, 138); x += i.w + 6; }
        save(); repaint();
    }
    void moved() override { save(); }
    void mouseDown (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) { menu(); return; } from = getPosition(); dragging = true; setMouseCursor (juce::MouseCursor::DraggingHandCursor); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging) return; auto b = getBounds().withPosition (from + (e.getScreenPosition() - e.getMouseDownScreenPosition()));
        if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForPoint (e.getScreenPosition()))
            for (auto a : { d->userArea, d->totalArea })            // magnetic edges
            { if (std::abs (b.getBottom() - a.getBottom()) < 14) b.setY (a.getBottom() - b.getHeight()); if (std::abs (b.getY() - a.getY()) < 14) b.setY (a.getY()); if (std::abs (b.getX() - a.getX()) < 14) b.setX (a.getX()); if (std::abs (b.getRight() - a.getRight()) < 14) b.setX (a.getRight() - b.getWidth()); }
        setBounds (b);
    }
    void mouseUp (const juce::MouseEvent&) override { dragging = false; setMouseCursor (juce::MouseCursor::NormalCursor); }
    void mouseDoubleClick (const juce::MouseEvent&) override { dock (true, getHeight()); }

    void dock (bool bottom, int h)
    {
        auto& ds = juce::Desktop::getInstance().getDisplays(); auto* d = ready ? ds.getDisplayForRect (getBounds()) : ds.getPrimaryDisplay(); if (d == nullptr) { setSize (1240, h); return; }
        auto a = d->userArea; setBounds (bottom ? a.removeFromBottom (h) : a.removeFromTop (h));
    }
private:
    void menu()
    {
        juce::PopupMenu m, sz, sh; m.setLookAndFeel (&laf); m.addItem (1, "Snap to bottom of screen"); m.addItem (2, "Snap to top of screen");
        sz.addItem (10, "Small", true, getHeight() == 100); sz.addItem (11, "Medium", true, getHeight() == LH); sz.addItem (12, "Large", true, getHeight() == 210); m.addSubMenu ("Height", sz);
        const char* n[] { "Spectrum", "VU meters", "Stereo scope", "Loudness and phase", "Track clashes" }; for (int i = 0; i < 5; ++i) sh.addItem (20 + i, n[i], true, (shown >> i) & 1); m.addSubMenu ("Show", sh);
        m.addSeparator(); m.addItem (3, "Reset loudness and peak"); m.addItem (4, "Close strip");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuB), [sp = juce::Component::SafePointer<Strip> (this)] (int r)
        {
            if (sp == nullptr || r == 0) return; auto& t = *sp;
            if (r == 1 || r == 2) t.dock (r == 1, t.getHeight()); else if (r == 3) t.p.resetMeters = true; else if (r == 4) t.closeB.onClick();
            else if (r >= 20) { t.shown ^= 1 << (r - 20); if (t.shown == 0) t.shown = 1; t.resized(); }
            else { const int h = r == 10 ? 100 : r == 11 ? LH : 210; auto b = t.getBounds(); t.setBounds (b.withTop (b.getBottom() - h)); }           // grows upwards, the bottom edge stays put
        });
    }
    void save() { if (! ready) return; auto& s = p.apvts.state; s.setProperty ("stripX", getX(), nullptr); s.setProperty ("stripY", getY(), nullptr); s.setProperty ("stripW", getWidth(), nullptr); s.setProperty ("stripH", getHeight(), nullptr); s.setProperty ("stripShow", shown, nullptr); }
    void timerCallback() override
    {
       #if JUCE_MAC || JUCE_WINDOWS
        const bool front = juce::Process::isForegroundProcess(); if (front != isVisible()) setVisible (front);       // only over Ableton, not over other apps
        if (! front) return;
       #endif
        const auto f = p.frame(); if (disp.isVisible()) disp.update (f); if (vl.isVisible()) vl.tick(); if (vr.isVisible()) vr.tick(); if (num.isVisible()) num.tick();
        if (++n % 2 == 0 && gon.isVisible()) gon.tick(); if (n % 8 == 0 && clash.isVisible()) clash.update (f);
    }
    VisionProcessor& p; Laf laf; juce::Component body; Display disp; VuMeter vl, vr; Gonio gon; Numbers num; MiniClash clash; Btn menuB, closeB;
    juce::ComponentBoundsConstrainer limits; juce::ResizableBorderComponent border; juce::Point<int> from; int shown = 31, n = 0; bool ready = false, dragging = false;
};
}

void VisionProcessor::showStrip (bool on)
{
    if (on == stripOpen()) return;
    if (on) strip = std::make_unique<Strip> (*this); else strip.reset();
    apvts.state.setProperty ("strip", on, nullptr);
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}
