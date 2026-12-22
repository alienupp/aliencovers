#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginEditor.h"

namespace ac
{
// Transport / tool button drawn as an icon (it still has a name for screen readers and a tooltip).
class IconButton : public juce::Button
{
public:
    enum Icon { play, pause, stop, record, loop, metronome, undo };
    IconButton (const juce::String& title, Icon i) : juce::Button (title), icon (i) { setTitle (title); }

    void setIcon (Icon i) { if (i != icon) { icon = i; repaint(); } }
    juce::Colour onColour = col::accent, iconColour = col::text;
    bool prominent = false;   // the main action: filled with the accent colour

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        const bool on = getToggleState();
        auto base = prominent ? col::skin : on ? onColour.withAlpha (0.22f) : col::panel2;
        if (over) base = base.brighter (0.12f);
        if (down) base = base.darker (0.2f);
        g.setColour (base);
        ui::fillLeaf (g, r, 8.0f);
        if (! prominent) { g.setColour (on ? onColour : col::line); ui::drawLeaf (g, r, 8.0f, on ? 1.4f : 1.0f); }

        const auto c = prominent ? col::bg : on ? onColour : (isEnabled() ? iconColour : col::dim.withAlpha (0.5f));
        g.setColour (c);
        const auto b = r.withSizeKeepingCentre (16.0f, 16.0f);
        juce::Path p;
        const juce::PathStrokeType thin (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        switch (icon)
        {
            case play:   p.addTriangle (b.getX() + 2, b.getY(), b.getX() + 2, b.getBottom(), b.getRight(), b.getCentreY()); g.fillPath (p); break;
            case pause:  g.fillRoundedRectangle (b.getX() + 2, b.getY(), 4.5f, 16, 1.5f); g.fillRoundedRectangle (b.getRight() - 6.5f, b.getY(), 4.5f, 16, 1.5f); break;
            case stop:   g.fillRoundedRectangle (b.reduced (1.5f), 2.0f); break;
            case record: g.setColour (on ? onColour : col::warn); g.fillEllipse (b.reduced (1.0f)); break;
            case loop:
            {
                p.addCentredArc (b.getCentreX(), b.getCentreY(), 7, 7, 0, 0.5f, 5.6f, true);
                g.strokePath (p, thin);
                juce::Path a;
                const float ax = b.getCentreX() + 7 * std::sin (5.6f), ay = b.getCentreY() - 7 * std::cos (5.6f);
                a.addTriangle (ax - 1, ay - 5, ax + 5.5f, ay - 0.5f, ax - 1.5f, ay + 3.5f);
                g.fillPath (a);
                break;
            }
            case metronome:
                p.startNewSubPath (b.getX() + 5.5f, b.getY()); p.lineTo (b.getRight() - 5.5f, b.getY());
                p.lineTo (b.getRight() - 1.5f, b.getBottom()); p.lineTo (b.getX() + 1.5f, b.getBottom()); p.closeSubPath();
                p.startNewSubPath (b.getCentreX(), b.getBottom() - 4); p.lineTo (b.getRight(), b.getY() + 2);
                g.strokePath (p, thin);
                break;
            case undo:
            {
                p.addCentredArc (b.getCentreX() + 0.5f, b.getCentreY() + 1, 6.5f, 6.5f, 0, -1.2f, 2.6f, true);
                g.strokePath (p, thin);
                juce::Path a;
                const float ax = b.getCentreX() + 0.5f + 6.5f * std::sin (-1.2f), ay = b.getCentreY() + 1 - 6.5f * std::cos (-1.2f);
                a.addTriangle (ax - 4.5f, ay - 1.5f, ax + 4.5f, ay - 1.0f, ax - 0.5f, ay + 5.0f);
                g.fillPath (a);
                break;
            }
        }
    }

private:
    Icon icon;
};

// Start-screen action: a title with one line saying what it does.
class CardButton : public juce::Button
{
public:
    CardButton (const juce::String& t, const juce::String& d) : juce::Button (t), title (t), text (d) { setTitle (t); }
    bool primary = false;
    void setText (const juce::String& d) { text = d; repaint(); }
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        const float alpha = isEnabled() ? 1.0f : 0.4f;
        auto base = primary ? col::skin : col::panel2;
        if (over) base = base.brighter (primary ? 0.25f : 0.1f);
        if (down) base = base.darker (0.15f);
        g.setColour (base.withMultipliedAlpha (alpha));
        ui::fillLeaf (g, r, 10.0f);
        if (! primary) { g.setColour (over ? col::accent.withAlpha (0.7f) : col::line); ui::drawLeaf (g, r, 10.0f, 1.2f); }
        auto t = getLocalBounds().reduced (14, 9);
        g.setColour ((primary ? col::bg : col::text).withMultipliedAlpha (alpha));
        g.setFont (ui::font (15.0f));
        g.drawText (title, t.removeFromTop (20), juce::Justification::centredLeft);
        g.setColour ((primary ? col::bg.withAlpha (0.8f) : col::dim).withMultipliedAlpha (alpha));
        g.setFont (juce::FontOptions (12.5f));
        g.drawFittedText (text, t, juce::Justification::topLeft, 3, 0.9f);
    }
private:
    juce::String title, text;
};
} // namespace ac
