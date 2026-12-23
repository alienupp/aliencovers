#include "PluginHost.h"
#include "Language.h"

class PluginHost::Window : public juce::DocumentWindow
{
public:
    Window (PluginHost& h, juce::AudioPluginInstance& p, const juce::String& title)
        : DocumentWindow (title, juce::Colour (0xff110f1b), juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton),
          host (h), processor (p)
    {
        setUsingNativeTitleBar (true);
        juce::AudioProcessorEditor* ed = p.hasEditor() ? p.createEditorIfNeeded() : nullptr;
        if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (p);
        setContentOwned (ed, true);
        setResizable (ed->isResizable(), false);
        centreWithSize (juce::jmax (200, getWidth()), juce::jmax (100, getHeight()));
        setVisible (true);
        toFront (true);
    }

    ~Window() override { clearContentComponent(); }
    void closeButtonPressed() override { host.closeEditor (&processor); }

    PluginHost& host;
    juce::AudioProcessor& processor;
};

PluginHost::PluginHost()
{
    formats.addFormat (new juce::VST3PluginFormat());
}

PluginHost::~PluginHost() { closeAll(); }

const juce::Array<juce::File>& PluginHost::installedPlugins (bool rescan)
{
    if (scanned && ! rescan) return installed;
    scanned = true;
    installed.clear();

    std::function<void (const juce::File&, int)> scan = [&] (const juce::File& dir, int depth)
    {
        for (auto& f : dir.findChildFiles (juce::File::findFilesAndDirectories, false))
        {
            if (f.hasFileExtension ("vst3"))
            {
                if (! f.getFileName().containsIgnoreCase ("AlienCovers")) installed.addIfNotAlreadyThere (f);
            }
            else if (f.isDirectory() && depth < 4) scan (f, depth + 1);
        }
    };
   #if JUCE_MAC
    const juce::File roots[] = { juce::File ("/Library/Audio/Plug-Ins/VST3"), juce::File ("~/Library/Audio/Plug-Ins/VST3") };
   #else
    const juce::File roots[] = {
        juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("Common Files").getChildFile ("VST3"),
        juce::File (juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {})).getChildFile ("Programs").getChildFile ("Common").getChildFile ("VST3"),
    };
   #endif
    for (auto& r : roots)
        if (r.isDirectory()) scan (r, 0);

    std::sort (installed.begin(), installed.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getFileNameWithoutExtension().compareIgnoreCase (b.getFileNameWithoutExtension()) < 0;
    });
    return installed;
}

juce::Array<juce::PluginDescription> PluginHost::typesIn (const juce::File& vst3)
{
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : formats.getFormats())
        if (f->fileMightContainThisPluginType (vst3.getFullPathName()))
            f->findAllTypesForFile (found, vst3.getFullPathName());
    juce::Array<juce::PluginDescription> out;
    for (auto* d : found) out.add (*d);
    return out;
}

std::unique_ptr<juce::AudioPluginInstance> PluginHost::create (const juce::PluginDescription& desc, double sr, int block,
                                                               bool asInstrument, juce::String& error)
{
    auto inst = formats.createPluginInstance (desc, sr, block, error);
    if (inst == nullptr)
    {
        if (error.isEmpty()) error = ac::trf ("Could not load %1", desc.name);
        return nullptr;
    }

    const auto stereo = juce::AudioChannelSet::stereo();
    auto layout = inst->getBusesLayout();
    if (! asInstrument && layout.inputBuses.size() > 0) layout.inputBuses.getReference (0) = stereo;
    if (layout.outputBuses.size() > 0) layout.outputBuses.getReference (0) = stereo;

    bool ok = false;
    if (! asInstrument && layout.inputBuses.size() > 1)   // try to enable a stereo sidechain input
    {
        auto withSidechain = layout;
        withSidechain.inputBuses.getReference (1) = stereo;
        ok = inst->setBusesLayout (withSidechain);
    }
    if (! ok) ok = inst->setBusesLayout (layout);

    if (juce::jmax (inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()) > 16)
    {
        error = ac::trf ("%1 uses more than 16 channels, which AlienCovers can't host", desc.name);
        return nullptr;
    }
    if (inst->getTotalNumOutputChannels() == 0)
    {
        error = ac::trf ("%1 has no audio output", desc.name);
        return nullptr;
    }
    return inst;
}

juce::ValueTree PluginHost::saveSlot (const PluginSlot& slot) const
{
    juce::ValueTree v ("PLUGIN");
    if (slot.instance == nullptr) return v;
    v.setProperty ("name", slot.name, nullptr);
    v.setProperty ("bypass", slot.bypass.load(), nullptr);
    if (auto xml = slot.instance->getPluginDescription().createXml())
        v.setProperty ("desc", xml->toString (juce::XmlElement::TextFormat().singleLine()), nullptr);
    juce::MemoryBlock mb;
    slot.instance->getStateInformation (mb);
    v.setProperty ("state", mb.toBase64Encoding(), nullptr);
    return v;
}

std::unique_ptr<PluginSlot> PluginHost::restoreSlot (const juce::ValueTree& v, double sr, int block, bool asInstrument, juce::String& error)
{
    juce::PluginDescription desc;
    auto xml = juce::parseXML (v["desc"].toString());
    if (xml == nullptr || ! desc.loadFromXml (*xml)) { error = "Bad plugin entry"; return nullptr; }
    auto inst = create (desc, sr, block, asInstrument, error);
    if (inst == nullptr) return nullptr;

    juce::MemoryBlock mb;
    if (mb.fromBase64Encoding (v["state"].toString()) && mb.getSize() > 0)
        inst->setStateInformation (mb.getData(), (int) mb.getSize());

    auto slot = std::make_unique<PluginSlot>();
    slot->name = v.getProperty ("name", desc.name).toString();
    slot->bypass = (bool) v.getProperty ("bypass", false);
    slot->instance = std::move (inst);
    return slot;
}

void PluginHost::showEditor (juce::AudioPluginInstance& p, const juce::String& title)
{
    for (auto* w : windows)
        if (&w->processor == &p) { w->setVisible (true); w->toFront (true); return; }
    windows.add (new Window (*this, p, title));
}

void PluginHost::closeEditor (const juce::AudioProcessor* p)
{
    for (int i = windows.size(); --i >= 0;)
        if (&windows[i]->processor == p) windows.remove (i);
}

void PluginHost::closeEditorsFor (const Track& t)
{
    if (t.instrumentPlugin != nullptr) closeEditor (t.instrumentPlugin->instance.get());
    for (auto& s : t.inserts)
        if (s != nullptr) closeEditor (s->instance.get());
}

void PluginHost::closeEditorsFor (const Song& s)
{
    for (auto& t : s.tracks) closeEditorsFor (*t);
    for (auto& m : s.masterInserts)
        if (m != nullptr) closeEditor (m->instance.get());
}

void PluginHost::closeAll() { windows.clear(); }
