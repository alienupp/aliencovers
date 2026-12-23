// Offscreen screenshots of the real editor:  AlienCoversShots <outDir> <projectFolder>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <iostream>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 3) return 1;
    const juce::File out { juce::String (argv[1]) }, project { juce::String (argv[2]) };
    out.createDirectory();
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);   // show the app's layout
    AlienCoversProcessor proc;
    proc.setRateAndBufferSizeDetails (44100, 512);
    proc.prepareToPlay (44100, 512);
    std::unique_ptr<juce::AudioProcessorEditor> ed (new AlienCoversEditor (proc));
    auto shot = [&] (const juce::String& name)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (400);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds());
        auto f = out.getChildFile (name + ".png");
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (img, os);
        std::cout << f.getFullPathName() << std::endl;
    };
    ed->addToDesktop (0);
    ed->setVisible (true);
    shot ("1-start");
    juce::String err;
    if (! proc.loadSongFolder (project, err)) { std::cout << err << std::endl; return 1; }
    proc.seek (62.0);
    {
        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m;
        proc.processBlock (b, m);
    }
    shot ("2-arrange");
    auto key = [&] (int code, int mods = 0) { ed->keyPressed (juce::KeyPress (code, mods, 0)); };
    for (auto* c : ed->getChildren())
        if (auto* b = dynamic_cast<juce::TextButton*> (c); b != nullptr && b->getButtonText() == TRANS ("QUANTIZE") && b->isVisible())
        {
            b->onClick(); shot ("2-quantize"); b->onClick();
        }
    for (auto* c : ed->getChildren())
        if (auto* b = dynamic_cast<juce::TextButton*> (c); b != nullptr && b->getButtonText() == TRANS ("RESTYLE") && b->isVisible())
        {
            b->onClick();
            if (auto* w = dynamic_cast<juce::AlertWindow*> (juce::Component::getCurrentlyModalComponent()))
            {
                w->getComboBoxComponent ("style")->setSelectedItemIndex (4, juce::sendNotificationSync);
                juce::FileOutputStream os (out.getChildFile ("2-restyle.png")); os.setPosition (0); os.truncate();
                juce::PNGImageFormat().writeImageToStream (w->createComponentSnapshot (w->getLocalBounds()), os);
                w->exitModalState (0);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            }
        }
    key (juce::KeyPress::tabKey); shot ("3-mixer");
    key (juce::KeyPress::tabKey); shot ("4-editor");
    key (juce::KeyPress::tabKey);
    key ('P'); shot ("5-pads");
    key ('O'); shot ("5-keys");
    key (juce::KeyPress::F1Key); shot ("7-help"); key (juce::KeyPress::F1Key);
    if (auto* e = dynamic_cast<AlienCoversEditor*> (ed.get()))
    {
        for (int t : { 4, 7, 9 }) { e->showHelp (true, t); shot ("7-help-" + juce::String (t)); }
        e->showHelp (false);
        ed->setSize (1080, 700);   // the smallest size
        shot ("8-small-keys"); key ('P'); shot ("8-small-pads"); key ('I'); shot ("8-small-sound"); key (juce::KeyPress::tabKey); shot ("8-small-mixer"); key (juce::KeyPress::tabKey); key (juce::KeyPress::tabKey);
        for (int t = 0; t < (int) proc.getSong()->tracks.size(); ++t)
            if (proc.getSong()->tracks[(size_t) t]->isStem()) { e->openInEditor (t); shot ("8-small-vocals"); ed->setSize (1280, 820); shot ("4-vocals"); break; }
        ed->setSize (1280, 820);
    }
    key ('T', juce::ModifierKeys::ctrlModifier); shot ("6-tempo");
    return 0;
}
