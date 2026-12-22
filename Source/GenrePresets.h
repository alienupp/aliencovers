#pragma once

#include "Song.h"

// Genre loop presets for the drum pads / sequencer.
//
// Each drum line is a step string, one char per 16th note. 16 chars = 1 bar, 32 = a 2-bar
// phrase (repeated to fill the loop):
//   'X' accent   'x' normal   'o' ghost/soft   'r' roll (two 32nd hits)   '.' rest
// Bass steps: { step, length in 16ths, semitones from the root }. The root follows the song's
// key when it has one (else C), placed in the 808 register.
struct GenrePreset
{
    struct Line { int note; const char* steps; };
    struct BassNote { int step, length, semis; };

    const char* name;
    double bpm;
    float swing;                    // 0 = straight, 0.33 = heavy shuffle (delays the off 16ths)
    Instrument kit;
    Instrument bassInstrument;
    std::vector<Line> drums;
    std::vector<BassNote> bass;     // empty = no bass line
    int bassBars = 1;               // length of the bass phrase in bars
};

inline const std::vector<GenrePreset>& genrePresets()
{
    static const std::vector<GenrePreset> presets {
        { "Dembow", 118, 0.0f, Instrument::KitDembow, Instrument::Bass808,
          { { 36, "X...x...X...x..." },
            { 38, "...x..x....x..x." },
            { 42, "x.x.x.x.x.x.x.x." },
            { 74, "x.xx.xx.x.xx.xx." },
            { 65, "..............x." },
            { 66, "......x........." } },
          { { 0, 3, 0 }, { 3, 3, 0 }, { 6, 2, 0 }, { 8, 3, 0 }, { 11, 3, 0 }, { 14, 2, 3 } } },

        { "Reggaeton", 94, 0.0f, Instrument::KitDembow, Instrument::Bass808,
          { { 36, "X...x...X...x..." },
            { 38, "...x..x....x..x." },
            { 42, "x.x.x.x.x.x.x.x." },
            { 82, "o.oxo.oxo.oxo.ox" },
            { 46, "..............x." } },
          { { 0, 3, 0 }, { 3, 3, 0 }, { 6, 4, 0 }, { 10, 2, -2 }, { 12, 4, -2 } } },

        { "Trap", 140, 0.0f, Instrument::Kit808, Instrument::Bass808,
          { { 36, "X......x..x.....X.....x...x....." },
            { 39, "........X...............X......." },
            { 42, "x.x.x.x.x.x.xrx.x.x.x.x.rrrrx.x." },
            { 46, "......................x........." } },
          { { 0, 7, 0 }, { 7, 3, 0 }, { 10, 6, 3 }, { 16, 6, 0 }, { 22, 4, -2 }, { 26, 6, -4 } }, 2 },

        { "Drill", 142, 0.0f, Instrument::Kit808, Instrument::Bass808,
          { { 36, "X.........x.....X......x...x...." },
            { 38, "........X..x............X......." },
            { 42, "x..x..x.x..x..x.x..x..x.xrx..x.." },
            { 39, "...........................o...." } },
          { { 0, 10, 0 }, { 10, 4, 1 }, { 14, 2, 3 }, { 16, 7, 0 }, { 23, 4, -2 }, { 27, 5, -5 } }, 2 },

        { "Boom Bap", 90, 0.18f, Instrument::DrumKit, Instrument::FingerBass,
          { { 36, "X......x.x......X......x..x....." },
            { 38, "....X.......X.......X.......X..o" },
            { 42, "x.x.x.x.x.x.x.x." },
            { 46, "..............x." } },
          { { 0, 6, 0 }, { 7, 2, 0 }, { 9, 6, 3 }, { 16, 6, 5 }, { 23, 3, 3 }, { 26, 6, 0 } }, 2 },

        { "Lo-Fi", 80, 0.22f, Instrument::DrumKit, Instrument::FingerBass,
          { { 36, "X.......x.x.....X......x..x....." },
            { 37, "....x.......x..." },
            { 42, "o.x.o.x.o.x.o.x." },
            { 82, "..o...o...o...o." } },
          { { 0, 8, 0 }, { 8, 8, -2 }, { 16, 8, -4 }, { 24, 8, -5 } }, 2 },

        { "House", 124, 0.0f, Instrument::KitEdm, Instrument::ReeseBass,
          { { 36, "X...X...X...X..." },
            { 39, "....x.......x..." },
            { 42, "o.o.o.o.o.o.o.o." },
            { 46, "..x...x...x...x." },
            { 82, "oxoooxoooxoooxoo" } },
          { { 2, 2, 0 }, { 6, 2, 0 }, { 10, 2, 0 }, { 14, 2, 3 } } },

        { "Techno", 130, 0.0f, Instrument::KitEdm, Instrument::ReeseBass,
          { { 36, "X...X...X...X..." },
            { 42, "..x...x...x...x." },
            { 37, "...x.....x...x.." },
            { 39, "....x.......x..." },
            { 51, "x.x.x.x.x.x.x.x." } },
          { { 2, 1, 0 }, { 3, 1, 0 }, { 6, 1, 0 }, { 7, 1, 0 }, { 10, 1, 0 }, { 11, 1, 0 }, { 14, 1, 0 }, { 15, 1, 0 } } },

        { "EDM / Future House", 126, 0.0f, Instrument::KitEdm, Instrument::SynthBass,
          { { 36, "X...X...X...X..." },
            { 39, "....X.......X..." },
            { 46, "..x...x...x...x." },
            { 42, "xxxxxxxxxxxxxxxx" } },
          { { 2, 2, 0 }, { 5, 1, 12 }, { 6, 2, 0 }, { 10, 2, 0 }, { 13, 1, 12 }, { 14, 2, 3 } } },

        { "Afrobeats", 104, 0.12f, Instrument::KitDembow, Instrument::Bass808,
          { { 36, "X.....x...x.....X.....x...x..x.." },
            { 37, "...x..x....x..x." },
            { 82, "oxoxoxoxoxoxoxox" },
            { 63, "..x.x...x..x.x.." },
            { 64, "x.......x......." },
            { 39, "........x......." } },
          { { 0, 6, 0 }, { 6, 4, 0 }, { 10, 6, 5 }, { 16, 6, 3 }, { 22, 4, 3 }, { 26, 6, 0 } }, 2 },

        { "Dancehall", 100, 0.0f, Instrument::KitDembow, Instrument::Bass808,
          { { 36, "X..x..x.X..x..x." },
            { 38, "....X.......X..." },
            { 37, "...x..x....x..x." },
            { 42, "x.x.x.x.x.x.x.x." } },
          { { 0, 3, 0 }, { 3, 3, 0 }, { 6, 2, 0 }, { 8, 3, -2 }, { 11, 5, -2 } } },

        { "Moombahton", 108, 0.0f, Instrument::KitDembow, Instrument::Bass808,
          { { 36, "X...X...X...X..." },
            { 38, "...x..x....x..x." },
            { 39, "....x.......x..." },
            { 46, "..x...x...x...x." },
            { 65, "x..x..x.....x..." } },
          { { 0, 3, 0 }, { 3, 3, 0 }, { 6, 2, 0 }, { 8, 6, 5 }, { 14, 2, 3 } } },

        { "Cumbia", 92, 0.0f, Instrument::KitDembow, Instrument::FingerBass,
          { { 36, "X.......X......." },
            { 74, "x.xxx.xxx.xxx.xx" },
            { 63, "....x..x....x..x" },
            { 64, "x.......x......." },
            { 37, "....x.......x..." } },
          { { 0, 4, 0 }, { 6, 2, 7 }, { 8, 4, 7 }, { 14, 2, 0 } } },

        { "Salsa / Clave", 180, 0.0f, Instrument::KitDembow, Instrument::FingerBass,
          { { 75, "x..x...x..x.x..." },
            { 56, "x.x.x.x.x.x.x.x." },
            { 63, "..x.x.oo..x.x.oo" },
            { 64, "......x.......x." },
            { 66, "...............X" } },
          { { 3, 4, 0 }, { 6, 2, 7 }, { 11, 4, 7 }, { 14, 2, 0 } } },
    };
    return presets;
}
