#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "BinaryData.h"

namespace rb::ui
{
using C = juce::Colour;
const C bg { 0xff0b0c0a }, panel { 0xff121310 }, edge { 0xff272922 }, ink { 0xffeceee2 }, dim { 0xff9a9d8c }, faint { 0xff55584b };
const C lime { 0xffc6d94a }, limeDeep { 0xff66731f }, needle { 0xffe4f04e }, red { 0xffff4438 }, amber { 0xffffb03a }, cyan { 0xff4fd0e0 };

inline juce::Font font (float h, bool bold = false)
{
    static auto m = juce::Typeface::createSystemTypefaceFor (BinaryData::InterMedium_otf, BinaryData::InterMedium_otfSize);
    static auto b = juce::Typeface::createSystemTypefaceFor (BinaryData::InterSemiBold_otf, BinaryData::InterSemiBold_otfSize);
    return juce::Font (juce::FontOptions (bold ? b : m).withHeight (h * 1.2f));
}
inline void text (juce::Graphics& g, const juce::String& s, juce::Rectangle<float> r, float h, C c, juce::Justification j = juce::Justification::centredLeft, bool bold = false)
{
    g.setColour (c); g.setFont (font (h, bold)); g.drawText (s, r, j, false);
}
inline void drawPanel (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour (panel); g.fillRoundedRectangle (r, 6); g.setColour (edge); g.drawRoundedRectangle (r.reduced (0.5f), 6, 1);
}

struct Laf : juce::LookAndFeel_V4
{
    Laf()
    {
        setColour (juce::PopupMenu::backgroundColourId, C (0xff181a15)); setColour (juce::PopupMenu::textColourId, ink);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, limeDeep); setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour (juce::TextEditor::backgroundColourId, C (0xff181a15)); setColour (juce::TextEditor::textColourId, ink); setColour (juce::TextEditor::outlineColourId, lime); setColour (juce::TextEditor::focusedOutlineColourId, lime); setColour (juce::TextEditor::highlightColourId, limeDeep);
    }
    juce::Font getPopupMenuFont() override { return font (13); }
};

// rotary control: drag, shift = fine, wheel, double-click = default, click the value to type
class Knob : public juce::Component, private juce::Timer
{
public:
    Knob (juce::AudioProcessorValueTreeState& s, const juce::String& id, juce::String nm, C c = lime, bool bip = false) : apvts (s), name (std::move (nm)), col (c), bipolar (bip) { setParam (id); startTimerHz (30); setRepaintsOnMouseActivity (true); }
    void setParam (const juce::String& id) { p = apvts.getParameter (id); repaint(); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat(); const float v = p->getValue(); const bool on = isEnabled(); const float al = on ? 1.0f : 0.35f;
        text (g, name, r.removeFromTop (15), 10.5f, dim.withMultipliedAlpha (al), juce::Justification::centred);
        text (g, p->getCurrentValueAsText(), r.removeFromBottom (16), 11.5f, ink.withMultipliedAlpha (al), juce::Justification::centred, true);
        const float d = juce::jmin (r.getWidth(), r.getHeight()) - 4; const auto k = r.withSizeKeepingCentre (d, d); const auto c = k.getCentre(); const float rad = d * 0.5f - 2;
        const float a0 = -2.36f, a1 = 2.36f, a = a0 + v * (a1 - a0), z = bipolar ? a0 + p->getDefaultValue() * (a1 - a0) : a0;
        juce::Path t; t.addCentredArc (c.x, c.y, rad, rad, 0, a0, a1, true); g.setColour (edge.brighter (0.15f)); g.strokePath (t, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (std::abs (a - z) > 0.01f) { juce::Path q; q.addCentredArc (c.x, c.y, rad, rad, 0, juce::jmin (a, z), juce::jmax (a, z), true); g.setColour (col.withMultipliedAlpha (al)); g.strokePath (q, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)); }
        const float kr = rad - 6; const auto b = juce::Rectangle<float> (kr * 2, kr * 2).withCentre (c);
        g.setGradientFill (juce::ColourGradient (C (0xff34362e), c.x, b.getY(), C (0xff191a16), c.x, b.getBottom(), false)); g.fillEllipse (b);
        g.setColour (juce::Colours::black.withAlpha (0.6f)); g.drawEllipse (b, 1);
        juce::Path n; n.addRoundedRectangle (-1.1f, -kr + 2, 2.2f, kr * 0.5f, 1); g.setColour ((isMouseOverOrDragging() ? juce::Colours::white : ink).withMultipliedAlpha (al)); g.fillPath (n, juce::AffineTransform::rotation (a).translated (c.x, c.y));
    }
    void mouseDown (const juce::MouseEvent& e) override { typing = e.y > getHeight() - 17; if (! typing) { p->beginChangeGesture(); last = e.position; cur = p->getValue(); } }
    void mouseDrag (const juce::MouseEvent& e) override { if (typing) return; cur = juce::jlimit (0.0f, 1.0f, cur + ((last.y - e.position.y) + (e.position.x - last.x)) * (e.mods.isShiftDown() ? 0.0006f : 0.005f)); last = e.position; p->setValueNotifyingHost (cur); repaint(); }
    void mouseUp (const juce::MouseEvent&) override { if (typing) edit(); else p->endChangeGesture(); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (e.y > getHeight() - 17) return; p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture(); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override { p->beginChangeGesture(); p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->getValue() + w.deltaY * (e.mods.isShiftDown() ? 0.02f : 0.12f))); p->endChangeGesture(); }
private:
    void edit()
    {
        ed = std::make_unique<juce::TextEditor>(); addAndMakeVisible (*ed); ed->setBounds (getLocalBounds().removeFromBottom (19)); ed->setFont (font (11.5f)); ed->setJustification (juce::Justification::centred); ed->setText (p->getCurrentValueAsText()); ed->selectAll(); ed->grabKeyboardFocus();
        auto close = [this] { juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<Knob> (this)] { if (sp != nullptr) sp->ed.reset(); }); };
        ed->onReturnKey = [this, close] { p->beginChangeGesture(); p->setValueNotifyingHost (p->getValueForText (ed->getText())); p->endChangeGesture(); close(); };
        ed->onEscapeKey = close; ed->onFocusLost = close;
    }
    void timerCallback() override { const float v = p->getValue(); if (v != shown) { shown = v; repaint(); } }
    juce::AudioProcessorValueTreeState& apvts; juce::RangedAudioParameter* p = nullptr; juce::String name; C col; bool bipolar, typing = false; juce::Point<float> last; float cur = 0, shown = -1;
    std::unique_ptr<juce::TextEditor> ed;
};

// flat button; toggles a parameter, or calls onClick
class Btn : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    Btn (juce::String t, C c = lime) : label (std::move (t)), col (c) { setRepaintsOnMouseActivity (true); }
    Btn& attach (juce::RangedAudioParameter* q) { p = q; startTimerHz (20); return *this; }
    std::function<void()> onClick; std::function<bool()> isOn; std::function<juce::String()> dynamicText;
    void poll() { startTimerHz (20); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f); const bool on = state(), en = isEnabled();
        g.setColour (on ? col.withAlpha (isMouseOver() ? 1.0f : 0.9f) : C (isMouseOver() ? 0xff2a2c25 : 0xff1c1e19)); g.fillRoundedRectangle (r, 4);
        g.setColour (on ? col : edge.brighter (0.1f)); g.drawRoundedRectangle (r, 4, 1);
        text (g, dynamicText ? dynamicText() : label, r.reduced (5, 0), 11, (on ? C (0xff10110d) : ink).withMultipliedAlpha (en ? 1.0f : 0.35f), left ? juce::Justification::centredLeft : juce::Justification::centred, true);
        if (left) { juce::Path a; a.addTriangle (0, 0, 8, 0, 4, 5); g.setColour (dim); g.fillPath (a, juce::AffineTransform::translation (r.getRight() - 15, r.getCentreY() - 2)); }
    }
    void mouseUp (const juce::MouseEvent& e) override { if (! contains (e.getPosition()) || ! isEnabled()) return; if (onClick) onClick(); else if (p != nullptr) { p->beginChangeGesture(); p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f); p->endChangeGesture(); } repaint(); }
    bool left = false;
private:
    bool state() const { return isOn ? isOn() : (p != nullptr && p->getValue() > 0.5f); }
    void timerCallback() override { const auto k = (state() ? "1" : "0") + (dynamicText ? dynamicText() : juce::String()); if (k != shown) { shown = k; repaint(); } }
    juce::String label, shown; C col; juce::RangedAudioParameter* p = nullptr;
};
}
