#include "PianoRoll.h"
#include "PluginEditor.h"
#include "TempoTools.h"
#include "StandaloneApp.h"

namespace ac
{
static bool isBlack (int pitch) { const int pc = pitch % 12; return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10; }
static juce::String pitchName (int p)
{
    static const char* names[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    return juce::String (names[((p % 12) + 12) % 12]) + juce::String (p / 12 - 1);
}

PianoRollView::PianoRollView (AlienCoversEditor& e, AlienCoversProcessor& p) : editor (e), proc (p)
{
    setWantsKeyboardFocus (true);

    trackBox.onChange = [this] { const int id = trackBox.getSelectedId(); if (id > 0) editor.selectTrack (id - 1); };
    gridBox.addItemList ({ TRANS ("Grid: off"), TRANS ("Grid: 1/4"), TRANS ("Grid: 1/8"), TRANS ("Grid: 1/16"), TRANS ("Grid: 1/32") }, 1);
    gridBox.setSelectedId (4, juce::dontSendNotification);
    zoomIn.onClick  = [this] { pxPerSec *= 1.4; updateScrollBar(); repaint(); };
    zoomOut.onClick = [this] { pxPerSec = juce::jmax (4.0, pxPerSec / 1.4); updateScrollBar(); repaint(); };
    followButton.setClickingTogglesState (true);
    followButton.setToggleState (true, juce::dontSendNotification);
    quantizeButton.onClick = [this] { quantizeSelected(); };
    quantizeButton.setTooltip (TRANS ("Snap the selected notes (or all) to the grid (Q)"));
    hint.setFont (juce::FontOptions (12.0f));
    hint.setColour (juce::Label::textColourId, col::dim);
    hint.setMinimumHorizontalScale (0.6f);
    status.setFont (juce::FontOptions (12.0f));
    status.setColour (juce::Label::textColourId, col::accent);
    status.setMinimumHorizontalScale (0.6f);

    // tuner (audio tracks)
    modeBox.addItemList ({ TRANS ("Tune to the melody"), TRANS ("Tune to the key"), TRANS ("Tune to nearest note") }, 1);
    modeBox.onChange = [this] { if (auto* t = track()) { t->tune.mode = modeBox.getSelectedId() - 1; tuneChanged(); } };
    guideBox.onChange = [this] { if (auto* t = track()) { if (const int i = guideBox.getSelectedId() - 1; i >= 0 && i < (int) song->tracks.size()) { t->tune.guideTrack = song->tracks[(size_t) i]->name; tuneChanged(); } } };
    auto setupSlider = [this] (juce::Slider& s, double lo, double hi, const juce::String& tip, std::function<void (double)> write)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setRange (lo, hi, 0.001);
        s.setPopupDisplayEnabled (true, true, this);
        s.setTooltip (tip);
        s.setColour (juce::Slider::trackColourId, col::accent2);
        s.onValueChange = [this, &s, write] { write (s.getValue()); tuneChanged(); };
    };
    setupSlider (amount, 0, 1, TRANS ("AMOUNT: how far each note moves onto its target (100% = exactly on pitch)"),
                 [this] (double v) { if (auto* t = track()) t->tune.amount = (float) v; });
    setupSlider (speed, 0, 0.2, TRANS ("SPEED: seconds to glide into the corrected pitch (0 = hard / robotic, 0.05-0.1 = natural)"),
                 [this] (double v) { if (auto* t = track()) t->tune.speed = (float) v; });
    setupSlider (flatten, 0, 1, TRANS ("FLATTEN: how much wobble and vibrato inside each note is evened out"),
                 [this] (double v) { if (auto* t = track()) t->tune.flatten = (float) v; });
    amount.textFromValueFunction  = [] (double v) { return trf ("Amount %1%", juce::roundToInt (v * 100)); };
    speed.textFromValueFunction   = [] (double v) { return trf ("Speed %1 ms", juce::roundToInt (v * 1000)); };
    flatten.textFromValueFunction = [] (double v) { return trf ("Flatten %1%", juce::roundToInt (v * 100)); };
    formants.onClick = [this] { if (auto* t = track()) { t->tune.formants = formants.getToggleState(); tuneChanged(); } };
    applyButton.setColour (juce::TextButton::buttonColourId, col::accent.withAlpha (0.25f));
    applyButton.onClick = [this] { applyTuning(); };
    abButton.setClickingTogglesState (true);
    abButton.setTooltip (TRANS ("Hear the tuned take (on) or the original (off)"));
    abButton.onClick = [this] { if (auto* t = track()) { t->useTuned = abButton.getToggleState(); proc.mixerDirty = true; repaint(); } };
    voiceButton.onClick = [this] { showVoiceDialog(); };
    voiceButton.setTooltip (TRANS ("Turn this take into another voice (one you have the rights to)"));
    importButton.onClick = [this] { importTake(); };
    recordButton.setClickingTogglesState (true);
    recordButton.setColour (juce::TextButton::buttonOnColourId, col::warn);
    recordButton.onClick = [this] { toggleRecord(); };
    monitorButton.setClickingTogglesState (true);
    monitorButton.setTooltip (TRANS ("Hear the input while recording (use headphones)"));
    monitorButton.onClick = [this] { proc.monitorInput = monitorButton.getToggleState(); };

    for (juce::Component* c : { (juce::Component*) &trackBox, (juce::Component*) &gridBox, (juce::Component*) &zoomIn,
                                (juce::Component*) &zoomOut, (juce::Component*) &followButton, (juce::Component*) &quantizeButton,
                                (juce::Component*) &hint, (juce::Component*) &status, (juce::Component*) &modeBox,
                                (juce::Component*) &guideBox, (juce::Component*) &amount, (juce::Component*) &speed,
                                (juce::Component*) &flatten, (juce::Component*) &formants, (juce::Component*) &applyButton,
                                (juce::Component*) &abButton, (juce::Component*) &voiceButton, (juce::Component*) &importButton,
                                (juce::Component*) &recordButton, (juce::Component*) &monitorButton })
    {
        addAndMakeVisible (c);
        c->setWantsKeyboardFocus (false);
        c->setMouseClickGrabsKeyboardFocus (false);
    }
    hbar.addListener (this);
    hbar.setAutoHide (false);
    addAndMakeVisible (hbar);
}

PianoRollView::~PianoRollView() { *alive = false; }

void PianoRollView::visibilityChanged()
{
    if (isVisible()) { refresh(); startTimerHz (25); }
    else stopTimer();
}

void PianoRollView::setSong (std::shared_ptr<Song> s)
{
    song = std::move (s);
    pitch.reset();
    analysedClip = nullptr;
    trackIndex = -1;
    t0 = 0;
    refresh();
}

void PianoRollView::setTrack (int index)
{
    if (index == trackIndex) return;
    trackIndex = index;
    pitch.reset();
    analysedClip = nullptr;
    curve.clear();
    refresh();
    // frame the notes of the new track
    if (! notes.empty())
    {
        int hi = 0, lo = 127;
        for (auto& n : notes) { hi = juce::jmax (hi, n.note); lo = juce::jmin (lo, n.note); }
        topPitch = (float) juce::jmin (127, hi + 4);
        if (grid.getHeight() > 0) rowH = juce::jlimit (6.0f, 18.0f, (float) grid.getHeight() / (float) juce::jmax (24, hi - lo + 8));
    }
}

Track* PianoRollView::track() const
{
    return song != nullptr && trackIndex >= 0 && trackIndex < (int) song->tracks.size() ? song->tracks[(size_t) trackIndex].get() : nullptr;
}

bool PianoRollView::isAudioTrack() const
{
    auto* t = track();
    return t != nullptr && t->isAudio;
}

void PianoRollView::refresh()
{
    // the track list for the selector
    trackBox.clear (juce::dontSendNotification);
    guideBox.clear (juce::dontSendNotification);
    if (song != nullptr)
        for (int i = 0; i < (int) song->tracks.size(); ++i)
        {
            auto& t = *song->tracks[(size_t) i];
            trackBox.addItem ((t.isAudio ? "[audio] " : "") + lang::trackLabel (t.name), i + 1);
            if (! t.isAudio && ! t.isDrums) guideBox.addItem (lang::trackLabel (t.name), i + 1);
        }
    if (song != nullptr && trackIndex < 0) trackIndex = editor.getSelectedTrack();
    trackBox.setSelectedId (trackIndex + 1, juce::dontSendNotification);
    reloadNotes();
    syncTunerControls();
    resized();
    repaint();
}

void PianoRollView::reloadNotes()
{
    // keep the selection across a reload (notes get re-sorted on commit)
    std::vector<NoteEvent> sel;
    for (size_t i = 0; i < notes.size() && i < selected.size(); ++i) if (selected[i]) sel.push_back (notes[i]);
    notes.clear();
    if (auto* t = track(); t != nullptr && ! t->isAudio) notes = t->notes;
    selected.assign (notes.size(), false);
    for (size_t i = 0; i < notes.size(); ++i)
        for (auto& s : sel)
            if (std::abs (s.start - notes[i].start) < 1.0e-6 && s.note == notes[i].note) selected[i] = true;
}

void PianoRollView::syncTunerControls()
{
    const bool audio = isAudioTrack();
    for (juce::Component* c : { (juce::Component*) &modeBox, (juce::Component*) &guideBox, (juce::Component*) &amount,
                                (juce::Component*) &speed, (juce::Component*) &flatten, (juce::Component*) &formants,
                                (juce::Component*) &applyButton, (juce::Component*) &abButton, (juce::Component*) &voiceButton,
                                (juce::Component*) &importButton, (juce::Component*) &recordButton, (juce::Component*) &monitorButton })
        c->setVisible (audio);
    if (auto* st = track(); st != nullptr && st->isStem())   // a stem is the original recording: no takes on top of it
        for (auto* b : { &importButton, &recordButton, &monitorButton }) b->setVisible (false);
    quantizeButton.setVisible (! audio);
    gridBox.setVisible (true);
    auto* t = track();
    if (t == nullptr || ! audio)
    {
        hint.setText (t == nullptr ? juce::String (TRANS ("Pick a track")) : ui::keys (TRANS ("Double-click: add / delete a note.  Drag: move (edge: length).  Alt-drag: velocity.  "
                                                    "Del, Up/Down (Shift: octave), Ctrl+D duplicate, Q quantize.  Click a chord to change it.")),
                      juce::dontSendNotification);
        return;
    }
    modeBox.setSelectedId (t->tune.mode + 1, juce::dontSendNotification);
    const int g = song->trackIndex (t->tune.guideTrack);
    if (g >= 0) guideBox.setSelectedId (g + 1, juce::dontSendNotification);
    else guideBox.setText (t->tune.guideTrack.isNotEmpty() ? lang::trackLabel (t->tune.guideTrack) : juce::String (TRANS ("(no melody track)")), juce::dontSendNotification);
    amount.setValue (t->tune.amount, juce::dontSendNotification);
    speed.setValue (t->tune.speed, juce::dontSendNotification);
    flatten.setValue (t->tune.flatten, juce::dontSendNotification);
    formants.setToggleState (t->tune.formants, juce::dontSendNotification);
    abButton.setToggleState (t->useTuned.load(), juce::dontSendNotification);
    abButton.setEnabled (t->tunedClip != nullptr);
    guideBox.setEnabled (t->tune.mode == TuneSettings::followMelody);
    hint.setText (t->clip == nullptr ? TRANS ("No take yet: IMPORT TAKE (a WAV/MP3 of the vocal) or RECORD TAKE from your microphone.")
                                     : TRANS ("Drag a note up/down to choose its pitch by hand (right-click: automatic).  Grey line: as sung, green: tuned."),
                  juce::dontSendNotification);
}

// =============================================================================================
// Beat grid
// =============================================================================================
double PianoRollView::beatPos (double t) const
{
    if (song == nullptr) return 0;
    return song->beatAt (t);
}

double PianoRollView::timeAtBeat (double b) const
{
    if (song == nullptr) return 0;
    return song->timeAtBeat (b);
}

static int divisionsPerBeat (int gridId) { static const int d[] = { 0, 1, 2, 4, 8 }; return d[juce::jlimit (0, 4, gridId - 1)]; }

double PianoRollView::snap (double t) const
{
    const int div = divisionsPerBeat (gridBox.getSelectedId());
    if (div == 0) return t;
    return timeAtBeat (std::round (beatPos (t) * div) / div);
}

double PianoRollView::gridStep (double t) const
{
    const int div = juce::jmax (1, divisionsPerBeat (gridBox.getSelectedId()));
    const double b = beatPos (t);
    return timeAtBeat (b + 1.0 / div) - timeAtBeat (b);
}

void PianoRollView::updateScrollBar()
{
    if (song == nullptr || grid.getWidth() <= 0) return;
    const double visible = grid.getWidth() / pxPerSec;
    hbar.setRangeLimits (0.0, juce::jmax (song->duration + 4.0, visible));
    hbar.setCurrentRange (t0, visible, juce::dontSendNotification);
}

void PianoRollView::scrollBarMoved (juce::ScrollBar*, double start) { t0 = start; repaint(); }

// =============================================================================================
// Layout / paint
// =============================================================================================
void PianoRollView::resized()
{
    auto b = getLocalBounds().reduced (6, 4);
    const bool audio = isAudioTrack();
    bar1 = b.removeFromTop (30);
    {
        auto r = bar1;
        trackBox.setBounds (r.removeFromLeft (220).reduced (0, 2));
        r.removeFromLeft (6);
        gridBox.setBounds (r.removeFromLeft (110).reduced (0, 2));
        r.removeFromLeft (6);
        zoomOut.setBounds (r.removeFromLeft (30).reduced (0, 2));
        zoomIn.setBounds (r.removeFromLeft (30).reduced (0, 2));
        r.removeFromLeft (6);
        followButton.setBounds (r.removeFromLeft (72).reduced (0, 2));
        r.removeFromLeft (6);
        if (! audio) { quantizeButton.setBounds (r.removeFromLeft (90).reduced (0, 2)); r.removeFromLeft (8); }
        else
        {
            importButton.setBounds (r.removeFromLeft (104).reduced (0, 2));
            r.removeFromLeft (4);
            recordButton.setBounds (r.removeFromLeft (104).reduced (0, 2));
            r.removeFromLeft (4);
            monitorButton.setBounds (r.removeFromLeft (76).reduced (0, 2));
            r.removeFromLeft (8);
        }
        hint.setBounds (r);
    }
    if (audio)
    {
        bar2 = b.removeFromTop (30);
        auto r = bar2;
        const int less = juce::jlimit (0, 24, (1150 - r.getWidth()) / 5);   // small windows: room for AI VOICE and the status
        modeBox.setBounds (r.removeFromLeft (170 - less).reduced (0, 2));
        r.removeFromLeft (4);
        guideBox.setBounds (r.removeFromLeft (150 - less).reduced (0, 2));
        r.removeFromLeft (8);
        for (auto* s : { &amount, &speed, &flatten }) { s->setBounds (r.removeFromLeft (110 - less).reduced (0, 6)); r.removeFromLeft (4); }
        formants.setBounds (r.removeFromLeft (130));
        applyButton.setBounds (r.removeFromLeft (110).reduced (0, 2));
        r.removeFromLeft (4);
        abButton.setBounds (r.removeFromLeft (70).reduced (0, 2));
        r.removeFromLeft (8);
        voiceButton.setBounds (r.removeFromLeft (100).reduced (0, 2));
        r.removeFromLeft (8);
        status.setBounds (r);
    }
    else { bar2 = {}; status.setBounds (bar1.withTrimmedLeft (bar1.getWidth() - 220)); }
    b.removeFromTop (4);
    hbar.setBounds (b.removeFromBottom (12).withTrimmedLeft (54));
    ruler = b.removeFromTop (18).withTrimmedLeft (54);
    chordLane = b.removeFromTop (24).withTrimmedLeft (54);
    keys = b.removeFromLeft (54);
    grid = b;
    updateScrollBar();
}

void PianoRollView::paint (juce::Graphics& g)
{
    g.setColour (col::panel);
    ui::fillLeaf (g, getLocalBounds().toFloat(), 10.0f);
    if (song == nullptr || track() == nullptr) return;
    const bool audio = isAudioTrack();
    const double t1 = timeAt ((float) grid.getRight());

    // --- rows ---------------------------------------------------------------------------------------
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (grid);
        const int pTop = (int) std::ceil (topPitch), pBot = pitchAt ((float) grid.getBottom());
        for (int p = pBot; p <= pTop; ++p)
        {
            const float y = yOf ((float) p);
            g.setColour (isBlack (p) ? col::bg.withAlpha (0.85f) : col::panel2.withAlpha (0.55f));
            g.fillRect (juce::Rectangle<float> ((float) grid.getX(), y, (float) grid.getWidth(), rowH));
            if (p % 12 == 0) { g.setColour (col::line); g.drawHorizontalLine ((int) (y + rowH), (float) grid.getX(), (float) grid.getRight()); }
        }
        // beats / bars
        const int b0 = (int) std::floor (beatPos (t0)), b1 = (int) std::ceil (beatPos (t1));
        const int div = divisionsPerBeat (gridBox.getSelectedId());
        for (int bt = b0; bt <= b1; ++bt)
        {
            const float x = xOf (timeAtBeat (bt));
            g.setColour (bt % 4 == 0 ? col::line.brighter (0.4f) : col::line);
            g.drawVerticalLine ((int) x, (float) grid.getY(), (float) grid.getBottom());
            if (div > 1 && pxPerSec * (timeAtBeat (bt + 1) - timeAtBeat (bt)) / div > 10)
                for (int k = 1; k < div; ++k)
                {
                    g.setColour (col::line.withAlpha (0.35f));
                    g.drawVerticalLine ((int) xOf (timeAtBeat (bt + (double) k / div)), (float) grid.getY(), (float) grid.getBottom());
                }
        }

        const auto tc = col::track (trackIndex);
        if (! audio)
        {
            for (size_t i = 0; i < notes.size(); ++i)
            {
                const auto& n = notes[i];
                if (n.end < t0 || n.start > t1) continue;
                auto r = noteRect (n);
                g.setColour (tc.withAlpha (0.35f + 0.6f * n.velocity));
                g.fillRoundedRectangle (r, 2.5f);
                g.setColour (selected[i] ? col::text : tc.darker (0.4f));
                g.drawRoundedRectangle (r, 2.5f, selected[i] ? 1.6f : 0.8f);
                if (r.getWidth() > 34 && rowH >= 10)
                {
                    g.setColour (col::bg.withAlpha (0.8f));
                    g.setFont (juce::FontOptions (juce::jmin (11.0f, rowH - 1.0f)));
                    g.drawText (pitchName (n.note), r.reduced (3, 0), juce::Justification::centredLeft);
                }
            }
        }
        else
        {
            // melody guide (ghosted), then the sung line, the tuned line and the sung notes
            g.setColour (col::accent2.withAlpha (0.18f));
            for (auto& n : guideNotes)
                if (n.end >= t0 && n.start <= t1) g.fillRoundedRectangle (noteRect (n), 2.0f);
            if (pitch != nullptr)
            {
                juce::Path sung, tuned;
                bool sOpen = false, tOpen = false;
                for (size_t f = 0; f < pitch->midi.size(); ++f)
                {
                    const double t = pitch->timeOf (f);
                    if (t < t0 - 0.1 || t > t1 + 0.1) { sOpen = tOpen = false; continue; }
                    const float m = pitch->midi[f];
                    if (m <= 0) { sOpen = tOpen = false; continue; }
                    const float x = xOf (t), ys = yOf (m) + rowH * 0.5f;
                    if (! sOpen) sung.startNewSubPath (x, ys); else sung.lineTo (x, ys);
                    sOpen = true;
                    if (f < curve.size())
                    {
                        const float yt = yOf (m + curve[f]) + rowH * 0.5f;
                        if (! tOpen) tuned.startNewSubPath (x, yt); else tuned.lineTo (x, yt);
                        tOpen = true;
                    }
                }
                for (size_t k = 0; k < pitch->notes.size(); ++k)
                {
                    const auto& s = pitch->notes[k];
                    if (s.end < t0 || s.start > t1) continue;
                    const float target = curve.empty() ? s.pitch : tuner::correctedPitch (*pitch, curve, s);
                    const bool manual = track()->tune.overrides.count ((int) k) > 0;
                    auto r = juce::Rectangle<float> (xOf (s.start), yOf (target) + 1.0f, juce::jmax (3.0f, xOf (s.end) - xOf (s.start)), rowH - 2.0f);
                    g.setColour ((manual ? juce::Colour (0xffffd60b) : tc).withAlpha (k == (size_t) blobDragged ? 0.75f : 0.4f));
                    g.fillRoundedRectangle (r, 3.0f);
                    if (r.getWidth() > 30 && rowH >= 10)
                    {
                        g.setColour (col::text.withAlpha (0.85f));
                        g.setFont (juce::FontOptions (juce::jmin (11.0f, rowH - 1.0f)));
                        const float cents = (target - std::round (target)) * 100.0f;
                        g.drawText (pitchName ((int) std::round (target)) + (std::abs (cents) >= 10 ? juce::String (cents > 0 ? " +" : " ") + juce::String (juce::roundToInt (cents)) : juce::String()),
                                    r.reduced (3, 0), juce::Justification::centredLeft);
                    }
                }
                g.setColour (col::dim.withAlpha (0.8f));
                g.strokePath (sung, juce::PathStrokeType (1.3f));
                g.setColour (col::accent);
                g.strokePath (tuned, juce::PathStrokeType (1.8f));
            }
            else if (track()->clip != nullptr)
            {
                g.setColour (col::dim);
                g.drawText (analysing ? TRANS ("Analysing the pitch of the take...") : "", grid, juce::Justification::centred);
            }
        }

        if (drag == Drag::box)
        {
            g.setColour (col::accent.withAlpha (0.12f));
            g.fillRect (boxRect);
            g.setColour (col::accent.withAlpha (0.7f));
            g.drawRect (boxRect, 1.0f);
        }
        const float px = xOf (proc.getPosition());
        g.setColour (proc.takeRecording.load() ? col::warn : col::accent);
        g.drawLine (px, (float) grid.getY(), px, (float) grid.getBottom(), 1.5f);
    }

    // --- keyboard ----------------------------------------------------------------------------------
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (keys);
        for (int p = pitchAt ((float) keys.getBottom()); p <= (int) std::ceil (topPitch); ++p)
        {
            const float y = yOf ((float) p);
            auto r = juce::Rectangle<float> ((float) keys.getX(), y, (float) keys.getWidth() - 2.0f, rowH);
            g.setColour (isBlack (p) ? juce::Colour (0xff1b232d) : juce::Colour (0xffd9e2e8));
            g.fillRect (r.reduced (0, 0.5f));
            if (p % 12 == 0 && rowH >= 8)
            {
                g.setColour (col::bg);
                g.setFont (juce::FontOptions (juce::jmin (11.0f, rowH)));
                g.drawText (pitchName (p), r.reduced (3, 0), juce::Justification::centredRight);
            }
        }
    }

    // --- ruler + chords ---------------------------------------------------------------------------
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (ruler.getUnion (chordLane));
        g.setColour (col::panel2);
        g.fillRect (ruler);
        g.setFont (juce::FontOptions (10.0f));
        const int b0 = (int) std::floor (beatPos (t0) / 4.0), b1 = (int) std::ceil (beatPos (t1) / 4.0);
        const int every = pxPerSec * (timeAtBeat (4) - timeAtBeat (0)) < 28 ? 4 : 1;
        for (int bar = juce::jmax (0, b0); bar <= b1; ++bar)
        {
            if (bar % every != 0) continue;
            const float x = xOf (timeAtBeat (bar * 4.0));
            g.setColour (col::dim);
            g.drawText (juce::String (bar + 1), (int) x + 2, ruler.getY() + 2, 40, 14, juce::Justification::left);
        }
        g.setColour (col::bg.withAlpha (0.6f));
        g.fillRect (chordLane);
        for (size_t i = 0; i < song->chords.size(); ++i)
        {
            const auto& c = song->chords[i];
            const double end = i + 1 < song->chords.size() ? song->chords[i + 1].time : song->duration;
            if (end < t0 || c.time > t1) continue;
            auto r = juce::Rectangle<float> (xOf (c.time), (float) chordLane.getY() + 2.0f, (float) ((end - c.time) * pxPerSec) - 2.0f, (float) chordLane.getHeight() - 4.0f);
            g.setColour (col::accent2.withAlpha (c.name == "-" ? 0.08f : 0.25f));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (col::text);
            g.setFont (ui::font (12.0f));
            if (r.getWidth() > 14) g.drawText (c.name, r.reduced (4, 0), juce::Justification::centredLeft);
        }
        const float px = xOf (proc.getPosition());
        g.setColour (col::accent);
        g.drawLine (px, (float) ruler.getY(), px, (float) ruler.getBottom(), 2.0f);
    }
}

// =============================================================================================
// MIDI editing
// =============================================================================================
juce::Rectangle<float> PianoRollView::noteRect (const NoteEvent& n) const
{
    const float x1 = xOf (n.start), x2 = juce::jmax (x1 + 3.0f, xOf (n.end));
    return { x1, yOf ((float) n.note) + 1.0f, x2 - x1, rowH - 2.0f };
}

int PianoRollView::noteAt (juce::Point<float> p, bool& onRightEdge) const
{
    for (int i = (int) notes.size(); --i >= 0;)
    {
        const auto r = noteRect (notes[(size_t) i]);
        if (r.expanded (0, 1).contains (p))
        {
            onRightEdge = p.x > r.getRight() - juce::jmin (6.0f, r.getWidth() * 0.3f);
            return i;
        }
    }
    return -1;
}

void PianoRollView::audition (int p, float vel)
{
    if (trackIndex < 0 || isAudioTrack()) return;
    proc.previewNote (trackIndex, p, vel);
    juce::Timer::callAfterDelay (260, [w = std::weak_ptr<bool> (alive), this, ti = trackIndex, p]
    {
        if (! w.expired()) proc.previewNote (ti, p, 0.0f);
    });
}

void PianoRollView::commit()
{
    if (trackIndex < 0 || isAudioTrack()) return;
    std::vector<NoteEvent> sorted = notes;
    std::sort (sorted.begin(), sorted.end(), [] (const NoteEvent& a, const NoteEvent& b) { return a.start < b.start; });
    proc.setTrackNotes (trackIndex, sorted);
    reloadNotes();
    repaint();
}

void PianoRollView::deleteSelected()
{
    std::vector<NoteEvent> keep;
    for (size_t i = 0; i < notes.size(); ++i) if (! selected[i]) keep.push_back (notes[i]);
    if (keep.size() == notes.size()) return;
    notes = keep;
    selected.assign (notes.size(), false);
    commit();
}

void PianoRollView::transposeSelected (int semis)
{
    bool any = false;
    for (size_t i = 0; i < notes.size(); ++i)
        if (selected[i]) { notes[i].note = juce::jlimit (0, 127, notes[i].note + semis); any = true; audition (notes[i].note); }
    if (any) commit();
}

void PianoRollView::quantizeSelected()
{
    bool any = false;
    for (bool b : selected) any |= b;
    for (size_t i = 0; i < notes.size(); ++i)
        if (selected[i] || ! any)
        {
            const double len = notes[i].end - notes[i].start;
            notes[i].start = juce::jmax (0.0, snap (notes[i].start));
            notes[i].nudge = 0;
            notes[i].end = notes[i].start + len;
        }
    commit();
}

void PianoRollView::duplicateSelected()
{
    double a = 1.0e12, b = -1;
    for (size_t i = 0; i < notes.size(); ++i) if (selected[i]) { a = juce::jmin (a, notes[i].start); b = juce::jmax (b, notes[i].end); }
    if (b < 0) return;
    // shift by the selection's length rounded up to whole beats
    const double beats = std::ceil (beatPos (b) - beatPos (a) - 1.0e-6);
    const double shift = timeAtBeat (beatPos (a) + juce::jmax (1.0, beats)) - a;
    std::vector<NoteEvent> add;
    for (size_t i = 0; i < notes.size(); ++i)
        if (selected[i]) { auto n = notes[i]; n.start += shift; n.end += shift; add.push_back (n); }
    selected.assign (notes.size(), false);
    for (auto& n : add) { notes.push_back (n); selected.push_back (true); }
    commit();
}

void PianoRollView::showChordMenu (int chordIndex, double time)
{
    juce::PopupMenu m;
    m.addSectionHeader (chordIndex >= 0 ? trf ("Chord: %1", song->chords[(size_t) chordIndex].name) : TRANS ("Add a chord change here"));
    static const char* roots[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    static const char* qualityLabel[7] = { "major", "minor", "7", "m7", "maj7", "dim", "sus4" };
    auto setChord = [this, chordIndex, time] (const juce::String& name)
    {
        auto chords = song->chords;
        if (chordIndex >= 0) chords[(size_t) chordIndex].name = name;
        else chords.push_back ({ time, name });
        proc.setChords (chords);
        repaint();
    };
    for (int r = 0; r < 12; ++r)
    {
        juce::PopupMenu sub;
        for (int q = 0; q < chordQualities().size(); ++q)
        {
            const auto name = juce::String (roots[r]) + chordQualities()[q];
            sub.addItem (name + "   (" + TRANS (qualityLabel[q]) + ")", [setChord, name] { setChord (name); });
        }
        m.addSubMenu (roots[r], sub);
    }
    m.addSeparator();
    m.addItem (TRANS ("No chord (-)"), [setChord] { setChord ("-"); });
    if (chordIndex >= 0)
        m.addItem (TRANS ("Remove this chord change"), [this, chordIndex]
        {
            auto chords = song->chords;
            chords.erase (chords.begin() + chordIndex);
            proc.setChords (chords);
            repaint();
        });
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

// =============================================================================================
// Mouse / keys
// =============================================================================================
void PianoRollView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    downPos = e.position;
    changed = false;
    drag = Drag::none;
    if (song == nullptr || track() == nullptr) return;

    if (ruler.contains (e.getPosition())) { proc.seek (juce::jmax (0.0, timeAt (e.position.x))); drag = Drag::seek; return; }
    if (chordLane.contains (e.getPosition()))
    {
        const double t = timeAt (e.position.x);
        int idx = -1;
        for (int i = 0; i < (int) song->chords.size(); ++i) if (song->chords[(size_t) i].time <= t) idx = i;
        showChordMenu (idx, snap (t));
        return;
    }
    if (keys.contains (e.getPosition())) { audition (pitchAt (e.position.y)); return; }
    if (! grid.contains (e.getPosition())) return;

    if (isAudioTrack())
    {
        const int k = blobAt (e.position);
        if (k < 0) return;
        if (e.mods.isPopupMenu())
        {
            track()->tune.overrides.erase (k);
            tuneChanged();
            return;
        }
        blobDragged = k;
        drag = Drag::blob;
        return;
    }

    bool edge = false;
    const int hit = noteAt (e.position, edge);
    before = notes;
    if (hit >= 0)
    {
        if (e.mods.isShiftDown()) { selected[(size_t) hit] = ! selected[(size_t) hit]; repaint(); return; }
        if (! selected[(size_t) hit]) { selected.assign (notes.size(), false); selected[(size_t) hit] = true; }
        anchor = hit;
        drag = e.mods.isAltDown() ? Drag::velocity : (edge ? Drag::resize : Drag::move);
        lastAuditioned = notes[(size_t) hit].note;
        audition (lastAuditioned, notes[(size_t) hit].velocity);
    }
    else
    {
        if (! e.mods.isShiftDown()) selected.assign (notes.size(), false);
        drag = Drag::box;
        boxRect = {};
    }
    repaint();
}

void PianoRollView::mouseDrag (const juce::MouseEvent& e)
{
    if (drag == Drag::seek) { proc.seek (juce::jmax (0.0, timeAt (e.position.x))); return; }
    if (drag == Drag::blob && pitch != nullptr && blobDragged >= 0 && blobDragged < (int) pitch->notes.size())
    {
        const int target = pitchAt (e.position.y);
        auto& ov = track()->tune.overrides;
        if (ov[blobDragged] != target) { ov[blobDragged] = target; rebuildCurve(); repaint(); changed = true; }
        return;
    }
    if (drag == Drag::box)
    {
        boxRect = juce::Rectangle<float> (downPos, e.position);
        for (size_t i = 0; i < notes.size(); ++i)
            if (noteRect (notes[i]).intersects (boxRect)) selected[i] = true;
            else if (! e.mods.isShiftDown()) selected[i] = false;
        repaint();
        return;
    }
    if (anchor < 0 || anchor >= (int) before.size()) return;
    const auto& a = before[(size_t) anchor];
    const double rawDt = timeAt (e.position.x) - timeAt (downPos.x);
    if (drag == Drag::move)
    {
        const double dt = e.mods.isCommandDown() ? rawDt : snap (a.start + rawDt) - a.start;   // Ctrl: no snap
        const int dp = pitchAt (e.position.y) - pitchAt (downPos.y);
        for (size_t i = 0; i < notes.size(); ++i)
            if (selected[i])
            {
                notes[i].start = juce::jmax (0.0, before[i].start + dt);
                notes[i].end = notes[i].start + (before[i].end - before[i].start);
                notes[i].note = juce::jlimit (0, 127, before[i].note + dp);
            }
        if (notes[(size_t) anchor].note != lastAuditioned) { lastAuditioned = notes[(size_t) anchor].note; audition (lastAuditioned); }
    }
    else if (drag == Drag::resize)
    {
        const double newEnd = e.mods.isCommandDown() ? a.end + rawDt : snap (a.end + rawDt);
        const double dt = newEnd - a.end;
        for (size_t i = 0; i < notes.size(); ++i)
            if (selected[i]) notes[i].end = juce::jmax (before[i].start + 0.03, before[i].end + dt);
    }
    else if (drag == Drag::velocity)
    {
        const float dv = (downPos.y - e.position.y) / 150.0f;
        for (size_t i = 0; i < notes.size(); ++i)
            if (selected[i]) notes[i].velocity = juce::jlimit (0.05f, 1.0f, before[i].velocity + dv);
    }
    changed = true;
    repaint();
}

void PianoRollView::mouseUp (const juce::MouseEvent&)
{
    if (drag == Drag::blob && changed) { tuningStale = true; proc.mixerDirty = true; }
    else if ((drag == Drag::move || drag == Drag::resize || drag == Drag::velocity) && changed) commit();
    drag = Drag::none;
    blobDragged = -1;
    anchor = -1;
    repaint();
}

void PianoRollView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! grid.contains (e.getPosition()) || isAudioTrack() || track() == nullptr) return;
    bool edge = false;
    const int hit = noteAt (e.position, edge);
    if (hit >= 0)
    {
        notes.erase (notes.begin() + hit);
        selected.erase (selected.begin() + hit);
        commit();
        return;
    }
    const double t = juce::jmax (0.0, divisionsPerBeat (gridBox.getSelectedId()) > 0 ? timeAtBeat (std::floor (beatPos (timeAt (e.position.x)) * divisionsPerBeat (gridBox.getSelectedId())) / divisionsPerBeat (gridBox.getSelectedId()))
                                                                                    : timeAt (e.position.x));
    const double len = divisionsPerBeat (gridBox.getSelectedId()) > 0 ? gridStep (t) : 60.0 / juce::jmax (1.0, song->bpm) / 2;
    const int p = pitchAt (e.position.y);
    selected.assign (notes.size(), false);
    notes.push_back ({ t, t + len, p, 0.8f });
    selected.push_back (true);
    audition (p);
    commit();
}

void PianoRollView::mouseMove (const juce::MouseEvent& e)
{
    if (isAudioTrack()) { setMouseCursor (blobAt (e.position) >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor); return; }
    bool edge = false;
    const int hit = grid.contains (e.getPosition()) ? noteAt (e.position, edge) : -1;
    setMouseCursor (hit < 0 ? juce::MouseCursor::NormalCursor : edge ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor);
}

void PianoRollView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown())   // zoom around the mouse
    {
        const double at = timeAt (e.position.x);
        pxPerSec = juce::jlimit (4.0, 2000.0, pxPerSec * (w.deltaY > 0 ? 1.2 : 1.0 / 1.2));
        t0 = juce::jmax (0.0, at - (e.position.x - grid.getX()) / pxPerSec);
    }
    else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        t0 = juce::jmax (0.0, t0 - (w.deltaX != 0 ? w.deltaX : w.deltaY) * 200.0 / pxPerSec);
    else
        topPitch = juce::jlimit ((float) grid.getHeight() / rowH, 127.0f, topPitch + w.deltaY * 12.0f);
    updateScrollBar();
    repaint();
}

bool PianoRollView::keyPressed (const juce::KeyPress& k)
{
    const auto m = k.getModifiers();
    const int code = k.getKeyCode();
    const int upper = (code >= 'a' && code <= 'z') ? code - 32 : code;
    if (isAudioTrack()) return false;
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) { deleteSelected(); return true; }
    if (code == juce::KeyPress::upKey)   { transposeSelected (m.isShiftDown() ? 12 : 1); return true; }
    if (code == juce::KeyPress::downKey) { transposeSelected (m.isShiftDown() ? -12 : -1); return true; }
    if (code == juce::KeyPress::escapeKey) { selected.assign (notes.size(), false); repaint(); return true; }
    if (m.isCommandDown() && upper == 'A') { selected.assign (notes.size(), true); repaint(); return true; }
    if (m.isCommandDown() && upper == 'D') { duplicateSelected(); return true; }
    if (! m.isAnyModifierKeyDown() && upper == 'Q') { quantizeSelected(); return true; }
    return false;   // Space, Ctrl+Z ... go to the main window
}

// =============================================================================================
// Audio tracks: pitch analysis, tuning, takes, AI voice
// =============================================================================================
int PianoRollView::blobAt (juce::Point<float> p) const
{
    if (pitch == nullptr) return -1;
    for (size_t k = 0; k < pitch->notes.size(); ++k)
    {
        const auto& s = pitch->notes[k];
        const float target = curve.empty() ? s.pitch : tuner::correctedPitch (*pitch, curve, s);
        if (juce::Rectangle<float> (xOf (s.start), yOf (target), xOf (s.end) - xOf (s.start), rowH).expanded (0, 2).contains (p)) return (int) k;
    }
    return -1;
}

void PianoRollView::analyseIfNeeded()
{
    auto* t = track();
    if (t == nullptr || ! t->isAudio || t->clip == nullptr || analysing) return;
    if (! t->regions.empty()) { proc.flattenTrack (trackIndex); t = track(); }   // tuning needs one continuous take
    if (analysedClip == t->clip.get() && pitch != nullptr) return;
    analysing = true;
    auto clip = t->clip;
    juce::Thread::launch ([this, clip, w = std::weak_ptr<bool> (alive), safe = juce::Component::SafePointer<PianoRollView> (this)]
    {
        auto pt = std::make_shared<tuner::PitchTrack> (tuner::analysePitch (*clip));
        juce::MessageManager::callAsync ([this, clip, pt, w, safe]
        {
            if (w.expired() || safe == nullptr) return;
            analysing = false;
            auto* tr = track();
            if (tr == nullptr || tr->clip != clip) return;
            pitch = pt;
            analysedClip = clip.get();
            rebuildCurve();
            // frame the sung range
            float lo = 127, hi = 0;
            for (auto& n : pt->notes) { lo = juce::jmin (lo, n.pitch); hi = juce::jmax (hi, n.pitch); }
            if (hi > lo) topPitch = juce::jmin (127.0f, hi + 5.0f);
            status.setText (trf ("%1 sung notes", (int) pt->notes.size()), juce::dontSendNotification);
            repaint();
        });
    });
}

void PianoRollView::rebuildCurve()
{
    auto* t = track();
    if (t == nullptr || pitch == nullptr) { curve.clear(); return; }
    guideNotes.clear();
    const int gi = song->trackIndex (t->tune.guideTrack);
    if (gi >= 0 && ! song->tracks[(size_t) gi]->isAudio) guideNotes = song->tracks[(size_t) gi]->notes;
    int keyRoot = -1;
    bool minor = false;
    if (t->tune.mode != TuneSettings::chromatic)
    {
        const auto k = tempo::parseKey (song->key);
        if (k.valid()) { keyRoot = k.root; minor = k.minor; }
    }
    const int mode = t->tune.mode;
    curve = tuner::correctionCurve (*pitch, t->tune, [&] (size_t, const tuner::SungNote& s)
    {
        if (mode == TuneSettings::followMelody)
        {
            const int m = tuner::melodyTarget (s, guideNotes);
            if (m >= 0) return m;
        }
        return tuner::scaleTarget (s.pitch, mode == TuneSettings::chromatic ? -1 : keyRoot, minor);
    });
}

void PianoRollView::tuneChanged()
{
    rebuildCurve();
    tuningStale = true;
    proc.mixerDirty = true;
    syncTunerControls();
    repaint();
}

void PianoRollView::applyTuning()
{
    auto* t = track();
    if (t == nullptr || t->clip == nullptr || pitch == nullptr || rendering) return;
    rendering = true;
    renderProgress = 0;
    auto clip = t->clip;
    auto voiceSrc = t->voiceSource;
    const auto c = curve;
    auto pt = pitch;
    const bool fm = t->tune.formants;
    const int ti = trackIndex;
    const auto file = proc.takesFolder().getChildFile (clip->file.getFileNameWithoutExtension().upToFirstOccurrenceOf (" (tuned", false, false) + " (tuned).wav");
    juce::Thread::launch ([=, w = std::weak_ptr<bool> (alive), safe = juce::Component::SafePointer<PianoRollView> (this)]
    {
        auto tuned = tuner::renderTuned (*clip, *pt, c, fm, &renderProgress);
        juce::String err;
        auto withFile = std::make_shared<AudioClip> (*tuned);
        withFile->file = file;
        file.getParentDirectory().createDirectory();
        tempo::writeWav (file, withFile->audio, withFile->sampleRate, err);
        juce::MessageManager::callAsync ([=]
        {
            if (w.expired() || safe == nullptr) return;
            rendering = false;
            proc.setTrackClips (ti, clip, withFile, voiceSrc);
            if (auto* tr = track()) tr->useTuned = true;
            tuningStale = false;
            status.setText (err.isEmpty() ? TRANS ("Tuning applied") : err, juce::dontSendNotification);
            syncTunerControls();
            repaint();
        });
    });
}

void PianoRollView::importTake()
{
    chooser = std::make_unique<juce::FileChooser> (TRANS ("Import a vocal take (it starts where the playhead is)"), juce::File(),
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
    {
        if (! fc.getResult().existsAsFile()) return;
        juce::String err;
        if (! proc.importTake (trackIndex, fc.getResult(), proc.getPosition(), err)) editor.showMessage (err);
        pitch.reset();
        analysedClip = nullptr;
        refresh();
    });
}

void PianoRollView::toggleRecord()
{
    if (recordButton.getToggleState())
    {
        juce::String err;
        proc.recordLatency = standalone::prepareForRecording();
        if (! proc.startTakeRecording (trackIndex, err))
        {
            recordButton.setToggleState (false, juce::dontSendNotification);
            editor.showMessage (err);
        }
    }
    else
    {
        proc.stopTakeRecording();
        pitch.reset();
        analysedClip = nullptr;
        refresh();
    }
}

void PianoRollView::showVoiceDialog()
{
    auto* t = track();
    if (t == nullptr || t->clip == nullptr) { editor.showMessage (TRANS ("Import or record a take first")); return; }
    chooser = std::make_unique<juce::FileChooser> (TRANS ("Choose the target voice: 10-30 s of clean singing (WAV/MP3)"), juce::File(),
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
    {
        const auto ref = fc.getResult();
        if (! ref.existsAsFile()) return;
        auto* w = new juce::AlertWindow (TRANS ("AI voice"),
            trf ("Converts this take to the voice in \"%1\". The melody, timing and words stay as sung.\n\n"
            "Only use a voice you have the right to use: your own, a singer who gave you permission, or a voice licensed "
            "for commercial use. Never use an artist's voice (for example from their songs) without permission.", ref.getFileName()),
            juce::MessageBoxIconType::WarningIcon, this);
        w->addComboBox ("rights", { TRANS ("Choose..."), TRANS ("It is my own voice"), TRANS ("The singer gave me permission"), TRANS ("The voice is licensed for commercial use") },
                        TRANS ("Rights to this voice"));
        w->addComboBox ("quality", { TRANS ("Draft (fast)"), TRANS ("Standard"), TRANS ("High (slow)") }, TRANS ("Quality"));
        w->getComboBoxComponent ("quality")->setSelectedItemIndex (1);
        w->addTextEditor ("semis", "0", TRANS ("Pitch shift for the new voice (semitones, e.g. +12 / -12 for another register)"));
        w->addButton (TRANS ("CONVERT"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (TRANS ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, ref] (int r)
        {
            if (r != 1) return;
            if (w->getComboBoxComponent ("rights")->getSelectedItemIndex() <= 0)
            {
                editor.showMessage (TRANS ("AI voice needs you to confirm you have the rights to that voice."));
                return;
            }
            static const int steps[] = { 15, 30, 60 };
            const int q = steps[juce::jlimit (0, 2, w->getComboBoxComponent ("quality")->getSelectedItemIndex())];
            const int semis = juce::jlimit (-24, 24, w->getTextEditorContents ("semis").getIntValue());
            proc.convertVoice (trackIndex, ref, semis, q);
        }), true);
    });
}

void PianoRollView::timerCallback()
{
    if (song == nullptr) return;
    if (followButton.getToggleState() && proc.isPlaying())
    {
        const double pos = proc.getPosition();
        const double visible = grid.getWidth() / pxPerSec;
        if (pos > t0 + visible * 0.9 || pos < t0) { t0 = juce::jmax (0.0, pos - visible * 0.1); updateScrollBar(); }
    }
    if (isAudioTrack())
    {
        analyseIfNeeded();
        auto* t = track();
        if (t != nullptr && t->clip != nullptr && analysedClip != t->clip.get() && ! analysing) { pitch.reset(); analyseIfNeeded(); }
        recordButton.setToggleState (proc.takeRecording.load(), juce::dontSendNotification);
        applyButton.setButtonText (rendering ? trf ("TUNING %1%", juce::roundToInt (renderProgress.load() * 100)) : juce::String (TRANS ("APPLY TUNING")));
        applyButton.setColour (juce::TextButton::buttonColourId, tuningStale ? col::accent.withAlpha (0.55f) : col::accent.withAlpha (0.2f));
        if (proc.voiceBusy.load())
            status.setText (trf ("AI voice %1%: %2", juce::roundToInt (proc.voiceProgress.load() * 100), proc.voiceStatus), juce::dontSendNotification);
        else if (proc.voiceStatus.isNotEmpty() && status.getText() != TRANS ("Tuning applied"))
            status.setText (proc.voiceStatus, juce::dontSendNotification);
        if (proc.takeRecording.load())
            status.setText (trf ("Recording...  input %1 dB", juce::String (juce::Decibels::gainToDecibels (proc.inputLevel.exchange (0.0f)), 1)),
                            juce::dontSendNotification);
    }
    repaint();
}
} // namespace ac
