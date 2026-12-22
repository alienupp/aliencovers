#include "DrumSamples.h"
#include "BinaryData.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace
{
struct Bank
{
    std::map<juce::String, SamplePtr> files;
    std::array<std::array<const SampleData*, 128>, 4> kits {};

    Bank()
    {
        juce::FlacAudioFormat flac;
        for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        {
            const char* id = BinaryData::namedResourceList[i];
            const juce::String name (BinaryData::getNamedResourceOriginalFilename (id));
            if (! name.endsWith (".flac")) continue;
            int size = 0;
            const char* data = BinaryData::getNamedResource (id, size);
            std::unique_ptr<juce::AudioFormatReader> r (flac.createReaderFor (new juce::MemoryInputStream (data, (size_t) size, false), true));
            if (r == nullptr) { jassertfalse; continue; }
            auto s = std::make_shared<SampleData>();
            s->sampleRate = r->sampleRate;
            s->builtInDrum = true;
            s->buffer.setSize ((int) r->numChannels, (int) r->lengthInSamples + 1);   // (+1: the player interpolates)
            s->buffer.clear();
            r->read (&s->buffer, 0, (int) r->lengthInSamples, 0, true, true);
            files[name.upToLastOccurrenceOf (".", false, false)] = s;
        }

        // A kit uses its own sound, else the shared percussion, else the studio kit (toms).
        static const char* names[] = { "studio", "k808", "dembow", "edm" };
        for (size_t k = 0; k < kits.size(); ++k)
            for (int n = 0; n < 128; ++n)
            {
                int note = n;
                switch (n)   // GM variants of the same drum
                {
                    case 35: note = 36; break;    case 40: note = 38; break;    case 44: note = 42; break;
                    case 52: case 55: case 57: note = 49; break;                case 59: note = 51; break;
                    default: break;
                }
                for (auto* prefix : { names[k], "perc", "studio" })
                    if (auto it = files.find (juce::String (prefix) + "_" + juce::String (note)); it != files.end())
                    {
                        kits[k][(size_t) n] = it->second.get();
                        break;
                    }
            }
    }
};

const Bank& bank() { static const Bank b; return b; }
}

void drums::load() { bank(); }

const SampleData* drums::sample (Instrument kit, int note)
{
    if (! isDrumKit (kit) || note < 0 || note > 127) return nullptr;
    return bank().kits[(size_t) kit - (size_t) Instrument::DrumKit][(size_t) note];
}
