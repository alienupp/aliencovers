#include "EngineRunner.h"
#include "Language.h"

#if JUCE_WINDOWS
extern "C" __declspec (dllimport) unsigned long __stdcall GetModuleFileNameW (void*, wchar_t*, unsigned long);
#endif

namespace
{
juce::File thisModuleFile()
{
   #if JUCE_WINDOWS
    wchar_t buf[2048] = {};
    GetModuleFileNameW (juce::Process::getCurrentModuleInstanceHandle(), buf, 2048);
    return juce::File (juce::String (buf));
   #else
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile);
   #endif
}
} // namespace

EngineRunner::EngineRunner() : juce::Thread ("AlienCovers engine") {}

EngineRunner::~EngineRunner()
{
    alive.reset();   // drop any callbacks still queued on the message thread
    cancel();
}

void EngineRunner::post (std::function<void()> fn)
{
    juce::MessageManager::callAsync ([w = std::weak_ptr<int> (alive), fn = std::move (fn)]
    {
        if (w.lock() != nullptr) fn();
    });
}

juce::File EngineRunner::songsFolder()
{
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("ALIENCOVERS_SONGS_DIR", {}); juce::File::isAbsolutePath (dir))
        return juce::File (dir);   // tests and demo recordings
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("AlienCovers").getChildFile ("Songs");
}

#if JUCE_MAC
static const char* const installerName = "Install AI Engine.command";
#else
static const char* const installerName = "Install AI Engine.bat";
#endif

juce::File EngineRunner::dataFolder()
{
   #if JUCE_WINDOWS
    juce::String local = juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {});
    if (local.isEmpty())
        local = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("AppData\\Local").getFullPathName();
    return juce::File (local).getChildFile ("AlienCovers");
   #else
    return juce::File ("~/Library/Application Support/AlienCovers");
   #endif
}

bool EngineRunner::runInstaller()
{
    const auto installer = findInstaller();
    if (installer == juce::File()) return false;
   #if JUCE_MAC
    // macOS refuses to open a script that came with a download, and may run the app from a temporary
    // place that disappears with it. Fresh copies of the installer's own files have neither problem.
    const auto setup = dataFolder().getChildFile ("setup");
    setup.getChildFile ("Engine").createDirectory();
    const auto fresh = [] (const juce::File& from, const juce::File& to)
    {
        juce::MemoryBlock data;
        to.deleteFile();
        return from.loadFileAsData (data) && to.replaceWithData (data.getData(), data.getSize());
    };
    for (auto& f : installer.getSiblingFile ("Engine").findChildFiles (juce::File::findFiles, false, "*.py;*.txt;*.sh"))
        if (! fresh (f, setup.getChildFile ("Engine").getChildFile (f.getFileName()))) return false;
    const auto script = setup.getChildFile (installerName);
    return fresh (installer, script) && script.setExecutePermission (true) && script.startAsProcess();   // opens in Terminal
   #else
    return installer.startAsProcess();
   #endif
}

juce::File EngineRunner::findInstaller()
{
    auto dir = thisModuleFile().getParentDirectory();
    for (int up = 0; up < 5 && dir.exists(); ++up, dir = dir.getParentDirectory())
    {
        if (auto f = dir.getChildFile (installerName); f.existsAsFile()) return f;
        if (auto f = dir.getChildFile ("Resources").getChildFile (installerName); onMac && f.existsAsFile()) return f;   // inside the app or plugin
    }
   #ifdef ALIENCOVERS_DEV_ENGINE_DIR
    if (auto f = juce::File (juce::String (ALIENCOVERS_DEV_ENGINE_DIR)).getSiblingFile ("package").getChildFile (installerName); f.existsAsFile()) return f;
   #endif
    return {};
}

juce::StringArray EngineRunner::findEngineCommand (juce::String& description)
{
   #if JUCE_WINDOWS
    // 1. Packaged engine (PyInstaller build) next to the plugin/app, or a few folders up
    //    (a VST3 bundle nests the DLL in Contents/x86_64-win).
    auto dir = thisModuleFile().getParentDirectory();
    for (int up = 0; up < 4 && dir.exists(); ++up, dir = dir.getParentDirectory())
    {
        for (auto sub : { "AlienCoversEngine", "Resources/AlienCoversEngine" })
        {
            auto exe = dir.getChildFile (sub).getChildFile ("aliencovers_engine.exe");
            if (exe.existsAsFile()) { description = exe.getFullPathName(); return { exe.getFullPathName() }; }
        }
    }

    auto shared = juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory)
                      .getChildFile ("AlienCovers/AlienCoversEngine/aliencovers_engine.exe");
    if (shared.existsAsFile()) { description = shared.getFullPathName(); return { shared.getFullPathName() }; }

   #endif

    // 2. Runtime installed by engine/setup_engine.ps1 or .sh: venv + script in dataFolder().
    //    In a dev build, prefer the script from the source tree so edits apply immediately.
    auto root = dataFolder();
    auto py = root.getChildFile (onMac ? "venv/bin/python3" : "venv/Scripts/python.exe");
    auto script = root.getChildFile ("aliencovers_engine.py");
   #ifdef ALIENCOVERS_DEV_ENGINE_DIR
    const auto devScript = juce::File (juce::String (ALIENCOVERS_DEV_ENGINE_DIR)).getChildFile ("aliencovers_engine.py");
   #endif
    // The installer copies the script last, so it also marks a finished installation. The copy of the
    // script that came with this app is preferred: after an update it is the newer one.
    const bool installed = script.existsAsFile();
    if (const auto bat = findInstaller(); installed && bat != juce::File())
        if (auto own = bat.getSiblingFile ("Engine").getChildFile ("aliencovers_engine.py"); own.existsAsFile()) script = own;
   #ifdef ALIENCOVERS_DEV_ENGINE_DIR
    if (devScript.existsAsFile()) script = devScript;
   #endif
    if (py.existsAsFile() && installed)
    {
        description = "Python engine: " + script.getFullPathName();
        return { py.getFullPathName(), "-u", script.getFullPathName() };
    }

    description = TRANS ("The AI analysis engine isn't installed yet.") + "\n\n" + (onMac ? TRANS ("Choose FILE > Install the AI engine, then try again.") : TRANS ("Run \"Install AI Engine.bat\" (in the AlienCovers folder) once, then try again.")) +
                  "\n\n" + TRANS ("Looked for:") + "\n  " + py.getFullPathName() + "  " + (py.existsAsFile() ? TRANS ("(found)") : TRANS ("(missing)"))
                  + "\n  " + script.getFullPathName() + "  " + (script.existsAsFile() ? TRANS ("(found)") : TRANS ("(missing)"));
    return {};
}

void EngineRunner::start (const juce::File& audioFile, const juce::File& outputFolder, const Options& o)
{
    cancel();

    juce::String desc;
    command = findEngineCommand (desc);
    if (command.isEmpty())
    {
        if (onFailed) onFailed (desc);
        return;
    }

    songFolder = outputFolder;
    songFolder.createDirectory();
    command.addArray ({ audioFile.getFullPathName(), "--out", songFolder.getFullPathName(),
                        "--model", o.model, "--quantize", juce::String (o.quantize, 2), "--device", o.device });
    if (o.stemsFrom != juce::File()) command.addArray ({ "--stems-from", o.stemsFrom.getFullPathName() });
    gotResult = false;
    lastError = {};
    startThread();
}

void EngineRunner::startArrange (const juce::File& projectFolder, const juce::File& outputFolder,
                                 const juce::String& style, double bpm, const juce::String& device)
{
    cancel();

    juce::String desc;
    command = findEngineCommand (desc);
    if (command.isEmpty())
    {
        if (onFailed) onFailed (desc);
        return;
    }

    songFolder = outputFolder;
    songFolder.createDirectory();
    command.addArray ({ "--arrange", projectFolder.getFullPathName(), "--style", style,
                        "--bpm", juce::String (bpm, 2), "--out", songFolder.getFullPathName(), "--device", device });
    gotResult = false;
    lastError = {};
    startThread();
}

void EngineRunner::startScript (const juce::String& scriptName, const juce::StringArray& args, const juce::File& resultFolder)
{
    cancel();
    juce::String desc;
    command = findEngineCommand (desc);
    if (command.isEmpty()) { if (onFailed) onFailed (desc); return; }
    const auto script = juce::File (command[command.size() - 1]).getSiblingFile (scriptName);
    if (command.size() < 3 || ! script.existsAsFile())
    {
        if (onFailed) onFailed (TRANS ("The AI voice part isn't installed. Choose FILE > Reinstall or update the AI engine."));
        return;
    }
    command.set (command.size() - 1, script.getFullPathName());
    command.addArray (args);
    songFolder = resultFolder;
    gotResult = false;
    lastError = {};
    startThread();
}

void EngineRunner::cancel()
{
    signalThreadShouldExit();
    {
        const juce::ScopedLock sl (processLock);
        if (process.isRunning()) process.kill();
    }
    stopThread (5000);
}

void EngineRunner::handleLine (const juce::String& raw)
{
    const auto line = raw.trim();
    if (line.isEmpty()) return;

    if (line.startsWith ("PROGRESS "))
    {
        auto rest = line.fromFirstOccurrenceOf ("PROGRESS ", false, false);
        const float frac = rest.upToFirstOccurrenceOf (" ", false, false).getFloatValue();
        const auto msg = rest.fromFirstOccurrenceOf (" ", false, false);
        if (onProgress) post ([this, frac, msg] { if (onProgress) onProgress (frac, msg); });
    }
    else if (line.startsWith ("DONE "))
    {
        gotResult = true;
        const auto folder = juce::File (line.fromFirstOccurrenceOf ("DONE ", false, false).trim()).getParentDirectory();
        post ([this, folder] { if (onFinished) onFinished (folder); });
    }
    else if (line.startsWith ("ERROR "))
    {
        gotResult = true;
        const auto err = line.fromFirstOccurrenceOf ("ERROR ", false, false);
        post ([this, err] { if (onFailed) onFailed (err); });
    }
    else
    {
        lastError = line;   // keep the last stderr line for unexpected crashes
    }
}

void EngineRunner::run()
{
    {
        const juce::ScopedLock sl (processLock);
        if (! process.start (command, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
        {
            post ([this] { if (onFailed) onFailed (TRANS ("Could not start the analysis engine.")); });
            return;
        }
    }

    juce::MemoryBlock pending;
    char c = 0;
    // Read byte-wise: ChildProcess::readProcessOutput blocks until the buffer is full, and we
    // want each progress line as soon as it is printed.
    while (! threadShouldExit() && process.readProcessOutput (&c, 1) == 1)
    {
        if (c == '\n' || c == '\r')
        {
            handleLine (juce::String::fromUTF8 ((const char*) pending.getData(), (int) pending.getSize()));
            pending.reset();
        }
        else pending.append (&c, 1);
    }
    if (pending.getSize() > 0)
        handleLine (juce::String::fromUTF8 ((const char*) pending.getData(), (int) pending.getSize()));

    if (threadShouldExit()) return;

    process.waitForProcessToFinish (2000);
    if (! gotResult)
    {
        const auto err = ac::trf ("Engine exited unexpectedly (code %1): %2", (int) process.getExitCode(), lastError);
        post ([this, err] { if (onFailed) onFailed (err); });
    }
}
