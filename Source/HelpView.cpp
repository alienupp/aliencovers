#include "HelpView.h"
#include "Links.h"

namespace ac
{
#if JUCE_MAC
 #define VST3_FOLDER "/Library/Audio/Plug-Ins/VST3"
#else
 #define VST3_FOLDER "C:\\Program Files\\Common Files\\VST3"
#endif

// Markup: "# " heading, "- " bullet, "key | meaning" a row, anything else a paragraph, "" a gap.
struct HelpTopic { const char* title; std::vector<const char*> lines; };

static const std::vector<HelpTopic>& helpTopics()
{
    static const std::vector<HelpTopic> t {
        { "Quick start", {
            "# From a song to your own version",
            "1. Drop an MP3, WAV or FLAC on the start screen. AlienCovers finds its tempo, key and chords, splits it into stems, and writes a MIDI version of each one.",
            "2. The song opens as a multitrack project. The MIDI tracks play right away with the built-in instruments. The original stems sit underneath them, muted.",
            "3. Use HEAR: MIDI / STEMS at the top to compare your version with the original.",
            "4. Swap any sound: click a track, then pick an instrument in the SOUND panel, load a sample, or use one of your VST3 instruments.",
            "5. Change the TEMPO and KEY knobs. Everything follows, including stems and vocals.",
            "6. Edit in the EDITOR, record new parts, balance in the MIXER, then EXPORT.",
            "",
            "# First time only",
            "Splitting stems needs the AI engine, a one-time download. The start screen shows whether it's installed and has an INSTALL button. Everything else works without it: beats, synths, tempo & key changes, recording, mixing and VSTs.",
            "",
            "# How accurate is the MIDI?",
            "It is a very good starting point, not a perfect score. Bass, drums and vocal melody usually come out cleanest. Dense guitars and keyboards need the most tidying in the EDITOR." } },
        { "Stems", {
            "# What you get",
            "Up to six stems: vocals, drums, bass, guitar, piano and other. A part the song doesn't have is left out. Each stem is an ordinary audio track, so it has a fader, effects, mute and solo.",
            "",
            "# Using them",
            "- Mix and match: un-mute \"Vocals (stem)\" and keep the MIDI band for a remake under the original singer.",
            "- EXPORT STEMS > Original separated stems saves them as WAV files, at the tempo and key set on the knobs.",
            "- The untouched files are in the project folder, under \"stems\" (EXPORT STEMS > Open project folder).",
            "",
            "# Please note",
            "Stems are pieces of the original recording. They are fine for practice and study, but releasing audio that contains them needs permission from whoever owns the recording. The EXPORT panel tells you when a mix contains them." } },
        { "Tempo and key", {
            "# In a project",
            "The TEMPO knob shows beats per minute and the KEY knob shows the resulting key. Double-click the number to type a value, for example 96. Stems and recorded vocals are time-stretched and pitch-shifted, so they stay in tune and in time. Drums are never transposed.",
            "",
            "# Without splitting anything",
            "TEMPO & KEY at the top works on whole files. Drop in one or more songs, see each one's BPM and key, choose a new tempo or key (or match another song), then EXPORT ALL.",
            "- If a tempo is detected at half or double speed, use /2 or x2.",
            "- Extreme changes are audible. Within about 15% of the tempo and 3 semitones usually sounds natural." } },
        { "Arranging", {
            "# Moving around",
            "Mouse wheel | scroll the tracks",
            "Ctrl + wheel | zoom in and out",
            "Shift + wheel | scroll through the song",
            "Click on a lane | move the playhead",
            "Drag on lanes | select a range (snaps to the beat)",
            "Double-click a lane | open it in the EDITOR",
            "",
            "# Editing a range",
            "- CUT removes the range from every track and closes the gap.",
            "- DUPLICATE repeats the range right after itself.",
            "- CLEAR deletes the selected track's notes in the range.",
            "- QUANTIZE opens a slider: press PLAY and drag until it feels right. 0% is as played, 100% is on the beat. It works on all tracks or one, and you can change it again later. Ctrl+Q does the selected track with the same strength.",
            "New songs start at the strength set on the start screen. A song split by an older version gets better timing and cleaner notes with FILE > Redo the MIDI from this song's stems: it makes a new project and keeps the old one.",
            "Audio follows CUT and DUPLICATE, and UNDO brings everything back.",
            "",
            "# Tracks",
            "+ TRACK adds an instrument, drum, vocal or audio track. Right-click a track for its sounds, to rename it or to delete it." } },
        { "Editor", {
            "# Notes (MIDI tracks)",
            "Double-click | add a note, or delete one",
            "Drag a note | move it",
            "Drag its right edge | change its length",
            "Alt + drag | change how hard it plays",
            "Ctrl + drag | move without snapping",
            "Up / Down | transpose the selection (Shift: an octave)",
            "Ctrl+A, Ctrl+D | select all, duplicate",
            "Q | quantize to the GRID setting",
            "Delete | delete the selection",
            "",
            "Click a chord in the lane above the notes to correct it.",
            "",
            "# Vocals (audio tracks)",
            "The grey line is what was sung, the green line is the tuned result. Choose what to tune to, set Amount, Speed and Flatten, and press APPLY TUNING. Drag a note up or down to choose its pitch yourself. TUNED switches between before and after.",
            "",
            "# AI voice",
            "AI VOICE turns a take into another voice, from a 10-30 second recording of that voice. The melody and timing stay as sung. Only use your own voice, a singer who agreed to it, or a licensed voice." } },
        { "Recording", {
            "# With a MIDI keyboard",
            "1. Select the track to play (or + TRACK > Instrument track).",
            "2. Press REC and play. Notes appear on that track. With LOOP on, each pass adds to the last one.",
            "In the standalone app, turn your keyboard on under AUDIO > MIDI keyboards.",
            "",
            "# Without a keyboard",
            "Open the KEYS panel and click the keys, or play them from your computer keyboard: A S D F G H J K are the white notes, W E T Y U the black ones.",
            "",
            "# Drum pads",
            "Open the PADS panel. Play with the mouse or with 1234 / QWER / ASDF / ZXCV. Right-click a pad to give it your own sample. LOAD LOOP drops in a ready-made groove.",
            "",
            "# Vocals and instruments",
            "+ TRACK > Vocal track opens the EDITOR. Press RECORD TAKE and sing. Use headphones. You can slow the song down with TEMPO while recording: the take is fitted back to the original speed." } },
        { "Mixer and VSTs", {
            "# Channel strip",
            "- Each track has 4 effect slots, reverb send, pan, fader, mute and solo.",
            "- SIDECHAIN makes a track duck when another one plays, for example the bass under the kick.",
            "- MASTER has its own 4 slots and a limiter.",
            "",
            "# Your plugins",
            "AlienCovers loads 64-bit VST3 effects and instruments from {VST3}. Click \"+ insert\" for an effect. For an instrument, right-click the track and choose VST3 instrument.",
            onMac ? "- Audio Units, older VST2 plugins, and VST3s made only for Intel Macs can't be loaded." : "- Older VST2 plugins (.dll) and 32-bit plugins can't be loaded.",
            "- Plugin settings are saved with the project and used when you export.",
            "",
            "# AlienCovers inside your DAW",
           #if JUCE_MAC
            "Copy AlienCovers.vst3 to {VST3}, or AlienCovers.component to /Library/Audio/Plug-Ins/Components for Logic Pro and GarageBand, and rescan. It follows your DAW's transport. DRAG MIDI drops the parts onto your DAW's tracks."
           #else
            "Copy the AlienCovers.vst3 folder to {VST3} and rescan. It follows your DAW's transport. DRAG MIDI drops the parts onto your DAW's tracks."
           #endif
        } },
        { "Shortcuts", {
            "# Playback",
            "Space | play / pause",
            "Enter | stop and go back to the start",
            "Ctrl+Space | record",
            "Left / Right | one bar back / forward (Shift: 4 bars)",
            "L, K | loop, metronome",
            "",
            "# Editing",
            "Ctrl+Z | undo",
            "Ctrl+X, Ctrl+D | cut / duplicate the range",
            "Ctrl+Q | quantize",
            "Delete | clear the range on the selected track",
            "Esc | clear the selection",
            "",
            "# Views and tracks",
            "Tab | arrange, mixer, editor",
            "I, O, P | sound, keys, pads panel",
            "Up / Down | select a track",
            "Shift+M, Shift+S | mute / solo it",
            "",
            "# Project",
            "Ctrl+Shift+N, Ctrl+N | new song, new beat",
            "Ctrl+O, Ctrl+S | open, save",
            "Ctrl+E, Ctrl+M | export the song, export MIDI",
            "Ctrl+Shift+E | export stems",
            "Ctrl+T | tempo & key",
            "F1 | this help" } },
        { "Troubleshooting", {
            "# No sound",
            "Standalone app: press AUDIO at the top (or OUT on the mixer's MASTER), choose your speakers or interface, and play a test sound. Then check that no other track is soloed.",
            "",
            "# Splitting a song doesn't start",
            "The AI engine isn't installed, or its download was interrupted. Run INSTALL on the start screen again: it continues where it stopped.",
            "",
            "# Splitting is slow",
            onMac ? "The Mac's graphics chip does the work, and the processor takes over if it can't. Closing other big apps helps." :
            "An NVIDIA card is optional. With one, splitting takes about as long as the song itself. Without one, your processor does the work: about 3 times the length of the song on a fast PC, and longer on an older one.",
            "",
            "# My microphone isn't recorded",
            onMac ? "AUDIO > Record from, and choose your microphone. macOS also has to allow it: System Settings > Privacy & Security > Microphone > AlienCovers." :
            "AUDIO > Record from, and choose your microphone. Windows also has to allow it: Settings > Privacy & security > Microphone > Let desktop apps access your microphone.",
            "",
            "# A plugin is missing or won't load",
            "It must be a 64-bit VST3. In the plugin menu, try \"Rescan plugin folders\" or \"Browse\".",
            "",
            onMac ? "# macOS won't open the app" : "# Windows warns about an unknown publisher",
            onMac ? "The app isn't signed with an Apple developer account. If you trust where you got it: try to open it once, then System Settings > Privacy & Security > Open Anyway." :
            "The app isn't code-signed. Choose More info > Run anyway if you trust where you got it.",
            "",
            "# Another language",
            "AlienCovers follows your computer's language. To choose another one, press EN / ES / FR at the top, or use FILE > Language.",
            "",
            "# Where are my files?",
            onMac ? "Projects are in Documents/AlienCovers/Songs, exports in Documents/AlienCovers/Exports." :
            "Projects are in Documents\\AlienCovers\\Songs, exports in Documents\\AlienCovers\\Exports." } },
        { "Licence and about", {
            "# AlienCovers " ALIENCOVERS_VERSION,
            "Free and open source, for personal and commercial use.",
            "",
            "# The music you make is yours",
            "The licence covers the software, not your music. You owe nothing for what you create with it.",
            "",
            "# The software",
            "GNU Affero General Public License, version 3. You may use, share, change and sell it. If you distribute a changed version, or run one as an online service, you must share its source code under the same licence.",
            "",
            "# No warranty",
            "AlienCovers comes with absolutely no warranty, to the extent permitted by law. You use it at your own risk. See LICENSE.txt.",
            "",
            "# Covers and copyright",
            "A cover is a new recording, but the song itself still belongs to its writers. Releasing one normally needs a mechanical licence, which many distributors can arrange. Videos need permission from the publisher. This isn't legal advice.",
            "",
            "# Built with",
            "JUCE, Signalsmith Stretch, Demucs, Basic Pitch, CREPE and Seed-VC. See THIRD-PARTY-NOTICES.txt. VST is a trademark of Steinberg Media Technologies GmbH." } },
    };
    return t;
}

class HelpView::Page : public juce::Component
{
public:
    void setTopic (int i) { topic = i; }
    int layout (int width)   // returns the height needed
    {
        blocks.clear();
        float y = 4;
        const float w = (float) width - 12.0f;
        for (auto* raw : helpTopics()[(size_t) topic].lines)
        {
            const auto line = ui::keys (TRANS (raw).replace ("{VST3}", VST3_FOLDER));
            if (line.isEmpty()) { y += 8; continue; }
            if (line.startsWith ("# "))
            {
                y += blocks.empty() ? 0.0f : 6.0f;
                y += add (line.substring (2), ui::font (17.0f), col::accent, 0, y, w) + 6.0f;
            }
            else if (line.startsWith ("- "))
            {
                add (juce::String::charToString (0x2022), juce::FontOptions (15.0f), col::accent, 4, y, 14);
                y += add (line.substring (2), juce::FontOptions (15.0f), col::text, 20, y, w - 20) + 5.0f;
            }
            else if (line.contains (" | "))
            {
                const float keyW = juce::jmin (220.0f, w * 0.36f);
                const float h1 = add (line.upToFirstOccurrenceOf (" | ", false, false), ui::font (15.0f), col::text, 0, y, keyW - 8);
                const float h2 = add (line.fromFirstOccurrenceOf (" | ", false, false), juce::FontOptions (15.0f), col::text.withAlpha (0.8f), keyW, y, w - keyW);
                y += juce::jmax (h1, h2) + 5.0f;
            }
            else y += add (line, juce::FontOptions (15.0f), col::text.withAlpha (0.9f), 0, y, w) + 7.0f;
        }
        return (int) y + 12;
    }
    void paint (juce::Graphics& g) override { for (auto& b : blocks) b.second.draw (g, b.first); }
private:
    float add (const juce::String& s, juce::FontOptions f, juce::Colour c, float x, float y, float w)
    {
        juce::AttributedString a;
        a.setWordWrap (juce::AttributedString::byWord);
        a.setLineSpacing (3.0f);
        a.append (s, juce::Font (f), c);
        juce::TextLayout tl;
        tl.createLayout (a, w);
        const float h = tl.getHeight();
        blocks.push_back ({ { x, y, w, h + 4 }, std::move (tl) });
        return h;
    }
    int topic = 0;
    std::vector<std::pair<juce::Rectangle<float>, juce::TextLayout>> blocks;
};

HelpView::HelpView() : page (std::make_unique<Page>())
{
    for (int i = 0; i < (int) helpTopics().size(); ++i)
    {
        auto* b = topics.add (new juce::TextButton (TRANS (helpTopics()[(size_t) i].title)));
        b->setRadioGroupId (91);
        b->setClickingTogglesState (true);
        b->onClick = [this, i] { showTopic (i); };
        addAndMakeVisible (b);
    }
    viewport.setViewedComponent (page.get(), false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
    closeButton.onClick = [this] { if (onClose) onClose(); };
    addAndMakeVisible (closeButton);
    sourceButton.onClick = [] { juce::URL (ALIENCOVERS_REPO_URL).launchInDefaultBrowser(); };
    donateButton.onClick = [] { juce::URL (ALIENCOVERS_DONATE_URL).launchInDefaultBrowser(); };
    donateButton.setColour (juce::TextButton::buttonColourId, col::accent.withAlpha (0.25f));
    if (juce::String (ALIENCOVERS_REPO_URL).isNotEmpty()) addAndMakeVisible (sourceButton);
    if (juce::String (ALIENCOVERS_DONATE_URL).isNotEmpty()) addAndMakeVisible (donateButton);
}

HelpView::~HelpView() { viewport.setViewedComponent (nullptr, false); }

void HelpView::showTopic (int i)
{
    i = juce::jlimit (0, topics.size() - 1, i);
    topics[i]->setToggleState (true, juce::dontSendNotification);
    page->setTopic (i);
    resized();
    viewport.setViewPosition (0, 0);
    page->repaint();
}

void HelpView::paint (juce::Graphics& g)
{
    g.fillAll (col::bg.withAlpha (0.8f));
    g.setColour (col::panel);
    ui::fillLeaf (g, panel.toFloat(), 12.0f);
    g.setColour (col::line);
    ui::drawLeaf (g, panel.toFloat().reduced (0.5f), 12.0f, 1.0f);
    g.setColour (col::text);
    g.setFont (ui::font (20.0f));
    g.drawText (TRANS ("Help"), panel.reduced (22, 16).removeFromTop (30), juce::Justification::centredLeft);
}

void HelpView::resized()
{
    panel = getLocalBounds().withSizeKeepingCentre (juce::jmin (940, getWidth() - 60), juce::jmin (680, getHeight() - 50));
    auto b = panel.reduced (20, 16);
    auto top = b.removeFromTop (32);
    closeButton.setBounds (top.removeFromRight (84));
    b.removeFromTop (12);
    auto nav = b.removeFromLeft (190);
    for (auto* t : topics) { t->setBounds (nav.removeFromTop (34)); nav.removeFromTop (4); }
    if (donateButton.isVisible()) { donateButton.setBounds (nav.removeFromBottom (34)); nav.removeFromBottom (6); }
    if (sourceButton.isVisible()) sourceButton.setBounds (nav.removeFromBottom (34));
    b.removeFromLeft (24);
    viewport.setBounds (b);
    const int w = juce::jmax (100, b.getWidth() - viewport.getScrollBarThickness() - 4);
    page->setSize (w, page->layout (w));
}
} // namespace ac
