// AlienCoversTempo: the Tempo & Key Match workflow from the command line.
#include "../Source/TempoTools.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <iostream>

static void usage()
{
    std::cout << "AlienCoversTempo - detect BPM and key, change tempo and/or key of audio files\n\n"
                 "  AlienCoversTempo <files...> --bpm 96                 new tempo (key unchanged)\n"
                 "  AlienCoversTempo <files...> --key \"A minor\"          new key (tempo unchanged)\n"
                 "  AlienCoversTempo <files...> --semitones -2           shift the key by semitones\n"
                 "  AlienCoversTempo <files...> --match ref.mp3          use ref's tempo\n"
                 "  AlienCoversTempo <files...> --match-key ref.mp3      use ref's key\n"
                 "  AlienCoversTempo <files...> --detect                 only show BPM and key\n\n"
                 "Options (combine freely, e.g. --bpm 96 --key Gm):\n"
                 "  --from <bpm>       source BPM instead of detecting it\n"
                 "  --from-key <key>   source key instead of detecting it\n"
                 "  --out <folder>     where to write (default: next to each file)\n"
                 "  --turntable        tempo change moves the pitch too, like a record (no key options)\n"
                 "  --no-formants      don't preserve vocal formants when shifting the key\n";
}

static bool analyse (const juce::File& f, juce::AudioBuffer<float>& buf, double& sr, tempo::Analysis& an, tempo::KeyAnalysis& key)
{
    juce::String err;
    if (! tempo::loadAudio (f, buf, sr, err)) { std::cerr << err << "\n"; return false; }
    an = tempo::detectBpm (buf, sr);
    key = tempo::detectKey (buf, sr);
    return true;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    juce::Array<juce::File> files;
    double target = 0, from = 0, semis = 0;
    bool haveSemis = false;
    tempo::Key targetKey, fromKey;
    juce::File reference, keyReference, outDir;
    bool detectOnly = false, keepPitch = true, formants = true;

    for (int i = 1; i < argc; ++i)
    {
        const juce::String a (argv[i]);
        auto next = [&] { return i + 1 < argc ? juce::String (argv[++i]) : juce::String(); };
        if (a == "--bpm") target = next().getDoubleValue();
        else if (a == "--from") from = next().getDoubleValue();
        else if (a == "--key") { targetKey = tempo::parseKey (next()); if (! targetKey.valid()) { std::cerr << "Unknown key\n"; return 1; } }
        else if (a == "--from-key") fromKey = tempo::parseKey (next());
        else if (a == "--semitones") { semis = next().getDoubleValue(); haveSemis = true; }
        else if (a == "--match") reference = juce::File (next());
        else if (a == "--match-key") keyReference = juce::File (next());
        else if (a == "--out") outDir = juce::File (next());
        else if (a == "--detect") detectOnly = true;
        else if (a == "--turntable") keepPitch = false;
        else if (a == "--no-formants") formants = false;
        else if (a == "--help" || a == "-h") { usage(); return 0; }
        else files.add (juce::File (a));
    }
    if (files.isEmpty()) { usage(); return 1; }

    for (auto* ref : { &reference, &keyReference })
    {
        if (*ref == juce::File()) continue;
        juce::AudioBuffer<float> buf; double sr = 0; tempo::Analysis an; tempo::KeyAnalysis ka;
        if (! analyse (*ref, buf, sr, an, ka)) return 1;
        std::cout << "Reference " << ref->getFileName() << ": " << tempo::formatBpm (an.bpm) << " BPM, " << ka.key.name() << "\n";
        if (ref == &reference) { if (an.bpm <= 0) { std::cerr << "No tempo found in the reference\n"; return 1; } target = an.bpm; }
        else { if (! ka.key.valid()) { std::cerr << "No key found in the reference\n"; return 1; } targetKey = ka.key; }
    }
    const bool keyChange = targetKey.valid() || haveSemis;
    if (! detectOnly && target <= 0 && ! keyChange) { std::cerr << "Nothing to do: give --bpm, --key, --semitones or --match (or --detect)\n"; return 1; }
    if (! keepPitch && keyChange) { std::cerr << "--turntable can't be combined with key options\n"; return 1; }

    int failures = 0;
    for (auto& f : files)
    {
        juce::AudioBuffer<float> buf; double sr = 0; tempo::Analysis an; tempo::KeyAnalysis ka;
        if (! analyse (f, buf, sr, an, ka)) { ++failures; continue; }
        std::cout << f.getFileName() << ": " << juce::String (an.duration, 2) << " s, " << tempo::formatBpm (an.bpm) << " BPM (" << an.method
                  << "), key " << ka.key.name() << " (confidence " << juce::String (ka.confidence, 2) << ", or " << ka.runnerUp.name() << ")";
        if (detectOnly) { std::cout << "\n"; continue; }

        const double srcBpm = from > 0 ? from : an.bpm;
        const double dstBpm = target > 0 ? target : srcBpm;
        if (target > 0 && srcBpm <= 0) { std::cout << " - no tempo found; use --from\n"; ++failures; continue; }
        const auto srcKey = fromKey.valid() ? fromKey : ka.key;
        double shift = semis;
        tempo::Key outKey;
        if (targetKey.valid())
        {
            if (! srcKey.valid()) { std::cout << " - no key found; use --from-key or --semitones\n"; ++failures; continue; }
            shift = tempo::semitonesBetween (srcKey, targetKey);
            outKey = targetKey;   // the target or its relative major/minor (same notes): name it as asked
        }
        else if (haveSemis && srcKey.valid() && std::abs (semis - std::round (semis)) < 1.0e-6) outKey = tempo::transposed (srcKey, (int) semis);

        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        auto out = tempo::changeTempo (buf, sr, srcBpm > 0 ? srcBpm : 1.0, srcBpm > 0 ? dstBpm : 1.0, keepPitch, shift, formants);
        juce::String err;
        auto dest = tempo::outputFileFor (f, target > 0 ? dstBpm : 0.0, outDir == juce::File() ? f.getParentDirectory() : outDir,
                                          keyChange ? outKey : tempo::Key {});
        if (! tempo::writeWav (dest, out, sr, err)) { std::cout << "\n" << err << "\n"; ++failures; continue; }
        std::cout << "\n   -> ";
        if (target > 0) std::cout << tempo::formatBpm (dstBpm) << " BPM  ";
        if (keyChange) std::cout << (shift >= 0 ? "+" : "") << juce::String (shift, 1) << " semitones" << (outKey.valid() ? " = " + outKey.name() : juce::String()) << "  ";
        std::cout << juce::String (out.getNumSamples() / sr, 2) << " s, " << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1)
                  << " s to render\n   " << dest.getFullPathName() << "\n";
    }
    return failures == 0 ? 0 : 1;
}
