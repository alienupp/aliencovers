#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "Song.h"

// Hosting of third-party VST3 plugins (insert effects and instruments). Message thread only.
class PluginHost
{
public:
    PluginHost();
    ~PluginHost();

    // .vst3 files / bundles in the standard VST3 folders (cached after the first call).
    const juce::Array<juce::File>& installedPlugins (bool rescan = false);
    // The plugin types inside one .vst3 (shells such as Waves hold many). Loads the module.
    juce::Array<juce::PluginDescription> typesIn (const juce::File& vst3);

    // Creates an instance with a stereo layout (and a stereo sidechain input when the effect has one).
    // The caller prepares it (CoverPlayer::preparePlugin) before the audio thread sees it.
    std::unique_ptr<juce::AudioPluginInstance> create (const juce::PluginDescription&, double sampleRate, int blockSize,
                                                       bool asInstrument, juce::String& error);

    juce::ValueTree saveSlot (const PluginSlot&) const;   // PLUGIN node: description + state + bypass
    std::unique_ptr<PluginSlot> restoreSlot (const juce::ValueTree&, double sampleRate, int blockSize,
                                             bool asInstrument, juce::String& error);

    void showEditor (juce::AudioPluginInstance&, const juce::String& title);
    void closeEditor (const juce::AudioProcessor*);
    void closeEditorsFor (const Track&);
    void closeEditorsFor (const Song&);
    void closeAll();

private:
    class Window;
    juce::AudioPluginFormatManager formats;
    juce::Array<juce::File> installed;
    bool scanned = false;
    juce::OwnedArray<Window> windows;
};
