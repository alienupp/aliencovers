#pragma once
#include <juce_core/juce_core.h>

// The app's language: English, Spanish or French. Follows the computer's language unless the user picks one.
// Texts live in Resources/lang/strings.txt. TRANS ("...") looks one up; trf fills in %1, %2, %3.
namespace ac
{
template <typename... Args>
juce::String fillIn (const juce::String& text, const Args&... args)   // one pass, so a "%2" inside a file name stays as it is
{
    const juce::String values[] = { juce::String (args)..., juce::String() };
    juce::String out;
    int from = 0;
    for (;;)
    {
        const int at = text.indexOfChar (from, '%');
        if (at < 0) return out + text.substring (from);
        const int n = (int) text[at + 1] - '1';
        if (n >= 0 && n < (int) sizeof... (Args)) { out << text.substring (from, at) << values[n]; from = at + 2; }
        else                                      { out << text.substring (from, at + 1); from = at + 1; }
    }
}

template <typename... Args>
juce::String trf (const char* english, const Args&... args) { return fillIn (juce::translate (juce::String (english)), args...); }

namespace lang
{
    void initialise();                                  // reads the saved choice; cheap to call again
    juce::String preference();                          // "auto", "en", "es" or "fr"
    void setPreference (const juce::String&);           // applies at once, and saves
    juce::String current();                             // the language in use: "en", "es" or "fr"
    juce::String automatic();                           // what "auto" gives on this computer
    juce::String nameOf (const juce::String& code);     // in its own language
    int version();                                      // goes up at each change: editors rebuild themselves

    juce::String engineMessage (const juce::String&);   // progress and errors from the Python engine
    juce::String trackLabel (const juce::String& name); // built-in track names; the user's own stay as they are
    juce::String keyLabel (const juce::String& name);   // "A minor" -> "A menor"
}
} // namespace ac