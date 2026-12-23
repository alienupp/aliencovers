#include "TempoMatchView.h"
#include "PluginEditor.h"

namespace ac
{
static bool isAudio (const juce::File& f) { return f.hasFileExtension ("wav;mp3;flac;ogg;aif;aiff;m4a"); }

juce::String TempoMatchView::Plan::signature() const
{
    return juce::String (fromBpm, 6) + "|" + juce::String (toBpm, 6) + "|" + juce::String (semitones, 4) + "|"
         + (keepPitch ? "k" : "t") + (formants ? "f" : "-");
}

TempoMatchView::Plan TempoMatchView::planFor (const Item& it) const
{
    Plan p;
    p.keepPitch = keepPitch.getToggleState();
    p.formants = keepFormants.getToggleState();
    p.fromBpm = p.toBpm = it.sourceBpm > 0 ? it.sourceBpm : 1.0;
    if (target > 0 && it.sourceBpm > 0 && std::abs (target - it.sourceBpm) > 1.0e-6)
    {
        p.toBpm = target;
        p.tempoChange = true;
    }

    if (! p.keepPitch)   // turntable: the pitch follows the speed
    {
        p.semitones = 12.0 * std::log2 (p.toBpm / p.fromBpm);
        if (it.sourceKey.valid() && std::abs (p.semitones - std::round (p.semitones)) < 0.05)
            p.resultKey = tempo::transposed (it.sourceKey, (int) std::round (p.semitones));
        return p;
    }

    const int mode = keyBox.getSelectedId();
    if (mode == shiftKey)
    {
        p.semitones = shift;
        p.keyChange = shift != 0;
        if (it.sourceKey.valid()) p.resultKey = tempo::transposed (it.sourceKey, shift);
    }
    else if (mode >= firstKeyId && targetKey.valid())
    {
        if (! it.sourceKey.valid()) p.missingKey = true;
        else
        {
            p.semitones = tempo::semitonesBetween (it.sourceKey, targetKey);
            p.keyChange = p.semitones != 0;
            p.resultKey = targetKey;   // lands on the target or its relative major/minor (same notes): name it as asked
        }
    }
    else p.resultKey = it.sourceKey;
    return p;
}

// One file in the list: name, detected BPM and key (both correctable), what it will become, previews.
class TempoMatchView::Row : public juce::Component
{
public:
    Row (TempoMatchView& o, std::shared_ptr<Item> it, int i) : owner (o), item (std::move (it)), index (i)
    {
        bpm.setEditable (true);
        bpm.setJustificationType (juce::Justification::centred);
        bpm.setFont (ui::font (19.0f));
        bpm.setColour (juce::Label::textColourId, col::accent);
        bpm.setColour (juce::Label::backgroundColourId, col::bg);
        bpm.setColour (juce::Label::outlineColourId, col::line);
        bpm.setTooltip (TRANS ("Detected tempo (BPM). Click to type the right one if the detection is off."));
        bpm.onTextChange = [this]
        {
            const double v = bpm.getText().retainCharacters ("0123456789.").getDoubleValue();
            if (v >= 20 && v <= 400) item->sourceBpm = v;
            owner.syncRows();
        };
        half.onClick = [this] { if (item->sourceBpm > 0) item->sourceBpm /= 2; owner.syncRows(); };
        dbl.onClick  = [this] { if (item->sourceBpm > 0) item->sourceBpm *= 2; owner.syncRows(); };
        half.setTooltip (TRANS ("Half: the song is really half this tempo"));
        dbl.setTooltip (TRANS ("Double: the song is really twice this tempo"));
        key.setTooltip (TRANS ("Detected key. Click to correct it."));
        key.onClick = [this] { showKeyMenu(); };
        key.setColour (juce::TextButton::textColourOffId, col::accent2.brighter (0.4f));
        playNew.onClick  = [this] { owner.select (index); owner.previewItem (index, true); };
        playOrig.onClick = [this] { owner.select (index); owner.previewItem (index, false); };
        playNew.setTooltip (TRANS ("Preview with the changes (Space)"));
        playOrig.setTooltip (TRANS ("Preview the original"));
        remove.setTooltip (TRANS ("Remove from the list"));
        remove.onClick = [this]
        {
            auto& v = owner.items;
            const auto* cur = owner.proc.currentPreview();
            if (cur != nullptr && (cur == item->rendered.get() || cur == item->original.get())) owner.proc.stopPreview();
            v.erase (std::remove (v.begin(), v.end(), item), v.end());
            owner.selected = juce::jmin (owner.selected, (int) v.size() - 1);
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<TempoMatchView> (&owner)] { if (safe != nullptr) safe->rebuildRows(); });
        };
        playNew.setColour (juce::TextButton::buttonColourId, col::accent.withAlpha (0.2f));
        for (juce::Component* c : { (juce::Component*) &bpm, (juce::Component*) &half, (juce::Component*) &dbl, (juce::Component*) &key,
                                    (juce::Component*) &playNew, (juce::Component*) &playOrig, (juce::Component*) &remove })
        {
            addAndMakeVisible (c);
            c->setWantsKeyboardFocus (c == &bpm);
            c->setMouseClickGrabsKeyboardFocus (c == &bpm);
        }
        sync();
    }

    void showKeyMenu()
    {
        owner.select (index);
        juce::PopupMenu m;
        m.addSectionHeader (trf ("Key of %1", item->file.getFileNameWithoutExtension()));
        const auto& ka = item->keyAnalysis;
        for (int i = 0; i < 24; ++i)
        {
            const auto k = tempo::parseKey (tempo::allKeyNames()[i]);
            juce::String label = lang::keyLabel (k.name());
            if (k == ka.key) label << "   " << TRANS ("(detected)");
            else if (k == ka.runnerUp) label << "   " << TRANS ("(2nd guess)");
            m.addItem (label, true, k == item->sourceKey, [this, k] { item->sourceKey = k; item->keyCorrected = true; owner.syncRows(); });
        }
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&key));
    }

    void sync()
    {
        if (! bpm.isBeingEdited())
            bpm.setText (item->sourceBpm > 0 ? tempo::formatBpm (item->sourceBpm) : juce::String (item->ready ? "?" : "..."), juce::dontSendNotification);
        juce::String k = item->ready ? (item->sourceKey.valid() ? lang::keyLabel (item->sourceKey.name()) : juce::String (TRANS ("key?"))) : juce::String ("...");
        if (item->ready && item->sourceKey.valid() && ! item->keyCorrected && item->keyAnalysis.confidence < tempo::unsureKeyConfidence) k << " ?";
        key.setButtonText (k);
        for (auto* b : { &half, &dbl, &playNew, &playOrig, &key }) b->setEnabled (item->ready);
        bpm.setEditable (item->ready);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const bool sel = owner.selected == index;
        auto r = getLocalBounds().toFloat().reduced (2.0f, 3.0f);
        g.setColour (sel ? col::panel2.brighter (0.07f) : col::panel2);
        ui::fillLeaf (g, r, 8.0f);
        if (sel) { g.setColour (col::accent.withAlpha (0.6f)); ui::drawLeaf (g, r, 8.0f, 1.2f); }

        auto text = getLocalBounds().reduced (14, 8);
        text.removeFromRight (rightW);
        g.setColour (col::text);
        g.setFont (ui::font (14.5f));
        g.drawFittedText (item->file.getFileName(), text.removeFromTop (22), juce::Justification::centredLeft, 1, 0.7f);

        juce::String info;
        juce::Colour infoCol = col::dim;
        if (item->failed) { info = item->status; infoCol = col::warn; }
        else if (! item->ready) info = item->status.isNotEmpty() ? item->status : juce::String (TRANS ("Analysing..."));
        else
        {
            const auto p = owner.planFor (*item);
            juce::StringArray parts;
            if (p.tempoChange)
            {
                const double change = (p.toBpm / p.fromBpm - 1.0) * 100.0;
                parts.add (trf ("%1 BPM (%2% speed)", tempo::formatBpm (p.toBpm), (change >= 0 ? "+" : "") + juce::String (change, 1)));
            }
            if (! p.keepPitch && p.tempoChange)
                parts.add (trf ("pitch %1", tempo::formatSemitones (std::round (p.semitones * 10) / 10)) + (p.resultKey.valid() ? " = " + lang::keyLabel (p.resultKey.name()) : juce::String()));
            if (p.keyChange)
                parts.add (tempo::formatSemitones (p.semitones) + (p.resultKey.valid() ? " = " + lang::keyLabel (p.resultKey.name()) : juce::String()));
            else if (p.keepPitch && owner.keyBox.getSelectedId() >= firstKeyId && ! p.missingKey)
                parts.add (trf ("already in %1", lang::keyLabel (p.resultKey.name())));
            if (p.missingKey) { parts.add (TRANS ("key unknown: click the key to set it")); infoCol = col::warn; }
            info << juce::String (item->analysis.duration, 1) << " s";
            info << (parts.isEmpty() ? "   -   " + TRANS ("no change yet") : "   ->   " + parts.joinIntoString ("   "));
            if (item->status.isNotEmpty()) info << "   -   " << item->status;
        }
        g.setColour (infoCol);
        g.setFont (juce::FontOptions (12.5f));
        g.drawFittedText (info, text, juce::Justification::topLeft, 2, 0.8f);

        const auto* cur = owner.proc.currentPreview();
        if (owner.proc.isPreviewPlaying() && cur != nullptr && (cur == item->rendered.get() || cur == item->original.get()))
        {
            g.setColour (cur == item->rendered.get() ? col::accent : col::dim);
            const float w = (float) getWidth() - 8.0f;
            g.fillRect (juce::Rectangle<float> (4.0f, (float) getHeight() - 5.0f, w * owner.proc.previewProgress(), 2.0f));
        }
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (10, 12);
        auto right = b.removeFromRight (rightW - 10);
        remove.setBounds (right.removeFromRight (28).withSizeKeepingCentre (28, 30));
        right.removeFromRight (6);
        playOrig.setBounds (right.removeFromRight (56).withSizeKeepingCentre (56, 30));
        right.removeFromRight (4);
        playNew.setBounds (right.removeFromRight (56).withSizeKeepingCentre (56, 30));
        right.removeFromRight (10);
        key.setBounds (right.removeFromRight (104).withSizeKeepingCentre (104, 30));
        right.removeFromRight (8);
        dbl.setBounds (right.removeFromRight (32).withSizeKeepingCentre (32, 30));
        right.removeFromRight (3);
        bpm.setBounds (right.removeFromRight (70).withSizeKeepingCentre (70, 34));
        right.removeFromRight (3);
        half.setBounds (right.removeFromRight (32).withSizeKeepingCentre (32, 30));
    }

    void mouseDown (const juce::MouseEvent&) override { owner.select (index); }

private:
    static constexpr int rightW = 430;
    TempoMatchView& owner;
    std::shared_ptr<Item> item;
    int index;
    juce::Label bpm;
    juce::TextButton half { "/2" }, dbl { "x2" }, key, playNew { TRANS ("NEW") }, playOrig { TRANS ("ORIG") }, remove { "X" };
};

// =============================================================================================
TempoMatchView::TempoMatchView (AlienCoversProcessor& p) : proc (p)
{
    outputFolder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                       .getChildFile ("AlienCovers").getChildFile ("Exports").getChildFile ("Tempo Match");

    viewport.setViewedComponent (&rowHolder, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    backButton.onClick = [this] { if (onClose) onClose(); };
    addButton.onClick = [this] { chooseFiles (false); };
    referenceButton.onClick = [this] { chooseFiles (true); };
    minusButton.onClick = [this] { setTarget (juce::jmax (20.0, std::round (target > 0 ? target - 1 : 95)), false); };
    plusButton.onClick  = [this] { setTarget (juce::jmin (400.0, std::round (target > 0 ? target + 1 : 97)), false); };
    keepTempoButton.onClick = [this] { setTarget (0, false); };
    keepTempoButton.setTooltip (TRANS ("Don't change the tempo (only the key)"));
    shiftDown.onClick = [this] { setShift (shift - 1); };
    shiftUp.onClick   = [this] { setShift (shift + 1); };
    previewButton.onClick = [this] { togglePreview(); };
    exportButton.onClick = [this] { exportAll(); };
    folderButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (TRANS ("Save exports to..."), outputFolder);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult().isDirectory()) outputFolder = fc.getResult();
                                  resized();
                              });
    };
    openFolderButton.onClick = [this] { outputFolder.createDirectory(); outputFolder.startAsProcess(); };
    keepPitch.setToggleState (true, juce::dontSendNotification);
    keepPitch.onClick = [this] { updateKeyControls(); syncRows(); };
    keepFormants.setToggleState (true, juce::dontSendNotification);
    keepFormants.setTooltip (TRANS ("Keeps voices sounding natural (no chipmunk / giant effect) when the key moves"));
    keepFormants.onClick = [this] { syncRows(); };
    refTempo.setToggleState (true, juce::dontSendNotification);
    refKey.setToggleState (true, juce::dontSendNotification);
    exportButton.setColour (juce::TextButton::buttonColourId, col::accent.withAlpha (0.25f));
    referenceButton.setTooltip (TRANS ("Pick a second song: its tempo and/or key become the target (or drop it on this panel)"));

    keyBox.addItem (TRANS ("Keep each file's key"), keepKey);
    keyBox.addItem (TRANS ("Shift by semitones"), shiftKey);
    keyBox.addSeparator();
    for (int i = 0; i < 24; ++i) keyBox.addItem (trf ("Change to %1", lang::keyLabel (tempo::allKeyNames()[i])), firstKeyId + i);
    keyBox.setSelectedId (keepKey, juce::dontSendNotification);
    keyBox.onChange = [this]
    {
        const int id = keyBox.getSelectedId();
        if (id >= firstKeyId) targetKey = tempo::parseKey (tempo::allKeyNames()[id - firstKeyId]);
        updateKeyControls();
        syncRows();
    };

    for (auto* l : { &targetLabel, &keyLabel })
    {
        l->setFont (ui::font (12.0f));
        l->setColour (juce::Label::textColourId, col::dim);
    }
    targetLabel.setText (TRANS ("TARGET TEMPO"), juce::dontSendNotification);
    keyLabel.setText (TRANS ("TARGET KEY"), juce::dontSendNotification);
    targetValue.setEditable (true);
    targetValue.setJustificationType (juce::Justification::centred);
    targetValue.setFont (ui::font (34.0f));
    targetValue.setColour (juce::Label::textColourId, col::accent);
    targetValue.setColour (juce::Label::backgroundColourId, col::bg);
    targetValue.setColour (juce::Label::outlineColourId, col::line);
    targetValue.setTooltip (TRANS ("Click and type the BPM you want"));
    targetValue.onTextChange = [this]
    {
        const double v = targetValue.getText().retainCharacters ("0123456789.").getDoubleValue();
        setTarget (v >= 20 && v <= 400 ? v : target, false);
    };
    shiftValue.setJustificationType (juce::Justification::centred);
    shiftValue.setFont (ui::font (20.0f));
    shiftValue.setColour (juce::Label::textColourId, col::accent2.brighter (0.4f));
    for (auto* l : { &referenceLabel, &folderLabel, &statusLabel })
    {
        l->setFont (juce::FontOptions (12.5f));
        l->setColour (juce::Label::textColourId, col::dim);
        l->setJustificationType (juce::Justification::topLeft);
        l->setMinimumHorizontalScale (0.7f);
    }
    statusLabel.setColour (juce::Label::textColourId, col::text);
    referenceLabel.setText (TRANS ("Or drop a song on this panel to copy its tempo and/or key."), juce::dontSendNotification);

    for (juce::Component* c : { (juce::Component*) &backButton, (juce::Component*) &addButton, (juce::Component*) &referenceButton,
                                (juce::Component*) &minusButton, (juce::Component*) &plusButton, (juce::Component*) &keepTempoButton,
                                (juce::Component*) &shiftDown, (juce::Component*) &shiftUp, (juce::Component*) &shiftValue,
                                (juce::Component*) &previewButton, (juce::Component*) &exportButton, (juce::Component*) &folderButton,
                                (juce::Component*) &openFolderButton, (juce::Component*) &targetLabel, (juce::Component*) &targetValue,
                                (juce::Component*) &keyLabel, (juce::Component*) &keyBox, (juce::Component*) &referenceLabel,
                                (juce::Component*) &folderLabel, (juce::Component*) &statusLabel, (juce::Component*) &keepPitch,
                                (juce::Component*) &keepFormants, (juce::Component*) &refTempo, (juce::Component*) &refKey })
    {
        addAndMakeVisible (c);
        if (c != &targetValue) { c->setWantsKeyboardFocus (false); c->setMouseClickGrabsKeyboardFocus (false); }
    }
    setTarget (0, false);
    setShift (0);
    updateKeyControls();
}

TempoMatchView::~TempoMatchView()
{
    *alive = false;
    pool.removeAllJobs (true, 10000);
}

bool TempoMatchView::isBusy() const
{
    for (auto& i : items) if (i->busy || (! i->ready && ! i->failed)) return true;
    return pool.getNumJobs() > 0;
}

void TempoMatchView::takeOver (TempoMatchView& old)
{
    items = old.items;
    for (auto& i : items) if (! i->failed) i->status = {};
    outputFolder = old.outputFolder;
    keepPitch.setToggleState (old.keepPitch.getToggleState(), juce::dontSendNotification);
    keepFormants.setToggleState (old.keepFormants.getToggleState(), juce::dontSendNotification);
    refTempo.setToggleState (old.refTempo.getToggleState(), juce::dontSendNotification);
    refKey.setToggleState (old.refKey.getToggleState(), juce::dontSendNotification);
    keyBox.setSelectedId (old.keyBox.getSelectedId(), juce::dontSendNotification);
    targetKey = old.targetKey;
    rebuildRows();
    if (! items.empty()) select (juce::jlimit (0, (int) items.size() - 1, old.selected));
    setTarget (old.target, false);
    setShift (old.shift);
    updateKeyControls();
}

void TempoMatchView::visibilityChanged()
{
    if (isVisible()) startTimerHz (15);
    else { stopTimer(); proc.stopPreview(); }
}

// --- files ------------------------------------------------------------------------------------
void TempoMatchView::chooseFiles (bool reference)
{
    chooser = std::make_unique<juce::FileChooser> (reference ? TRANS ("Choose a song with the tempo / key you want") : TRANS ("Choose songs or loops"),
                                                   juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads"),
                                                   "*.wav;*.mp3;*.flac;*.ogg;*.aif;*.aiff;*.m4a");
    const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                    | (reference ? 0 : juce::FileBrowserComponent::canSelectMultipleItems);
    chooser->launchAsync (flags, [this, reference] (const juce::FileChooser& fc)
    {
        if (fc.getResults().isEmpty()) return;
        if (reference) setReference (fc.getResult());
        else addFiles (fc.getResults());
    });
}

void TempoMatchView::addFiles (const juce::Array<juce::File>& files)
{
    for (auto& f : files)
    {
        if (! isAudio (f) || ! f.existsAsFile()) continue;
        auto item = std::make_shared<Item>();
        item->file = f;
        item->busy = true;
        item->status = TRANS ("Analysing tempo and key...");
        items.push_back (item);

        pool.addJob ([this, item, weak = std::weak_ptr<bool> (alive), safe = juce::Component::SafePointer<TempoMatchView> (this)]
        {
            struct Result { juce::AudioBuffer<float> audio; double sr = 0; tempo::Analysis an; tempo::KeyAnalysis key; juce::String err; bool ok = false; };
            auto res = std::make_shared<Result>();
            res->ok = tempo::loadAudio (item->file, res->audio, res->sr, res->err);
            if (res->ok)
            {
                res->an = tempo::detectBpm (res->audio, res->sr);
                res->key = tempo::detectKey (res->audio, res->sr);
            }
            juce::MessageManager::callAsync ([this, item, res, weak, safe]
            {
                if (weak.expired() || safe == nullptr) return;
                item->busy = false;
                if (! res->ok) { item->failed = true; item->status = res->err; }
                else
                {
                    item->audio = std::move (res->audio);
                    item->sampleRate = res->sr;
                    item->analysis = res->an;
                    item->keyAnalysis = res->key;
                    item->sourceBpm = res->an.bpm;
                    item->sourceKey = res->key.key;
                    item->ready = true;
                    item->status = res->an.bpm > 0 ? juce::String() : juce::String (TRANS ("No beat found: type its BPM"));
                }
                syncRows();
            });
        });
    }
    if (selected < 0 && ! items.empty()) selected = 0;
    rebuildRows();
}

void TempoMatchView::setReference (const juce::File& f)
{
    if (! isAudio (f)) return;
    referenceFile = f;
    referenceLabel.setText (trf ("Analysing %1...", f.getFileName()), juce::dontSendNotification);
    pool.addJob ([this, f, weak = std::weak_ptr<bool> (alive), safe = juce::Component::SafePointer<TempoMatchView> (this)]
    {
        juce::AudioBuffer<float> buf; double sr = 0; juce::String err;
        tempo::Analysis an;
        tempo::KeyAnalysis ka;
        const bool ok = tempo::loadAudio (f, buf, sr, err);
        if (ok) { an = tempo::detectBpm (buf, sr); ka = tempo::detectKey (buf, sr); }
        juce::MessageManager::callAsync ([this, f, ok, an, ka, err, weak, safe]
        {
            if (weak.expired() || safe == nullptr || f != referenceFile) return;
            if (! ok) { referenceLabel.setText (err, juce::dontSendNotification); return; }
            juce::StringArray used;
            if (refTempo.getToggleState() && an.bpm > 0) { setTarget (an.bpm, true); used.add (tempo::formatBpm (an.bpm) + " BPM"); }
            if (refKey.getToggleState() && ka.key.valid()) { setTargetKey (ka.key); used.add (lang::keyLabel (ka.key.name()) + (ka.confidence < tempo::unsureKeyConfidence ? " " + TRANS ("(unsure)") : juce::String())); }
            referenceLabel.setText (trf ("Matching %1: %2. Adjust below if needed.", f.getFileName(), used.isEmpty() ? juce::String (TRANS ("nothing detected")) : used.joinIntoString (", ")), juce::dontSendNotification);
        });
    });
}

void TempoMatchView::setTarget (double bpm, bool fromReference)
{
    target = bpm;
    targetValue.setText (target > 0 ? tempo::formatBpm (target) : juce::String (TRANS ("keep")), juce::dontSendNotification);
    keepTempoButton.setToggleState (target <= 0, juce::dontSendNotification);
    juce::ignoreUnused (fromReference);
    syncRows();
}

void TempoMatchView::setTargetKey (const tempo::Key& k)
{
    targetKey = k;
    const int idx = tempo::allKeyNames().indexOf (k.name());
    keyBox.setSelectedId (idx >= 0 ? firstKeyId + idx : keepKey, juce::dontSendNotification);
    updateKeyControls();
    syncRows();
}

void TempoMatchView::setShift (int s)
{
    shift = juce::jlimit (-12, 12, s);
    shiftValue.setText (shift == 0 ? juce::String ("0 st") : tempo::formatSemitones (shift), juce::dontSendNotification);
    syncRows();
}

void TempoMatchView::updateKeyControls()
{
    const bool keep = keepPitch.getToggleState();
    keyBox.setEnabled (keep);
    keepFormants.setEnabled (keep);
    refKey.setEnabled (keep);
    const bool shifting = keep && keyBox.getSelectedId() == shiftKey;
    for (juce::Component* c : { (juce::Component*) &shiftDown, (juce::Component*) &shiftUp, (juce::Component*) &shiftValue })
        c->setVisible (shifting);
    keyLabel.setText (keep ? TRANS ("TARGET KEY") : TRANS ("TARGET KEY  (turntable mode: the pitch follows the tempo)"), juce::dontSendNotification);
}

bool TempoMatchView::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files) if (isAudio (juce::File (f))) return true;
    return false;
}

void TempoMatchView::filesDropped (const juce::StringArray& files, int x, int y)
{
    dragging = false;
    juce::Array<juce::File> list;
    for (auto& f : files) if (isAudio (juce::File (f))) list.add (juce::File (f));
    if (list.isEmpty()) return;
    if (panelZone.contains (x, y)) setReference (list.getFirst());
    else addFiles (list);
    repaint();
}

// --- list -------------------------------------------------------------------------------------
void TempoMatchView::rebuildRows()
{
    rows.clear();
    for (int i = 0; i < (int) items.size(); ++i)
        rowHolder.addAndMakeVisible (rows.add (new Row (*this, items[(size_t) i], i)));
    resized();
    repaint();
}

void TempoMatchView::syncRows()
{
    for (auto* r : rows) r->sync();
}

void TempoMatchView::select (int index)
{
    selected = index;
    for (auto* r : rows) r->repaint();
}

void TempoMatchView::togglePreview()
{
    if (proc.isPreviewPlaying()) { proc.stopPreview(); return; }
    if (items.empty()) return;
    previewItem (juce::jlimit (0, (int) items.size() - 1, selected < 0 ? 0 : selected), true);
}

void TempoMatchView::previewItem (int index, bool converted)
{
    if (index < 0 || index >= (int) items.size()) return;
    auto item = items[(size_t) index];
    if (! item->ready) return;

    if (! converted)
    {
        if (item->original == nullptr) item->original = std::make_shared<const juce::AudioBuffer<float>> (item->audio);
        if (proc.isPreviewPlaying() && proc.currentPreview() == item->original.get()) { proc.stopPreview(); return; }
        proc.playPreview (item->original, item->sampleRate);
        return;
    }
    const auto plan = planFor (*item);
    if (! plan.tempoChange && ! plan.keyChange)
    {
        statusLabel.setText (TRANS ("Nothing to change yet: set a target tempo or key"), juce::dontSendNotification);
        return;
    }
    if (item->rendered != nullptr && item->renderedFor == plan.signature())
    {
        if (proc.isPreviewPlaying() && proc.currentPreview() == item->rendered.get()) { proc.stopPreview(); return; }
        proc.playPreview (item->rendered, item->sampleRate);
        return;
    }
    if (item->busy) return;
    item->busy = true;
    item->status = TRANS ("Rendering...");
    syncRows();
    pool.addJob ([this, item, plan, weak = std::weak_ptr<bool> (alive), safe = juce::Component::SafePointer<TempoMatchView> (this)]
    {
        auto out = std::make_shared<const juce::AudioBuffer<float>> (tempo::changeTempo (item->audio, item->sampleRate, plan.fromBpm, plan.toBpm,
                                                                                          plan.keepPitch, plan.keepPitch ? plan.semitones : 0.0, plan.formants));
        juce::MessageManager::callAsync ([this, item, out, plan, weak, safe]
        {
            if (weak.expired() || safe == nullptr) return;
            item->busy = false;
            item->status = {};
            item->rendered = out;
            item->renderedFor = plan.signature();
            if (planFor (*item).signature() == plan.signature()) proc.playPreview (item->rendered, item->sampleRate);
            syncRows();
        });
    });
}

void TempoMatchView::exportAll()
{
    exportsPending = exportsDone = exportFailures = 0;
    int skipped = 0;
    for (auto& item : items)
    {
        if (! item->ready) continue;
        const auto plan = planFor (*item);
        if (! plan.tempoChange && ! plan.keyChange) { ++skipped; item->status = plan.missingKey ? TRANS ("skipped: key unknown") : TRANS ("skipped: nothing to change"); continue; }
        ++exportsPending;
        item->busy = true;
        item->status = TRANS ("Exporting...");
        auto cached = item->rendered != nullptr && item->renderedFor == plan.signature() ? item->rendered : nullptr;
        const auto keyTag = plan.keyChange && plan.resultKey.valid() ? plan.resultKey : tempo::Key {};
        const auto extra = plan.keyChange && ! plan.resultKey.valid() ? tempo::formatSemitones (plan.semitones) : juce::String();
        const auto dest = tempo::outputFileFor (item->file, plan.tempoChange ? plan.toBpm : 0.0, outputFolder, keyTag, extra);
        pool.addJob ([this, item, plan, cached, dest, weak = std::weak_ptr<bool> (alive), safe = juce::Component::SafePointer<TempoMatchView> (this)]
        {
            auto out = cached != nullptr ? cached
                                         : std::make_shared<const juce::AudioBuffer<float>> (tempo::changeTempo (item->audio, item->sampleRate, plan.fromBpm, plan.toBpm,
                                                                                                                 plan.keepPitch, plan.keepPitch ? plan.semitones : 0.0, plan.formants));
            juce::String err;
            const bool ok = tempo::writeWav (dest, *out, item->sampleRate, err);
            juce::MessageManager::callAsync ([this, item, out, plan, ok, err, dest, weak, safe]
            {
                if (weak.expired() || safe == nullptr) return;
                item->busy = false;
                item->status = ok ? trf ("Saved %1", dest.getFileName()) : err;
                item->rendered = out;
                item->renderedFor = plan.signature();
                ++exportsDone;
                exportFailures += ok ? 0 : 1;
                statusLabel.setText (exportsDone < exportsPending
                                         ? trf ("Exporting %1 / %2...", exportsDone, exportsPending)
                                         : (exportFailures == 0 ? trf ("Done: %1 file(s) saved in %2", exportsDone, outputFolder.getFullPathName())
                                                                : trf ("%1 export(s) failed - see the list", exportFailures)),
                                     juce::dontSendNotification);
                syncRows();
            });
        });
    }
    if (exportsPending == 0)
        statusLabel.setText (items.empty() ? TRANS ("Add audio files first") : TRANS ("Nothing to export: set a target tempo and/or key"), juce::dontSendNotification);
    else
        statusLabel.setText (trf ("Exporting %1 file(s)...", exportsPending) + (skipped > 0 ? " " + trf ("(%1 skipped)", skipped) : juce::String()),
                             juce::dontSendNotification);
    syncRows();
}

// --- layout / paint -------------------------------------------------------------------------------
void TempoMatchView::timerCallback()
{
    previewButton.setButtonText (proc.isPreviewPlaying() ? TRANS ("STOP PREVIEW") : TRANS ("PREVIEW"));
    bool anyReady = false;
    for (auto& it : items) anyReady |= it->ready;
    exportButton.setEnabled (anyReady);
    previewButton.setEnabled (anyReady);
    if (proc.isPreviewPlaying()) for (auto* r : rows) r->repaint();
}

void TempoMatchView::resized()
{
    auto b = getLocalBounds().reduced (14);
    auto top = b.removeFromTop (36);
    backButton.setBounds (top.removeFromLeft (90));
    top.removeFromLeft (10);
    addButton.setBounds (top.removeFromRight (170));
    b.removeFromTop (10);

    auto panel = b.removeFromRight (350);
    b.removeFromRight (12);
    dropZone = b;
    panelZone = panel;
    viewport.setBounds (b);
    const int rowH = 72;
    rowHolder.setSize (b.getWidth() - (rowH * (int) rows.size() > b.getHeight() ? viewport.getScrollBarThickness() : 0),
                       juce::jmax (b.getHeight(), rowH * rows.size()));
    for (int i = 0; i < rows.size(); ++i) rows[i]->setBounds (0, i * rowH, rowHolder.getWidth(), rowH);

    auto p = panel.reduced (16, 12);
    auto tl = p.removeFromTop (20);
    keepTempoButton.setBounds (tl.removeFromRight (96).reduced (0, 1));
    targetLabel.setBounds (tl);
    p.removeFromTop (4);
    auto tv = p.removeFromTop (48);
    minusButton.setBounds (tv.removeFromLeft (44).reduced (0, 8));
    plusButton.setBounds (tv.removeFromRight (44).reduced (0, 8));
    targetValue.setBounds (tv.reduced (8, 0));
    p.removeFromTop (12);

    keyLabel.setBounds (p.removeFromTop (18));
    p.removeFromTop (4);
    keyBox.setBounds (p.removeFromTop (30));
    p.removeFromTop (4);
    auto sv = p.removeFromTop (30);
    shiftDown.setBounds (sv.removeFromLeft (44));
    shiftUp.setBounds (sv.removeFromRight (44));
    shiftValue.setBounds (sv);
    p.removeFromTop (6);
    keepFormants.setBounds (p.removeFromTop (22));
    p.removeFromTop (12);

    referenceButton.setBounds (p.removeFromTop (30));
    p.removeFromTop (3);
    auto rt = p.removeFromTop (22);
    refTempo.setBounds (rt.removeFromLeft (rt.getWidth() / 2));
    refKey.setBounds (rt);
    referenceLabel.setBounds (p.removeFromTop (38));
    p.removeFromTop (6);
    keepPitch.setBounds (p.removeFromTop (36));
    p.removeFromTop (8);

    auto f = p.removeFromTop (26);
    openFolderButton.setBounds (f.removeFromRight (104));
    f.removeFromRight (6);
    folderButton.setBounds (f.removeFromRight (74));
    p.removeFromTop (2);
    folderLabel.setText (trf ("Save to: %1", outputFolder.getFullPathName()), juce::dontSendNotification);
    folderLabel.setBounds (p.removeFromTop (30));
    p.removeFromTop (6);
    auto btns = p.removeFromTop (40);
    previewButton.setBounds (btns.removeFromLeft (btns.getWidth() / 2 - 4));
    btns.removeFromLeft (8);
    exportButton.setBounds (btns);
    p.removeFromTop (6);
    statusLabel.setBounds (p);
}

void TempoMatchView::paint (juce::Graphics& g)
{
    g.setColour (col::text);
    g.setFont (ui::font (20.0f));
    g.drawText (TRANS ("TEMPO & KEY MATCH"), backButton.getRight() + 16, backButton.getY(), 260, 36, juce::Justification::centredLeft);
    g.setColour (col::dim);
    g.setFont (juce::FontOptions (13.0f));
    g.drawText (TRANS ("Change the BPM and/or key of any song or loop"), backButton.getRight() + 260, backButton.getY(),
                juce::jmax (0, addButton.getX() - backButton.getRight() - 270), 36, juce::Justification::centredLeft);

    auto panel = panelZone.toFloat();
    g.setColour (col::panel);
    ui::fillLeaf (g, panel, 10.0f);
    const bool overRef = dragging && panelZone.contains (dragPoint);
    g.setColour (overRef ? col::accent : col::line);
    ui::drawLeaf (g, panel.reduced (0.5f), 10.0f, overRef ? 2.0f : 1.0f);
    g.setColour (col::line);   // dividers between the tempo, key and output sections
    for (auto* c : { (juce::Component*) &keyLabel, (juce::Component*) &referenceButton, (juce::Component*) &keepPitch, (juce::Component*) &folderButton })
        g.drawHorizontalLine (c->getY() - 6, panel.getX() + 16, panel.getRight() - 16);

    auto list = dropZone.toFloat();
    g.setColour (col::panel);
    ui::fillLeaf (g, list, 10.0f);
    const bool overList = dragging && dropZone.contains (dragPoint);
    if (items.empty() || overList)
    {
        juce::Path border, dashed;
        border.addPath (ui::leaf (list.reduced (1.0f), 10.0f));
        const float dashes[] = { 8.0f, 6.0f };
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, border, dashes, 2);
        g.setColour (overList ? col::accent : col::line.brighter (0.2f));
        g.fillPath (dashed);
    }
    if (items.empty())
    {
        auto t = dropZone.withSizeKeepingCentre (juce::jmin (540, dropZone.getWidth() - 40), 150);
        g.setColour (col::text);
        g.setFont (ui::font (26.0f));
        g.drawText (TRANS ("Drop songs or loops here"), t.removeFromTop (44), juce::Justification::centred);
        g.setColour (col::dim);
        g.setFont (juce::FontOptions (14.0f));
        g.drawFittedText (TRANS ("AlienCovers detects each file's BPM and key. On the right, set the tempo and/or key you want - "
                          "type them, pick them, or drop a second song there to match it - then EXPORT ALL."),
                          t, juce::Justification::centredTop, 3);
    }
}
} // namespace ac
