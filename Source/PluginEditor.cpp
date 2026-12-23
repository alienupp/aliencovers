#include "PluginEditor.h"
#include "GenrePresets.h"
#include "TempoMatchView.h"
#include "TempoTools.h"
#include "PianoRoll.h"
#include "Widgets.h"
#include "HelpView.h"
#include "StandaloneApp.h"
#include "BinaryData.h"
#include <map>

namespace ac
{
juce::Colour col::track (int i)
{
    static const juce::uint32 palette[] = { 0xff9bff1f, 0xff9f7bff, 0xffffd60b, 0xff35e6e0, 0xffff5fc8, 0xffff8a3c, 0xff5aa9ff, 0xff7dffb0 };
    return juce::Colour (palette[(size_t) i % 8]);
}

// ---------------------------------------------------------------------------------------------
juce::Path ui::leaf (juce::Rectangle<float> r, float size)
{
    juce::Path p;
    const float c = juce::jmin (size * 1.7f, juce::jmin (r.getWidth(), r.getHeight()) * 0.5f);
    const float s = juce::jmin (2.0f, c);
    p.startNewSubPath (r.getX() + c, r.getY());
    p.lineTo (r.getRight() - s, r.getY());
    p.quadraticTo (r.getRight(), r.getY(), r.getRight(), r.getY() + s);
    p.lineTo (r.getRight(), r.getBottom() - c);
    p.quadraticTo (r.getRight(), r.getBottom(), r.getRight() - c, r.getBottom());
    p.lineTo (r.getX() + s, r.getBottom());
    p.quadraticTo (r.getX(), r.getBottom(), r.getX(), r.getBottom() - s);
    p.lineTo (r.getX(), r.getY() + c);
    p.quadraticTo (r.getX(), r.getY(), r.getX() + c, r.getY());
    p.closeSubPath();
    return p;
}

juce::ColourGradient ui::ring (juce::Rectangle<float> r, float alpha)
{
    return { col::accent.withAlpha (alpha), r.getX(), r.getY(), juce::Colour (0xff712bf9).withAlpha (alpha), r.getRight(), r.getBottom(), false };
}

void ui::stitches (juce::Graphics& g, float x, float cy, juce::Colour c)
{
    g.setColour (c);
    g.drawLine (x, cy + 1.0f, x + 18.0f, cy - 1.0f, 1.6f);
    for (int i = 0; i < 4; ++i) g.drawLine (x + 3.0f + (float) i * 4.0f, cy - 4.0f, x + 3.0f + (float) i * 4.0f, cy + 4.0f, 1.6f);
}

// Deep space with the logo's ring rising behind the panels.
static juce::Image makeSpace (int w, int h, float scale)
{
    juce::Image img (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) w * scale)), juce::jmax (1, juce::roundToInt ((float) h * scale)), true);
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::scale (scale));
    const auto r = juce::Rectangle<int> (w, h).toFloat();
    g.fillAll (col::bg);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff712bf9).withAlpha (0.26f), r.getRight(), r.getHeight() * 0.35f, juce::Colours::transparentBlack, r.getWidth() * 0.35f, r.getBottom(), true));
    g.fillRect (r);
    g.setGradientFill (juce::ColourGradient (col::accent.withAlpha (0.12f), 0, 0, juce::Colours::transparentBlack, r.getWidth() * 0.4f, r.getHeight() * 0.5f, true));
    g.fillRect (r);
    juce::Random rnd (51);
    for (int i = 0; i < w * h / 5200; ++i)
    {
        const float size = 0.6f + 1.3f * std::pow (rnd.nextFloat(), 4.0f), a = 0.15f + 0.55f * rnd.nextFloat() * rnd.nextFloat();
        const auto tint = rnd.nextInt (5);
        g.setColour ((tint == 0 ? col::accent : tint == 1 ? col::accent2 : juce::Colours::white).withAlpha (a));
        g.fillEllipse (rnd.nextFloat() * r.getWidth(), rnd.nextFloat() * r.getHeight(), size, size);
    }
    const auto planet = juce::Rectangle<float> (r.getWidth() * 1.25f, r.getWidth() * 1.25f).withCentre ({ r.getCentreX(), r.getWidth() * 0.625f + 3.0f });
    for (auto [width, alpha] : { std::pair { 14.0f, 0.05f }, std::pair { 6.0f, 0.10f }, std::pair { 1.5f, 0.55f } })
    {
        g.setGradientFill (juce::ColourGradient (col::accent.withAlpha (alpha), 0, 0, juce::Colour (0xff712bf9).withAlpha (alpha), r.getRight(), 0, false));
        g.drawEllipse (planet, width);
    }
    return img;
}

static juce::String formatTime (double s)
{
    const int m = (int) (s / 60.0);
    return juce::String (m) + ":" + juce::String (s - m * 60.0, 1).paddedLeft ('0', 4);
}

// =============================================================================================
void LookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (juce::jmin (6, b.getWidth() / 10), 2), juce::Justification::centred, b.getHeight() >= 36 ? 2 : 1, 0.7f);
}

LookAndFeel::LookAndFeel()
{
   #if JUCE_WINDOWS
    // (fonts are resolved through the default look-and-feel, not this one)
    juce::LookAndFeel::getDefaultLookAndFeel().setDefaultSansSerifTypefaceName ("Segoe UI");
    setDefaultSansSerifTypefaceName ("Segoe UI");
   #elif JUCE_MAC
    juce::LookAndFeel::getDefaultLookAndFeel().setDefaultSansSerifTypefaceName ("Helvetica Neue");
    setDefaultSansSerifTypefaceName ("Helvetica Neue");
   #endif
    setColour (juce::ScrollBar::thumbColourId, col::line.brighter (0.25f));
    setColour (juce::TextEditor::backgroundColourId, col::bg);
    setColour (juce::TextEditor::textColourId, col::text);
    setColour (juce::TextEditor::outlineColourId, col::line);
    setColour (juce::TextEditor::focusedOutlineColourId, col::accent);
    setColour (juce::TextEditor::highlightColourId, col::accent.withAlpha (0.3f));
    setColour (juce::TextEditor::highlightedTextColourId, col::text);
    setColour (juce::CaretComponent::caretColourId, col::accent);
    setColour (juce::TooltipWindow::backgroundColourId, col::panel2);
    setColour (juce::TooltipWindow::textColourId, col::text);
    setColour (juce::TooltipWindow::outlineColourId, col::line);
    setColour (juce::PopupMenu::headerTextColourId, col::dim);
    setColour (juce::ResizableWindow::backgroundColourId, col::bg);
    setColour (juce::Label::textColourId, col::text);
    setColour (juce::TextButton::buttonColourId, col::panel2);
    setColour (juce::TextButton::buttonOnColourId, col::accent);
    setColour (juce::TextButton::textColourOffId, col::text);
    setColour (juce::TextButton::textColourOnId, col::bg);
    setColour (juce::ComboBox::backgroundColourId, col::panel2);
    setColour (juce::ComboBox::textColourId, col::text);
    setColour (juce::ComboBox::outlineColourId, col::line);
    setColour (juce::ComboBox::arrowColourId, col::accent);
    setColour (juce::PopupMenu::backgroundColourId, col::panel);
    setColour (juce::PopupMenu::textColourId, col::text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, col::accent.withAlpha (0.2f));
    setColour (juce::PopupMenu::highlightedTextColourId, col::accent);
    setColour (juce::Slider::textBoxTextColourId, col::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ToggleButton::textColourId, col::dim);
    setColour (juce::ToggleButton::tickColourId, col::accent);
    setColour (juce::ToggleButton::tickDisabledColourId, col::line);
    setColour (juce::AlertWindow::backgroundColourId, col::panel);
    setColour (juce::AlertWindow::textColourId, col::text);
}

void LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    auto b = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (6);
    const float r = juce::jmin (b.getWidth(), b.getHeight()) * 0.5f;
    const auto c = b.getCentre();
    const float a = start + pos * (end - start);
    const bool bipolar = s.getMinimum() < 0 && s.getMaximum() > 0;
    const float from = bipolar ? (start + end) * 0.5f : start;
    const auto accent = s.findColour (juce::Slider::rotarySliderFillColourId, true) == juce::Colour()
                            ? col::accent : s.findColour (juce::Slider::rotarySliderFillColourId);

    juce::Path track, value;
    track.addCentredArc (c.x, c.y, r, r, 0, start, end, true);
    value.addCentredArc (c.x, c.y, r, r, 0, juce::jmin (from, a), juce::jmax (from, a), true);
    g.setColour (col::line);
    g.strokePath (track, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (accent.withAlpha (0.25f));
    g.strokePath (value, juce::PathStrokeType (9.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (accent);
    g.strokePath (value, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // the alien's eye: a black glossy ball whose iris looks at the value
    const auto ball = b.withSizeKeepingCentre (r * 1.42f, r * 1.42f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2b2540), ball.getCentreX(), ball.getY(), juce::Colour (0xff050409), ball.getCentreX(), ball.getBottom(), false));
    g.fillEllipse (ball);
    g.setColour (accent.withAlpha (s.isMouseOverOrDragging() ? 0.7f : 0.28f));
    g.drawEllipse (ball, 1.2f);
    juce::Path iris;   // an almond, pointed at both ends
    const float len = r * 0.56f, wide = r * 0.15f;
    iris.startNewSubPath (0, -len * 0.5f);
    iris.quadraticTo (wide * 1.6f, 0, 0, len * 0.5f);
    iris.quadraticTo (-wide * 1.6f, 0, 0, -len * 0.5f);
    iris.closeSubPath();
    iris.applyTransform (juce::AffineTransform::translation (0, -r * 0.36f).rotated (a).translated (c.x, c.y));
    g.setColour (s.isEnabled() ? accent.brighter (0.25f) : col::dim);
    g.fillPath (iris);
    juce::Path glint;   // the light in the eye
    glint.addCentredArc (ball.getCentreX(), ball.getCentreY(), ball.getWidth() * 0.37f, ball.getWidth() * 0.37f, 0, -1.25f, -0.55f, true);
    g.setColour (juce::Colours::white.withAlpha (0.5f));
    g.strokePath (glint, juce::PathStrokeType (juce::jmax (1.2f, r * 0.07f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

}

void LookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle style, juce::Slider& s)
{
    if (style == juce::Slider::LinearVertical)   // mixer fader: groove, unity mark, cap
    {
        const float cx = (float) x + (float) w * 0.5f;
        auto groove = juce::Rectangle<float> (cx - 2.5f, (float) y, 5.0f, (float) h);
        g.setColour (col::bg);
        g.fillRoundedRectangle (groove, 2.5f);
        const auto c = s.findColour (juce::Slider::trackColourId);
        g.setColour (c.withAlpha (0.75f));
        g.fillRoundedRectangle (groove.withTop (pos), 2.5f);
        g.setColour (col::line.brighter (0.3f));
        const float unity = (float) s.getPositionOfValue (1.0);
        g.drawLine (cx - 14, unity, cx - 6, unity, 1.2f);
        g.drawLine (cx + 6, unity, cx + 14, unity, 1.2f);
        auto cap = juce::Rectangle<float> (juce::jmin (34.0f, (float) w), 16.0f).withCentre ({ cx, pos });
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (cap.translated (0, 2), 4.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff5d5380), 0, cap.getY(), juce::Colour (0xff251f3a), 0, cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 4.0f);
        g.setColour (c);
        g.fillRect (cap.reduced (4.0f, 7.2f));
        return;
    }
    auto b = juce::Rectangle<float> ((float) x, (float) y + h * 0.5f - 3.0f, (float) w, 6.0f);
    g.setColour (col::line);
    g.fillRoundedRectangle (b, 3.0f);
    const auto c = s.findColour (juce::Slider::trackColourId);
    g.setColour (c);
    g.fillRoundedRectangle (b.withRight (pos), 3.0f);
    g.fillEllipse (juce::Rectangle<float> (10, 10).withCentre ({ pos, b.getCentreY() }));
}

void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bgc, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool on = b.getToggleState();
    auto base = on ? b.findColour (juce::TextButton::buttonOnColourId) : bgc;
    if (over) base = base.brighter (0.12f);
    if (down) base = base.darker (0.2f);
    g.setColour (base);
    ui::fillLeaf (g, r, 6.0f);
    g.setColour (on ? base.brighter (0.3f) : col::line);
    ui::drawLeaf (g, r, 6.0f, 1.0f);
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<int> (w, h).toFloat().reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    ui::fillLeaf (g, r, 6.0f);
    g.setColour (col::line);
    ui::drawLeaf (g, r, 6.0f, 1.0f);
    juce::Path arrow;
    const float ax = (float) w - 16.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 5, ay - 2, ax + 5, ay - 2, ax, ay + 4);
    g.setColour (col::accent);
    g.fillPath (arrow);
}

void LookAndFeel::drawProgressBar (juce::Graphics& g, juce::ProgressBar&, int w, int h, double progress, const juce::String&)
{
    auto r = juce::Rectangle<int> (w, h).toFloat();
    g.setColour (col::panel2);
    g.fillRoundedRectangle (r, h * 0.5f);
    if (progress >= 0)
    {
        juce::ColourGradient grad (col::accent2, 0, 0, col::accent, (float) w, 0, false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (r.withWidth (juce::jmax ((float) h, (float) (w * progress))), h * 0.5f);
    }
}

Knob::Knob (const juce::String& caption)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 20);
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    slider.setColour (juce::Slider::textBoxTextColourId, col::text);
    slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    slider.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
    label.setText (caption, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    label.setFont (ui::font (12.0f));
    label.setColour (juce::Label::textColourId, col::dim);
    addAndMakeVisible (slider);
    addAndMakeVisible (label);
}

void Knob::resized()
{
    auto b = getLocalBounds();
    label.setBounds (b.removeFromTop (16));
    slider.setBounds (b);
}

// =============================================================================================
// Track header (left of each lane) and the arrangement view
// =============================================================================================
class TrackHeader : public juce::Component, public juce::FileDragAndDropTarget, public juce::SettableTooltipClient
{
public:
    TrackHeader (AlienCoversEditor& e, Track& t, int i) : editor (e), track (t), index (i)
    {
        for (auto* b : { &muteButton, &soloButton })
        {
            b->setClickingTogglesState (true);
            addAndMakeVisible (b);
        }
        muteButton.setColour (juce::TextButton::buttonOnColourId, col::warn);
        soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffd60b));
        muteButton.setToggleState (t.mute.load(), juce::dontSendNotification);
        soloButton.setToggleState (t.solo.load(), juce::dontSendNotification);
        muteButton.onClick = [this] { track.mute = muteButton.getToggleState(); if (onChanged) onChanged(); };
        soloButton.onClick = [this] { track.solo = soloButton.getToggleState(); if (onChanged) onChanged(); };
        setTooltip (t.isStem() ? TRANS ("Separated from the original recording. Double-click its lane to see and tune it; right-click for more.")
                  : t.isAudio ? TRANS ("Audio track. Double-click its lane to record, tune or change the voice; right-click for more.")
                              : TRANS ("Right-click: change the sound (built-in, your sample, VST3), rename or delete. Drop an audio file here to use it as the sound."));
        muteButton.setTooltip (TRANS ("Mute"));
        soloButton.setTooltip (TRANS ("Solo: hear only this track"));
        volume.setTooltip (TRANS ("Volume"));

        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        volume.setRange (0.0, 1.5);
        volume.setValue (t.gain.load(), juce::dontSendNotification);
        volume.setColour (juce::Slider::trackColourId, col::track (i));
        volume.onValueChange = [this] { track.gain = (float) volume.getValue(); editor.markMixerDirty(); };
        volume.setDoubleClickReturnValue (true, 0.8);
        addAndMakeVisible (volume);
    }

    void syncFromTrack()
    {
        volume.setValue (track.gain.load(), juce::dontSendNotification);
        muteButton.setToggleState (track.mute.load(), juce::dontSendNotification);
        soloButton.setToggleState (track.solo.load(), juce::dontSendNotification);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const bool selected = editor.getSelectedTrack() == index;
        auto r = getLocalBounds().toFloat().reduced (2.0f, 2.0f);
        g.setColour (selected ? col::panel2.brighter (0.08f) : col::panel2);
        ui::fillLeaf (g, r, 6.0f);
        g.setColour (col::track (index));
        g.fillRoundedRectangle (r.withWidth (4.0f), 2.0f);
        if (selected) { g.setColour (col::track (index).withAlpha (0.6f)); ui::drawLeaf (g, r, 6.0f, 1.2f); }

        auto text = getLocalBounds().reduced (12, 4).withTrimmedRight (74);
        g.setColour (col::text);
        g.setFont (ui::font (15.0f));
        g.drawText (lang::trackLabel (track.name), text.removeFromTop (text.getHeight() / 2), juce::Justification::bottomLeft);
        g.setColour (col::dim);
        g.setFont (juce::FontOptions (12.5f));
        juce::String inst = TRANS (instrumentNames()[track.instrument.load()]);
        if (track.instrumentPlugin != nullptr) inst = "VST: " + track.instrumentPlugin->name;
        else if (track.instrument.load() == (int) Instrument::Sampler)
            inst = track.sample != nullptr ? track.sample->file.getFileNameWithoutExtension() : juce::String (TRANS ("Sampler (empty)"));
        int fx = 0;
        for (auto& s : track.inserts) fx += s != nullptr ? 1 : 0;
        juce::String what = trf ("%1 notes", (int) track.notes.size());
        if (track.isAudio)
        {
            inst = track.isStem() ? juce::String (TRANS ("Original audio")) : track.clip == nullptr ? juce::String (TRANS ("Audio track, empty"))
                 : track.voiceSource != nullptr ? juce::String (TRANS ("AI voice")) : juce::String (TRANS ("Audio"));
            what = track.tunedClip != nullptr ? (track.useTuned.load() ? TRANS ("tuned") : TRANS ("tuning off")) : juce::String();
        }
        else if (track.notes.empty()) what = TRANS ("empty");
        if (what.isNotEmpty()) inst << ", " << what;
        g.drawText (inst + (fx > 0 ? ", " + juce::String (fx) + " FX" : juce::String()),
                    text, juce::Justification::topLeft);
    }

    bool isInterestedInFileDrag (const juce::StringArray& f) override { return f.size() == 1 && juce::File (f[0]).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3"); }
    void filesDropped (const juce::StringArray& f, int, int) override { editor.dropOnTrack (index, juce::File (f[0])); }

    void resized() override
    {
        auto b = getLocalBounds().reduced (6, 6);
        auto right = b.removeFromRight (66);
        auto top = right.removeFromTop (juce::jmin (24, right.getHeight() / 2));
        muteButton.setBounds (top.removeFromLeft (32));
        soloButton.setBounds (top.withTrimmedLeft (2));
        volume.setBounds (right);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        editor.selectTrack (index);
        if (e.mods.isPopupMenu()) editor.showTrackMenu (index);
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { editor.openInEditor (index); }

    std::function<void()> onChanged;

private:
    AlienCoversEditor& editor;
    Track& track;
    int index;
    juce::TextButton muteButton { "M" }, soloButton { "S" };
    juce::Slider volume;
};

// =============================================================================================
// Arrangement: ruler, track lanes with notes, playhead, beat-snapped range selection
// =============================================================================================
class ArrangementView : public juce::Component, private juce::ScrollBar::Listener
{
public:
    ArrangementView (AlienCoversEditor& e, AlienCoversProcessor& p) : editor (e), proc (p)
    {
        addAndMakeVisible (headerHolder);
        for (auto* b : { &zoomOut, &zoomIn, &fitButton }) addAndMakeVisible (b);
        zoomIn.onClick  = [this] { zoom (1.6, viewStart + viewLen * 0.5); };
        zoomOut.onClick = [this] { zoom (1.0 / 1.6, viewStart + viewLen * 0.5); };
        fitButton.onClick = [this] { fit(); };
        zoomIn.setTooltip (TRANS ("Zoom in (Ctrl + mouse wheel)"));
        zoomOut.setTooltip (TRANS ("Zoom out (Ctrl + mouse wheel)"));
        fitButton.setTooltip (TRANS ("Show the whole song"));
        for (auto* s : { &hbar, &vbar }) { s->setAutoHide (true); s->addListener (this); addAndMakeVisible (s); }
    }

    void setSong (std::shared_ptr<Song> s)
    {
        const bool other = s != song;
        song = std::move (s);
        headers.clear();
        if (song != nullptr)
            for (int i = 0; i < (int) song->tracks.size(); ++i)
            {
                auto* h = headers.add (new TrackHeader (editor, *song->tracks[(size_t) i], i));
                h->onChanged = [this] { invalidate(); editor.markMixerDirty(); };
                headerHolder.addAndMakeVisible (h);
            }
        if (song == nullptr || selEnd > song->duration) selStart = selEnd = 0;
        if (other) { viewStart = 0; viewLen = 0; scrollY = 0; }
        invalidate();
        resized();
    }

    void invalidate() { cache = {}; repaint(); }
    void refreshHeaders() { for (auto* h : headers) h->syncFromTrack(); updateBars(); invalidate(); }
    void showTrack (int i)   // scroll the selected track into view
    {
        if (i < 0 || i >= headers.size()) return;
        const int y = i * laneH, h = getHeight() - rulerH - barH;
        if (h < laneH) return;   // not laid out yet
        if (y < scrollY) setScrollY (y);
        else if (y + laneH > scrollY + h) setScrollY (y + laneH - h);
    }

    bool hasSelection() const { return selEnd > selStart + 1.0e-3; }
    double selStart = 0, selEnd = 0;
    void setSelection (double a, double b) { selStart = a; selEnd = b; repaint(); editor.selectionChanged(); }

    void fit() { viewStart = 0; viewLen = 0; updateBars(); invalidate(); }
    void zoom (double factor, double anchor)
    {
        if (song == nullptr) return;
        const double old = visibleLen();
        const double len = juce::jlimit (juce::jmin (2.0, total()), total(), old / factor);
        viewStart = anchor - (anchor - viewStart) * len / old;
        viewLen = len;
        updateBars();
        invalidate();
    }

    void resized() override
    {
        cache = {};
        auto corner = juce::Rectangle<int> (0, 0, headerW, rulerH).reduced (4, 5);
        fitButton.setBounds (corner.removeFromRight (44));
        corner.removeFromRight (4);
        zoomIn.setBounds (corner.removeFromRight (28));
        corner.removeFromRight (4);
        zoomOut.setBounds (corner.removeFromRight (28));
        headerHolder.setBounds (0, rulerH, headerW, juce::jmax (0, getHeight() - rulerH - barH));
        hbar.setBounds (headerW + 6, getHeight() - barH, getWidth() - headerW - 8 - 12, barH - 2);
        vbar.setBounds (getWidth() - 11, rulerH, 10, juce::jmax (0, getHeight() - rulerH - barH));
        const int n = headers.size();
        laneH = n > 0 ? juce::jlimit (46, 84, headerHolder.getHeight() / n) : 46;
        setScrollY (scrollY);
    }

    juce::Rectangle<int> laneArea() const
    {
        const int w = getWidth() - headerW - 8 - (vbar.isVisible() ? 12 : 0);
        return { headerW + 6, rulerH, juce::jmax (1, w), juce::jmax (1, juce::jmin (headers.size() * laneH, getHeight() - rulerH - barH)) };
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (col::panel);
        ui::fillLeaf (g, getLocalBounds().toFloat(), 10.0f);
        if (song == nullptr || song->duration <= 0) return;
        if (cache.isNull() || cache.getWidth() != getWidth() || cache.getHeight() != getHeight()) renderCache();
        g.drawImageAt (cache, 0, 0);

        auto lanes = laneArea();
        const float bottom = (float) lanes.getBottom();
        g.reduceClipRegion (lanes.getX(), 0, lanes.getWidth(), getHeight() - barH);

        if (hasSelection())
        {
            const float x1 = xOf (selStart), x2 = xOf (selEnd);
            const auto c = proc.loopEnabled.load() ? col::accent : col::accent2;
            g.setColour (c.withAlpha (0.13f));
            g.fillRect (juce::Rectangle<float> (x1, 0.0f, x2 - x1, bottom));
            g.setColour (c.withAlpha (0.8f));
            g.fillRect (juce::Rectangle<float> (x1, 0.0f, x2 - x1, 4.0f));
            g.fillRect (x1, 0.0f, 1.0f, bottom);
            g.fillRect (x2, 0.0f, 1.0f, bottom);
        }

        const float x = xOf (proc.getPosition());
        const auto c = proc.recording.load() ? col::warn : col::accent;
        g.setColour (c.withAlpha (0.2f));
        g.fillRect (juce::Rectangle<float> (x - 3.0f, 0.0f, 6.0f, bottom));
        g.setColour (c);
        g.drawLine (x, 0.0f, x, bottom, 1.5f);
        juce::Path head;
        head.addTriangle (x - 6, 0, x + 6, 0, x, 8);
        g.fillPath (head);
    }

    void followPlayhead()   // zoomed in: turn the page when the playhead leaves the view
    {
        if (song == nullptr || viewLen <= 0 || dragging || ! proc.isPlaying()) return;
        const double p = proc.getPosition();
        if (p > viewStart + viewLen || p < viewStart) { viewStart = p - viewLen * 0.05; updateBars(); invalidate(); }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const double d = w.deltaY != 0 ? w.deltaY : w.deltaX;
        if (e.mods.isCommandDown() || e.mods.isCtrlDown()) zoom (std::pow (2.0, d * 1.5), timeAt (e.getEventRelativeTo (this).x));
        else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY)) { viewStart -= d * visibleLen() * 0.4; if (viewLen > 0) { updateBars(); invalidate(); } else viewStart = 0; }
        else setScrollY (scrollY - (int) std::round (d * 200.0));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = false;
        downTime = timeAt (e.x);
        const int i = laneAt (e.y);
        if (i >= 0 && e.x >= laneArea().getX())
        {
            editor.selectTrack (i);
            if (e.mods.isPopupMenu()) editor.showTrackMenu (i);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (song == nullptr || e.getMouseDownX() < laneArea().getX() || e.mods.isPopupMenu()) return;
        if (! dragging && e.getDistanceFromDragStart() < 5) return;
        dragging = true;
        double a = snap (downTime), b = snap (timeAt (e.x));
        if (b < a) std::swap (a, b);
        setSelection (a, b);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool was = dragging;
        dragging = false;
        if (song == nullptr || was || e.x < laneArea().getX() || e.mods.isPopupMenu()) return;
        if (! e.mods.isShiftDown()) setSelection (0, 0);
        proc.seek (downTime);
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int i = laneAt (e.y);
        if (i >= 0) editor.openInEditor (i);
    }

private:
    int laneAt (int y) const
    {
        if (song == nullptr || y < rulerH) return -1;
        const int i = (y - rulerH + scrollY) / juce::jmax (1, laneH);
        return i >= 0 && i < headers.size() ? i : -1;
    }
    double total() const { return song != nullptr ? juce::jmax (0.5, song->duration) : 1.0; }
    double visibleLen() const { return viewLen > 0 ? viewLen : total(); }
    float xOf (double t) const
    {
        auto lanes = laneArea();
        return (float) lanes.getX() + (float) ((t - viewStart) / visibleLen()) * (float) lanes.getWidth();
    }
    double timeAt (int x) const
    {
        if (song == nullptr) return 0;
        auto lanes = laneArea();
        return juce::jlimit (0.0, song->duration, viewStart + (double) (x - lanes.getX()) / lanes.getWidth() * visibleLen());
    }
    double snap (double t) const { return juce::jlimit (0.0, song->duration, song->snapToBeats (t, 1.0)); }

    void setScrollY (int y)
    {
        const int content = headers.size() * laneH;
        scrollY = juce::jlimit (0, juce::jmax (0, content - headerHolder.getHeight()), y);
        for (int i = 0; i < headers.size(); ++i) headers[i]->setBounds (0, i * laneH - scrollY, headerW, laneH);
        updateBars();
        invalidate();
    }

    void updateBars()
    {
        const double len = visibleLen();
        if (len >= total() - 1.0e-6) { viewLen = 0; viewStart = 0; }
        else viewStart = juce::jlimit (0.0, total() - len, viewStart);
        hbar.setRangeLimits (0.0, total(), juce::dontSendNotification);
        hbar.setCurrentRange (viewStart, visibleLen(), juce::dontSendNotification);
        const double page = juce::jmax (1, headerHolder.getHeight());
        vbar.setRangeLimits (0.0, juce::jmax (page, (double) headers.size() * laneH), juce::dontSendNotification);
        vbar.setCurrentRange (scrollY, page, juce::dontSendNotification);
        fitButton.setEnabled (viewLen > 0);
    }
    void scrollBarMoved (juce::ScrollBar* b, double start) override
    {
        if (b == &hbar) { viewStart = start; invalidate(); }
        else setScrollY ((int) start);
    }

    void renderCache()
    {
        cache = juce::Image (juce::Image::ARGB, juce::jmax (1, getWidth()), juce::jmax (1, getHeight()), true);
        juce::Graphics g (cache);
        auto lanes = laneArea();
        const double t1 = viewStart + visibleLen();
        g.reduceClipRegion (lanes.getX(), 0, lanes.getWidth(), getHeight() - barH);

        const bool solo = song->anySolo();
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (lanes);
            for (int i = 0; i < headers.size(); ++i)
            {
                auto lane = juce::Rectangle<int> (lanes.getX(), rulerH + i * laneH - scrollY + 2, lanes.getWidth(), laneH - 4).toFloat();
                if (lane.getBottom() < (float) rulerH || lane.getY() > (float) lanes.getBottom()) continue;
                g.setColour (col::bg.withAlpha (0.6f));
                g.fillRoundedRectangle (lane, 4.0f);
            }
        }

        // bars, from the song's own beats
        const int bar0 = (int) std::floor (song->beatAt (viewStart) / 4.0), bar1 = (int) std::ceil (song->beatAt (t1) / 4.0);
        const double pxPerBar = lanes.getWidth() / juce::jmax (1.0, (double) (bar1 - bar0));
        int every = 1;
        while (every * pxPerBar < 44.0) every *= 2;
        for (int bar = bar0; bar <= bar1; ++bar)
        {
            const bool major = ((bar % every) + every) % every == 0;
            if (! major && pxPerBar < 6.0) continue;
            const float x = xOf (song->timeAtBeat (bar * 4.0));
            g.setColour (major ? col::line.brighter (0.3f) : col::line.withAlpha (0.5f));
            g.fillRect (x, major ? 6.0f : (float) rulerH, 1.0f, (float) lanes.getBottom() - (major ? 6.0f : (float) rulerH));
            if (major && bar >= 0)
            {
                g.setColour (col::dim);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText (juce::String (bar + 1), (int) x + 4, 2, 40, 15, juce::Justification::left);
            }
            if (pxPerBar > 90.0)
                for (int k = 1; k < 4; ++k) { g.setColour (col::line.withAlpha (0.35f)); g.fillRect (xOf (song->timeAtBeat (bar * 4.0 + k)), (float) rulerH, 1.0f, (float) lanes.getHeight()); }
        }

        // chords under the bar numbers (skipped where they would overlap)
        const juce::Font chordFont (ui::font (13.0f));
        g.setFont (chordFont);
        float lastRight = -1.0e9f;
        for (auto& ch : song->chords)
        {
            const float x = xOf (ch.time);
            const float w = (float) juce::GlyphArrangement::getStringWidthInt (chordFont, ch.name) + 7.0f;
            if (x < lastRight || x < (float) lanes.getX() - w || x > (float) lanes.getRight() || ch.name == "-") continue;
            g.setColour (col::accent2.brighter (0.5f));
            g.drawText (ch.name, (int) x + 4, 19, (int) w + 2, 16, juce::Justification::left);
            lastRight = x + w;
        }

        g.reduceClipRegion (lanes);
        for (int i = 0; i < headers.size(); ++i)
        {
            auto& t = *song->tracks[(size_t) i];
            auto lane = juce::Rectangle<int> (lanes.getX(), rulerH + i * laneH - scrollY + 2, lanes.getWidth(), laneH - 4).toFloat();
            if (lane.getBottom() < (float) rulerH || lane.getY() > (float) lanes.getBottom()) continue;
            const bool audible = ! t.mute.load() && (! solo || t.solo.load());
            const auto c = col::track (i).withAlpha (audible ? 0.95f : 0.28f);

            if (t.isAudio) { drawAudio (g, t, lane, c); continue; }
            if (t.notes.empty())
            {
                g.setColour (col::dim);
                g.setFont (juce::FontOptions (13.0f));
                g.drawText (TRANS ("Empty: press REC and play, or double-click to draw notes"), lane.reduced (10, 0), juce::Justification::centredLeft);
                continue;
            }

            int lo = 127, hi = 0;
            for (auto& n : t.notes) { lo = juce::jmin (lo, n.note); hi = juce::jmax (hi, n.note); }
            const float range = (float) juce::jmax (t.isDrums ? 1 : 12, hi - lo + 1);
            const float noteH = juce::jlimit (2.0f, t.isDrums ? lane.getHeight() * 0.5f : 8.0f, (lane.getHeight() - 6.0f) / range);
            for (auto& n : t.notes)
            {
                if (n.end < viewStart || n.start > t1) continue;
                const float x1 = xOf (n.start), x2 = t.isDrums ? x1 + 2.0f : juce::jmax (x1 + 1.5f, xOf (n.end) - 0.5f);
                const float y = lane.getBottom() - 3.0f - ((float) (n.note - lo) + 0.5f) / range * (lane.getHeight() - 6.0f) - noteH * 0.5f;
                g.setColour (c.withMultipliedAlpha (0.45f + 0.55f * n.velocity));
                g.fillRect (juce::Rectangle<float> (x1, y, x2 - x1, noteH));
            }
        }
    }

    void drawAudio (juce::Graphics& g, const Track& t, juce::Rectangle<float> lane, juce::Colour c)
    {
        const auto* clip = t.activeClip();
        if (clip == nullptr)
        {
            g.setColour (col::dim);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (TRANS ("Empty: double-click to record or import audio"), lane.reduced (10, 0), juce::Justification::centredLeft);
            return;
        }
        const auto& pk = clip->peaks();
        const float mid = lane.getCentreY(), half = lane.getHeight() * 0.46f;
        const double secPerPx = visibleLen() / lane.getWidth(), perPeak = clip->sampleRate / 256.0;
        static const AudioRegion whole { 0, 0, 1.0e6 };
        const auto* rs = t.regions.empty() ? &whole : t.regions.data();
        const size_t nr = t.regions.empty() ? 1 : t.regions.size();
        g.setColour (c.withMultipliedAlpha (0.85f));
        for (size_t k = 0; k < nr; ++k)
        {
            const auto& r = rs[k];
            const double a = juce::jmax (r.at, viewStart), b = juce::jmin (r.at + r.len, viewStart + visibleLen());
            for (int x = (int) xOf (a); x < (int) std::ceil (xOf (b)); ++x)
            {
                const double tm = juce::jmax (a, viewStart + (x - lane.getX()) * secPerPx);
                const double src = (r.from + (tm - r.at) - clip->start) * perPeak;
                const int i0 = (int) src, i1 = juce::jmax (i0 + 1, (int) (src + secPerPx * perPeak));
                if (src < 0 || i0 >= (int) pk.size()) continue;
                float v = 0;
                for (int i = i0; i < juce::jmin (i1, (int) pk.size()); ++i) v = juce::jmax (v, pk[(size_t) i]);
                const float h = juce::jmax (0.5f, std::pow (v, 0.7f) * half);   // (gentle curve: quiet parts stay visible)
                g.fillRect ((float) x, mid - h, 1.0f, h * 2);
            }
            if (nr > 1 && r.at > 0) { g.setColour (col::text.withAlpha (0.35f)); g.fillRect (xOf (r.at), lane.getY(), 1.0f, lane.getHeight()); g.setColour (c.withMultipliedAlpha (0.85f)); }
        }
    }

    AlienCoversEditor& editor;
    AlienCoversProcessor& proc;
    std::shared_ptr<Song> song;
    juce::Component headerHolder;
    juce::OwnedArray<TrackHeader> headers;
    juce::TextButton zoomOut { "-" }, zoomIn { "+" }, fitButton { TRANS ("FIT") };
    juce::ScrollBar hbar { false }, vbar { true };
    juce::Image cache;
    static constexpr int rulerH = 38, headerW = 254, barH = 12;
    int laneH = 46, scrollY = 0;
    double viewStart = 0, viewLen = 0;   // seconds; viewLen 0 = the whole song
    bool dragging = false;
    double downTime = 0;
};

// =============================================================================================
// On-screen piano: mouse or computer keys, plays (and records onto) the selected track
// =============================================================================================
class KeysPanel : public juce::Component, private juce::MidiKeyboardState::Listener
{
public:
    explicit KeysPanel (AlienCoversProcessor& p) : proc (p), keyboard (state, juce::MidiKeyboardComponent::horizontalKeyboard)
    {
        state.addListener (this);
        keyboard.setAvailableRange (24, 96);
        keyboard.setKeyPressBaseOctave (5);
        keyboard.setOctaveForMiddleC (4);
        keyboard.setKeyWidth (24.0f);
        keyboard.setScrollButtonsVisible (false);
        keyboard.setColour (juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour (0xffdfe8e4));
        keyboard.setColour (juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour (0xff14111f));
        keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, col::accent.withAlpha (0.75f));
        keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, col::accent.withAlpha (0.25f));
        keyboard.setColour (juce::MidiKeyboardComponent::shadowColourId, juce::Colours::transparentBlack);
        addAndMakeVisible (keyboard);
        quantize.setToggleState (proc.quantizeRecording.load(), juce::dontSendNotification);
        quantize.onClick = [this] { proc.quantizeRecording = quantize.getToggleState(); };
        quantize.setTooltip (TRANS ("Snap what you record to 1/16 of the beat"));
        addAndMakeVisible (quantize);
        for (auto* b : { &down, &up }) addAndMakeVisible (b);
        down.onClick = [this] { setOctave (octave - 1); };
        up.onClick = [this] { setOctave (octave + 1); };
        hint.setFont (juce::FontOptions (13.0f));
        hint.setColour (juce::Label::textColourId, col::dim);
        hint.setText (TRANS ("Keys A-K play the white notes, W E T Y U the black ones. Press REC to record onto the selected track."), juce::dontSendNotification);
        hint.setMinimumHorizontalScale (0.8f);
        addAndMakeVisible (hint);
    }
    ~KeysPanel() override { state.removeListener (this); }

    void grab() { if (keyboard.isShowing()) keyboard.grabKeyboardFocus(); }
    void visibilityChanged() override { if (isVisible()) quantize.setToggleState (proc.quantizeRecording.load(), juce::dontSendNotification); }
    void resized() override
    {
        auto b = getLocalBounds();
        auto row = b.removeFromTop (28);
        up.setBounds (row.removeFromRight (70));
        row.removeFromRight (4);
        down.setBounds (row.removeFromRight (70));
        row.removeFromRight (10);
        quantize.setBounds (row.removeFromRight (130));
        hint.setBounds (row);
        b.removeFromTop (6);
        keyboard.setBounds (b);
        keyboard.setKeyWidth (juce::jmax (18.0f, (float) b.getWidth() / 43.0f));   // C1..C7: 43 white keys
    }

private:
    void setOctave (int o)
    {
        octave = juce::jlimit (2, 7, o);
        keyboard.setKeyPressBaseOctave (octave);
        grab();
    }
    void handleNoteOn (juce::MidiKeyboardState*, int, int note, float v) override { proc.playKey (note, juce::jmax (0.05f, v)); }
    void handleNoteOff (juce::MidiKeyboardState*, int, int note, float) override { proc.playKey (note, 0.0f); }

    AlienCoversProcessor& proc;
    juce::MidiKeyboardState state;
    juce::MidiKeyboardComponent keyboard;
    juce::ToggleButton quantize { TRANS ("Quantize rec") };
    juce::TextButton down { TRANS ("OCT -") }, up { "OCT +" };
    juce::Label hint;
    int octave = 5;
};
// =============================================================================================
// 4x4 drum pads: mouse or keyboard (1234 / QWER / ASDF / ZXCV), records into Pad tracks
// =============================================================================================
class PadsPanel : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit PadsPanel (AlienCoversProcessor& p) : proc (p)
    {
        setWantsKeyboardFocus (true);
        quantize.setToggleState (proc.quantizeRecording.load(), juce::dontSendNotification);
        quantize.onClick = [this] { proc.quantizeRecording = quantize.getToggleState(); };
        addAndMakeVisible (quantize);

        kitBox.addItemList ({ TRANS ("808 Kit"), TRANS ("Dembow Kit"), TRANS ("EDM Kit"), TRANS ("Drum Kit") }, 1);
        kitBox.setSelectedId (4, juce::dontSendNotification);
        kitBox.onChange = [this] { applyKit(); };
        addAndMakeVisible (kitBox);

        // genre loop presets
        for (auto& pr : genrePresets())
            presetBox.addItem (juce::String (pr.name) + "  (" + juce::String ((int) pr.bpm) + ")", presetBox.getNumItems() + 1);
        presetBox.setTextWhenNothingSelected (TRANS ("Loop preset..."));
        barsBox.addItemList ({ TRANS ("1 bar"), TRANS ("2 bars"), TRANS ("4 bars"), TRANS ("8 bars") }, 1);
        barsBox.setSelectedId (3, juce::dontSendNotification);
        withBass.setToggleState (true, juce::dontSendNotification);
        loadButton.setColour (juce::TextButton::buttonColourId, col::accent.withAlpha (0.2f));
        loadButton.onClick = [this] { loadPreset(); };
        presetBox.onChange = [this] { loadPreset(); };
        for (juce::Component* c : { (juce::Component*) &presetBox, (juce::Component*) &barsBox,
                                    (juce::Component*) &withBass, (juce::Component*) &loadButton })
            addAndMakeVisible (c);
        startTimerHz (30);
    }

    void loadPreset()
    {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx < 0) return;
        static const int barCounts[] = { 1, 2, 4, 8 };
        proc.loadGenrePreset (idx, barCounts[juce::jlimit (0, 3, barsBox.getSelectedId() - 1)], withBass.getToggleState(), true);
        static const Instrument kits[] = { Instrument::Kit808, Instrument::KitDembow, Instrument::KitEdm, Instrument::DrumKit };
        for (int k = 0; k < 4; ++k)
            if (kits[k] == genrePresets()[(size_t) idx].kit) kitBox.setSelectedId (k + 1, juce::dontSendNotification);
    }

    struct Pad { const char* label; int note; char key; int group; };
    static const Pad* layout()
    {
        static const Pad pads[16] = {
            { "TIMBAL HI", 65, '1', 3 }, { "TIMBAL LO", 66, '2', 3 }, { "TOM", 45, '3', 3 },     { "CRASH", 49, '4', 2 },
            { "CONGA HI", 63, 'Q', 3 },  { "CONGA LO", 64, 'W', 3 },  { "BONGO", 60, 'E', 3 },   { "COWBELL", 56, 'R', 3 },
            { "HAT", 42, 'A', 2 },       { "OPEN HAT", 46, 'S', 2 },  { "GUIRA", 74, 'D', 3 },   { "SHAKER", 82, 'F', 3 },
            { "KICK", 36, 'Z', 0 },      { "SNARE", 38, 'X', 1 },     { "CLAP", 39, 'C', 1 },    { "RIM", 37, 'V', 1 },
        };
        return pads;
    }

    void paint (juce::Graphics& g) override
    {
        static const juce::Colour groupCol[4] = { col::accent, juce::Colour (0xffff6bb5), juce::Colour (0xff4fc3ff), juce::Colour (0xffffd60b) };
        const double now = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 16; ++i)
        {
            auto r = padBounds (i).toFloat();
            const auto& p = layout()[i];
            const float flash = (float) juce::jlimit (0.0, 1.0, 1.0 - (now - hitTime[i]) / 180.0);
            const auto c = groupCol[p.group];
            g.setColour (col::panel2.interpolatedWith (c, 0.12f + 0.6f * flash));
            ui::fillLeaf (g, r, 8.0f);
            g.setColour (c.withAlpha (0.35f + 0.65f * flash));
            ui::drawLeaf (g, r.reduced (0.5f), 8.0f, 1.5f);
            g.setColour (col::text);
            g.setFont (ui::font (11.5f));
            g.drawText (p.label, r.reduced (6, 4), juce::Justification::bottomLeft);
            g.setColour (col::dim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::charToString ((juce::juce_wchar) p.key), r.reduced (7, 5), juce::Justification::topRight);
            if (auto smp = proc.getPadSample (p.note))   // a loaded sample replaces the kit sound
            {
                g.setColour (c);
                g.setFont (ui::font (9.5f));
                g.drawFittedText (smp->file.getFileNameWithoutExtension(), r.reduced (6, 5).withTrimmedRight (14).toNearestInt(), juce::Justification::topLeft, 1, 0.6f);
            }
            if (i == dropTarget)
            {
                g.setColour (col::accent);
                ui::drawLeaf (g, r.reduced (1.5f), 8.0f, 2.5f);
            }
        }
    }

    // --- samples on pads: right-click menu or drop an audio file -------------------------------
    bool isInterestedInFileDrag (const juce::StringArray& f) override
    {
        return f.size() == 1 && juce::File (f[0]).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
    }
    void fileDragMove (const juce::StringArray&, int x, int y) override { dropTarget = padAt ({ x, y }); repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropTarget = -1; repaint(); }
    void filesDropped (const juce::StringArray& f, int x, int y) override
    {
        dropTarget = -1;
        const int i = padAt ({ x, y });
        if (i >= 0) loadSample (i, juce::File (f[0]));
        repaint();
    }

    void loadSample (int i, const juce::File& file)
    {
        juce::String err;
        if (! proc.loadPadSample (layout()[i].note, file, err))
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AlienCovers", err);
        repaint();
    }

    void showPadMenu (int i)
    {
        const auto& p = layout()[i];
        juce::PopupMenu m;
        m.addSectionHeader (trf ("%1 pad", p.label));
        m.addItem (TRANS ("Load sample..."), [this, i]
        {
            chooser = std::make_unique<juce::FileChooser> (trf ("Sample for the %1 pad", layout()[i].label),
                                                           juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this, i] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) loadSample (i, fc.getResult()); });
        });
        m.addItem (TRANS ("Use kit sound (clear sample)"), proc.getPadSample (p.note) != nullptr, false,
                   [this, i] { proc.clearPadSample (layout()[i].note); repaint(); });
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    void resized() override
    {
        auto b = getLocalBounds();
        auto side = b.removeFromRight (190).reduced (8, 0);
        presetBox.setBounds (side.removeFromTop (26));
        side.removeFromTop (4);
        auto row = side.removeFromTop (24);
        barsBox.setBounds (row.removeFromLeft (row.getWidth() / 2 - 2));
        withBass.setBounds (row.withTrimmedLeft (6));
        side.removeFromTop (4);
        loadButton.setBounds (side.removeFromTop (28));
        side.removeFromTop (10);
        kitBox.setBounds (side.removeFromTop (26));
        side.removeFromTop (4);
        quantize.setBounds (side.removeFromTop (22));
        padArea = b;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        const int i = padAt (e.getPosition());
        if (i < 0) return;
        if (e.mods.isPopupMenu()) { showPadMenu (i); return; }
        auto r = padBounds (i);
        const float vel = 0.55f + 0.45f * (1.0f - (float) (e.y - r.getY()) / (float) r.getHeight());   // hit higher = harder
        trigger (i, vel);
    }

    int padAt (juce::Point<int> pt) const
    {
        for (int i = 0; i < 16; ++i)
            if (padBounds (i).contains (pt)) return i;
        return -1;
    }

    bool keyPressed (const juce::KeyPress& k) override   // swallow pad-key repeats; keyStateChanged triggers
    {
        const auto c = juce::CharacterFunctions::toUpperCase (k.getTextCharacter());
        const auto m = k.getModifiers();
        for (int i = 0; i < 16; ++i)
            if (c == (juce::juce_wchar) layout()[i].key && ! m.isCommandDown() && ! m.isCtrlDown() && ! m.isAltDown() && ! m.isShiftDown()) return true;
        return false;
    }

    bool keyStateChanged (bool) override
    {
        bool handled = false;
        // Ctrl / Alt / Shift + key are shortcuts (Ctrl+Z, Ctrl+X...), not pad hits
        const auto mods = juce::ModifierKeys::getCurrentModifiersRealtime();
        const bool modified = mods.isCtrlDown() || mods.isAltDown() || mods.isCommandDown() || mods.isShiftDown();
        for (int i = 0; i < 16; ++i)
        {
            const int code = (int) layout()[i].key;
            const bool down = juce::KeyPress::isKeyCurrentlyDown (code) || juce::KeyPress::isKeyCurrentlyDown (juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) code));
            if (down && ! keyDown[i] && ! modified) { trigger (i, 0.9f); handled = true; }
            keyDown[i] = down;
        }
        return handled;
    }

private:
    juce::Rectangle<int> padBounds (int i) const
    {
        const int w = padArea.getWidth() / 4, h = padArea.getHeight() / 4;
        return { padArea.getX() + (i % 4) * w, padArea.getY() + (i / 4) * h, w - 6, h - 6 };
    }

    void trigger (int i, float vel)
    {
        hitTime[i] = juce::Time::getMillisecondCounterHiRes();
        proc.padHit (layout()[i].note, vel);
        repaint();
    }

    // the kit the pads will really play: their own tracks, or before the first hit the song's drums
    void visibilityChanged() override
    {
        static const Instrument kits[] = { Instrument::Kit808, Instrument::KitDembow, Instrument::KitEdm, Instrument::DrumKit };
        auto s = proc.getSong();
        if (s == nullptr || ! isVisible()) return;
        int kit = -1; bool fromPads = false;
        for (auto& t : s->tracks)
        {
            const bool pad = t->name.startsWith ("Pad ");
            if (! t->isDrums || (kit >= 0 && (fromPads || ! pad))) continue;
            if (isDrumKit ((Instrument) t->instrument.load())) { kit = t->instrument.load(); fromPads = pad; }
        }
        for (int k = 0; k < 4; ++k)
            if ((int) kits[k] == kit) kitBox.setSelectedId (k + 1, juce::dontSendNotification);
    }

    void applyKit()
    {
        static const Instrument kits[] = { Instrument::Kit808, Instrument::KitDembow, Instrument::KitEdm, Instrument::DrumKit };
        proc.ensurePadTrack();
        if (auto s = proc.getSong())
            for (auto& t : s->tracks)
                if (t->name.startsWith ("Pad ") && t->isDrums) t->instrument = (int) kits[kitBox.getSelectedId() - 1];
    }

    void timerCallback() override { repaint(); }

    AlienCoversProcessor& proc;
    juce::Rectangle<int> padArea;
    juce::ToggleButton quantize { TRANS ("Quantize rec (1/16)") }, withBass { TRANS ("+ Bass") };
    juce::ComboBox kitBox, presetBox, barsBox;
    juce::TextButton loadButton { TRANS ("LOAD LOOP") };
    std::unique_ptr<juce::FileChooser> chooser;
    double hitTime[16] {};
    bool keyDown[16] {};
    int dropTarget = -1;
};

// =============================================================================================
// Mixer console: one strip per track + master
// =============================================================================================
static bool isAudioFile (const juce::String& path)
{
    return juce::File (path).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
}

// Peak meter with a dB scale (-60..+6), decaying in the UI.
struct LevelMeter
{
    float l = 0, r = 0;
    void push (float pl, float pr) { l = juce::jmax (pl, l * 0.82f); r = juce::jmax (pr, r * 0.82f); }

    static float norm (float v)
    {
        const float db = juce::Decibels::gainToDecibels (v, -60.0f);
        return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
    }

    void paint (juce::Graphics& g, juce::Rectangle<float> area) const
    {
        g.setColour (col::bg);
        g.fillRoundedRectangle (area, 3.0f);
        const float w = (area.getWidth() - 3.0f) / 2.0f;
        for (int c = 0; c < 2; ++c)
        {
            auto bar = juce::Rectangle<float> (area.getX() + 1.0f + c * (w + 1.0f), area.getY() + 1.0f, w, area.getHeight() - 2.0f);
            const float n = norm (c == 0 ? l : r);
            auto lit = bar.withTop (bar.getBottom() - bar.getHeight() * n);
            juce::ColourGradient grad (col::accent, 0, bar.getBottom(), col::warn, 0, bar.getY(), false);
            grad.addColour (0.8, juce::Colour (0xffffd60b));
            g.setGradientFill (grad);
            g.fillRect (lit);
        }
        g.setColour (col::dim.withAlpha (0.5f));   // 0 dB mark
        const float y0 = area.getBottom() - area.getHeight() * (60.0f / 66.0f);
        g.drawHorizontalLine ((int) y0, area.getX(), area.getRight());
    }
};

// Insert slot: left click = add / open the plugin, right click = menu
struct SlotButton : public juce::TextButton
{
    std::function<void (bool popup)> onSlot;
    void clicked (const juce::ModifierKeys& m) override { if (onSlot) onSlot (m.isPopupMenu()); }
};

class ChannelStrip : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    ChannelStrip (AlienCoversEditor& e, AlienCoversProcessor& p, std::shared_ptr<Song> s, int trackIndex)
        : editor (e), proc (p), song (std::move (s)), index (trackIndex)
    {
        const bool master = index < 0;
        for (int k = 0; k < numInserts; ++k)
        {
            slots[k].onSlot = [this, k] (bool popup) { slotClicked (k, popup); };
            slots[k].setTooltip (trf ("Insert %1: click to add a VST3 effect or open it, right-click for options", k + 1));
            addAndMakeVisible (slots[k]);
        }

        fader.setSliderStyle (juce::Slider::LinearVertical);
        fader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        fader.setRange (0.0, 1.5);
        fader.setSkewFactorFromMidPoint (0.5);
        fader.setDoubleClickReturnValue (true, 0.8);
        fader.setColour (juce::Slider::trackColourId, master ? col::accent2 : col::track (index));
        addAndMakeVisible (fader);

        if (master)
        {
            masterAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.params, "master", fader);
            limiterButton.setClickingTogglesState (true);
            limiterButton.setTooltip (TRANS ("Brick-wall limiter at -0.3 dB on the master (exports too)"));
            limiterButton.onClick = [this] { song->masterLimiter = limiterButton.getToggleState(); editor.mixerChanged(); };
            addAndMakeVisible (limiterButton);
            outButton.setTooltip (TRANS ("Where the sound goes. Click to choose speakers, microphone and MIDI keyboard"));
            outButton.onClick = [this] { editor.showAudioMenu (outButton); };
            addChildComponent (outButton);
            outButton.setVisible (proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone);
        }
        else
        {
            auto& t = track();
            instButton.onClick = [this] { editor.selectTrack (index); editor.showTrackMenu (index); };
            instButton.setTooltip (TRANS ("Instrument: built-in synth, Sampler or a VST3 instrument"));
            addAndMakeVisible (instButton);

            fader.onValueChange = [this] { track().gain = (float) fader.getValue(); editor.mixerChanged(); };

            scBox.setTooltip (TRANS ("Sidechain: duck this track (and feed VST sidechain inputs) from another track, e.g. the kick"));
            scBox.onChange = [this]
            {
                track().sidechainSource = scBox.getSelectedId() - 2;
                if (track().sidechainSource.load() >= 0 && track().sidechainAmount.load() <= 0.0f)
                {
                    track().sidechainAmount = 0.6f;   // sensible pump to start from
                    duck.setValue (0.6, juce::dontSendNotification);
                }
                editor.mixerChanged();
            };
            addAndMakeVisible (scBox);

            auto setupMini = [this] (juce::Slider& s, double lo, double hi, const juce::String& tip, std::function<void (double)> write)
            {
                s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                s.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
                s.setRange (lo, hi, 0.01);
                s.setPopupDisplayEnabled (true, true, this);
                s.setTooltip (tip);
                s.setColour (juce::Slider::rotarySliderFillColourId, col::track (index));
                s.onValueChange = [this, &s, write] { write (s.getValue()); editor.mixerChanged(); };
                addAndMakeVisible (s);
            };
            setupMini (duck, 0, 1, TRANS ("Duck amount (sidechain)"), [this] (double v) { track().sidechainAmount = (float) v; });
            setupMini (send, 0, 1, TRANS ("Reverb send"), [this] (double v) { track().reverb = (float) v; });
            setupMini (pan, -1, 1, TRANS ("Pan"), [this] (double v) { track().pan = (float) v; });
            pan.setDoubleClickReturnValue (true, 0.0);

            for (auto* b : { &muteButton, &soloButton })
            {
                b->setClickingTogglesState (true);
                addAndMakeVisible (b);
            }
            muteButton.setColour (juce::TextButton::buttonOnColourId, col::warn);
            soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffd60b));
            muteButton.onClick = [this] { track().mute = muteButton.getToggleState(); editor.mixerChanged(); };
            soloButton.onClick = [this] { track().solo = soloButton.getToggleState(); editor.mixerChanged(); };
            juce::ignoreUnused (t);
        }
        sync();
    }

    Track& track() const { return *song->tracks[(size_t) index]; }
    bool valid() const { return index < 0 || index < (int) song->tracks.size(); }   // false after an undo removed the track

    void sync()
    {
        if (! valid()) return;
        const bool master = index < 0;
        for (int k = 0; k < numInserts; ++k)
        {
            auto* s = proc.getInsert (index, k);
            const bool filled = s != nullptr && s->instance != nullptr;
            slots[k].setButtonText (filled ? s->name : TRANS ("+ insert"));
            slots[k].setColour (juce::TextButton::textColourOffId, ! filled ? col::dim : s->bypass.load() ? col::dim.darker (0.3f) : col::text);
            slots[k].setColour (juce::TextButton::buttonColourId, filled && ! s->bypass.load() ? col::accent2.withAlpha (0.28f) : col::panel2);
        }
        if (master)
        {
            limiterButton.setToggleState (song->masterLimiter.load(), juce::dontSendNotification);
            showOutput();
            return;
        }

        auto& t = track();
        const bool vst = t.instrumentPlugin != nullptr && t.instrumentPlugin->instance != nullptr;
        instButton.setButtonText (t.isStem() ? juce::String (TRANS ("Original audio")) : t.isAudio ? juce::String (TRANS ("Audio"))
                                             : vst ? "VST: " + t.instrumentPlugin->name : TRANS (instrumentNames()[t.instrument.load()]));
        instButton.setColour (juce::TextButton::buttonColourId, vst ? col::accent2.withAlpha (0.28f) : col::panel2);

        if (! fader.isMouseButtonDown()) fader.setValue (t.gain.load(), juce::dontSendNotification);
        if (! duck.isMouseButtonDown())  duck.setValue (t.sidechainAmount.load(), juce::dontSendNotification);
        if (! send.isMouseButtonDown())  send.setValue (t.reverb.load(), juce::dontSendNotification);
        if (! pan.isMouseButtonDown())   pan.setValue (t.pan.load(), juce::dontSendNotification);
        muteButton.setToggleState (t.mute.load(), juce::dontSendNotification);
        soloButton.setToggleState (t.solo.load(), juce::dontSendNotification);

        if (scBox.getNumItems() != (int) song->tracks.size())
        {
            scBox.clear (juce::dontSendNotification);
            scBox.addItem (TRANS ("Duck: off"), 1);
            for (int j = 0; j < (int) song->tracks.size(); ++j)
                if (j != index) scBox.addItem (lang::trackLabel (song->tracks[(size_t) j]->name), j + 2);
        }
        if (! scBox.isPopupActive()) scBox.setSelectedId (t.sidechainSource.load() + 2, juce::dontSendNotification);
        if (getHeight() > 0) resized();   // a plugin may have been added to a hidden slot
    }

    void showOutput()
    {
        const auto o = standalone::output();
        outButton.setButtonText (o.ok ? trf ("OUT: %1", o.name) : juce::String (TRANS ("NO OUTPUT")));
        outButton.setColour (juce::TextButton::buttonColourId, o.ok ? col::panel2 : col::warn.withAlpha (0.5f));
    }

    void updateMeters()
    {
        if (! valid()) return;
        if (index < 0) meter.push (proc.takeMasterPeak (0), proc.takeMasterPeak (1));
        else
        {
            auto& t = track();
            meter.push (t.meterL.exchange (0.0f), t.meterR.exchange (0.0f));
            duckGain = t.duckGain.load();
        }
        repaint (meterArea.expanded (2).getUnion (duckArea).getUnion (dbArea));
    }

    void paint (juce::Graphics& g) override
    {
        if (! valid()) return;
        const bool master = index < 0;
        const bool selected = ! master && editor.getSelectedTrack() == index;
        auto r = getLocalBounds().toFloat().reduced (2.0f);
        g.setColour (selected ? col::panel2.brighter (0.06f) : col::panel2.withAlpha (0.7f));
        ui::fillLeaf (g, r, 8.0f);
        const auto c = master ? col::accent2 : col::track (index);
        g.setColour (c);
        g.fillRoundedRectangle (r.removeFromTop (4.0f), 2.0f);
        if (selected) { g.setColour (c.withAlpha (0.6f)); ui::drawLeaf (g, getLocalBounds().toFloat().reduced (2.0f), 8.0f, 1.2f); }

        g.setColour (col::text);
        g.setFont (ui::font (13.0f));
        g.drawFittedText (master ? juce::String (TRANS ("MASTER")) : lang::trackLabel (track().name), nameArea, juce::Justification::centred, 1, 0.7f);

        meter.paint (g, meterArea.toFloat());
        const float gain = master ? proc.params.getRawParameterValue ("master")->load() : track().gain.load();
        g.setColour (col::dim);
        g.setFont (juce::FontOptions (11.0f));
        g.drawText (juce::Decibels::toString (juce::Decibels::gainToDecibels (gain), 1, -60.0f, false), dbArea, juce::Justification::centred);

        if (! master && ! duckArea.isEmpty())
        {
            auto d = duckArea.toFloat();
            g.setColour (col::bg);
            g.fillRoundedRectangle (d, 2.0f);
            g.setColour (col::warn.withAlpha (0.85f));
            g.fillRoundedRectangle (d.withWidth (d.getWidth() * (1.0f - juce::jlimit (0.0f, 1.0f, duckGain))), 2.0f);
            g.setColour (col::dim);
            g.setFont (ui::font (9.0f));
            auto lab = knobLabels;
            const int w = lab.getWidth() / 3;
            for (auto& txt : { TRANS ("DUCK"), TRANS ("SEND"), TRANS ("PAN") }) g.drawText (txt, lab.removeFromLeft (w), juce::Justification::centred);
        }
    }

    void resized() override
    {
        const bool master = index < 0;
        auto b = getLocalBounds().reduced (7, 6);
        b.removeFromTop (4);
        nameArea = b.removeFromTop (22);
        b.removeFromTop (2);
        if (master)
        {
            if (outButton.isVisible()) { outButton.setBounds (b.removeFromTop (24)); b.removeFromTop (3); }
            limiterButton.setBounds (b.removeFromTop (24));
        }
        else instButton.setBounds (b.removeFromTop (24));
        b.removeFromTop (6);
        // in a small window the empty slots 3 and 4 make room for the fader
        int shown = numInserts;
        if (! master && getHeight() < 390)
            for (shown = 2; shown < numInserts; ++shown)
            {
                bool used = false;
                for (int k = shown; k < numInserts; ++k) used = used || proc.getInsert (index, k) != nullptr;
                if (! used) break;
            }
        int row = 0;
        for (auto& s : slots)
        {
            s.setVisible (row++ < shown);
            if (s.isVisible()) { s.setBounds (b.removeFromTop (22)); b.removeFromTop (3); }
        }
        b.removeFromTop (4);
        if (! master)
        {
            scBox.setBounds (b.removeFromTop (22));
            b.removeFromTop (3);
            duckArea = b.removeFromTop (4);
            b.removeFromTop (3);
            knobLabels = b.removeFromTop (11);
            auto knobs = b.removeFromTop (34);
            const int w = knobs.getWidth() / 3;
            duck.setBounds (knobs.removeFromLeft (w));
            send.setBounds (knobs.removeFromLeft (w));
            pan.setBounds (knobs);
            b.removeFromTop (4);
            auto ms = b.removeFromTop (22);
            muteButton.setBounds (ms.removeFromLeft (ms.getWidth() / 2).reduced (1, 0));
            soloButton.setBounds (ms.reduced (1, 0));
            b.removeFromTop (6);
        }
        dbArea = b.removeFromBottom (16);
        auto faderArea = b;
        meterArea = faderArea.removeFromRight (16).reduced (0, 6);
        fader.setBounds (faderArea.reduced (4, 0));
    }

    void mouseDown (const juce::MouseEvent&) override { if (index >= 0) editor.selectTrack (index); }

    bool isInterestedInFileDrag (const juce::StringArray& f) override { return index >= 0 && f.size() == 1 && isAudioFile (f[0]); }
    void filesDropped (const juce::StringArray& f, int, int) override { editor.dropOnTrack (index, juce::File (f[0])); }

private:
    juce::String title (int k) const
    {
        auto* s = proc.getInsert (index, k);
        return (index < 0 ? juce::String (TRANS ("Master")) : lang::trackLabel (track().name)) + " - " + (s != nullptr ? s->name : juce::String());
    }

    void slotClicked (int k, bool popup)
    {
        auto* s = proc.getInsert (index, k);
        const bool filled = s != nullptr && s->instance != nullptr;
        auto add = [this, k]
        {
            editor.choosePlugin (false, [this, k] (const juce::PluginDescription& d)
            {
                juce::String err;
                if (! proc.setInsertPlugin (index, k, d, err)) editor.showMessage (err);
                else if (auto* p = proc.getInsert (index, k)) proc.pluginHost.showEditor (*p->instance, title (k));
                editor.mixerChanged();
            });
        };
        if (! filled) { add(); return; }
        if (! popup) { proc.pluginHost.showEditor (*s->instance, title (k)); return; }

        juce::PopupMenu m;
        m.addSectionHeader (s->name);
        m.addItem (TRANS ("Open editor"), [this, k] { if (auto* p = proc.getInsert (index, k)) proc.pluginHost.showEditor (*p->instance, title (k)); });
        m.addItem (TRANS ("Bypass"), true, s->bypass.load(), [this, k] { if (auto* p = proc.getInsert (index, k)) { p->bypass = ! p->bypass.load(); editor.mixerChanged(); } });
        m.addItem (TRANS ("Replace..."), add);
        m.addSeparator();
        m.addItem (TRANS ("Remove"), [this, k] { proc.removeInsertPlugin (index, k); editor.mixerChanged(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&slots[k]));
    }

    AlienCoversEditor& editor;
    AlienCoversProcessor& proc;
    std::shared_ptr<Song> song;
    int index;
    SlotButton slots[numInserts];
    juce::TextButton instButton, limiterButton { TRANS ("LIMITER") }, outButton, muteButton { "M" }, soloButton { "S" };
    juce::ComboBox scBox;
    juce::Slider fader, duck, send, pan;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> masterAtt;
    LevelMeter meter;
    float duckGain = 1;
    juce::Rectangle<int> nameArea, meterArea, dbArea, duckArea, knobLabels;
};

class MixerView : public juce::Component, private juce::Timer
{
public:
    MixerView (AlienCoversEditor& e, AlienCoversProcessor& p) : editor (e), proc (p)
    {
        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (false, true);
        addAndMakeVisible (viewport);
    }

    void setSong (std::shared_ptr<Song> s)
    {
        strips.clear();
        master.reset();
        song = std::move (s);
        if (song != nullptr)
        {
            for (int i = 0; i < (int) song->tracks.size(); ++i)
                content.addAndMakeVisible (strips.add (new ChannelStrip (editor, proc, song, i)));
            master = std::make_unique<ChannelStrip> (editor, proc, song, -1);
            addAndMakeVisible (*master);
        }
        resized();
    }

    void refresh()
    {
        for (auto* s : strips) { s->sync(); s->repaint(); }
        if (master != nullptr) master->sync();
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (col::panel);
        ui::fillLeaf (g, getLocalBounds().toFloat(), 10.0f);
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (6);
        if (master != nullptr) master->setBounds (b.removeFromRight (128));
        b.removeFromRight (8);
        viewport.setBounds (b);
        const int h = b.getHeight() - (stripW * strips.size() > b.getWidth() ? viewport.getScrollBarThickness() : 0);
        content.setSize (juce::jmax (b.getWidth(), stripW * strips.size()), h);
        for (int i = 0; i < strips.size(); ++i) strips[i]->setBounds (i * stripW, 0, stripW, h);
    }

    void visibilityChanged() override
    {
        if (isVisible()) { refresh(); startTimerHz (30); }
        else stopTimer();
    }

private:
    void timerCallback() override
    {
        for (auto* s : strips) s->updateMeters();
        if (master != nullptr) master->updateMeters();
        if (++ticks % 6 == 0) refresh();   // pick up changes made elsewhere (headers, synth panel, undo)
    }

    static constexpr int stripW = 122;
    AlienCoversEditor& editor;
    AlienCoversProcessor& proc;
    std::shared_ptr<Song> song;
    juce::Viewport viewport;
    juce::Component content;
    juce::OwnedArray<ChannelStrip> strips;
    std::unique_ptr<ChannelStrip> master;
    int ticks = 0;
};

// =============================================================================================
// QUANTIZE: a slider that moves the notes while the song plays. Not modal: PLAY, LOOP and zoom keep working.
// =============================================================================================
class QuantizePanel : public juce::Component
{
public:
    QuantizePanel (AlienCoversProcessor& p, float& last) : proc (p), lastStrength (last)
    {
        amount.setSliderStyle (juce::Slider::LinearHorizontal);
        amount.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 24);
        amount.setRange (0, 100, 1);
        amount.setTextValueSuffix ("%");
        amount.setName (TRANS ("Quantize strength"));
        amount.setColour (juce::Slider::trackColourId, col::accent);
        amount.onValueChange = [this] { apply(); };
        grid.addItemList ({ TRANS ("Song's own grid"), TRANS ("1/4 notes"), TRANS ("1/8 notes"), TRANS ("1/8 triplets"), TRANS ("1/16 notes"), TRANS ("1/16 triplets"), TRANS ("1/32 notes") }, 1);
        grid.setTooltip (TRANS ("The lines notes move to"));
        grid.onChange = [this] { apply(); };
        for (auto* b : { &all, &one })
        {
            b->setClickingTogglesState (true);
            b->setRadioGroupId (77);
            b->onClick = [this] { apply(); };
            addAndMakeVisible (b);
        }
        cancel.onClick = [this] { close (false); };
        done.onClick = [this] { close (true); };
        done.setColour (juce::TextButton::buttonColourId, col::accent.withAlpha (0.35f));
        note.setFont (juce::FontOptions (12.0f));
        note.setColour (juce::Label::textColourId, col::dim);
        note.setJustificationType (juce::Justification::centredLeft);
        for (juce::Component* c : { (juce::Component*) &amount, (juce::Component*) &grid, (juce::Component*) &cancel, (juce::Component*) &done, (juce::Component*) &note })
            addAndMakeVisible (c);
        setSize (400, 178);
    }

    void open (int trackIndex, double from, double to, bool range, double songGrid)
    {
        auto s = proc.getSong();
        if (s == nullptr) return;
        track = trackIndex; a = from; b = to; own = songGrid;
        proc.beginQuantize();
        const bool fits = track >= 0 && track < (int) s->tracks.size() && ! s->tracks[(size_t) track]->isAudio;
        one.setButtonText (fits ? lang::trackLabel (s->tracks[(size_t) track]->name).toUpperCase() : juce::String (TRANS ("ONE TRACK")));
        one.setEnabled (fits);
        all.setToggleState (true, juce::dontSendNotification);
        grid.setSelectedId (1, juce::dontSendNotification);
        amount.setValue (s->quantize * 100.0, juce::dontSendNotification);
        bool stems = false;
        for (auto& t : s->tracks) stems |= t->isStem();
        note.setText (stems && s->beats.size() < 4 ? TRANS ("Split by an older version: use FILE > Redo the MIDI for better timing.")
                      : range ? TRANS ("Selected range. 0% is as played, 100% is on the beat.")
                              : TRANS ("Press PLAY and drag. 0% is as played, 100% is on the beat."), juce::dontSendNotification);
        song = proc.songVersion.load();
        edit = proc.editVersion.load();
        setVisible (true);
        toFront (false);
    }

    void close (bool keep)
    {
        if (! isVisible()) return;
        setVisible (false);
        proc.endQuantize (keep);
    }

    // another edit or another song ends the session
    void check()
    {
        if (proc.songVersion.load() == song && proc.editVersion.load() == edit) return;
        setVisible (false);
        proc.quantizeBase.clear();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (col::panel.withAlpha (0.98f)); ui::fillLeaf (g, r, 12.0f);
        g.setGradientFill (ui::ring (r, 0.9f)); ui::drawLeaf (g, r, 12.0f, 1.5f);
        g.setColour (col::text); g.setFont (ui::font (14.0f));
        g.drawText (TRANS ("QUANTIZE"), 16, 10, 120, 22, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14, 10);
        auto top = r.removeFromTop (24);
        grid.setBounds (top.removeFromRight (160));
        r.removeFromTop (8);
        amount.setBounds (r.removeFromTop (28));
        r.removeFromTop (8);
        auto who = r.removeFromTop (26);
        all.setBounds (who.removeFromLeft (who.getWidth() / 2 - 3));
        who.removeFromLeft (6);
        one.setBounds (who);
        note.setBounds (r.removeFromTop (24));
        auto foot = r.removeFromBottom (26);
        done.setBounds (foot.removeFromRight (90));
        foot.removeFromRight (6);
        cancel.setBounds (foot.removeFromRight (90));
    }

private:
    void apply()
    {
        static const double beats[] = { 0, 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
        const int g = juce::jlimit (0, 6, grid.getSelectedId() - 1);
        lastStrength = (float) amount.getValue() / 100.0f;
        proc.previewQuantize (one.getToggleState() ? track : -1, a, b, g == 0 ? own : beats[g], lastStrength);
        edit = proc.editVersion.load();
    }

    AlienCoversProcessor& proc;
    float& lastStrength;
    juce::Slider amount;
    juce::ComboBox grid;
    juce::TextButton all { TRANS ("ALL TRACKS") }, one, cancel { TRANS ("CANCEL") }, done { TRANS ("DONE") };
    juce::Label note;
    int track = -1, song = 0, edit = 0;
    double a = 0, b = 0, own = 0.25;
};

// =============================================================================================
AlienCoversEditor::AlienCoversEditor (AlienCoversProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&lnf);
    setWantsKeyboardFocus (true);
    logo = juce::ImageCache::getFromMemory (BinaryData::logo_png, BinaryData::logo_pngSize);
    logoSmall = juce::ImageCache::getFromMemory (BinaryData::logo_small_png, BinaryData::logo_small_pngSize);

    arrangement = std::make_unique<ArrangementView> (*this, proc);
    addChildComponent (*arrangement);
    pads = std::make_unique<PadsPanel> (proc);
    addChildComponent (*pads);
    mixer = std::make_unique<MixerView> (*this, proc);
    addChildComponent (*mixer);
    tempoView = std::make_unique<TempoMatchView> (proc);
    tempoView->onClose = [this] { showTempo (false); };
    help = std::make_unique<HelpView>();
    help->onClose = [this] { showHelp (false); };
    addChildComponent (*help);
    addChildComponent (*tempoView);
    keysView = std::make_unique<KeysPanel> (proc);
    addChildComponent (*keysView);

    // --- header ---
    for (auto* b : { &fileButton, &helpButton, &langButton }) addAndMakeVisible (b);
    langButton.setButtonText (lang::current().toUpperCase());
    langButton.setTooltip ("Language / Idioma / Langue");
    langButton.onClick = [this] { languageMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (langButton)); };
    addChildComponent (audioButton);
    audioButton.setVisible (proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone);   // in a DAW, the DAW does this
    audioButton.onClick = [this] { showAudioMenu (audioButton); };
    audioButton.setTooltip (TRANS ("Choose your speakers, microphone and MIDI keyboard, or play a test sound"));
    fileButton.onClick = [this] { showFileMenu(); };
    fileButton.setTooltip (TRANS ("New song, new beat, open, save"));
    helpButton.onClick = [this] { showHelp (true); };
    helpButton.setTooltip (TRANS ("How everything works, and all shortcuts (F1)"));
    restyleButton.onClick = [this] { showRestyleDialog(); };
    restyleButton.setTooltip (TRANS ("Rebuild this song in one of 16 styles: same melody, chords and form, new tempo and new parts"));
    addChildComponent (restyleButton);
    addTrackButton.onClick = [this] { showAddTrackMenu(); };
    addTrackButton.setTooltip (TRANS ("Add an instrument, drum, vocal or audio track"));
    addTrackButton.setColour (juce::TextButton::buttonColourId, col::accent.withAlpha (0.2f));
    addChildComponent (addTrackButton);
    for (auto* b : { &arrangeTab, &editTab, &mixerTab, &tempoButton })
    {
        b->setClickingTogglesState (false);
        b->setColour (juce::TextButton::buttonOnColourId, col::accent);
        addChildComponent (b);
    }
    arrangeTab.setConnectedEdges (juce::Button::ConnectedOnRight);
    arrangeTab.setToggleState (true, juce::dontSendNotification);
    arrangeTab.onClick  = [this] { showTempo (false); showView (0); };
    mixerTab.onClick    = [this] { showTempo (false); showView (1); };
    editTab.onClick     = [this] { showTempo (false); showView (2); };
    tempoButton.onClick = [this] { showTempo (! tempoMode); };
    arrangeTab.setTooltip (TRANS ("All tracks over time (Tab)"));
    mixerTab.setTooltip (TRANS ("Levels, VST3 effects, sidechain and master (Tab)"));
    editTab.setTooltip (TRANS ("Piano roll for the selected track: notes, chords, vocal tuning and AI voice (Tab)"));
    tempoButton.setTooltip (TRANS ("Change the BPM or key of whole audio files, without splitting them (Ctrl+T)"));
    roll = std::make_unique<PianoRollView> (*this, proc);
    addChildComponent (*roll);
    hearMidi.setTooltip (TRANS ("Hear the MIDI version, played by your instruments"));
    hearStems.setTooltip (TRANS ("Hear the stems split from the original recording"));
    for (auto* b : { &hearMidi, &hearStems })
    {
        b->setColour (juce::TextButton::buttonOnColourId, col::accent2);
        addChildComponent (b);
    }
    hearMidi.onClick  = [this] { proc.setStemsAudible (false); mixerChanged(); };
    hearStems.onClick = [this] { proc.setStemsAudible (true); mixerChanged(); };

    // --- start screen ---
    chooseButton = std::make_unique<CardButton> (TRANS ("Choose a song"), TRANS ("Split it into stems and turn every part into editable MIDI."));
    startBeatButton = std::make_unique<CardButton> (TRANS ("Start from scratch"), TRANS ("Drum pads, genre loops, instruments and recording."));
    startTempoButton = std::make_unique<CardButton> (TRANS ("Change tempo or key"), TRANS ("Detect a file's BPM and key, change them, export."));
    chooseButton->primary = true;
    chooseButton->onClick = [this] { chooseSongFile(); };
    startBeatButton->onClick = [this] { proc.newBeat (100.0); showPads (true); };
    startTempoButton->onClick = [this] { showTempo (true); };
    cancelButton.onClick = [this] { proc.cancelAnalysis(); };
    installButton.onClick = [this] { installEngine(); };
    installButton.setColour (juce::TextButton::buttonColourId, col::accent.withAlpha (0.25f));
    addChildComponent (installButton);
    for (int i = 0; i < 8; ++i)
    {
        auto* b = recentButtons.add (new juce::TextButton());
        b->onClick = [this, i] { if (i < recents.size()) openProject (recents[i]); };
        addChildComponent (b);
    }

    qualityBox.addItemList ({ TRANS ("Best - 6 stems (drums, bass, piano, guitar, other, vocals)"), TRANS ("Fast - 4 stems (drums, bass, other, vocals)") }, 1);
    qualityBox.setSelectedId (1, juce::dontSendNotification);
    quantizeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    quantizeSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 110, 26);
    quantizeSlider.setRange (0, 100, 1);
    quantizeSlider.setColour (juce::Slider::trackColourId, col::accent);
    quantizeSlider.textFromValueFunction = [] (double v) { return v < 0.5 ? juce::String (TRANS ("0% as played")) : v > 99.5 ? juce::String (TRANS ("100% on beat")) : juce::String (juce::roundToInt (v)) + "%"; };
    quantizeSlider.setValue (80, juce::dontSendNotification);
    quantizeSlider.updateText();
    quantizeSlider.setTooltip (TRANS ("How far notes move to the beat. You can change it later with QUANTIZE."));
    for (auto* l : { &qualityLabel, &quantizeLabel }) { l->setColour (juce::Label::textColourId, col::dim); l->setFont (ui::font (12.0f)); }
    statusLabel.setJustificationType (juce::Justification::centred);
    statusLabel.setColour (juce::Label::textColourId, col::text);
    for (juce::Component* c : { (juce::Component*) chooseButton.get(), (juce::Component*) startBeatButton.get(), (juce::Component*) startTempoButton.get(), (juce::Component*) &cancelButton,
                                (juce::Component*) &qualityBox, (juce::Component*) &quantizeSlider, (juce::Component*) &qualityLabel,
                                (juce::Component*) &quantizeLabel, (juce::Component*) &progressBar, (juce::Component*) &statusLabel })
        addChildComponent (c);

    // --- transport + edit tools ---
    playButton  = std::make_unique<IconButton> (TRANS ("Play"), IconButton::play);
    stopButton  = std::make_unique<IconButton> (TRANS ("Stop"), IconButton::stop);
    recButton   = std::make_unique<IconButton> (TRANS ("Record"), IconButton::record);
    loopButton  = std::make_unique<IconButton> (TRANS ("Loop"), IconButton::loop);
    metroButton = std::make_unique<IconButton> (TRANS ("Metronome"), IconButton::metronome);
    undoButton  = std::make_unique<IconButton> (TRANS ("Undo"), IconButton::undo);
    playButton->prominent = true;
    recButton->onColour = col::warn;
    playButton->onClick = [this] { if (proc.isPlaying()) proc.stop(); else proc.play(); };
    stopButton->onClick = [this] { proc.stop(); proc.seek (proc.loopEnabled.load() ? proc.loopStart.load() : 0.0); };
    recButton->setClickingTogglesState (true);
    recButton->onClick = [this]
    {
        const bool on = recButton->getToggleState();
        proc.setRecording (on);
        if (on) { proc.play(); if (panel == keysPanel) keysView->grab(); }
        else if (proc.isPlaying() && ! proc.loopEnabled.load()) proc.stop();
    };
    playButton->setTooltip (TRANS ("Play / pause (Space)"));
    stopButton->setTooltip (TRANS ("Stop and return to the start (Enter)"));
    recButton->setTooltip (TRANS ("Record what you play: MIDI keyboard or KEYS onto the selected track, PADS onto the pad tracks (Ctrl+Space)"));
    loopButton->setTooltip (TRANS ("Loop the selected range (L)"));
    metroButton->setTooltip (TRANS ("Metronome (K)"));
    loopButton->setClickingTogglesState (true);
    loopButton->onClick = [this]
    {
        if (loopButton->getToggleState() && ! arrangement->hasSelection())
        {
            if (auto s = proc.getSong())   // no range yet: loop the first 4 bars
                arrangement->setSelection (juce::jmax (0.0, s->timeAtBeat (0)), juce::jmin (s->duration, s->timeAtBeat (16)));
        }
        selectionChanged();
    };
    metroButton->setClickingTogglesState (true);
    metroButton->onClick = [this] { proc.metronome = metroButton->getToggleState(); };
    cutButton.onClick = [this] { double a, b; if (editRange (a, b, false)) { proc.cutRange (a, b); arrangement->setSelection (0, 0); } };
    dupButton.onClick = [this] { double a, b; if (editRange (a, b, false)) { proc.duplicateRange (a, b); arrangement->setSelection (b, b + (b - a)); } };
    clearButton.onClick = [this] { double a, b; if (editRange (a, b, true)) proc.clearRange (selectedTrack, a, b); };
    quantizeTrack = [this] { double a, b; if (editRange (a, b, true)) proc.quantizeRange (selectedTrack, a, b, quantizeGrid(), quantStrength); };
    quantPanel = std::make_unique<QuantizePanel> (proc, quantStrength);
    addChildComponent (*quantPanel);
    quantButton.onClick = [this]
    {
        if (quantPanel->isVisible()) { quantPanel->close (true); return; }
        double a, b;
        if (! editRange (a, b, true)) return;
        quantPanel->open (selectedTrack, a, b, arrangement->hasSelection(), quantizeGrid());
        quantPanel->setTopLeftPosition (juce::jlimit (8, juce::jmax (8, getWidth() - quantPanel->getWidth() - 8), quantButton.getX()), quantButton.getY() - quantPanel->getHeight() - 8);
    };
    undoButton->onClick = [this]
    {
        if (! proc.undo()) { hintLabel.setText (TRANS ("Nothing to undo"), juce::dontSendNotification); return; }
        shownSongVersion = proc.songVersion.load();   // tracks may be gone: rebuild before anything repaints
        shownEditVersion = proc.editVersion.load();
        rebuildForSong();
        resized();
    };
    cutButton.setTooltip (TRANS ("Remove the selected range from every track and close the gap (Ctrl+X)"));
    dupButton.setTooltip (TRANS ("Repeat the selected range right after itself (Ctrl+D)"));
    clearButton.setTooltip (TRANS ("Delete the selected track's notes in the range, or the whole track (Delete)"));
    quantButton.setTooltip (TRANS ("Move notes to the beat, as much as you like (Ctrl+Q: selected track, same strength)"));
    undoButton->setTooltip (TRANS ("Undo (Ctrl+Z)"));

    timeLabel.setFont (juce::FontOptions (onMac ? "Menlo" : "Consolas", onMac ? 16.0f : 17.0f, juce::Font::bold));
    timeLabel.setJustificationType (juce::Justification::centred);
    timeLabel.setColour (juce::Label::backgroundColourId, col::bg);
    timeLabel.setTooltip (TRANS ("Bar and beat, and time"));
    timeLabel.setColour (juce::Label::textColourId, col::accent);
    hintLabel.setFont (juce::FontOptions (13.0f));
    hintLabel.setMinimumHorizontalScale (0.75f);
    hintLabel.setColour (juce::Label::textColourId, col::dim);
    for (juce::Component* c : { (juce::Component*) playButton.get(), (juce::Component*) stopButton.get(), (juce::Component*) recButton.get(),
                                (juce::Component*) loopButton.get(), (juce::Component*) metroButton.get(), (juce::Component*) &cutButton,
                                (juce::Component*) &dupButton, (juce::Component*) &clearButton, (juce::Component*) &quantButton,
                                (juce::Component*) undoButton.get(), (juce::Component*) &timeLabel, (juce::Component*) &hintLabel,
                                (juce::Component*) &followHost, (juce::Component*) &midiSelected })
        addChildComponent (c);
    followAtt = std::make_unique<BA> (proc.params, "hostsync", followHost);
    midiSelAtt = std::make_unique<BA> (proc.params, "midisel", midiSelected);
    followHost.setTooltip (TRANS ("Play in time with your DAW's transport"));
    midiSelected.setTooltip (TRANS ("On: MIDI from the DAW plays the selected track. Off: MIDI channel 1 plays track 1, channel 2 track 2, and so on."));

    // --- synth / pads tabs ---
    for (auto* b : { &synthTab, &keysTab, &padsTab })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (77);
        addChildComponent (b);
    }
    synthTab.setToggleState (true, juce::dontSendNotification);
    synthTab.onClick = [this] { showPanel (soundPanel); };
    keysTab.onClick  = [this] { showPanel (keysPanel); };
    padsTab.onClick  = [this] { showPanel (padsPanel); };
    synthTab.setTooltip (TRANS ("The selected track's sound (I)"));
    keysTab.setTooltip (TRANS ("Play the selected track from the screen or your computer keyboard (O)"));
    padsTab.setTooltip (TRANS ("Drum pads and genre loops (P)"));

    synthTitle.setFont (ui::font (13.0f));
    synthTitle.setMinimumHorizontalScale (0.6f);
    for (auto& n : instrumentNames()) instrumentBox.addItem (TRANS (n), instrumentBox.getNumItems() + 1);
    instrumentBox.addSeparator();
    instrumentBox.addItem (TRANS ("VST3 instrument..."), 900);
    instrumentBox.onChange = [this]
    {
        const int id = instrumentBox.getSelectedId();
        auto s = proc.getSong();
        if (s == nullptr || selectedTrack >= (int) s->tracks.size() || id <= 0) return;
        const int track = selectedTrack;
        if (id == 900)
        {
            refreshSynthPanel();   // restore the combo until a plugin is chosen
            choosePlugin (true, [this, track] (const juce::PluginDescription& d)
            {
                juce::String err;
                if (! proc.setInstrumentPlugin (track, d, err)) { showMessage (err); return; }
                if (auto sg = proc.getSong(); sg != nullptr && track < (int) sg->tracks.size())
                    if (auto& ip = sg->tracks[(size_t) track]->instrumentPlugin)
                        proc.pluginHost.showEditor (*ip->instance, lang::trackLabel (sg->tracks[(size_t) track]->name) + " - " + ip->name);
                mixerChanged();
            });
            return;
        }
        proc.removeInstrumentPlugin (track);
        writeMacro ([id] (Track& t) { t.instrument = id - 1; });
        if (id - 1 == (int) Instrument::Sampler && s->tracks[(size_t) track]->sample == nullptr) chooseTrackSample (track);
        mixerChanged();
    };
    instExtraButton.onClick = [this]
    {
        auto s = proc.getSong();
        if (s == nullptr || selectedTrack >= (int) s->tracks.size()) return;
        auto& t = *s->tracks[(size_t) selectedTrack];
        if (t.isAudio) openInEditor (selectedTrack);
        else if (t.instrumentPlugin != nullptr) proc.pluginHost.showEditor (*t.instrumentPlugin->instance, lang::trackLabel (t.name) + " - " + t.instrumentPlugin->name);
        else chooseTrackSample (selectedTrack);
    };
    instExtraButton.setTooltip (TRANS ("Load a WAV/MP3 as this track's instrument (or drop one on the track)"));
    addChildComponent (synthTitle);
    addChildComponent (instrumentBox);
    addChildComponent (instExtraButton);

    auto setupKnob = [this] (Knob& k, double lo, double hi, double step, std::function<void (Track&, double)> write)
    {
        k.slider.setRange (lo, hi, step);
        k.slider.onValueChange = [this, &k, write]
        {
            const double v = k.slider.getValue();
            writeMacro ([write, v] (Track& t) { write (t, v); });
            proc.mixerDirty = true;
        };
        addChildComponent (k);
    };
    setupKnob (toneKnob,    0, 1, 0.01, [] (Track& t, double v) { t.tone = (float) v; });
    setupKnob (attackKnob,  0, 1, 0.01, [] (Track& t, double v) { t.attack = (float) v; });
    setupKnob (releaseKnob, 0, 1, 0.01, [] (Track& t, double v) { t.release = (float) v; });
    setupKnob (octaveKnob, -2, 2, 1,    [] (Track& t, double v) { t.octave = (int) v; });
    setupKnob (panKnob,    -1, 1, 0.01, [] (Track& t, double v) { t.pan = (float) v; });
    setupKnob (reverbKnob,  0, 1, 0.01, [] (Track& t, double v) { t.reverb = (float) v; });
    setupKnob (volumeKnob,  0, 1.5, 0.01, [this] (Track& t, double v) { t.gain = (float) v; arrangement->refreshHeaders(); });

    // --- master / karaoke ---
    for (auto* k : { &transposeKnob, &speedKnob, &masterKnob, &referenceKnob, &guideKnob })
    {
        k->slider.setColour (juce::Slider::rotarySliderFillColourId, col::accent2);
        addChildComponent (k);
    }
    transposeAtt = std::make_unique<SA> (proc.params, "transpose", transposeKnob.slider);
    speedAtt     = std::make_unique<SA> (proc.params, "speed", speedKnob.slider);
    masterAtt    = std::make_unique<SA> (proc.params, "master", masterKnob.slider);
    referenceAtt = std::make_unique<SA> (proc.params, "reference", referenceKnob.slider);
    guideAtt     = std::make_unique<SA> (proc.params, "guide", guideKnob.slider);
    auto pct = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "%"; };
    auto fromPct = [] (const juce::String& t) { return t.getDoubleValue() / 100.0; };
    for (auto* k : { &toneKnob, &attackKnob, &releaseKnob, &reverbKnob, &referenceKnob, &guideKnob })
    {
        k->slider.textFromValueFunction = pct;
        k->slider.valueFromTextFunction = fromPct;
    }
    for (auto* k : { &volumeKnob, &masterKnob })
    {
        k->slider.textFromValueFunction = [] (double v) { return v < 0.001 ? juce::String ("-inf") : juce::String (juce::Decibels::gainToDecibels (v), 1) + " dB"; };
        k->slider.valueFromTextFunction = [] (const juce::String& t) { return (double) juce::Decibels::decibelsToGain (t.getFloatValue()); };
        k->slider.setDoubleClickReturnValue (true, 0.8);
    }
    panKnob.slider.textFromValueFunction = [] (double v) { const int p = juce::roundToInt (v * 100); return p == 0 ? juce::String (TRANS ("Center")) : juce::String (std::abs (p)) + (p < 0 ? " L" : " R"); };
    panKnob.slider.setDoubleClickReturnValue (true, 0.0);
    octaveKnob.slider.textFromValueFunction = [] (double v) { const int o = juce::roundToInt (v); return (o > 0 ? "+" : "") + juce::String (o); };
    // KEY shows the key you will hear; TEMPO shows real BPM. Both can be typed.
    transposeKnob.slider.textFromValueFunction = [this] (double v)
    {
        const int st = juce::roundToInt (v);
        auto s = proc.getSong();
        const auto k = s != nullptr ? tempo::parseKey (s->key) : tempo::Key();
        const auto shift = (st > 0 ? "+" : "") + juce::String (st);
        if (! k.valid()) return shift + " st";
        const auto name = tempo::transposed (k, st).name();
        return name.upToFirstOccurrenceOf (" ", false, false) + (k.minor ? "m" : "") + (st != 0 ? " (" + shift + ")" : juce::String());
    };
    transposeKnob.slider.valueFromTextFunction = [this] (const juce::String& t)
    {
        const auto typed = t.trim();
        if (typed.containsAnyOf ("ABCDEFGabcdefg"))   // a key name
            if (auto s = proc.getSong())
            {
                const auto from = tempo::parseKey (s->key), to = tempo::parseKey (typed.upToFirstOccurrenceOf ("(", false, false).trim());
                if (from.valid() && to.valid()) return (double) tempo::semitonesBetween (from, to);
            }
        return (double) typed.getIntValue();
    };
    speedKnob.slider.textFromValueFunction = [this] (double v)
    {
        auto s = proc.getSong();
        return s != nullptr ? juce::String (s->bpm * v, 1) + " BPM" : juce::String (juce::roundToInt (v * 100)) + "%";
    };
    speedKnob.slider.valueFromTextFunction = [this] (const juce::String& t)
    {
        auto s = proc.getSong();
        const double v = t.getDoubleValue();
        return s == nullptr || t.contains ("%") ? v / 100.0 : v / juce::jmax (1.0, s->bpm);
    };
    transposeKnob.slider.setDoubleClickReturnValue (true, 0.0);
    speedKnob.slider.setDoubleClickReturnValue (true, 1.0);
    speedKnob.slider.setSkewFactorFromMidPoint (1.0);
    transposeKnob.setTooltips (TRANS ("KEY: transpose everything except drums. Double-click the number to type a key or semitones; double-click the knob to reset."));
    speedKnob.setTooltips (TRANS ("TEMPO: stems and vocals keep their pitch. Double-click the number to type a BPM; double-click the knob to reset."));
    masterKnob.setTooltips (TRANS ("Output level"));
    referenceKnob.setTooltips (TRANS ("Play the original song alongside, to compare. Never exported."));
    guideKnob.setTooltips (TRANS ("Play the original vocal quietly as a guide while you sing. Never exported."));
    toneKnob.setTooltips (TRANS ("Dark to bright"));
    attackKnob.setTooltips (TRANS ("How fast notes start"));
    releaseKnob.setTooltips (TRANS ("How long notes ring after they end"));
    reverbKnob.setTooltips (TRANS ("Reverb amount"));
    for (auto* k : { &toneKnob, &attackKnob, &releaseKnob, &reverbKnob, &volumeKnob, &panKnob, &octaveKnob, &transposeKnob, &speedKnob, &masterKnob, &referenceKnob, &guideKnob })
        k->slider.updateText();

    // --- export ---
    exportMixButton.setColour (juce::TextButton::buttonColourId, col::skin);
    exportMixButton.setColour (juce::TextButton::textColourOffId, col::bg);
    exportMixButton.onClick   = [this] { exportSong (false); };
    exportStemsButton.onClick = [this] { showExportStemsMenu(); };
    exportMixButton.setTooltip (TRANS ("Save the whole mix as a WAV file (Ctrl+E)"));
    exportStemsButton.setTooltip (TRANS ("Save one WAV per track, or the stems split from the original (Ctrl+Shift+E)"));
    exportMidiButton.setTooltip (TRANS ("Save all parts as a MIDI file (Ctrl+M)"));
    dragMidiButton.setTooltip (TRANS ("Drag this onto a track in your DAW"));
    exportMidiButton.onClick  = [this] { exportMidiFile(); };
    dragMidiButton.onClick    = [this] { exportStatus.setText (TRANS ("Press and drag DRAG MIDI onto a DAW track"), juce::dontSendNotification); };
    dragMidiButton.addMouseListener (this, false);
    exportStatus.setFont (juce::FontOptions (12.0f));
    exportStatus.setColour (juce::Label::textColourId, col::dim);
    exportStatus.setJustificationType (juce::Justification::topLeft);
    exportStatus.setMinimumHorizontalScale (0.85f);
    for (juce::Component* c : { (juce::Component*) &exportMixButton, (juce::Component*) &exportStemsButton,
                                (juce::Component*) &exportMidiButton, (juce::Component*) &dragMidiButton, (juce::Component*) &exportStatus })
        addChildComponent (c);

    // Keyboard shortcuts go to the editor (and the pads): controls must not keep the focus,
    // or Space would re-click the last button.
    removeKeyboardFocusFromControls (*this);

    setSize (1280, 820);
    startTimerHz (30);
    timerCallback();
}

void AlienCoversEditor::removeKeyboardFocusFromControls (juce::Component& root)
{
    for (auto* c : root.getChildren())
    {
        // (the pads panel itself keeps its focus: it wants 1234 / QWER / ASDF / ZXCV)
        if (dynamic_cast<juce::Button*> (c) != nullptr || dynamic_cast<juce::Slider*> (c) != nullptr
            || dynamic_cast<juce::ComboBox*> (c) != nullptr || dynamic_cast<juce::Viewport*> (c) != nullptr)
        {
            c->setWantsKeyboardFocus (false);
            c->setMouseClickGrabsKeyboardFocus (false);
        }
        removeKeyboardFocusFromControls (*c);
    }
}

AlienCoversEditor::~AlienCoversEditor()
{
    setLookAndFeel (nullptr);
}

// =============================================================================================
EditorShell::EditorShell (AlienCoversProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    build();
    setResizable (true, true);
    setResizeLimits (1080, 700, 5120, 2880);
    setSize (1280, 820);
    if (standalone::available())   // once the window around the editor exists
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<EditorShell> (this)]
                                         { if (safe != nullptr) standalone::polishWindow (*safe, 1080, 700); });
    startTimerHz (10);
}

void EditorShell::build()
{
    const auto view = editor != nullptr ? editor->viewState() : AlienCoversEditor::ViewState();
    auto next = std::make_unique<AlienCoversEditor> (proc);
    if (editor != nullptr) next->restore (view, *editor);
    shown = lang::version();
    editor = std::move (next);
    addAndMakeVisible (*editor);
    editor->toBack();
    editor->setBounds (getLocalBounds());
}

void EditorShell::timerCallback()
{
    // every text is read when the editor is built, so a new language means a new editor (as soon as nothing is in the middle of happening)
    if (shown != lang::version() && editor->canRebuild()) build();
}

AlienCoversEditor::ViewState AlienCoversEditor::viewState() const { return { selectedTrack, (int) panel, mixerVisible ? 1 : rollVisible ? 2 : 0, tempoMode }; }

bool AlienCoversEditor::canRebuild() const
{
    return juce::Component::getNumCurrentlyModalComponents() == 0 && ! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()
        && ! proc.recording.load() && ! proc.takeRecording.load() && ! tempoView->isBusy();
}

void AlienCoversEditor::restore (const ViewState& v, AlienCoversEditor& old)
{
    if (old.quantPanel->isVisible()) old.quantPanel->close (true);
    quantStrength = old.quantStrength;
    tempoView->takeOver (*old.tempoView);
    loopButton->setToggleState (old.loopButton->getToggleState(), juce::dontSendNotification);
    metroButton->setToggleState (old.metroButton->getToggleState(), juce::dontSendNotification);
    if (auto s = proc.getSong())
    {
        if (old.arrangement->hasSelection()) { arrangement->setSelection (old.arrangement->selStart, old.arrangement->selEnd); selectionChanged(); }
        if (v.track < (int) s->tracks.size()) selectTrack (v.track);
        showPanel ((Panel) v.panel);
        showView (v.view);
    }
    if (v.tempo) showTempo (true);
}

// =============================================================================================
void AlienCoversEditor::paint (juce::Graphics& g)
{
    const float scale = juce::jlimit (1.0f, 3.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (space.isNull() || space.getWidth() != juce::roundToInt ((float) getWidth() * scale) || space.getHeight() != juce::roundToInt ((float) getHeight() * scale))
        space = makeSpace (getWidth(), getHeight(), scale);
    g.drawImage (space, getLocalBounds().toFloat());
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);

    // logo + wordmark
    {
        if (logoSmall.isValid()) g.drawImage (logoSmall, juce::Rectangle<float> (12, 5, 48, 48), juce::RectanglePlacement::centred);
        juce::GlyphArrangement word;
        word.addLineOfText (juce::Font (ui::font (25.0f)).withExtraKerningFactor (0.06f), "ALIENCOVERS", 70, 38);
        juce::Path p;
        word.createPath (p);
        g.setGradientFill (juce::ColourGradient (col::skin, 70, 0, col::accent, 235, 0, false));
        g.fillPath (p);
    }

    auto section = [&g] (juce::Rectangle<int> r, const juce::String& title)
    {
        if (r.isEmpty()) return;
        g.setColour (col::panel.withAlpha (0.93f));
        ui::fillLeaf (g, r.toFloat(), 14.0f);
        g.setGradientFill (ui::ring (r.toFloat(), 0.55f));
        ui::drawLeaf (g, r.toFloat().reduced (0.5f), 14.0f, 1.2f);
        if (title.isNotEmpty())
        {
            const auto head = r.reduced (16, 10).removeFromTop (16);
            ui::stitches (g, (float) head.getX(), (float) head.getCentreY(), col::skin);
            g.setColour (col::dim);
            g.setFont (ui::font (12.5f));
            g.drawText (title, head.withTrimmedLeft (26), juce::Justification::left);
        }
    };

    if (! dropArea.isEmpty())
    {
        const bool busy = proc.engineBusy.load();
        auto r = dropArea.toFloat();
        g.setColour (dragHover ? col::accent.withAlpha (0.12f) : col::panel.withAlpha (0.72f));
        ui::fillLeaf (g, r, 24.0f);
        g.setGradientFill (ui::ring (r, dragHover ? 1.0f : 0.8f));
        ui::drawLeaf (g, r.reduced (1.0f), 24.0f, dragHover ? 3.0f : 1.6f);

        auto t = dropArea.reduced (30, 0).withTrimmedTop (juce::jmax (16, dropArea.getHeight() / 2 - 290));
        if (logo.isValid())
            g.drawImage (logo, t.removeFromTop (128).withSizeKeepingCentre (128, 128).toFloat(), juce::RectanglePlacement::centred);
        g.setColour (col::text);
        g.setFont (ui::font (30.0f));
        g.drawText (busy ? TRANS ("Abducting your song...") : TRANS ("Drop a song here"), t.removeFromTop (48), juce::Justification::centred);
        g.setColour (col::dim);
        g.setFont (juce::FontOptions (15.0f));
        g.drawFittedText (busy ? TRANS ("Splitting the stems and writing the MIDI. You can cancel at any time.")
                               : TRANS ("MP3, WAV or FLAC. You get its tempo and key, separate stems, and a MIDI version of every part."),
                          t.removeFromTop (40), juce::Justification::centredTop, 2);

        section (sideArea, TRANS ("RECENT PROJECTS"));
        if (recents.isEmpty())
        {
            g.setColour (col::dim);
            g.setFont (juce::FontOptions (14.0f));
            g.drawFittedText (TRANS ("Your songs and beats will appear here."), sideArea.reduced (14, 36).removeFromTop (40), juce::Justification::topLeft, 2);
        }
        auto foot = sideArea.reduced (14, 12).removeFromBottom (engineReady ? 44 : 128);
        g.setColour (col::line);
        g.fillRect (foot.removeFromTop (1));
        foot.removeFromTop (9);
        auto head = foot.removeFromTop (20);
        g.setColour (engineReady ? col::accent : col::warn);
        g.fillEllipse (head.removeFromLeft (10).withSizeKeepingCentre (9, 9).toFloat());
        head.removeFromLeft (8);
        g.setColour (col::text);
        g.setFont (ui::font (14.0f));
        g.drawText (engineReady ? TRANS ("AI engine installed") : TRANS ("AI engine not installed"), head, juce::Justification::centredLeft);
        if (! engineReady)
        {
            g.setColour (col::dim);
            g.setFont (juce::FontOptions (13.0f));
            g.drawFittedText (onMac ? TRANS ("Needed once to split songs. Downloads about 1 GB.") : TRANS ("Needed once to split songs. Downloads about 1 GB (3.5 GB with an NVIDIA card)."),
                              foot.removeFromTop (40), juce::Justification::topLeft, 2);
        }
        return;
    }

    if (songBar.isEmpty()) return;
    if (auto s = proc.getSong())
    {
        auto r = songBar;
        const juce::Font titleFont (ui::font (19.0f)), chipFont (ui::font (13.5f));
        const double speed = proc.params.getRawParameterValue ("speed")->load();
        const int st = juce::roundToInt (proc.params.getRawParameterValue ("transpose")->load());
        juce::StringArray chips { juce::String (s->bpm * speed, 1) + " BPM" };
        if (const auto k = tempo::parseKey (s->key); k.valid()) chips.add (lang::keyLabel (tempo::transposed (k, st).name()));
        int chipsW = 0;
        for (auto& c : chips) chipsW += juce::GlyphArrangement::getStringWidthInt (chipFont, c) + 28;
        const int tw = juce::jmin (juce::GlyphArrangement::getStringWidthInt (titleFont, s->title) + 12, juce::jmax (60, r.getWidth() - chipsW));
        g.setColour (col::text);
        g.setFont (titleFont);
        g.drawText (s->title, r.removeFromLeft (tw), juce::Justification::centredLeft, true);
        g.setFont (chipFont);
        for (auto& c : chips)
        {
            auto chip = r.removeFromLeft (juce::GlyphArrangement::getStringWidthInt (chipFont, c) + 20).withSizeKeepingCentre (juce::GlyphArrangement::getStringWidthInt (chipFont, c) + 20, 24);
            r.removeFromLeft (8);
            g.setColour (col::accent.withAlpha (0.13f));
            ui::fillLeaf (g, chip.toFloat(), 12.0f);
            g.setColour (col::accent);
            g.drawText (c, chip, juce::Justification::centred);
        }
    }
    if (hearMidi.isVisible())
    {
        g.setColour (col::dim);
        g.setFont (ui::font (12.0f));
        g.drawText (TRANS ("HEAR"), hearArea.withTrimmedRight (144), juce::Justification::centredLeft);
    }
    section (synthArea, "");
    section (masterArea, TRANS ("PERFORMANCE"));
    section (exportArea, TRANS ("EXPORT"));
}

// Translated texts can be longer: a button gets at least the width it needs.
static int widthFor (juce::TextButton& b, int usual)
{
    return juce::jmax (usual, juce::GlyphArrangement::getStringWidthInt (juce::Font (ui::font (14.0f)), b.getButtonText()) + 16);
}

void AlienCoversEditor::resized()
{
    if (help == nullptr) return;   // still constructing
    help->setBounds (getLocalBounds());
    auto b = getLocalBounds().reduced (14);
    auto header = b.removeFromTop (40).reduced (0, 3);
    header.removeFromLeft (262);
    const bool hasSong = proc.getSong() != nullptr && ! proc.engineBusy.load();
    if (hasSong)
    {
        arrangeTab.setBounds (header.removeFromLeft (widthFor (arrangeTab, 98)));
        mixerTab.setBounds (header.removeFromLeft (widthFor (mixerTab, 84)));
        editTab.setBounds (header.removeFromLeft (widthFor (editTab, 84)));
        header.removeFromLeft (10);
    }
    tempoButton.setBounds (header.removeFromLeft (widthFor (tempoButton, 128)));
    langButton.setBounds (header.removeFromRight (42));
    header.removeFromRight (6);
    helpButton.setBounds (header.removeFromRight (widthFor (helpButton, 74)));
    header.removeFromRight (6);
    if (audioButton.isVisible()) { audioButton.setBounds (header.removeFromRight (widthFor (audioButton, 84))); header.removeFromRight (6); }
    fileButton.setBounds (header.removeFromRight (widthFor (fileButton, 74)));
    b.removeFromTop (8);

    tempoView->setBounds (b);
    if (tempoMode) { dropArea = sideArea = songBar = synthArea = masterArea = exportArea = {}; return; }

    if (! hasSong)
    {
        songBar = synthArea = masterArea = exportArea = {};
        sideArea = b.removeFromRight (290);
        b.removeFromRight (12);
        dropArea = b;

        auto col1 = b.withSizeKeepingCentre (juce::jmin (640, b.getWidth() - 60), b.getHeight())
                     .withTrimmedTop (juce::jmax (16, b.getHeight() / 2 - 290) + 230);
        chooseButton->setBounds (col1.removeFromTop (66).withSizeKeepingCentre (juce::jmin (420, col1.getWidth()), 66));
        col1.removeFromTop (14);
        auto row = [&col1] (juce::Label& l, juce::Component& c)
        {
            auto r = col1.removeFromTop (30).withSizeKeepingCentre (juce::jmin (560, col1.getWidth()), 30);
            l.setBounds (r.removeFromLeft (90));
            c.setBounds (r);
            col1.removeFromTop (8);
        };
        auto busyRows = col1;
        row (qualityLabel, qualityBox);
        row (quantizeLabel, quantizeSlider);
        col1.removeFromTop (22);
        auto cards = col1.removeFromTop (78);
        startBeatButton->setBounds (cards.removeFromLeft (cards.getWidth() / 2 - 6));
        cards.removeFromLeft (12);
        startTempoButton->setBounds (cards);

        // while a song is analysed the options make room for the progress
        busyRows.translate (0, -60);
        progressBar.setBounds (busyRows.removeFromTop (14));
        busyRows.removeFromTop (12);
        statusLabel.setBounds (busyRows.removeFromTop (26));
        busyRows.removeFromTop (12);
        cancelButton.setBounds (busyRows.removeFromTop (34).withSizeKeepingCentre (130, 34));

        auto side = sideArea.reduced (14, 12);
        auto foot = side.removeFromBottom (engineReady ? 44 : 128);
        installButton.setBounds (foot.removeFromBottom (32));
        side.removeFromTop (26);
        for (auto* rb : recentButtons)
        {
            rb->setBounds (side.getHeight() >= 36 ? side.removeFromTop (36) : juce::Rectangle<int>());
            if (side.getHeight() >= 6) side.removeFromTop (6);
        }
        return;
    }

    dropArea = sideArea = {};
    auto bar = b.removeFromTop (32);
    b.removeFromTop (8);
    addTrackButton.setBounds (bar.removeFromRight (widthFor (addTrackButton, 92)));
    bar.removeFromRight (6);
    restyleButton.setBounds (bar.removeFromRight (widthFor (restyleButton, 86)));
    bar.removeFromRight (16);
    const int hearW = juce::GlyphArrangement::getStringWidthInt (juce::Font (ui::font (13.0f)), TRANS ("HEAR")) + 14;
    hearArea = bar.removeFromRight (144 + hearW);
    {
        auto h = hearArea.withTrimmedLeft (hearW);
        hearMidi.setBounds (h.removeFromLeft (h.getWidth() / 2));
        hearStems.setBounds (h);
    }
    bar.removeFromRight (12);
    songBar = bar;

    auto bottom = b.removeFromBottom (getHeight() < 780 ? 178 : 222);   // small windows: more room for tracks and faders
    auto transport = b.removeFromBottom (46);
    b.removeFromBottom (4);
    arrangement->setBounds (b);
    mixer->setBounds (b);
    roll->setBounds (b);

    transport = transport.reduced (0, 5);
    auto place = [&transport] (juce::Component& c, int w, int gap = 5) { c.setBounds (transport.removeFromLeft (w)); transport.removeFromLeft (gap); };
    place (*stopButton, 40); place (*playButton, 58); place (*recButton, 40); place (*loopButton, 40); place (*metroButton, 40, 10);
    place (timeLabel, 206, 10);
    place (*undoButton, 40, 10);
    place (cutButton, widthFor (cutButton, 54)); place (dupButton, widthFor (dupButton, 96)); place (clearButton, widthFor (clearButton, 66)); place (quantButton, widthFor (quantButton, 92), 8);
    if (proc.wrapperType != juce::AudioProcessor::wrapperType_Standalone)
    {
        auto r = transport.removeFromRight (juce::jmin (160, transport.getWidth()));
        followHost.setBounds (r.removeFromTop (r.getHeight() / 2));
        midiSelected.setBounds (r);
    }
    hintLabel.setBounds (transport);

    bottom.removeFromTop (4);
    exportArea = bottom.removeFromRight (250);
    bottom.removeFromRight (8);
    masterArea = panel == soundPanel ? bottom.removeFromRight (juce::jmin (440, bottom.getWidth() * 44 / 100))
                                     : bottom.removeFromRight (juce::jmin (440, bottom.getWidth() * 2 / 5));
    bottom.removeFromRight (8);
    synthArea = bottom;

    {
        auto s = synthArea.reduced (12, 8);
        auto top = s.removeFromTop (30);
        synthTab.setBounds (top.removeFromLeft (widthFor (synthTab, 66)).reduced (0, 1));
        keysTab.setBounds (top.removeFromLeft (widthFor (keysTab, 54)).reduced (0, 1));
        padsTab.setBounds (top.removeFromLeft (widthFor (padsTab, 54)).reduced (0, 1));
        top.removeFromLeft (8);
        instExtraButton.setBounds (top.removeFromRight (widthFor (instExtraButton, 100)).reduced (0, 1));
        top.removeFromRight (6);
        instrumentBox.setBounds (top.removeFromRight (juce::jlimit (juce::jmin (130, top.getWidth()), 180, top.getWidth() * 3 / 5)).reduced (0, 1));
        top.removeFromRight (6);
        synthTitle.setBounds (top.getWidth() >= 40 ? top : juce::Rectangle<int>());   // (the selected track is highlighted above)
        s.removeFromTop (6);
        pads->setBounds (s);
        keysView->setBounds (s);
        const int kw = s.getWidth() / 7;
        for (auto* k : { &toneKnob, &attackKnob, &releaseKnob, &octaveKnob, &panKnob, &reverbKnob, &volumeKnob })
            k->setBounds (s.removeFromLeft (kw).reduced (1, 2));
    }
    {
        auto s = masterArea.reduced (10, 8);
        s.removeFromTop (30);
        const int kw = s.getWidth() / 5;
        for (auto* k : { &transposeKnob, &speedKnob, &masterKnob, &referenceKnob, &guideKnob })
            k->setBounds (s.removeFromLeft (kw).reduced (1, 2));
    }
    {
        auto s = exportArea.reduced (14, 8);
        s.removeFromTop (24);
        auto r1 = s.removeFromTop (44), r2 = s.removeFromTop (44);
        exportMixButton.setBounds (r1.removeFromLeft (r1.getWidth() / 2).reduced (2));
        exportStemsButton.setBounds (r1.reduced (2));
        exportMidiButton.setBounds (r2.removeFromLeft (r2.getWidth() / 2).reduced (2));
        dragMidiButton.setBounds (r2.reduced (2));
        exportStatus.setBounds (s.withTrimmedTop (4));
    }
}

void AlienCoversEditor::showPanel (Panel p)
{
    panel = p;
    synthTab.setToggleState (p == soundPanel, juce::dontSendNotification);
    keysTab.setToggleState (p == keysPanel, juce::dontSendNotification);
    padsTab.setToggleState (p == padsPanel, juce::dontSendNotification);
    updateVisibility();
    resized();
    repaint();
    if (p == padsPanel && pads->isShowing()) pads->grabKeyboardFocus();
    else if (p == keysPanel) keysView->grab();
}

void AlienCoversEditor::updateVisibility()
{
    const bool busy = proc.engineBusy.load();
    auto song = proc.getSong();
    const bool hasSong = song != nullptr && ! busy, start = ! hasSong;

    for (juce::Component* c : { (juce::Component*) chooseButton.get(), (juce::Component*) startBeatButton.get(), (juce::Component*) startTempoButton.get(),
                                (juce::Component*) &qualityBox, (juce::Component*) &quantizeSlider, (juce::Component*) &qualityLabel, (juce::Component*) &quantizeLabel })
        c->setVisible (start && ! busy);
    for (int i = 0; i < recentButtons.size(); ++i)
    {
        recentButtons[i]->setVisible (start && i < recents.size());
        recentButtons[i]->setEnabled (! busy);
    }
    installButton.setVisible (start && ! engineReady);
    progressBar.setVisible (busy);
    cancelButton.setVisible (busy);
    statusLabel.setVisible (busy);

    arrangement->setVisible (hasSong && ! mixerVisible && ! rollVisible);
    mixer->setVisible (hasSong && mixerVisible);
    roll->setVisible (hasSong && rollVisible);
    for (juce::Component* c : { (juce::Component*) playButton.get(), (juce::Component*) stopButton.get(),
                                (juce::Component*) recButton.get(), (juce::Component*) loopButton.get(), (juce::Component*) metroButton.get(),
                                (juce::Component*) &cutButton, (juce::Component*) &dupButton, (juce::Component*) &clearButton,
                                (juce::Component*) &quantButton, (juce::Component*) undoButton.get(), (juce::Component*) &timeLabel,
                                (juce::Component*) &hintLabel, (juce::Component*) &synthTab, (juce::Component*) &keysTab, (juce::Component*) &padsTab,
                                (juce::Component*) &transposeKnob, (juce::Component*) &speedKnob,
                                (juce::Component*) &masterKnob, (juce::Component*) &referenceKnob, (juce::Component*) &guideKnob,
                                (juce::Component*) &exportMixButton, (juce::Component*) &exportStemsButton,
                                (juce::Component*) &exportMidiButton, (juce::Component*) &dragMidiButton, (juce::Component*) &exportStatus,
                                (juce::Component*) &arrangeTab, (juce::Component*) &mixerTab, (juce::Component*) &editTab,
                                (juce::Component*) &addTrackButton, (juce::Component*) &restyleButton })
        c->setVisible (hasSong);

    for (juce::Component* c : { (juce::Component*) &synthTitle, (juce::Component*) &instrumentBox, (juce::Component*) &instExtraButton,
                                (juce::Component*) &toneKnob, (juce::Component*) &attackKnob, (juce::Component*) &releaseKnob,
                                (juce::Component*) &octaveKnob, (juce::Component*) &panKnob, (juce::Component*) &reverbKnob,
                                (juce::Component*) &volumeKnob })
        c->setVisible (hasSong && panel == soundPanel);
    pads->setVisible (hasSong && panel == padsPanel);
    keysView->setVisible (hasSong && panel == keysPanel);

    bool stems = false;
    if (song != nullptr) for (auto& t : song->tracks) stems = stems || t->isStem();
    hearMidi.setVisible (hasSong && stems);
    hearStems.setVisible (hasSong && stems);

    const bool plugin = proc.wrapperType != juce::AudioProcessor::wrapperType_Standalone;
    followHost.setVisible (hasSong && plugin);
    midiSelected.setVisible (hasSong && plugin);
    restyleButton.setEnabled (! busy && proc.canRestyle());

    // Tempo & Key takes over everything below the header
    tempoButton.setVisible (true);
    tempoButton.setEnabled (! busy);
    tempoButton.setToggleState (tempoMode, juce::dontSendNotification);
    const int view = tempoMode ? -1 : mixerVisible ? 1 : rollVisible ? 2 : 0;
    arrangeTab.setToggleState (view == 0, juce::dontSendNotification);
    mixerTab.setToggleState (view == 1, juce::dontSendNotification);
    editTab.setToggleState (view == 2, juce::dontSendNotification);
    tempoView->setVisible (tempoMode);
    if (tempoMode)
        for (auto* c : getChildren())
            if (c != tempoView.get() && c != help.get() && c != &fileButton && c != &audioButton && c != &helpButton && c != &langButton && c != &tempoButton
                && c != &arrangeTab && c != &mixerTab && c != &editTab && dynamic_cast<juce::TooltipWindow*> (c) == nullptr
                && dynamic_cast<juce::ResizableCornerComponent*> (c) == nullptr)
                c->setVisible (false);
}

// =============================================================================================
void AlienCoversEditor::showHelp (bool show, int topic)
{
    if (show) help->showTopic (topic);
    help->setVisible (show);
    if (show) help->toFront (false);
    grabKeyboardFocus();
}

juce::PopupMenu AlienCoversEditor::languageMenu()
{
    juce::PopupMenu m;
    auto choose = [this] (const juce::String& code)
    {
        if (proc.recording.load() || proc.takeRecording.load()) { showMessage (TRANS ("Stop recording before changing the language")); return; }
        lang::setPreference (code);   // the EditorShell notices and rebuilds this editor
    };
    m.addItem (TRANS ("Automatic (your computer's language)"), true, lang::preference() == "auto", [choose] { choose ("auto"); });
    m.addSeparator();
    for (auto* code : { "en", "es", "fr" })
        m.addItem (lang::nameOf (code), true, lang::preference() == code, [choose, code] { choose (code); });
    return m;
}

void AlienCoversEditor::showFileMenu()
{
    const bool busy = proc.engineBusy.load();
    auto s = proc.getSong();
    juce::PopupMenu m;
    auto item = [&m] (const juce::String& text, const juce::String& key, bool enabled, std::function<void()> fn)
    {
        juce::PopupMenu::Item i (text);
        i.shortcutKeyDescription = ui::keys (key);
        i.isEnabled = enabled;
        i.action = std::move (fn);
        m.addItem (std::move (i));
    };
    item (TRANS ("New song from an audio file..."), "Ctrl+Shift+N", ! busy, [this] { showTempo (false); chooseSongFile(); });
    item (TRANS ("New beat"), "Ctrl+N", ! busy, [this] { showTempo (false); startBeatButton->onClick(); });
    item (TRANS ("Open project..."), "Ctrl+O", ! busy, [this] { showTempo (false); openExistingProject(); });
    refreshRecents();
    juce::PopupMenu rec;
    for (auto& f : recents) rec.addItem (f.getFileName(), [this, f] { showTempo (false); openProject (f); });
    m.addSubMenu (TRANS ("Recent projects"), rec, ! busy && ! recents.isEmpty());
    m.addSeparator();
    item (TRANS ("Save"), "Ctrl+S", s != nullptr, [this] { proc.saveProject(); showMessage (TRANS ("Project saved")); });
    item (TRANS ("Open project folder"), {}, s != nullptr, [this] { if (auto sg = proc.getSong()) sg->folder.revealToUser(); });
    item (TRANS ("Redo the MIDI from this song's stems"), {}, ! busy && engineReady && hasReusableStems(), [this] { redoMidi(); });
    m.addSeparator();
    item (engineReady ? TRANS ("Reinstall or update the AI engine...") : TRANS ("Install the AI engine..."), {}, ! busy, [this] { installEngine(); });
    m.addSubMenu (TRANS ("Language"), languageMenu());
    item (TRANS ("Help"), "F1", true, [this] { showHelp (true); });
    item (TRANS ("About and licence"), {}, true, [this] { showHelp (true, help->numTopics() - 1); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (fileButton));
}

void AlienCoversEditor::showAudioMenu (juce::Component& target)
{
    standalone::showAudioMenu (target, [safe = juce::Component::SafePointer<AlienCoversEditor> (this)] { if (safe != nullptr) safe->mixer->refresh(); });
}

bool AlienCoversEditor::hasReusableStems() const
{
    auto s = proc.getSong();
    return s != nullptr && s->folder.getChildFile ("mix.wav").existsAsFile()
        && s->folder.getChildFile ("stems").getNumberOfChildFiles (juce::File::findFiles, "*.wav") > 0;
}

void AlienCoversEditor::redoMidi()
{
    if (! hasReusableStems()) return;
    proc.stop();
    proc.saveProject();
    EngineRunner::Options o;
    o.stemsFrom = proc.getSong()->folder;   // makes a new project next to it: this one stays as it is
    o.quantize = quantizeSlider.getValue() / 100.0;
    proc.analyse (o.stemsFrom.getChildFile ("mix.wav"), o);
    timerCallback();
}

void AlienCoversEditor::refreshRecents()
{
    juce::Array<std::pair<juce::Time, juce::File>> found;
    for (auto& d : EngineRunner::songsFolder().findChildFiles (juce::File::findDirectories, false))
        if (auto j = d.getChildFile ("song.json"); j.existsAsFile()) found.add ({ j.getLastModificationTime(), d });
    std::sort (found.begin(), found.end(), [] (auto& a, auto& b) { return a.first > b.first; });
    recents.clear();
    for (auto& f : found) if (recents.size() < recentButtons.size()) recents.add (f.second);
    for (int i = 0; i < recentButtons.size(); ++i)
        recentButtons[i]->setButtonText (i < recents.size() ? recents[i].getFileName() : juce::String());
}

void AlienCoversEditor::openProject (const juce::File& folder)
{
    juce::String err;
    proc.stop();
    if (! proc.loadSongFolder (folder, err))
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AlienCovers", err);
}

void AlienCoversEditor::installEngine()
{
    const auto bat = EngineRunner::findInstaller();
    if (bat == juce::File())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AlienCovers",
            onMac ? TRANS ("The installer is missing from this copy of AlienCovers. Download the app again.")
                     : TRANS ("The installer wasn't found next to the app. Unzip the whole AlienCovers folder (not only the .exe), then run \"Install AI Engine.bat\" from it."));
        return;
    }
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::NoIcon, TRANS ("Install the AI engine"),
        onMac ? TRANS ("This downloads the free tools that split songs and write MIDI: about 1 GB. It takes 10 to 40 minutes, once.\n\nA window will show the progress. You can keep using AlienCovers meanwhile.")
              : TRANS ("This downloads the free tools that split songs and write MIDI: about 1 GB, or about 3.5 GB if you have an NVIDIA graphics card. It takes 10 to 40 minutes, once.\n\nA window will show the progress. You can keep using AlienCovers meanwhile."),
        TRANS ("INSTALL"), TRANS ("Cancel"), this, juce::ModalCallbackFunction::create ([] (int ok) { if (ok == 1) EngineRunner::runInstaller(); }));
}

void AlienCoversEditor::rebuildNow()
{
    shownSongVersion = proc.songVersion.load();
    shownEditVersion = proc.editVersion.load();
    rebuildForSong();
    updateVisibility();
    resized();
    repaint();
}

void AlienCoversEditor::showAddTrackMenu()
{
    if (proc.getSong() == nullptr) return;
    auto add = [this] (const juce::String& name, Instrument inst, bool drums)
    {
        const int t = proc.addMidiTrack (name, inst, drums);
        if (t < 0) return;
        rebuildNow();
        selectTrack (t);
        showMessage (trf ("Added %1. Press REC and play to record onto it.", lang::trackLabel (name)));
    };
    juce::PopupMenu m, inst, kits;
    for (int i = 0; i < (int) Instrument::NumInstruments; ++i)
    {
        const auto in = (Instrument) i;
        if (in == Instrument::Sampler) continue;
        const auto name = instrumentNames()[i];
        (isDrumKit (in) ? kits : inst).addItem (TRANS (name), [add, name, in] { add (name, in, isDrumKit (in)); });
    }
    m.addSubMenu (TRANS ("Instrument track"), inst);
    m.addSubMenu (TRANS ("Drum track"), kits);
    m.addSeparator();
    m.addItem (TRANS ("Vocal track (record or import)"), [this] { addVocalTrack(); });
    m.addItem (TRANS ("Audio file..."), [this]
    {
        chooser = std::make_unique<juce::FileChooser> (TRANS ("Add an audio file as a track"), juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) importAudioTrack (fc.getResult()); });
    });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addTrackButton));
}

void AlienCoversEditor::importAudioTrack (const juce::File& f)
{
    const int t = proc.addAudioTrack (f.getFileNameWithoutExtension());
    if (t < 0) return;
    juce::String err;
    const bool ok = proc.importTake (t, f, 0.0, err);
    if (! ok) proc.removeTrack (t);
    rebuildNow();
    if (ok) selectTrack (t);
    else showMessage (err);
}

void AlienCoversEditor::dropOnTrack (int track, const juce::File& f)
{
    auto s = proc.getSong();
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) return;
    auto& t = *s->tracks[(size_t) track];
    if (! t.isAudio) { loadTrackSample (track, f); return; }
    if (t.isStem()) { importAudioTrack (f); return; }   // never replaces a stem: it becomes its own track
    juce::String err;
    if (! proc.importTake (track, f, 0.0, err)) showMessage (err);
    selectTrack (track);
    mixerChanged();
}

void AlienCoversEditor::renameTrackDialog (int track)
{
    auto s = proc.getSong();
    if (s == nullptr || track >= (int) s->tracks.size()) return;
    auto* w = new juce::AlertWindow (TRANS ("Rename track"), {}, juce::MessageBoxIconType::NoIcon, this);
    const auto shown = lang::trackLabel (s->tracks[(size_t) track]->name);
    w->addTextEditor ("name", shown);
    w->addButton (TRANS ("RENAME"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (TRANS ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, track, shown] (int r)
    {
        if (r != 1 || w->getTextEditorContents ("name").trim() == shown) return;   // (a translated name is not a rename)
        if (proc.renameTrack (track, w->getTextEditorContents ("name"))) rebuildNow();
        else showMessage (TRANS ("Another track already has that name"));
    }), true);
}

void AlienCoversEditor::deleteTrackDialog (int track)
{
    auto s = proc.getSong();
    if (s == nullptr || track >= (int) s->tracks.size()) return;
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, TRANS ("Delete track"),
        trf ("Delete \"%1\"? This can't be undone. Its audio files stay in the project folder.", lang::trackLabel (s->tracks[(size_t) track]->name)),
        TRANS ("DELETE"), TRANS ("Cancel"), this, juce::ModalCallbackFunction::create ([this, track] (int ok)
        {
            if (ok != 1) return;
            proc.removeTrack (track);
            rebuildNow();
        }));
}

void AlienCoversEditor::updatePerformanceText()
{
    transposeKnob.slider.updateText();
    speedKnob.slider.updateText();
}

void AlienCoversEditor::showRestyleDialog()
{
    if (! proc.canRestyle())
    {
        showMessage (TRANS ("Restyle works on songs analysed from audio (it needs the separated stems)."));
        return;
    }
    struct StyleInfo { const char* id; const char* title; int bpm; const char* about; };
    static const StyleInfo styles[] = {
        { "bachata", "Bachata", 128, "Two guitars, bass, bongo and guira. Opens up into mambo where nobody sings." },
        { "salsa", "Salsa", 180, "Piano montuno, tumbao bass, clave, congas and brass." },
        { "merengue", "Merengue", 150, "Fast guira and tambora, piano, saxes and accordion." },
        { "cumbia", "Cumbia", 96, "Guira shuffle, congas, walking bass, organ and accordion." },
        { "reggaeton", "Reggaeton", 94, "Dembow beat, 808 bass, plucks and a soft pad." },
        { "dembow", "Dembow", 118, "Fast Dominican dembow with 808 bass, stabs and mallets." },
        { "afrobeats", "Afrobeats", 104, "Swinging percussion, picked guitar, electric piano and mallets." },
        { "dancehall", "Dancehall", 100, "Bouncing kick, off-beat organ, 808 bass and plucks." },
        { "reggae", "Reggae", 76, "One-drop drums, guitar skank, organ bubble, deep bass and horns." },
        { "house", "House", 124, "Four on the floor, house piano, off-beat bass and strings." },
        { "edm", "EDM", 128, "Festival drums, supersaw chords, reese bass and arpeggios." },
        { "trap", "Trap", 140, "Long 808s, rolling hats, bells and a dark pad." },
        { "drill", "Drill", 142, "Off-kilter kick and snare, moving 808s, strings and piano." },
        { "boombap", "Boom Bap", 90, "Swung hip-hop drums, electric piano, round bass and horns." },
        { "poprock", "Pop Rock", 120, "Live drums, two guitars, driving bass and organ." },
        { "synthwave", "Synthwave", 108, "80s drums, pulsing synth bass, arpeggios and wide pads." },
    };

    const auto about = [] (int i)
    {
        return TRANS (styles[i].about) + "\n\n" + TRANS ("Keeps the melody, chords and song form, and builds new instrument parts. "
               "It opens as a new project; this one is not changed. The original vocal, re-timed, plays on the GUIDE VOX knob.");
    };
    auto* w = new juce::AlertWindow (TRANS ("Restyle this song"), about (0), juce::MessageBoxIconType::NoIcon, this);
    juce::StringArray names;
    for (auto& s : styles) names.add (juce::String (s.title) + "  -  " + juce::String (s.bpm) + " BPM");
    w->addComboBox ("style", names, TRANS ("Style"));
    w->addTextEditor ("bpm", juce::String (styles[0].bpm), TRANS ("Tempo (BPM)"));
    w->getComboBoxComponent ("style")->onChange = [w, about]
    {
        const int i = juce::jlimit (0, (int) std::size (styles) - 1, w->getComboBoxComponent ("style")->getSelectedItemIndex());
        w->getTextEditor ("bpm")->setText (juce::String (styles[i].bpm), false);
        w->setMessage (about (i));
    };
    w->addButton (TRANS ("RESTYLE"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (TRANS ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result)
    {
        if (result != 1) return;
        const int idx = juce::jlimit (0, (int) std::size (styles) - 1, w->getComboBoxComponent ("style")->getSelectedItemIndex());
        double bpm = w->getTextEditorContents ("bpm").retainCharacters ("0123456789.").getDoubleValue();
        if (bpm < 40 || bpm > 240) bpm = styles[idx].bpm;
        proc.restyle (styles[idx].id, styles[idx].title, bpm);
        timerCallback();
    }), true);
}

void AlienCoversEditor::showTempo (bool show)
{
    if (show == tempoMode) return;
    tempoMode = show;
    if (show) proc.stop();
    else proc.stopPreview();
    updateVisibility();
    resized();
    repaint();
}

void AlienCoversEditor::selectionChanged()
{
    const bool has = arrangement->hasSelection();
    if (has)
    {
        proc.loopStart = arrangement->selStart;
        proc.loopEnd = arrangement->selEnd;
    }
    proc.loopEnabled = loopButton->getToggleState() && has;
    auto s = proc.getSong();
    if (has && s != nullptr)
    {
        const double beats = s->beatAt (arrangement->selEnd) - s->beatAt (arrangement->selStart);
        const int bar = (int) std::floor (s->beatAt (arrangement->selStart) / 4.0 + 1.0e-3) + 1;
        hintLabel.setText (trf ("%1 beats selected from bar %2", juce::roundToInt (beats), bar), juce::dontSendNotification);
    }
    else hintLabel.setText (TRANS ("Drag on the lanes to select a range"), juce::dontSendNotification);

    arrangement->repaint();
}

bool AlienCoversEditor::editRange (double& a, double& b, bool wholeSongIfNone)
{
    auto s = proc.getSong();
    if (s == nullptr) return false;
    if (arrangement->hasSelection()) { a = arrangement->selStart; b = arrangement->selEnd; return true; }
    if (wholeSongIfNone) { a = 0; b = s->duration + 1.0; return true; }
    hintLabel.setText (TRANS ("Select a range first: drag across the lanes"), juce::dontSendNotification);
    return false;
}

void AlienCoversEditor::showMixer (bool show) { showView (show ? 1 : 0); }

void AlienCoversEditor::showView (int view)
{
    mixerVisible = view == 1;
    rollVisible = view == 2;
    updateVisibility();
    if (rollVisible) { roll->setTrack (selectedTrack); roll->refresh(); roll->grabKeyboardFocus(); }
}

void AlienCoversEditor::openInEditor (int track)
{
    selectTrack (track);
    showView (2);
}

void AlienCoversEditor::addVocalTrack()
{
    const int t = proc.addAudioTrack ("Vocal Take");
    if (t < 0) return;
    rebuildNow();
    openInEditor (t);
}

void AlienCoversEditor::toggleRecord()
{
    recButton->setToggleState (! proc.recording.load(), juce::dontSendNotification);
    recButton->onClick();
}

void AlienCoversEditor::nudge (double bars)
{
    auto s = proc.getSong();
    if (s == nullptr) return;
    const double bar = std::round (s->beatAt (proc.getPosition()) / 4.0) + bars;
    proc.seek (juce::jlimit (0.0, s->duration, s->timeAtBeat (bar * 4.0)));
}

bool AlienCoversEditor::keyPressed (const juce::KeyPress& k)
{
    const auto m = k.getModifiers();
    const bool ctrl = m.isCommandDown() || m.isCtrlDown();
    const bool shift = m.isShiftDown();
    const int code = k.getKeyCode();
    const int upper = (code >= 'a' && code <= 'z') ? code - 32 : code;
    const bool hasSong = proc.getSong() != nullptr && ! proc.engineBusy.load();

    if (code == juce::KeyPress::F1Key) { showHelp (! help->isVisible()); return true; }
    if (help->isVisible())
    {
        if (code == juce::KeyPress::escapeKey) showHelp (false);
        return true;
    }
    if (proc.engineBusy.load()) return false;
    if (ctrl && upper == 'T') { showTempo (! tempoMode); return true; }
    if (tempoMode)
    {
        if (code == juce::KeyPress::spaceKey) { tempoView->togglePreview(); return true; }
        if (code == juce::KeyPress::escapeKey) { showTempo (false); return true; }
        return false;
    }
    if (ctrl && upper == 'N') { if (shift) chooseSongFile(); else startBeatButton->onClick(); return true; }
    if (ctrl && upper == 'O') { openExistingProject(); return true; }
    if (! hasSong) return false;

    if (code == juce::KeyPress::spaceKey)
    {
        if (ctrl) toggleRecord();
        else if (proc.isPlaying()) proc.stop();
        else proc.play();
        return true;
    }
    if (code == juce::KeyPress::returnKey) { stopButton->onClick(); return true; }
    if (code == juce::KeyPress::homeKey)   { proc.seek (proc.loopEnabled.load() ? proc.loopStart.load() : 0.0); return true; }
    if (code == juce::KeyPress::leftKey)   { nudge (shift ? -4.0 : -1.0); return true; }
    if (code == juce::KeyPress::rightKey)  { nudge (shift ? 4.0 : 1.0); return true; }
    if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
    {
        if (auto s = proc.getSong(); s != nullptr && ! s->tracks.empty())
            selectTrack (juce::jlimit (0, (int) s->tracks.size() - 1, selectedTrack + (code == juce::KeyPress::upKey ? -1 : 1)));
        return true;
    }
    if (code == juce::KeyPress::tabKey)    { showView (rollVisible ? 0 : mixerVisible ? 2 : 1); return true; }
    if (code == juce::KeyPress::escapeKey) { arrangement->setSelection (0, 0); return true; }
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
    {
        // Only with a range selected: a stray Delete must not wipe a whole track (the CLEAR button can).
        if (arrangement->hasSelection()) clearButton.onClick();
        else showMessage (TRANS ("Select a range first (drag across the lanes), then press Delete"));
        return true;
    }

    if (ctrl)
    {
        switch (upper)
        {
            case 'Z': undoButton->onClick(); return true;
            case 'X': cutButton.onClick(); return true;
            case 'D': dupButton.onClick(); return true;
            case 'Q': if (onMac && m.isCommandDown()) return false; quantizeTrack(); return true;   // Cmd+Q quits
            case 'S': proc.saveProject(); showMessage (TRANS ("Project saved")); return true;
            case 'E': if (shift) showExportStemsMenu(); else exportSong (false); return true;
            case 'M': exportMidiFile(); return true;
            default: break;
        }
        return false;
    }
    if (shift && (upper == 'M' || upper == 'S'))
    {
        if (auto s = proc.getSong(); s != nullptr && selectedTrack < (int) s->tracks.size())
        {
            auto& t = *s->tracks[(size_t) selectedTrack];
            if (upper == 'M') t.mute = ! t.mute.load(); else t.solo = ! t.solo.load();
            arrangement->refreshHeaders();
            mixerChanged();
        }
        return true;
    }
    if (m.isAnyModifierKeyDown()) return false;
    switch (upper)
    {
        case 'L': loopButton->setToggleState (! loopButton->getToggleState(), juce::dontSendNotification); loopButton->onClick(); return true;
        case 'K': metroButton->setToggleState (! metroButton->getToggleState(), juce::dontSendNotification); metroButton->onClick(); return true;
        case 'P': showPads (true); return true;
        case 'I': showPanel (soundPanel); grabKeyboardFocus(); return true;
        case 'O': showPanel (keysPanel); return true;
        default: break;
    }
    return false;
}

void AlienCoversEditor::showMessage (const juce::String& msg)
{
    if (msg.length() > 80 || msg.containsChar ('\n'))
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AlienCovers", msg);
    else
        hintLabel.setText (msg, juce::dontSendNotification);
}

void AlienCoversEditor::mixerChanged()
{
    proc.mixerDirty = true;
    arrangement->refreshHeaders();
    refreshSynthPanel();
    mixer->refresh();
}

void AlienCoversEditor::choosePlugin (bool instrument, std::function<void (const juce::PluginDescription&)> onChosen)
{
    auto pickFrom = [this, instrument, onChosen] (const juce::File& file)
    {
        showMessage (trf ("Loading %1...", file.getFileNameWithoutExtension()));
        auto types = proc.pluginHost.typesIn (file);
        if (types.isEmpty()) { showMessage (trf ("%1 is not a VST3 plugin this app can load.", file.getFileName())); return; }

        juce::Array<juce::PluginDescription> wanted;
        for (auto& d : types)
            if (d.isInstrument == instrument) wanted.add (d);
        if (wanted.isEmpty()) wanted = types;   // some plugins mislabel themselves; let the user try
        showMessage ({});

        if (wanted.size() == 1) { onChosen (wanted[0]); return; }
        juce::PopupMenu m;   // shells (e.g. Waves) hold many plugins
        m.addSectionHeader (file.getFileNameWithoutExtension());
        for (int i = 0; i < wanted.size(); ++i) m.addItem (i + 1, wanted[i].name);
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [wanted, onChosen] (int r)
        {
            if (r > 0) onChosen (wanted[r - 1]);
        });
    };

    const auto& files = proc.pluginHost.installedPlugins();
    juce::PopupMenu m;
    m.addSectionHeader (instrument ? TRANS ("VST3 INSTRUMENT") : TRANS ("VST3 EFFECT"));
    std::map<juce::String, juce::PopupMenu> vendors;   // plugins inside vendor folders go in submenus
    for (int i = 0; i < files.size(); ++i)
    {
        const auto parent = files[i].getParentDirectory();
        if (parent.getFileName().equalsIgnoreCase ("VST3")) m.addItem (i + 1, files[i].getFileNameWithoutExtension());
        else vendors[parent.getFileName()].addItem (i + 1, files[i].getFileNameWithoutExtension());
    }
    for (auto& [name, sub] : vendors) m.addSubMenu (name, sub);
    if (files.isEmpty()) m.addItem (-1, TRANS ("No plugins found"), false);
    m.addSeparator();
    m.addItem (10000, TRANS ("Browse for a .vst3 file..."));
    m.addItem (10001, TRANS ("Rescan plugin folders"));

    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [this, instrument, onChosen, pickFrom] (int r)
    {
        if (r <= 0) return;
        if (r == 10001) { proc.pluginHost.installedPlugins (true); choosePlugin (instrument, onChosen); return; }
        if (r == 10000)
        {
            chooser = std::make_unique<juce::FileChooser> (TRANS ("Choose a VST3 plugin"),
                juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("Common Files").getChildFile ("VST3"), "*.vst3");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                                  [pickFrom] (const juce::FileChooser& fc) { if (fc.getResult().exists()) pickFrom (fc.getResult()); });
            return;
        }
        const auto& list = proc.pluginHost.installedPlugins();
        if (r - 1 < list.size()) pickFrom (list[r - 1]);
    });
}

void AlienCoversEditor::showTrackMenu (int track)
{
    auto s = proc.getSong();
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) return;
    auto& t = *s->tracks[(size_t) track];
    const bool vst = t.instrumentPlugin != nullptr;

    juce::PopupMenu m;
    m.addSectionHeader (lang::trackLabel (t.name));
    auto addCommon = [this, track, &m]
    {
        m.addSeparator();
        m.addItem (TRANS ("Rename..."), [this, track] { renameTrackDialog (track); });
        m.addItem (TRANS ("Delete track..."), [this, track] { deleteTrackDialog (track); });
    };
    if (t.isAudio)
    {
        m.addItem (t.isStem() ? TRANS ("Open in the editor (pitch, tuning)") : TRANS ("Open in the editor (record, tune, AI voice)"), [this, track] { openInEditor (track); });
        if (! t.isStem())
            m.addItem (t.clip != nullptr ? TRANS ("Replace with an audio file...") : TRANS ("Import an audio file..."), [this, track]
            {
                chooser = std::make_unique<juce::FileChooser> (TRANS ("Choose an audio file"), juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                               "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                      [this, track] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) dropOnTrack (track, fc.getResult()); });
            });
        if (t.clip != nullptr) m.addItem (TRANS ("Show the audio file"), [f = t.clip->file] { f.revealToUser(); });
        addCommon();
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
        return;
    }
    m.addItem (TRANS ("Open in the editor (piano roll)"), [this, track] { openInEditor (track); });
    m.addSeparator();
    juce::PopupMenu builtIn;
    for (int i = 0; i < (int) Instrument::NumInstruments; ++i)
        if (i != (int) Instrument::Sampler)
            builtIn.addItem (TRANS (instrumentNames()[i]), true, ! vst && t.instrument.load() == i, [this, track, i]
            {
                proc.removeInstrumentPlugin (track);
                if (auto sg = proc.getSong(); sg != nullptr && track < (int) sg->tracks.size()) sg->tracks[(size_t) track]->instrument = i;
                mixerChanged();
            });
    m.addSubMenu (TRANS ("Built-in instrument"), builtIn);
    m.addItem (t.sample != nullptr ? TRANS ("Sampler: load another sample...") : TRANS ("Sampler: load a sample..."), [this, track] { chooseTrackSample (track); });
    if (t.sample != nullptr && (vst || t.instrument.load() != (int) Instrument::Sampler))
        m.addItem (trf ("Sampler: use %1", t.sample->file.getFileNameWithoutExtension()), [this, track]
        {
            proc.removeInstrumentPlugin (track);
            if (auto sg = proc.getSong(); sg != nullptr && track < (int) sg->tracks.size()) sg->tracks[(size_t) track]->instrument = (int) Instrument::Sampler;
            mixerChanged();
        });
    m.addSeparator();
    m.addItem (vst ? TRANS ("Replace VST3 instrument...") : TRANS ("VST3 instrument..."), [this, track]
    {
        choosePlugin (true, [this, track] (const juce::PluginDescription& d)
        {
            juce::String err;
            if (! proc.setInstrumentPlugin (track, d, err)) { showMessage (err); return; }
            if (auto sg = proc.getSong(); sg != nullptr && track < (int) sg->tracks.size())
                if (auto& ip = sg->tracks[(size_t) track]->instrumentPlugin)
                    proc.pluginHost.showEditor (*ip->instance, lang::trackLabel (sg->tracks[(size_t) track]->name) + " - " + ip->name);
            mixerChanged();
        });
    });
    if (vst)
    {
        m.addItem (trf ("Open %1", t.instrumentPlugin->name), [this, track]
        {
            if (auto sg = proc.getSong(); sg != nullptr && track < (int) sg->tracks.size())
                if (auto& ip = sg->tracks[(size_t) track]->instrumentPlugin)
                    proc.pluginHost.showEditor (*ip->instance, lang::trackLabel (sg->tracks[(size_t) track]->name) + " - " + ip->name);
        });
        m.addItem (TRANS ("Remove VST3 instrument"), [this, track] { proc.removeInstrumentPlugin (track); mixerChanged(); });
    }
    addCommon();
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void AlienCoversEditor::chooseTrackSample (int track)
{
    chooser = std::make_unique<juce::FileChooser> (TRANS ("Choose a sample (WAV, AIFF, FLAC, OGG or MP3)"),
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, track] (const juce::FileChooser& fc)
                          {
                              if (fc.getResult().existsAsFile()) loadTrackSample (track, fc.getResult());
                              else refreshSynthPanel();
                          });
}

void AlienCoversEditor::loadTrackSample (int track, const juce::File& file)
{
    juce::String err;
    if (! proc.loadTrackSample (track, file, err)) { showMessage (err); return; }
    selectTrack (track);
    showMessage ("Sampler: " + file.getFileName());
    mixerChanged();
}

void AlienCoversEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (e.eventComponent == &dragMidiButton && ! midiDragActive && e.getDistanceFromDragStart() > 6)
    {
        midiDragActive = true;
        dragMidiOut();
    }
}

void AlienCoversEditor::mouseUp (const juce::MouseEvent&) { midiDragActive = false; }

void AlienCoversEditor::timerCallback()
{
    if (! focusedOnce && isShowing())   // take the keyboard so shortcuts work right away
    {
        focusedOnce = true;
        grabKeyboardFocus();
    }
    if (++autosaveTicks >= 60)   // every ~2 s: persist mixer / synth settings if they changed
    {
        autosaveTicks = 0;
        if (proc.mixerDirty.load() && ! proc.exportState->running.load()) proc.saveProject();
    }

    const bool busy = proc.engineBusy.load();
    if (autosaveTicks == 0 || shownSongVersion < 0)   // the engine may have been installed meanwhile
    {
        juce::String desc;
        const bool ready = ! EngineRunner::findEngineCommand (desc).isEmpty();
        if (ready != engineReady || shownSongVersion < 0)
        {
            engineReady = ready;
            if (! dropArea.isEmpty()) { updateVisibility(); resized(); repaint(); }
        }
    }
    if (autosaveTicks % 15 == 0 && audioButton.isVisible())
    {
        const auto o = standalone::output();
        audioButton.setButtonText (o.ok ? TRANS ("AUDIO") : TRANS ("NO AUDIO"));
        audioButton.setColour (juce::TextButton::buttonColourId, o.ok ? findColour (juce::TextButton::buttonColourId) : col::warn.withAlpha (0.5f));
    }
    if (quantPanel != nullptr && quantPanel->isVisible()) quantPanel->check();
    proc.drainRecordedNotes();
    const int version = proc.songVersion.load();

    if (version != shownSongVersion || busy != lastBusy)
    {
        lastBusy = busy;
        if (version != shownSongVersion)
        {
            shownSongVersion = version;
            shownEditVersion = proc.editVersion.load();
            rebuildForSong();
        }
        if (proc.getSong() == nullptr) refreshRecents();
        updateVisibility();
        resized();
        repaint();
    }
    if (proc.editVersion.load() != shownEditVersion)
    {
        shownEditVersion = proc.editVersion.load();
        arrangement->refreshHeaders();
        if (rollVisible) roll->refresh();
    }
    if (proc.loopVersion.load() != shownLoopVersion)
    {
        shownLoopVersion = proc.loopVersion.load();
        loopButton->setToggleState (proc.loopEnabled.load(), juce::dontSendNotification);
        arrangement->setSelection (proc.loopStart.load(), proc.loopEnd.load());
    }

    progressValue = proc.engineProgress.load();
    statusLabel.setText (proc.engineStatus, juce::dontSendNotification);

    if (proc.engineError.isNotEmpty())
    {
        auto err = proc.engineError;
        proc.engineError = {};
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AlienCovers", err);
    }

    if (auto s = proc.getSong())
    {
        playButton->setIcon (proc.isPlaying() ? IconButton::pause : IconButton::play);
        recButton->setToggleState (proc.recording.load(), juce::dontSendNotification);
        const double pos = proc.getPosition(), beat = juce::jmax (0.0, s->beatAt (pos) + 1.0e-3);   // (a pickup before bar 1 shows as 1.1)
        const int bar = (int) std::floor (beat / 4.0);
        timeLabel.setText (juce::String (bar + 1) + "." + juce::String ((int) std::floor (beat - bar * 4.0) + 1) + "  "
                           + formatTime (pos) + "/" + formatTime (s->duration), juce::dontSendNotification);
        undoButton->setEnabled (proc.canUndo());
        arrangement->followPlayhead();
        arrangement->repaint();
        if (proc.recording.load() && selectedTrack < (int) s->tracks.size())
            hintLabel.setText (trf ("Recording: %1 notes", proc.recordedNotes.load()), juce::dontSendNotification);

        bool stemsOn = false, midiOn = false;
        for (auto& t : s->tracks)
            if (! t->mute.load()) { stemsOn = stemsOn || t->isStem(); midiOn = midiOn || ! t->isAudio; }
        hearStems.setToggleState (stemsOn, juce::dontSendNotification);
        hearMidi.setToggleState (midiOn, juce::dontSendNotification);

        const double shown = proc.params.getRawParameterValue ("speed")->load() * 1000 + proc.params.getRawParameterValue ("transpose")->load();
        if (std::abs (shown - shownPerformance) > 1.0e-6) { shownPerformance = shown; repaint (songBar); }
    }

    auto ex = proc.exportState;
    if (ex->running) exportStatus.setText (trf ("Rendering... %1%", juce::roundToInt (ex->progress * 100.0f)), juce::dontSendNotification);
    else
    {
        const juce::String note (TRANS ("This mix includes stems of the original recording."));
        const bool original = proc.mixHasOriginalAudio();
        if (original && exportStatus.getText().isEmpty()) exportStatus.setText (note, juce::dontSendNotification);
        else if (! original && exportStatus.getText() == note) exportStatus.setText ({}, juce::dontSendNotification);
    }
    for (auto* b : { &exportMixButton, &exportStemsButton }) b->setEnabled (! ex->running);
}

void AlienCoversEditor::rebuildForSong()
{
    auto s = proc.getSong();
    if (s.get() != shownSong) { selectedTrack = 0; exportStatus.setText ({}, juce::dontSendNotification); }
    shownSong = s.get();
    arrangement->setSong (s);
    mixer->setSong (s);
    roll->setSong (s);
    removeKeyboardFocusFromControls (*this);
    updatePerformanceText();
    if (s != nullptr) selectTrack (juce::jlimit (0, juce::jmax (0, (int) s->tracks.size() - 1), selectedTrack));
}

void AlienCoversEditor::selectTrack (int index)
{
    selectedTrack = index;
    proc.liveTrack = index;   // what a MIDI keyboard and the KEYS panel play
    refreshSynthPanel();
    roll->setTrack (index);
    arrangement->showTrack (index);
    arrangement->repaint();
}

void AlienCoversEditor::refreshSynthPanel()
{
    auto s = proc.getSong();
    if (s == nullptr || selectedTrack >= (int) s->tracks.size()) return;
    auto& t = *s->tracks[(size_t) selectedTrack];
    const bool vst = t.instrumentPlugin != nullptr;
    juce::String title = lang::trackLabel (t.name);
    if (vst) title << "   VST: " << t.instrumentPlugin->name;
    else if (t.instrument.load() == (int) Instrument::Sampler)
        title << "   " << trf ("sample: %1", t.sample != nullptr ? t.sample->file.getFileName() : juce::String (TRANS ("none loaded")));
    synthTitle.setText (title, juce::dontSendNotification);
    synthTitle.setColour (juce::Label::textColourId, col::track (selectedTrack));
    instrumentBox.setEnabled (! t.isAudio);
    if (t.isAudio) instrumentBox.setText (t.isStem() ? TRANS ("Original audio") : TRANS ("Audio"), juce::dontSendNotification);
    else if (vst) instrumentBox.setText ("VST: " + t.instrumentPlugin->name, juce::dontSendNotification);
    else instrumentBox.setSelectedId (t.instrument.load() + 1, juce::dontSendNotification);
    instExtraButton.setButtonText (t.isAudio ? TRANS ("OPEN EDITOR") : vst ? TRANS ("OPEN VST") : TRANS ("LOAD SAMPLE"));
    for (auto* k : { &toneKnob, &attackKnob, &releaseKnob })
        k->setEnabled (! vst && ! t.isAudio);
    toneKnob.slider.setValue (t.tone.load(), juce::dontSendNotification);
    attackKnob.slider.setValue (t.attack.load(), juce::dontSendNotification);
    releaseKnob.slider.setValue (t.release.load(), juce::dontSendNotification);
    octaveKnob.slider.setValue (t.octave.load(), juce::dontSendNotification);
    panKnob.slider.setValue (t.pan.load(), juce::dontSendNotification);
    reverbKnob.slider.setValue (t.reverb.load(), juce::dontSendNotification);
    volumeKnob.slider.setValue (t.gain.load(), juce::dontSendNotification);
    octaveKnob.setEnabled (! t.isDrums && ! vst && ! t.isAudio);
    for (auto* k : { &toneKnob, &attackKnob, &releaseKnob, &octaveKnob, &panKnob, &reverbKnob, &volumeKnob })
        k->slider.setColour (juce::Slider::rotarySliderFillColourId, col::track (selectedTrack));
    repaint();
}

void AlienCoversEditor::writeMacro (std::function<void (Track&)> fn)
{
    auto s = proc.getSong();
    if (s != nullptr && selectedTrack < (int) s->tracks.size())
        fn (*s->tracks[(size_t) selectedTrack]);
}

// =============================================================================================
bool AlienCoversEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return ! proc.engineBusy.load() && files.size() == 1
        && juce::File (files[0]).hasFileExtension ("mp3;wav;flac;ogg;aiff;aif");
}

void AlienCoversEditor::filesDropped (const juce::StringArray& files, int x, int y)
{
    dragHover = false;
    repaint();
    if (! isInterestedInFileDrag (files)) return;
    // On the synth panel: the file becomes the selected track's sample. Elsewhere: cover a new song.
    auto s = proc.getSong();
    if (s != nullptr && synthArea.contains (x, y) && panel == soundPanel && selectedTrack < (int) s->tracks.size() && ! s->tracks[(size_t) selectedTrack]->isAudio)
    {
        loadTrackSample (selectedTrack, juce::File (files[0]));
        return;
    }
    const juce::File f (files[0]);
    if (s == nullptr) { startAnalysis (f); return; }
    juce::PopupMenu m;
    m.addSectionHeader (f.getFileName());
    m.addItem (TRANS ("Add it to this project as a track"), [this, f] { importAudioTrack (f); });
    m.addItem (TRANS ("Split it as a new song"), [this, f] { startAnalysis (f); });
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void AlienCoversEditor::startAnalysis (const juce::File& f)
{
    if (! engineReady) { installEngine(); return; }
    proc.stop();
    EngineRunner::Options o;
    o.model = qualityBox.getSelectedId() == 2 ? "htdemucs" : "htdemucs_6s";
    o.quantize = quantizeSlider.getValue() / 100.0;
    proc.analyse (f, o);
    timerCallback();
}

void AlienCoversEditor::chooseSongFile()
{
    chooser = std::make_unique<juce::FileChooser> (TRANS ("Choose a song to cover"), juce::File(), "*.mp3;*.wav;*.flac;*.ogg;*.aiff;*.aif");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto f = fc.getResult();
                              if (f.existsAsFile()) startAnalysis (f);
                          });
}

void AlienCoversEditor::openExistingProject()
{
    chooser = std::make_unique<juce::FileChooser> (TRANS ("Open an AlienCovers project (song.json)"),
                                                   EngineRunner::songsFolder(), "song.json;song.mid");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto f = fc.getResult();
                              if (! f.existsAsFile()) return;
                              juce::String err;
                              if (! proc.loadSongFolder (f.getParentDirectory(), err))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AlienCovers", err);
                          });
}

juce::File AlienCoversEditor::exportsFolder() const
{
    auto f = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("AlienCovers").getChildFile ("Exports");
    f.createDirectory();
    return f;
}

void AlienCoversEditor::runExport (const juce::File& dest, AlienCoversProcessor::ExportWhat what)
{
    const bool original = what == AlienCoversProcessor::ExportWhat::originalStems || proc.mixHasOriginalAudio();
    proc.exportAudio (dest, what, [safe = juce::Component::SafePointer<AlienCoversEditor> (this), dest, original] (bool ok, juce::String msg)
    {
        if (safe == nullptr) return;
        safe->exportStatus.setText (ok ? trf ("Saved %1", dest.getFileName()) + (original ? ". " + TRANS ("Includes original audio.") : juce::String()) : msg, juce::dontSendNotification);
        safe->exportStatus.setTooltip (dest.getFullPathName());
    });
}

void AlienCoversEditor::showExportStemsMenu()
{
    auto s = proc.getSong();
    if (s == nullptr || proc.exportState->running.load()) return;
    bool has = false;
    for (auto& t : s->tracks) has = has || t->isStem();
    juce::PopupMenu m;
    m.addItem (TRANS ("My tracks, one WAV each"), [this] { exportSong (true); });
    m.addItem (TRANS ("Original separated stems"), has, false, [this]
    {
        auto sg = proc.getSong();
        if (sg == nullptr) return;
        const auto name = juce::File::createLegalFileName (sg->title) + " (original stems)";
        chooser = std::make_unique<juce::FileChooser> (TRANS ("Choose where to save the stems folder"), exportsFolder());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this, name] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult() != juce::File())
                                      runExport (fc.getResult().getChildFile (name), AlienCoversProcessor::ExportWhat::originalStems);
                              });
    });
    m.addSeparator();
    m.addItem (TRANS ("Open project folder"), [this] { if (auto sg = proc.getSong()) sg->folder.revealToUser(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (exportStemsButton));
}

void AlienCoversEditor::exportSong (bool stems)
{
    auto s = proc.getSong();
    if (s == nullptr || proc.exportState->running.load()) return;
    const auto title = juce::File::createLegalFileName (s->title);
    if (stems)
    {
        chooser = std::make_unique<juce::FileChooser> (TRANS ("Choose where to save the tracks folder"), exportsFolder());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this, title] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult() != juce::File())
                                      runExport (fc.getResult().getChildFile (title + " (AlienCovers tracks)"), AlienCoversProcessor::ExportWhat::coverStems);
                              });
        return;
    }
    chooser = std::make_unique<juce::FileChooser> (TRANS ("Export the song as WAV"), exportsFolder().getChildFile (title + " (AlienCovers).wav"), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc)
                          {
                              if (fc.getResult() != juce::File())
                                  runExport (fc.getResult().withFileExtension ("wav"), AlienCoversProcessor::ExportWhat::fullMix);
                          });
}

void AlienCoversEditor::exportMidiFile()
{
    auto s = proc.getSong();
    if (s == nullptr) return;
    chooser = std::make_unique<juce::FileChooser> (TRANS ("Export MIDI"),
        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("AlienCovers")
            .getChildFile (juce::File::createLegalFileName (s->title) + ".mid"), "*.mid");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto f = fc.getResult();
                              if (f == juce::File()) return;
                              juce::String err;
                              const bool ok = proc.writeMidi (f.withFileExtension ("mid"), err, true);
                              exportStatus.setText (ok ? trf ("Saved %1", f.getFileName()) : err, juce::dontSendNotification);
                          });
}

void AlienCoversEditor::dragMidiOut()
{
    auto s = proc.getSong();
    if (s == nullptr) return;
    auto f = juce::File::getSpecialLocation (juce::File::tempDirectory)
                 .getChildFile (juce::File::createLegalFileName (s->title) + " (AlienCovers).mid");
    juce::String err;
    if (proc.writeMidi (f, err, true))
    {
        exportStatus.setText (TRANS ("Drop the MIDI onto a DAW track"), juce::dontSendNotification);
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, &dragMidiButton,
                                                                   [this] { midiDragActive = false; });
    }
    else exportStatus.setText (err, juce::dontSendNotification);
}
} // namespace ac

