#pragma once

#include "Song.h"

// The built-in kits: rendered offline by Tools/make_drums.py and embedded as FLAC files.
namespace drums
{
void load();                                             // decodes every sound once; call off the audio thread
const SampleData* sample (Instrument kit, int note);     // nullptr: no such sound (the synth plays it instead)
}
