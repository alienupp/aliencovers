#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginEditor.h"

namespace ac
{
// In-app manual: topics on the left, the selected one on the right. F1 or the HELP button.
class HelpView : public juce::Component
{
public:
    HelpView();
    ~HelpView() override;
    std::function<void()> onClose;
    void showTopic (int index);
    int numTopics() const { return topics.size(); }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override { if (! panel.contains (e.getPosition()) && onClose) onClose(); }

private:
    class Page;
    juce::Rectangle<int> panel;
    juce::OwnedArray<juce::TextButton> topics;
    juce::TextButton closeButton { TRANS ("CLOSE") }, sourceButton { TRANS ("SOURCE CODE") }, donateButton { TRANS ("SUPPORT THE PROJECT") };
    juce::Viewport viewport;
    std::unique_ptr<Page> page;
};
} // namespace ac
