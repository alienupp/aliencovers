#include "StandaloneApp.h"
#include "Language.h"

#ifndef JucePlugin_Build_Standalone
 #define JucePlugin_Build_Standalone 0
#endif

#if JucePlugin_Build_Standalone
 #include <juce_audio_devices/juce_audio_devices.h>
 #include <juce_audio_utils/juce_audio_utils.h>
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

static juce::StandalonePluginHolder* holder()
{
    return juce::JUCEApplicationBase::isStandaloneApp() ? juce::StandalonePluginHolder::getInstance() : nullptr;
}

bool standalone::available() { return holder() != nullptr; }
void standalone::showAudioSettings() { if (auto* h = holder()) h->showAudioSettingsDialog(); }

standalone::Output standalone::output()
{
    auto* h = holder();
    if (h == nullptr) return { true, TRANS ("Speakers") };
    auto* d = h->deviceManager.getCurrentAudioDevice();
    if (d == nullptr || ! d->isOpen() || d->getActiveOutputChannels().countNumberOfSetBits() == 0) return { false, TRANS ("No output") };
    const auto name = h->deviceManager.getAudioDeviceSetup().outputDeviceName;
    return { true, name.isNotEmpty() ? name : d->getName() };
}

void standalone::showAudioMenu (juce::Component& target, std::function<void()> changed)
{
    auto* h = holder();
    if (h == nullptr) return;
    auto& dm = h->deviceManager;
    auto apply = [&dm, h, changed] (std::function<void (juce::AudioDeviceManager::AudioDeviceSetup&)> edit)
    {
        auto setup = dm.getAudioDeviceSetup();
        const auto before = setup;
        edit (setup);
        const auto err = dm.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty())
        {
            dm.setAudioDeviceSetup (before, true);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AlienCovers", TRANS ("That device could not be opened.") + "\n\n" + err);
        }
        h->saveAudioDeviceState();
        if (changed) changed();
    };

    juce::PopupMenu m;
    const auto setup = dm.getAudioDeviceSetup();
    auto* type = dm.getCurrentDeviceTypeObject();
    auto* device = dm.getCurrentAudioDevice();
    if (type != nullptr)
    {
        type->scanForDevices();
        m.addSectionHeader (TRANS ("Play through"));
        for (auto& n : type->getDeviceNames (false))
            m.addItem (n, true, output().ok && n == setup.outputDeviceName, [apply, n] { apply ([n] (auto& s) { s.outputDeviceName = n; s.useDefaultOutputChannels = true; }); });
        if (type->hasSeparateInputsAndOutputs())
        {
            juce::PopupMenu in;
            in.addItem (TRANS ("None"), true, setup.inputDeviceName.isEmpty(), [apply] { apply ([] (auto& s) { s.inputDeviceName = {}; }); });
            for (auto& n : type->getDeviceNames (true))
                in.addItem (n, true, n == setup.inputDeviceName, [apply, n] { apply ([n] (auto& s) { s.inputDeviceName = n; s.useDefaultInputChannels = true; }); });
            m.addSeparator();
            m.addSubMenu (TRANS ("Record from (microphone)"), in);
        }
    }
    if (device != nullptr)
    {
        juce::PopupMenu buf;
        const double sr = juce::jmax (1.0, device->getCurrentSampleRate());
        for (int n : device->getAvailableBufferSizes())
            if (n >= 64 && n <= 2048)
                buf.addItem (ac::trf ("%1 ms  (%2 samples)", juce::String (n * 1000.0 / sr, 1), n), true, n == device->getCurrentBufferSizeSamples(),
                             [apply, n] { apply ([n] (auto& s) { s.bufferSize = n; }); });
        m.addSubMenu (TRANS ("Delay (lower = pads and keys feel faster)"), buf, buf.getNumItems() > 0);
    }
    juce::PopupMenu keys;
    for (auto& d : juce::MidiInput::getAvailableDevices())
    {
        const bool on = dm.isMidiInputDeviceEnabled (d.identifier);
        keys.addItem (d.name, true, on, [&dm, h, id = d.identifier, on] { dm.setMidiInputDeviceEnabled (id, ! on); h->saveAudioDeviceState(); });
    }
    if (keys.getNumItems() == 0) keys.addItem (TRANS ("No MIDI keyboard found"), false, false, nullptr);
    m.addSubMenu (TRANS ("MIDI keyboards"), keys);
    m.addSeparator();
    m.addItem (TRANS ("Play a test sound"), device != nullptr, false, [&dm] { dm.playTestSound(); });
    m.addItem (TRANS ("All audio and MIDI settings..."), [] { showAudioSettings(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
}

void standalone::polishWindow (juce::Component& editor, int minWidth, int minHeight)
{
    auto* h = holder();
    auto* window = editor.findParentComponentOfClass<juce::DocumentWindow>();
    if (h == nullptr || window == nullptr) return;

    h->getMuteInputValue().setValue (false);   // the input only reaches the speakers while MONITOR is on, which always starts off
    for (auto* c : window->getChildren())
        if (auto* b = dynamic_cast<juce::TextButton*> (c); b != nullptr && b->getButtonText() == "Options")
            b->setVisible (false);             // FILE > Audio and MIDI settings replaces it
    window->setUsingNativeTitleBar (true);
    window->setTitleBarButtonsRequired (juce::DocumentWindow::allButtons, false);

    const int titleBar = 34;
    auto& desktop = juce::Desktop::getInstance();
    if (auto* display = desktop.getDisplays().getDisplayForRect (window->getBounds()))
    {
        auto area = display->userArea;
        const float fit = juce::jmin ((float) area.getWidth() / (float) minWidth, (float) area.getHeight() / (float) (minHeight + titleBar));
        if (fit < 1.0f)
        {
            desktop.setGlobalScaleFactor (fit);
            area = desktop.getDisplays().getDisplayForRect (window->getBounds())->userArea;
        }
        editor.setSize (juce::jlimit (minWidth, juce::jmax (minWidth, area.getWidth()), editor.getWidth()),
                        juce::jlimit (minHeight, juce::jmax (minHeight, area.getHeight() - titleBar), editor.getHeight()));
        auto b = window->getBounds();
        if (! area.contains (b))
            window->setTopLeftPosition (juce::jlimit (area.getX(), juce::jmax (area.getX(), area.getRight() - b.getWidth()), b.getX()),
                                        juce::jlimit (area.getY() + titleBar, juce::jmax (area.getY() + titleBar, area.getBottom() - b.getHeight()), b.getY()));
    }
}

double standalone::prepareForRecording()
{
    auto* h = holder();
    if (h == nullptr) return 0;
    h->getMuteInputValue().setValue (false);
    if (auto* d = h->deviceManager.getCurrentAudioDevice())
        if (d->getCurrentSampleRate() > 0)
            return (d->getInputLatencyInSamples() + d->getOutputLatencyInSamples()) / d->getCurrentSampleRate();
    return 0;
}
#else
bool standalone::available() { return false; }
standalone::Output standalone::output() { return { true, TRANS ("Speakers") }; }
void standalone::showAudioMenu (juce::Component&, std::function<void()>) {}
void standalone::showAudioSettings() {}
void standalone::polishWindow (juce::Component&, int, int) {}
double standalone::prepareForRecording() { return 0; }
#endif
