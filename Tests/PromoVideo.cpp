// Records the vertical (9:16) promo: the real editor, filmed in close-up, with every cut on a bar line.
//   AlienCoversPromo <analysed project> <folder of restyled projects> <voice folder> <ffmpeg.exe> <work folder> <out.mp4> <start second>
// The projects are changed while recording: give it copies.
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "BinaryData.h"
#include <cstdio>
#include <iostream>

using namespace ac;
namespace
{
constexpr int W = 1080, H = 1920, fps = 30, block = 1470;
constexpr double rate = 44100.0;
const juce::Rectangle<float> screen { 0, 520, 1080, 900 };   // the apps' own buttons and captions cover the edges, so nothing important goes there

struct Promo
{
    AlienCoversProcessor proc;
    std::unique_ptr<juce::AudioProcessorEditor> ed;
    AlienCoversEditor* app = nullptr;
    FILE* video = nullptr;
    std::unique_ptr<juce::AudioFormatWriter> wav;
    juce::File voiceFolder;
    juce::AudioBuffer<float> voice;
    int voicePos = 0, frames = 0;
    float duck = 1, gain = 1, target = 1, makeup = 1, held = 1, ripple = 1, pop = 1, level = 0, flash = 0, cardFade = 0;
    juce::Point<float> mouse { 500, 500 }, mouseTo { 500, 500 };
    juce::Rectangle<float> cam { 0, 0, 600, 500 }, camTo = cam;
    float camSpeed = 0.12f;
    juce::String top, big;
    juce::Colour bigColour = col::skin;
    juce::Image logo;
    std::vector<float> levels = std::vector<float> (45, 0.0f);
    double last = 0, sum = 0; int count = 0;
    bool showMouse = true;

    void pump()
    {
        // the editor's own 30 Hz timer needs real time to pass
        const double now = juce::Time::getMillisecondCounterHiRes();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (juce::jmax (2, (int) (35.0 - (now - last))));
        last = juce::Time::getMillisecondCounterHiRes();
    }
    bool speaking() const { return voicePos < voice.getNumSamples(); }
    void speak (const juce::String& id)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (voiceFolder.getChildFile (id + ".wav")));
        if (r == nullptr || r->sampleRate != rate) { std::cout << "MISSING voice " << id << std::endl; return; }
        voice.setSize (1, (int) r->lengthInSamples);
        r->read (&voice, 0, (int) r->lengthInSamples, 0, true, false);
        voicePos = 0;
    }
    void sound()
    {
        juce::AudioBuffer<float> b (2, block); b.clear();
        juce::MidiBuffer midi;
        proc.processBlock (b, midi);
        const float r = b.getRMSLevel (0, 0, block); sum += r * r; ++count;
        const float g0 = gain; gain += juce::jlimit (-0.2f, 0.2f, target - gain);
        b.applyGainRamp (0, block, g0, gain);
        b.applyGain (makeup);                                   // the scenes are equally loud
        const float d0 = duck; duck += juce::jlimit (-0.2f, 0.08f, (speaking() ? 0.38f : 1.0f) - duck);
        b.applyGainRamp (0, block, d0, duck);
        if (speaking())
        {
            const int n = juce::jmin (block, voice.getNumSamples() - voicePos);
            for (int c = 0; c < 2; ++c) b.addFrom (c, 0, voice, 0, voicePos, n);
            voicePos += n;
        }
        const float h0 = held, peak = b.getMagnitude (0, block);   // a simple limiter
        held = juce::jmin (0.92f / juce::jmax (0.92f, peak), held + 0.06f);
        b.applyGainRamp (0, block / 8, juce::jmin (h0, held + 0.1f), held); b.applyGain (block / 8, block - block / 8, held);
        for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::clip (b.getWritePointer (c), b.getReadPointer (c), -0.98f, 0.98f, block);
        level = juce::jmax (level * 0.8f, b.getMagnitude (0, block));
        levels.erase (levels.begin()); levels.push_back (b.getRMSLevel (0, 0, block));
        wav->writeFromAudioSampleBuffer (b, 0, block);
    }
    void section (const char* n) { if (count > 0) std::cout << "  level before " << n << ": " << juce::Decibels::gainToDecibels (std::sqrt (sum / count)) << " dB, " << (double) frames / fps << " s" << std::endl; sum = 0; count = 0; }

    void pointer (juce::Graphics& g, float s)
    {
        const auto p = juce::Point<float> ((mouse.x - cam.getX()) * s, (mouse.y - cam.getY()) * s);
        if (ripple < 1.0f)
        {
            g.setColour (col::skin.withAlpha (1.0f - ripple));
            const float q = 20 + 80 * ripple;
            g.drawEllipse (juce::Rectangle<float> (q * 2, q * 2).withCentre (p), 7.0f);
        }
        juce::Path a;
        a.startNewSubPath (0, 0); a.lineTo (0, 27); a.lineTo (6.5f, 21); a.lineTo (11, 31); a.lineTo (15.5f, 29); a.lineTo (11, 19.5f); a.lineTo (19.5f, 19); a.closeSubPath();
        a.applyTransform (juce::AffineTransform::scale (2.0f).translated (p));
        g.setColour (juce::Colours::white); g.fillPath (a);
        g.setColour (juce::Colours::black); g.strokePath (a, juce::PathStrokeType (2.5f));
    }
    static void centred (juce::Graphics& g, const juce::String& s, float y, float h, float size, juce::Colour c, float grow = 1.0f)
    {
        // as large as asked, but always inside the side margins
        auto f = ui::font (size);
        juce::GlyphArrangement ga; ga.addLineOfText (f, s, 0, 0);
        const float w = ga.getBoundingBox (0, -1, true).getWidth(), fit = juce::jmin (1.0f, 940.0f / juce::jmax (1.0f, w)) * grow;
        g.setFont (ui::font (size * fit)); g.setColour (c);
        g.drawText (s, juce::Rectangle<float> (0, y, (float) W, h), juce::Justification::centred);
    }
    void frame()
    {
        sound(); pump();
        ripple = juce::jmin (1.0f, ripple + 0.08f); pop = juce::jmin (1.0f, pop + 0.14f); flash *= 0.8f;
        mouse += (mouseTo - mouse) * 0.22f;
        auto mix = [&] (float a, float b) { return a + (b - a) * camSpeed; };
        cam = { mix (cam.getX(), camTo.getX()), mix (cam.getY(), camTo.getY()), mix (cam.getWidth(), camTo.getWidth()), mix (cam.getHeight(), camTo.getHeight()) };

        juce::Image img (juce::Image::ARGB, W, H, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.fillAll (col::bg);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff712bf9).withAlpha (0.30f + 0.25f * juce::jmin (1.0f, level)), W * 0.5f, 900, juce::Colours::transparentBlack, W * 0.5f, 1900, true)); g.fillAll();
        for (int i = 0; i < (int) levels.size(); ++i)
        {
            const float h = juce::jlimit (6.0f, 260.0f, levels[(size_t) i] * 620.0f);
            g.setColour (col::accent.withAlpha (0.25f + 0.55f * (float) i / (float) levels.size()));
            g.fillRoundedRectangle ((float) i * 24.0f + 6, 1610 - h * 0.5f, 13, h, 6);
        }
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        if (cardFade < 1.0f)
        {
            {
                juce::Graphics::ScopedSaveState keep (g);
                g.reduceClipRegion (screen.toNearestInt());
                g.setOrigin (screen.getTopLeft().toInt());
                const float s = screen.getWidth() / cam.getWidth();
                const auto area = cam.getSmallestIntegerContainer().getIntersection (ed->getLocalBounds());
                g.setOpacity (1.0f);
                g.drawImageTransformed (ed->createComponentSnapshot (area, true, s), juce::AffineTransform::translation (((float) area.getX() - cam.getX()) * s, ((float) area.getY() - cam.getY()) * s));
                if (showMouse) pointer (g, s);
                if (flash > 0.02f) { g.setColour (bigColour.withAlpha (flash * 0.5f)); g.fillAll(); }
            }
            g.setGradientFill (juce::ColourGradient (col::accent, 0, 0, juce::Colour (0xff712bf9), (float) W, 0, false));
            g.fillRect (screen.withHeight (6).translated (0, -6)); g.fillRect (screen.withY (screen.getBottom()).withHeight (6));
            g.setOpacity (1.0f);
            g.drawImage (logo, juce::Rectangle<float> (352, 158, 76, 76));
            g.setColour (col::skin); g.setFont (ui::font (46.0f)); g.drawText ("ALIENCOVERS", juce::Rectangle<float> (444, 158, 400, 76), juce::Justification::centredLeft);
            const float e = 1.0f - (1.0f - pop) * (1.0f - pop);
            centred (g, top, 262, 90, 74, col::text.withAlpha (e));
            centred (g, big, 345, 150, 138, bigColour.withAlpha (e), 0.8f + 0.2f * e);
        }
        if (cardFade > 0.0f)
        {
            g.setColour (col::bg.withAlpha (cardFade)); g.fillRect (0, 0, W, 1480);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff712bf9).withAlpha (0.45f * cardFade), W * 0.5f, 560, juce::Colours::transparentBlack, W * 0.5f, 1400, true)); g.fillRect (0, 0, W, 1480);
            const float q = 430 + 22 * juce::jmin (1.0f, level);
            g.setOpacity (cardFade); g.drawImage (logo, juce::Rectangle<float> (q, q).withCentre ({ W * 0.5f, 520 }));
            centred (g, "ALIENCOVERS", 780, 150, 150, col::skin.withAlpha (cardFade));
            centred (g, "FREE + OPEN SOURCE", 950, 90, 80, col::accent.withAlpha (cardFade));
            centred (g, "WINDOWS APP + VST3", 1045, 80, 62, col::text.withAlpha (cardFade));
            auto r = juce::Rectangle<float> (110, 1180, 860, 110);
            g.setColour (col::skin.withAlpha (cardFade)); g.fillRoundedRectangle (r, 26);
            g.setColour (juce::Colours::black.withAlpha (cardFade)); g.setFont (juce::FontOptions ("Segoe UI", 46.0f, juce::Font::bold)); g.drawText ("alienupp.github.io/aliencovers", r, juce::Justification::centred);
            centred (g, "Song: \"Straight From Mars\", made with Suno", 1340, 50, 34, col::dim.withAlpha (cardFade));
        }
        juce::Image::BitmapData d (img, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < H; ++y) std::fwrite (d.getLinePointer (y), 1, (size_t) W * 4, video);
        ++frames;
    }
    void say (const juce::String& t, const juce::String& b, juce::Colour c) { top = t; big = b; bigColour = c; pop = 0; }

    // --- finding the real controls ---
    template <typename F> juce::Component* find (juce::Component& root, F&& ok)
    {
        for (auto* c : root.getChildren())
        {
            if (! c->isVisible()) continue;
            if (ok (*c)) return c;
            if (auto* r = find (*c, ok)) return r;
        }
        return nullptr;
    }
    juce::Component* button (const juce::String& text, juce::Component* in = nullptr)
    {
        return find (in != nullptr ? *in : *ed, [&] (juce::Component& c) { auto* b = dynamic_cast<juce::Button*> (&c); return b != nullptr && (b->getButtonText() == text || b->getTitle() == text); });
    }
    juce::Slider* knob (const juce::String& name)
    {
        auto* k = find (*ed, [&] (juce::Component& c) { auto* q = dynamic_cast<Knob*> (&c); return q != nullptr && q->label.getText() == name; });
        return k != nullptr ? &static_cast<Knob*> (k)->slider : nullptr;
    }
    juce::Array<juce::Slider*> sliders (juce::Slider::SliderStyle style)
    {
        juce::Array<juce::Slider*> r;
        find (*ed, [&] (juce::Component& c) { if (auto* s = dynamic_cast<juce::Slider*> (&c)) if (s->getSliderStyle() == style) r.add (s); return false; });
        return r;
    }
    int track (const juce::String& name) const
    {
        auto s = proc.getSong();
        for (int i = 0; s != nullptr && i < (int) s->tracks.size(); ++i) if (s->tracks[(size_t) i]->name == name) return i;
        std::cout << "MISSING track " << name << std::endl;
        return 0;
    }
    juce::Component* header (int i) { auto s = sliders (juce::Slider::LinearHorizontal); return i < s.size() ? s[i]->getParentComponent() : nullptr; }
    juce::Rectangle<float> where (juce::Component* c) { return c == nullptr ? juce::Rectangle<float> (0, 0, 300, 100) : ed->getLocalArea (c, c->getLocalBounds()).toFloat(); }
    // a close-up that keeps the picture's shape and stays inside the window
    juce::Rectangle<float> shot (juce::Point<float> centre, float width) const
    {
        const float h = width * screen.getHeight() / screen.getWidth();
        return { juce::jlimit (0.0f, (float) ed->getWidth() - width, centre.x - width * 0.5f), juce::jlimit (0.0f, (float) ed->getHeight() - h, centre.y - h * 0.5f), width, h };
    }
    void press (juce::Component* c)
    {
        if (c == nullptr) { std::cout << "MISSING control at " << (double) frames / fps << " s (" << big << ")" << std::endl; return; }
        mouseTo = mouse = where (c).getCentre(); ripple = 0;
        if (auto* b = dynamic_cast<juce::Button*> (c)) b->triggerClick();
    }
    void point (juce::Component* c) { if (c != nullptr) mouseTo = where (c).getCentre(); }
    void settle (int n = 12) { for (int i = 0; i < n; ++i) pump(); }
    // film until this beat of the song
    void until (double beat) { auto s = proc.getSong(); for (int guard = 0; guard < 600 && s->beatAt (proc.getPosition()) < beat - 0.03; ++guard) frame(); }
    void startAt (double seconds)
    {
        proc.seek (seconds); proc.play();
        juce::AudioBuffer<float> b (2, block); juce::MidiBuffer m; b.clear(); juce::ignoreUnused (b, m);
        settle (6);
    }
};
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 8) return 1;
    const juce::File project { juce::String (argv[1]) }, styles { juce::String (argv[2]) }, work { juce::String (argv[5]) };
    const juce::String ffmpeg (argv[4]), out (argv[6]);
    if (juce::SystemStats::getEnvironmentVariable ("ALIENCOVERS_SONGS_DIR", {}).isEmpty()) { std::cout << "Set ALIENCOVERS_SONGS_DIR first" << std::endl; return 1; }
    work.createDirectory();
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    Promo d;
    d.voiceFolder = juce::File (juce::String (argv[3]));
    d.proc.setRateAndBufferSizeDetails (rate, block);
    d.proc.prepareToPlay (rate, block);
    juce::String error;
    if (! d.proc.loadSongFolder (project, error)) { std::cout << "FAILED: " << error << std::endl; return 1; }
    d.ed.reset (new AlienCoversEditor (d.proc));
    d.app = dynamic_cast<AlienCoversEditor*> (d.ed.get());
    d.ed->setSize (1080, 1240);
    d.ed->setTopLeftPosition (-6000, -6000);
    d.ed->addToDesktop (0);
    d.ed->setVisible (true);
    d.logo = juce::ImageCache::getFromMemory (BinaryData::logo_png, BinaryData::logo_pngSize);
    const auto wavFile = work.getChildFile ("sound.wav"), silent = work.getChildFile ("picture.mp4");
    wavFile.deleteFile(); silent.deleteFile();
    d.wav.reset (juce::WavAudioFormat().createWriterFor (new juce::FileOutputStream (wavFile), rate, 2, 24, {}, 0));
    d.video = _popen (("\"\"" + ffmpeg + "\" -y -loglevel error -f rawvideo -pix_fmt bgra -s 1080x1920 -r 30 -i - -vf scale=out_color_matrix=bt709:out_range=tv -colorspace bt709 -color_primaries bt709 -color_trc bt709 -c:v h264_nvenc -preset p7 -tune hq -rc vbr -cq 17 -b:v 0 -g 60 -pix_fmt yuv420p \"" + silent.getFullPathName() + "\"\"").toRawUTF8(), "wb");
    if (d.video == nullptr) return 1;
    d.settle (25);

    auto song = d.proc.getSong();
    d.proc.quantizeRange (-1, 0, song->duration, 0.25, 0.8f);
    song = d.proc.getSong();
    const double start = song->snapToBeats (juce::String (argv[7]).getDoubleValue(), 4.0), b0 = std::round (song->beatAt (start));
    std::cout << "starts at " << start << " s, beat " << b0 << std::endl;
    for (int i = 0; i < 6; ++i) { if (auto* b = dynamic_cast<juce::Button*> (d.button ("+"))) b->triggerClick(); d.settle (3); }

    const juce::Colour pink (0xffff4fa3), cyan (0xff35d6ff);
    // ---- 1. the whole song, as separate stems
    if (auto* b = dynamic_cast<juce::Button*> (d.button ("STEMS"))) b->triggerClick();
    d.settle (8);
    const int vox = d.track ("Vocals (stem)"), drm = d.track ("Drums (stem)"), bas = d.track ("Bass (stem)");
    auto solo = [&] (int t) { return d.button ("S", d.header (t)); };
    d.startAt (start);
    auto rowShot = [&] (int t, float w) { auto r = d.where (d.header (t)); return d.shot ({ r.getX() + w * 0.5f, r.getCentreY() }, w); };
    d.cam = d.shot ({ 540, 640 }, 1080); d.camTo = rowShot (drm, 640); d.camSpeed = 0.035f;
    d.mouse = d.mouseTo = { 420, 520 };
    d.say ("TAKE A SONG", "APART", col::skin); d.pop = 1.0f;     // the first frame is the thumbnail
    d.makeup = 2.1f;
    d.speak ("p0");
    d.until (b0 + 6); d.point (solo (vox)); d.until (b0 + 8);
    // ---- 2. one stem at a time
    d.section ("solos"); d.camSpeed = 0.14f;
    const struct { int t; const char* n; juce::Colour c; } parts[] = { { vox, "VOCALS", col::accent }, { drm, "DRUMS", pink }, { bas, "BASS", cyan } };
    for (int i = 0; i < 3; ++i)
    {
        if (i > 0) if (auto* b = dynamic_cast<juce::Button*> (solo (parts[i - 1].t))) b->triggerClick();
        d.press (solo (parts[i].t)); d.flash = 0.7f;
        d.camTo = rowShot (parts[i].t, 470);
        d.makeup = i == 0 ? 3.2f : i == 1 ? 2.6f : 2.2f;
        d.say ("JUST THE", parts[i].n, parts[i].c);
        d.until (b0 + 8 + 4 * i + 2.5); if (i < 2) d.point (solo (parts[i + 1].t));
        d.until (b0 + 12 + 4 * i);
    }
    // ---- 3. the MIDI
    d.section ("midi"); d.makeup = 1.25f;
    if (auto* b = dynamic_cast<juce::Button*> (solo (bas))) b->triggerClick();
    d.press (d.button ("MIDI")); d.flash = 0.7f;
    d.camTo = d.shot ({ 340, d.where (d.header (3)).getCentreY() }, 680); d.camSpeed = 0.10f;
    d.say ("NOW EVERY PART IS", "MIDI", col::skin);
    d.speak ("p1");
    d.until (b0 + 24); d.camTo = d.shot ({ 260, d.where (d.header (4)).getCentreY() }, 520); d.camSpeed = 0.05f;
    d.until (b0 + 28);
    // ---- 4. other sounds on the bass, with the drums
    d.section ("swap"); d.makeup = 1.5f;
    const int bass = d.track ("Bass");
    d.app->selectTrack (bass);
    for (auto& t : d.proc.getSong()->tracks) if (! t->isAudio && ! t->isDrums && t->name != "Bass") t->mute = true;
    auto* box = dynamic_cast<juce::ComboBox*> (d.find (*d.ed, [] (juce::Component& c)
    {
        auto* b = dynamic_cast<juce::ComboBox*> (&c);
        if (b == nullptr) return false;
        for (int i = 0; i < b->getNumItems(); ++i) if (b->getItemText (i) == "Strings") return true;
        return false;
    }));
    if (box == nullptr) std::cout << "MISSING instrument box" << std::endl;
    d.camSpeed = 0.16f;
    const struct { const char* id; juce::Colour c; } sounds[] = { { "808", col::skin }, { "Reese", col::accent }, { "Pluck", pink } };
    for (int i = 0; i < 3 && box != nullptr; ++i)
    {
        int id = 0; juce::String all;
        for (int k = 0; k < box->getNumItems(); ++k) { all << box->getItemText (k) << ", "; if (id == 0 && box->getItemText (k).contains (sounds[i].id) && ! box->getItemText (k).contains ("Kit")) id = box->getItemId (k); }
        if (id == 0) { std::cout << "MISSING sound " << sounds[i].id << " in " << all << std::endl; continue; }
        box->setSelectedId (id, juce::sendNotificationSync);
        d.press (box); d.flash = 0.7f;
        d.camTo = d.shot ({ d.where (box).getCentreX() - 70, d.where (box).getY() + 200 }, 450);
        d.say ("SWAP ANY SOUND", box->getText().toUpperCase(), sounds[i].c);
        if (i == 0) d.speak ("p2");
        d.until (b0 + 32 + 4 * i);
    }
    // ---- 5. whole new styles, with the re-timed vocal
    const struct { const char* id; const char* n; juce::Colour c; } looks[] = { { "dembow", "DEMBOW", col::accent }, { "house", "HOUSE", cyan }, { "bachata", "BACHATA", pink } };
    for (int i = 0; i < 3; ++i)
    {
        d.section (looks[i].id);
        if (! d.proc.loadSongFolder (styles.getChildFile (looks[i].id), error)) { std::cout << "FAILED style " << looks[i].id << ": " << error << std::endl; continue; }
        if (auto* q = d.proc.params.getParameter ("guide")) q->setValueNotifyingHost (q->convertTo0to1 (1.0f));
        d.settle (14);
        song = d.proc.getSong();
        for (auto& tr : song->tracks) tr->gain = tr->gain.load() * 0.5f;      // leave room for the singer
        d.makeup = 1.9f;
        for (int k = 0; k < 7; ++k) { if (auto* b = dynamic_cast<juce::Button*> (d.button ("+"))) b->triggerClick(); d.settle (3); }
        const double at = std::round (b0 + 8 + 8 * i);           // two bars of intro come first in a restyled song
        double t = 0; { double lo = 0, hi = song->duration; for (int k = 0; k < 50; ++k) { t = (lo + hi) / 2; (song->beatAt (t) < at ? lo : hi) = t; } }
        d.startAt (t);
        d.cam = d.shot ({ 390, 400 }, 780); d.camTo = d.shot ({ 310, 330 }, 620); d.camSpeed = 0.03f; d.showMouse = false;
        d.flash = 1.0f;
        d.say ("FLIP THE STYLE", looks[i].n, looks[i].c);
        if (i == 0) d.speak ("p3");
        std::cout << looks[i].id << ": guide " << (int) song->guideAligned << ", from " << t << " s" << std::endl;
        d.until (at + 8);
    }
    // ---- 6. where to get it
    d.section ("card");
    d.speak ("p4");
    for (int i = 0; i < 125; ++i) { d.cardFade = juce::jmin (1.0f, d.cardFade + 0.12f); if (i > 90) d.target = juce::jmax (0.0f, 1.0f - (float) (i - 90) / 32.0f); d.frame(); }

    d.wav.reset();
    _pclose (d.video);
    std::cout << d.frames << " frames, " << (double) d.frames / fps << " s" << std::endl;
    return std::system (("\"\"" + ffmpeg + "\" -y -loglevel error -i \"" + silent.getFullPathName() + "\" -i \"" + wavFile.getFullPathName()
                         + "\" -c:v copy -c:a aac -b:a 256k -ar 48000 -movflags +faststart -shortest \"" + out + "\"\"").toRawUTF8());
}
