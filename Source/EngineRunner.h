#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <functional>

// For texts and small differences; whole blocks use #if JUCE_MAC.
#if JUCE_MAC
inline constexpr bool onMac = true;
#else
inline constexpr bool onMac = false;
#endif

// Runs the analysis engine (stems + MIDI) as a separate process so heavy ML work never touches
// the DAW's audio thread or memory. Callbacks are delivered on the message thread.
class EngineRunner : private juce::Thread
{
public:
    struct Options
    {
        juce::String model = "htdemucs_6s";  // or "htdemucs" (faster, 4 stems)
        double quantize = 0.0;               // 0..1 grid snap strength
        juce::File stemsFrom;                // a project whose stems are reused: only the MIDI is made again
        juce::String device = "auto";
    };

    std::function<void (float, const juce::String&)> onProgress;
    std::function<void (const juce::File& songFolder)> onFinished;
    std::function<void (const juce::String& error)> onFailed;

    EngineRunner();
    ~EngineRunner() override;

    bool isBusy() const { return isThreadRunning(); }
    void start (const juce::File& audioFile, const juce::File& outputFolder, const Options&);
    // Rebuild an analysed project as a new arrangement in another style (engine --arrange).
    void startArrange (const juce::File& projectFolder, const juce::File& outputFolder,
                       const juce::String& style, double bpm, const juce::String& device = "auto");
    // Run another script that lives next to the engine script (e.g. aliencovers_voice.py) with the
    // same progress protocol. Needs the Python engine (not the packaged .exe).
    void startScript (const juce::String& scriptName, const juce::StringArray& args, const juce::File& resultFolder);
    void cancel();

    // Command used to launch the engine ({exe} or {python, script}); empty if none was found.
    static juce::StringArray findEngineCommand (juce::String& description);
    static juce::File songsFolder();
    static juce::File dataFolder();      // where the installer puts the engine
    static juce::File findInstaller();   // "Install AI Engine.bat" (.command on a Mac) of this copy of the app; File() if missing
    static bool runInstaller();          // opens it in a window of its own

private:
    void run() override;
    void handleLine (const juce::String& line);
    void post (std::function<void()> fn);

    std::shared_ptr<int> alive = std::make_shared<int> (0);

    juce::StringArray command;
    juce::File songFolder;
    juce::ChildProcess process;
    juce::CriticalSection processLock;
    bool gotResult = false;
    juce::String lastError;
};
