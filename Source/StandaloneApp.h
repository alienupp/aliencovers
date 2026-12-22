#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// Things only the standalone app has: its audio device. All are no-ops inside a DAW.
namespace standalone
{
    bool available();
    void showAudioSettings();
    struct Output { bool ok; juce::String name; };
    Output output();                                  // where the sound goes; ok = false: nowhere
    // Output, input, delay and MIDI keyboards one click away. changed: called after a new choice.
    void showAudioMenu (juce::Component& target, std::function<void()> changed);
    // Un-mutes the input (the app never sends it to the speakers unless MONITOR is on) and returns the
    // round-trip latency in seconds, so a recorded take lands where it was performed.
    double prepareForRecording();
    // Call once the editor is on screen: Windows' own title bar (with maximise) instead of the framework's,
    // no feedback warning (see above), and a window that fits small or heavily scaled displays.
    void polishWindow (juce::Component& editor, int minWidth, int minHeight);
}
