// Records a demonstration video: drives the real editor with a drawn mouse pointer, runs a real analysis of a
// song, and renders the app's own sound in step with the picture.
//   AlienCoversDemo <song> <songName> <workDir> <ffmpeg.exe> <out.mp4> [folder with the spoken lines 00.wav..13.wav] [analysed project: record only the QUANTIZE scene]
// Set ALIENCOVERS_SONGS_DIR to an empty folder first, so no other projects are shown.
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "BinaryData.h"
#include <cstdio>
#include <iostream>

using namespace ac;
namespace
{
constexpr int W = 1920, H = 1080, band = 118, fps = 30;      // the layout
constexpr int outW = 2560, outH = 1440;                       // the picture: drawn at this size, so text stays sharp
constexpr float zoom = (float) outW / (float) W;
constexpr double rate = 44100.0;
constexpr int block = 1470;   // one frame of sound

struct Demo
{
    AlienCoversProcessor proc;
    std::unique_ptr<juce::AudioProcessorEditor> ed;
    AlienCoversEditor* app = nullptr;
    FILE* video = nullptr;
    std::unique_ptr<juce::AudioFormatWriter> wav;
    juce::AudioBuffer<float> song;                     // the original recording, for the scenes before it is loaded
    int songPos = 0, frames = 0;
    float songGain = 1.0f, songTarget = 1.0f, appGain = 1.0f, appTarget = 1.0f;
    float scale = 1.35f;
    juce::Point<float> mouse { 700, 760 };             // editor coordinates
    float ripple = 1.0f, captionAge = 0;
    bool showMouse = true;
    juce::String step, line, tag, dragging;
    juce::Image mark;
    double last = 0;
    std::function<void()> everyFrame;
    juce::File voiceFolder;                            // spoken guide; the music dips under it
    juce::AudioBuffer<float> voice;
    int voicePos = 0;
    float duck = 1.0f;

    bool speaking() const { return voicePos < voice.getNumSamples(); }
    void speak (const juce::String& id)
    {
        if (voiceFolder == juce::File()) return;
        while (speaking()) frame();
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (voiceFolder.getChildFile (id + ".wav")));
        if (r == nullptr || r->sampleRate != rate) { std::cout << "MISSING voice " << id << std::endl; return; }
        voice.setSize (1, (int) r->lengthInSamples);
        r->read (&voice, 0, (int) r->lengthInSamples, 0, true, false);
        voicePos = 0;
    }
    void finishLine (double pause = 0.3) { while (speaking()) frame(); hold (pause); }

    void pump()
    {
        // the editor's own 30 Hz timer needs real time to pass
        const double now = juce::Time::getMillisecondCounterHiRes();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (juce::jmax (2, (int) (35.0 - (now - last))));
        last = juce::Time::getMillisecondCounterHiRes();
    }

    void sound()
    {
        juce::AudioBuffer<float> b (2, block);
        b.clear();
        juce::MidiBuffer midi;
        proc.processBlock (b, midi);
        const float a0 = appGain, s0 = songGain;
        appGain += juce::jlimit (-0.06f, 0.06f, appTarget - appGain);
        songGain += juce::jlimit (-0.05f, 0.05f, songTarget - songGain);
        b.applyGainRamp (0, block, a0, appGain);
        if ((s0 > 0 || songGain > 0) && songPos + block < song.getNumSamples())
        {
            for (int c = 0; c < 2; ++c) b.addFromWithRamp (c, 0, song.getReadPointer (juce::jmin (c, song.getNumChannels() - 1), songPos), block, s0, songGain);
            songPos += block;
        }
        const float d0 = duck, want = speaking() ? 0.32f : 1.0f;
        duck += juce::jlimit (-0.12f, 0.05f, want - duck);
        b.applyGainRamp (0, block, d0, duck);
        if (speaking())
        {
            const int n = juce::jmin (block, voice.getNumSamples() - voicePos);
            for (int c = 0; c < 2; ++c) b.addFrom (c, 0, voice, 0, voicePos, n);
            voicePos += n;
        }
        for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::clip (b.getWritePointer (c), b.getReadPointer (c), -0.98f, 0.98f, block);
        wav->writeFromAudioSampleBuffer (b, 0, block);
    }

    void write (const juce::Image& img)
    {
        juce::Image::BitmapData d (img, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < outH; ++y) std::fwrite (d.getLinePointer (y), 1, (size_t) outW * 4, video);
        ++frames;
    }

    void pointer (juce::Graphics& g)
    {
        const auto p = mouse * scale;
        if (dragging.isNotEmpty())
        {
            auto r = juce::Rectangle<float> (p.x + 16, p.y + 14, 250, 50);
            g.setColour (col::panel2.withAlpha (0.95f)); ui::fillLeaf (g, r, 10.0f);
            g.setColour (col::skin); ui::drawLeaf (g, r, 10.0f, 2.0f);
            for (int i = 0; i < 6; ++i) { const float h = (float) (8 + (i * 7) % 19); g.fillRect (r.getX() + 16 + (float) i * 5.0f, r.getCentreY() - h * 0.5f, 3.0f, h); }
            g.setColour (col::text); g.setFont (ui::font (20.0f));
            g.drawText (dragging, r.withTrimmedLeft (56), juce::Justification::centredLeft);
        }
        if (ripple < 1.0f)
        {
            g.setColour (col::skin.withAlpha (1.0f - ripple));
            const float q = 12 + 42 * ripple;
            g.drawEllipse (juce::Rectangle<float> (q * 2, q * 2).withCentre (p), 4.0f);
        }
        juce::Path a;
        a.startNewSubPath (0, 0); a.lineTo (0, 27); a.lineTo (6.5f, 21); a.lineTo (11, 31); a.lineTo (15.5f, 29); a.lineTo (11, 19.5f); a.lineTo (19.5f, 19); a.closeSubPath();
        a.applyTransform (juce::AffineTransform::scale (1.25f).translated (p));
        g.setColour (juce::Colours::white); g.fillPath (a);
        g.setColour (juce::Colours::black); g.strokePath (a, juce::PathStrokeType (1.8f));
    }

    juce::Image compose()
    {
        juce::Image img (juce::Image::ARGB, outW, outH, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (zoom));
        g.fillAll (col::bg);
        {
            // pixel for pixel: no resizing
            juce::Graphics::ScopedSaveState keep (g);
            g.addTransform (juce::AffineTransform::scale (1.0f / zoom));
            g.drawImageAt (ed->createComponentSnapshot (ed->getLocalBounds(), true, scale * zoom), 0, 0);
        }
        if (showMouse) pointer (g);
        auto b = juce::Rectangle<float> (0, (float) (H - band), (float) W, (float) band);
        g.setColour (juce::Colour (0xff0b0915)); g.fillRect (b);
        g.setGradientFill (juce::ColourGradient (col::accent, 0, 0, juce::Colour (0xff712bf9), (float) W, 0, false)); g.fillRect (b.removeFromTop (4));
        captionAge = juce::jmin (1.0f, captionAge + 0.08f);
        const float slide = 14.0f * (1.0f - captionAge);
        g.setOpacity (1.0f);
        g.drawImage (mark, juce::Rectangle<float> (28, b.getY() + 14, 86, 86));
        g.setColour (col::skin.withAlpha (captionAge)); g.setFont (ui::font (38.0f));
        g.drawText (step, juce::Rectangle<float> (140, b.getY() + 13 + slide, 1500, 44), juce::Justification::centredLeft);
        g.setColour (col::text.withAlpha (captionAge)); g.setFont (juce::FontOptions ("Segoe UI", 29.0f, juce::Font::plain));
        g.drawText (line, juce::Rectangle<float> (140, b.getY() + 57 + slide, 1500, 38), juce::Justification::centredLeft);
        if (tag.isNotEmpty())
        {
            auto t = juce::Rectangle<float> (W - 250.0f, b.getY() + 34, 210, 46);
            g.setColour (col::accent2.withAlpha (0.3f)); ui::fillLeaf (g, t, 12.0f);
            g.setColour (col::text); g.setFont (ui::font (22.0f)); g.drawText (tag, t, juce::Justification::centred);
        }
        return img;
    }

    void frame()
    {
        if (everyFrame) everyFrame();
        sound();
        pump();
        ripple = juce::jmin (1.0f, ripple + 0.07f);
        write (compose());
    }
    void hold (double s) { for (int i = 0; i < juce::roundToInt (s * fps); ++i) frame(); }
    void say (const juce::String& s, const juce::String& l, const juce::String& t = {}) { step = s; line = l; tag = t; captionAge = 0; }

    void moveTo (juce::Point<float> to, double s = 0.7)
    {
        const auto from = mouse;
        const int n = juce::jmax (1, juce::roundToInt (s * fps));
        for (int i = 1; i <= n; ++i)
        {
            const float t = (float) i / (float) n, e = t * t * (3 - 2 * t);
            mouse = from + (to - from) * e;
            frame();
        }
    }
    void moveTo (juce::Component& c, double s = 0.7) { moveTo (ed->getLocalArea (&c, c.getLocalBounds()).toFloat().getCentre(), s); }
    void click (juce::Component* c, double s = 0.7)
    {
        if (c == nullptr) { std::cout << "MISSING control at frame " << frames << " (" << step << ")" << std::endl; return; }
        moveTo (*c, s);
        ripple = 0;
        if (auto* b = dynamic_cast<juce::Button*> (c)) b->triggerClick();
        hold (0.25);
    }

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
    void turn (juce::Slider* s, double to, double secs)
    {
        if (s == nullptr) { std::cout << "MISSING slider" << std::endl; return; }
        moveTo (*s);
        ripple = 0;
        const double from = s->getValue();
        const int n = juce::roundToInt (secs * fps);
        const auto at = mouse;
        const float dir = to > from ? -1.0f : 1.0f;
        for (int i = 1; i <= n; ++i)
        {
            const double t = (double) i / n, e = t * t * (3 - 2 * t);
            s->setValue (from + (to - from) * e, juce::sendNotificationSync);
            mouse = at.translated (0, dir * 34.0f * (float) e);
            frame();
        }
    }

    // --- full-screen cards ---
    void card (const juce::String& big, const juce::StringArray& small, double secs, bool in, bool out)
    {
        auto logo = juce::ImageCache::getFromMemory (BinaryData::logo_png, BinaryData::logo_pngSize);
        const int n = juce::roundToInt (secs * fps);
        const auto under = compose();
        for (int i = 0; i < n; ++i)
        {
            sound();
            pump();
            juce::Image img (juce::Image::ARGB, outW, outH, true, juce::SoftwareImageType());
            juce::Graphics g (img);
            g.drawImageAt (under, 0, 0);
            g.addTransform (juce::AffineTransform::scale (zoom));
            const float fade = juce::jmin (in ? juce::jmin (1.0f, (float) i / 12.0f) : 1.0f, out ? juce::jmin (1.0f, (float) (n - i) / 12.0f) : 1.0f);
            g.setColour (col::bg.withAlpha (fade)); g.fillAll();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff712bf9).withAlpha (0.35f * fade), W * 0.5f, 380, juce::Colours::transparentBlack, W * 0.5f, 1250, true)); g.fillAll();
            const float grow = 380.0f + 10.0f * std::sin ((float) i * 0.09f);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.setOpacity (fade);
            g.drawImage (logo, juce::Rectangle<float> (grow, grow).withCentre ({ W * 0.5f, 340 }));
            g.setColour (col::skin.withAlpha (fade)); g.setFont (ui::font (92.0f));
            g.drawText (big, juce::Rectangle<int> (0, 575, W, 110), juce::Justification::centred);
            g.setFont (juce::FontOptions ("Segoe UI", 38.0f, juce::Font::plain));
            int y = 705;
            for (auto& s : small) { g.setColour ((y == 705 ? col::text : col::dim).withAlpha (fade)); g.drawText (s, juce::Rectangle<int> (0, y, W, 52), juce::Justification::centred); y += 58; }
            write (img);
        }
    }
};
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 6) return 1;
    const juce::File songFile { juce::String (argv[1]) }, work { juce::String (argv[3]) };
    const juce::String name (argv[2]), ffmpeg (argv[4]), out (argv[5]);
    if (juce::SystemStats::getEnvironmentVariable ("ALIENCOVERS_SONGS_DIR", {}).isEmpty()) { std::cout << "Set ALIENCOVERS_SONGS_DIR first" << std::endl; return 1; }
    work.createDirectory();
    const auto source = work.getChildFile (name + songFile.getFileExtension());
    songFile.copyFileTo (source);

    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    Demo d;
    if (argc > 6) d.voiceFolder = juce::File (juce::String (argv[6]));
    d.proc.setRateAndBufferSizeDetails (rate, block);
    d.proc.prepareToPlay (rate, block);
    d.ed.reset (new AlienCoversEditor (d.proc));
    d.app = dynamic_cast<AlienCoversEditor*> (d.ed.get());
    d.ed->setSize (juce::roundToInt (W / d.scale), juce::roundToInt ((H - band) / d.scale));
    d.ed->setTopLeftPosition (-6000, -6000);   // off screen: the real mouse must not light anything up
    d.ed->addToDesktop (0);
    d.ed->setVisible (true);
    d.mark = juce::ImageCache::getFromMemory (BinaryData::logo_png, BinaryData::logo_pngSize).rescaled (115, 115, juce::Graphics::highResamplingQuality);

    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (source));
    if (r == nullptr || std::abs (r->sampleRate - rate) > 1) { std::cout << "Song must be a 44.1 kHz file" << std::endl; return 1; }
    d.song.setSize ((int) r->numChannels, (int) r->lengthInSamples);
    r->read (&d.song, 0, (int) r->lengthInSamples, 0, true, true);

    const auto wavFile = work.getChildFile ("sound.wav"), silent = work.getChildFile ("picture.mp4");
    wavFile.deleteFile(); silent.deleteFile();
    d.wav.reset (juce::WavAudioFormat().createWriterFor (new juce::FileOutputStream (wavFile), rate, 2, 24, {}, 0));
    d.video = _popen (("\"\"" + ffmpeg + "\" -y -loglevel error -f rawvideo -pix_fmt bgra -s 2560x1440 -r 30 -i - -vf scale=out_color_matrix=bt709:out_range=tv -colorspace bt709 -color_primaries bt709 -color_trc bt709 -c:v h264_nvenc -preset p7 -tune hq -rc vbr -cq 18 -b:v 0 -spatial-aq 0 -temporal-aq 0 -g 150 -pix_fmt yuv420p \"" + silent.getFullPathName() + "\"\"").toRawUTF8(), "wb");
    if (d.video == nullptr) return 1;
    for (int i = 0; i < 20; ++i) d.pump();

    // The video compares before and after QUANTIZE, so this import keeps the raw timing.
    if (auto* q = dynamic_cast<juce::Slider*> (d.find (*d.ed, [] (juce::Component& c) { return dynamic_cast<juce::Slider*> (&c) != nullptr && c.isShowing() && c.getWidth() > 200; }))) q->setValue (0); else std::cout << "MISSING quantize slider at the start" << std::endl;

    const auto finish = [&]
    {
        d.wav.reset();
        _pclose (d.video);
        std::cout << d.frames << " frames, " << d.frames / fps << " s" << std::endl;
        const auto cmd = "\"\"" + ffmpeg + "\" -y -loglevel error -i \"" + silent.getFullPathName() + "\" -i \"" + wavFile.getFullPathName()
                         + "\" -c:v copy -c:a aac -b:a 256k -movflags +faststart -shortest \"" + out + "\"\"";
        return std::system (cmd.toRawUTF8());
    };
    const bool quick = argc > 7;
    if (quick)
    {
        juce::String error;
        d.songGain = d.songTarget = 0;
        if (! d.proc.loadSongFolder (juce::File (juce::String (argv[7])), error)) { std::cout << "FAILED: " << error << std::endl; return 1; }
    }
    else
    {
    // ---- 0. title
    d.speak ("00");
    d.songPos = (int) (rate * juce::SystemStats::getEnvironmentVariable ("ALIENCOVERS_DEMO_INTRO", "1").getDoubleValue());
    d.say ("1. Drop in a song", "MP3, WAV or FLAC, straight onto the start screen.");
    d.card ("ALIENCOVERS", { "Split a song. Swap the sounds. Make it yours.", "How to use it, with \"" + name + "\"" }, 5.0, false, true);
    d.speak ("01");

    // ---- 1. drop the song
    d.mouse = { 1390, 660 }; d.dragging = name + songFile.getFileExtension();
    d.hold (0.6);
    const juce::StringArray files { source.getFullPathName() };
    d.moveTo ({ 900, 560 }, 0.6);
    d.app->fileDragEnter (files, 0, 0);
    d.moveTo ({ 540, 470 }, 1.0);
    d.hold (0.3);
    d.ripple = 0; d.dragging = {};
    d.app->fileDragExit (files);
    d.app->filesDropped (files, 540, 470);
    for (int i = 0; i < 6; ++i) d.pump();

    // ---- 2. the real analysis, sped up
    d.say ("2. Let it work", "It finds the tempo and key, splits the stems and writes MIDI for each part. No NVIDIA card? It uses your processor.", "SPED UP");
    d.songTarget = 0.45f; d.showMouse = false;
    d.finishLine (0.1);
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    std::vector<juce::MemoryBlock> stills;   // twice a second, played back as six seconds
    double next = t0;
    while (d.proc.engineBusy.load() && juce::Time::getMillisecondCounterHiRes() - t0 < 900000)
    {
        juce::MemoryOutputStream os;
        juce::PNGImageFormat jpeg;
        d.captionAge = stills.empty() ? 0.0f : 1.0f;
        jpeg.writeImageToStream (d.compose(), os);
        stills.push_back (os.getMemoryBlock());
        next += 500;
        while (d.proc.engineBusy.load() && juce::Time::getMillisecondCounterHiRes() < next) d.pump();
    }
    d.speak ("02");
    for (int i = 0; i < 7 * fps && ! stills.empty(); ++i)
    {
        const auto& m = stills[juce::jmin (stills.size() - 1, stills.size() * (size_t) i / (7 * fps))];
        d.sound();
        d.write (juce::ImageFileFormat::loadFrom (m.getData(), m.getSize()).convertedToFormat (juce::Image::ARGB));
    }

    std::cout << "analysis took " << (int) ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000) << " s, frame " << d.frames << std::endl;
    }
    for (int i = 0; i < 10; ++i) d.pump();
    auto song = d.proc.getSong();
    if (song == nullptr) { std::cout << "FAILED: no song. " << d.proc.engineStatus << std::endl; return 1; }
    for (auto& t : song->tracks) std::cout << "  " << t->name << " " << t->notes.size() << std::endl;

    auto seekBar = [&] (double seconds) { d.proc.seek (song->snapToBeats (seconds, 4.0)); };

    if (! quick)
    {
    // ---- 3. the result
    d.songTarget = 0; d.showMouse = true; d.mouse = { 700, 500 };
    d.say ("3. Every part becomes a track", "This is the MIDI version, played by the built-in instruments. Tempo and key are at the top left.");
    d.speak ("03");
    // the scenes play around this moment (in seconds): choose a full part of the song
    const double full = juce::SystemStats::getEnvironmentVariable ("ALIENCOVERS_DEMO_AT", "27").getDoubleValue();
    seekBar (juce::jmax (13.0, full - 14.0));
    d.click (d.button ("Play"));
    d.moveTo ({ 150, 78 }, 0.9);
    d.finishLine (2.6);

    // ---- 4. A/B with the stems
    d.say ("4. Compare it with the original", "HEAR: STEMS plays the separated recording. MIDI plays your version.");
    d.speak ("04");
    d.click (d.button ("STEMS"));
    d.finishLine (2.2);
    d.click (d.button ("MIDI"), 0.4);
    d.hold (0.8);

    }
    else d.proc.play();

    // ---- 5. quantize, before and after on the same bars
    d.say ("5. Tighten the timing", "BEFORE: the raw MIDI, as played.");
    const int zooms = 5 + juce::jmax (0, juce::roundToInt (std::log2 (song->duration / 90.0) * 2.0));   // about four bars on screen
    for (int i = 0; i < zooms; ++i) d.click (d.button ("+"), i == 0 ? 0.6 : 0.08);
    d.speak ("05");
    const double part = juce::SystemStats::getEnvironmentVariable ("ALIENCOVERS_DEMO_AT", "27").getDoubleValue();
    seekBar (part);
    d.finishLine (3.2);
    d.say ("5. Tighten the timing", "Press QUANTIZE and drag until it feels right: all tracks or just one.");
    d.click (d.button ("QUANTIZE"), 0.5);
    d.hold (0.5);
    auto* strength = dynamic_cast<juce::Slider*> (d.find (*d.ed, [] (juce::Component& c) { return c.getName() == "Quantize strength" && c.isShowing(); }));
    if (strength == nullptr) std::cout << "MISSING quantize slider" << std::endl;
    else
    {
        // drag the slider's handle up to 100 %
        const auto bar = d.ed->getLocalArea (strength, strength->getLocalBounds().withTrimmedRight (58)).toFloat().reduced (8, 0);
        d.moveTo ({ bar.getX(), bar.getCentreY() }, 0.5);
        d.ripple = 0;
        for (int k = 1; k <= 45; ++k)
        {
            const float x = (float) k / 45.0f, e = x * x * (3 - 2 * x);
            d.mouse = { bar.getX() + bar.getWidth() * e, bar.getCentreY() };
            strength->setValue (100.0 * e, juce::sendNotificationSync);
            d.frame();
        }
        d.hold (0.6);
        d.click (d.button ("DONE"), 0.4);
    }
    double off = 0; int count = 0;
    for (auto& t : d.proc.getSong()->tracks) for (auto& n : t->notes) { off = juce::jmax (off, std::abs (n.start - song->snapToBeats (n.start, 0.25))); ++count; }
    std::cout << "after QUANTIZE: " << count << " notes, furthest from the beat " << off * 1000 << " ms" << std::endl;
    d.say ("5. Tighten the timing", "AFTER: every note starts on the song's own beat.");
    d.speak ("06");
    seekBar (part);
    d.finishLine (3.4);
    if (quick) return finish();
    d.click (d.button ("FIT"), 0.4);

    // ---- 6. new sound
    d.say ("6. Swap any sound", "Click a track, then pick an instrument, load your own sample, or use a VST3 plugin.");
    d.speak ("07");
    const int keys = d.track (d.proc.getSong()->trackIndex ("Synth Melody") >= 0 ? "Synth Melody" : "Keys & Synths");
    d.click (d.header (keys));
    d.app->selectTrack (keys);
    d.hold (0.6);
    auto* box = dynamic_cast<juce::ComboBox*> (d.find (*d.ed, [] (juce::Component& c)
    {
        auto* b = dynamic_cast<juce::ComboBox*> (&c);
        if (b == nullptr) return false;
        for (int i = 0; i < b->getNumItems(); ++i) if (b->getItemText (i) == "Strings") return true;
        return false;
    }));
    for (auto* sound : { "EDM Pluck", "Brass", "Mallets" })
    {
        if (box == nullptr) { std::cout << "MISSING instrument box" << std::endl; break; }
        int id = 0;
        for (int i = 0; i < box->getNumItems(); ++i) if (box->getItemText (i).containsIgnoreCase (sound)) { id = box->getItemId (i); break; }
        if (id == 0) { juce::String all; for (int i = 0; i < box->getNumItems(); ++i) all << box->getItemText (i) << ", "; std::cout << "no sound " << sound << ": " << all << std::endl; continue; }
        d.click (box, 0.6);
        box->setSelectedId (id, juce::sendNotificationSync);
        d.hold (2.0);
    }

    // ---- 7. tempo and key, with the real vocal
    d.finishLine (0.1);
    d.say ("7. Change the tempo and key", "Un-mute the vocal stem and turn TEMPO and KEY. The singer follows too.");
    const int vox = d.track ("Vocals (stem)");
    seekBar (part);
    d.app->selectTrack (vox);
    d.hold (0.4);
    if (auto* h = d.header (vox)) d.click (d.button ("M", h));
    if (song->tracks[(size_t) vox]->mute.load()) std::cout << "MISSING: vocal still muted" << std::endl;

    d.speak ("08");
    d.finishLine (0.5);
    if (auto* s = d.knob ("TEMPO")) d.turn (s, 0.84, 1.6);
    d.hold (2.4);
    if (auto* s = d.knob ("KEY")) d.turn (s, 3, 1.4);
    d.hold (3.2);

    // ---- 8. piano roll
    d.say ("8. Fix the notes", "Double-click a track to open the EDITOR. Draw, move, stretch and delete notes.");
    d.speak ("09");
    d.app->selectTrack (d.track ("Bass"));
    d.click (d.button ("EDITOR"));
    d.finishLine (2.0);

    // ---- 9. mixer
    d.speak ("10");
    d.say ("9. Mix it", "Volume, pan, sidechain ducking, and slots for the VST3 effects you already own.");
    d.click (d.button ("MIXER"));
    d.hold (0.8);
    auto faders = d.sliders (juce::Slider::LinearVertical);
    if (faders.size() > 5) { d.turn (faders[4], 1.15, 0.9); d.turn (faders[1], 0.55, 0.9); }
    d.hold (1.4);

    // ---- 10. pads: the song's own drums and the singer rest, so the kit can be heard
    for (auto& tr : d.proc.getSong()->tracks)
        if (tr->isDrums || tr->name == "Vocals (stem)") tr->mute = true;
    d.speak ("11");
    d.say ("10. Record your own parts", "Press REC and play the drum pads, the keys, a MIDI keyboard or a microphone.");
    d.click (d.button ("ARRANGE"), 0.6);
    d.click (d.button ("PADS"), 0.6);
    d.click (d.button ("Record"), 0.5);
    auto* pads = d.find (*d.ed, [] (juce::Component& c) { return juce::String (typeid (c).name()).contains ("PadsPanel"); });
    if (pads == nullptr) std::cout << "MISSING pads" << std::endl;
    else
    {
        // a simple beat on the grid: kick, hat, snare, hat with a clap (pads: bottom row 12-15, hats 8)
        int lastStep = -1;
        const int pattern[8] = { 12, 8, 13, 8, 12, 12, 13, 9 };
        d.everyFrame = [&]
        {
            const int step = (int) std::floor (song->beatAt (d.proc.getPosition()) * 2.0 + 0.05);
            if (step == lastStep) return;
            lastStep = step;
            const int pad = pattern[((step % 8) + 8) % 8];
            // same geometry as the panel: 4 x 4 pads on its left side
            juce::Rectangle<int> hit;
            for (int x = 4; x < pads->getWidth() && hit.isEmpty(); x += 4) juce::ignoreUnused (x);
            const float px = (float) pads->getWidth() * (0.075f + 0.15f * (float) (pad % 4)), py = (float) pads->getHeight() * (0.12f + 0.25f * (float) (pad / 4));
            const juce::Point<float> local (px, py);
            d.mouse = d.ed->getLocalPoint (pads, local);
            d.ripple = 0;
            const auto now = juce::Time::getCurrentTime();
            juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), local, juce::ModifierKeys::leftButtonModifier, 1.0f, 0, 0, 0, 0, pads, pads, now, local, now, 1, false);
            pads->mouseDown (e);
        };
        d.hold (5.0);
        d.everyFrame = nullptr;
        std::cout << "recorded " << d.proc.recordedNotes.load() << " pad hits" << std::endl;
    }
    d.click (d.button ("Record"), 0.5);
    if (! d.proc.isPlaying()) d.click (d.button ("Play"), 0.3);
    for (auto& t : d.proc.getSong()->tracks) if (t->name.containsIgnoreCase ("pad")) std::cout << "  " << t->name << " " << t->notes.size() << std::endl;
    d.hold (0.6);

    // ---- 11. export
    d.speak ("12");
    d.say ("11. Export", "Save the song, one file per track, the original stems, or MIDI for another DAW.");
    if (auto* b = d.button ("EXPORT SONG")) { d.moveTo (*b); d.ripple = 0; d.hold (1.1); }
    if (auto* b = d.button ("EXPORT STEMS")) { d.moveTo (*b, 0.5); d.hold (0.8); }
    if (auto* b = d.button ("EXPORT MIDI")) { d.moveTo (*b, 0.5); d.hold (1.0); }

    d.finishLine (0.1);
    d.showMouse = false;
    d.appTarget = 0.6f;
    d.speak ("13");
    for (int i = 0; i < 1; ++i) d.card ("ALIENCOVERS", { "Free and open source for Windows. No NVIDIA card needed.", "Press F1 in the app for the full guide." }, 3.6, true, false);
    for (int i = 0; i < 36; ++i) { d.appTarget = 0.6f * (1.0f - (float) i / 34.0f); d.card ("ALIENCOVERS", { "Free and open source for Windows. No NVIDIA card needed.", "Press F1 in the app for the full guide." }, 1.0 / fps, false, false); }

    return finish();
}
