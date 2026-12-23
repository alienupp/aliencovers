#include "Language.h"
#include "EngineRunner.h"
#include <BinaryData.h>

namespace ac::lang
{
namespace
{
    struct Text { juce::String english, translated; };
    struct State
    {
        juce::CriticalSection lock;
        bool ready = false;
        juce::String preference { "auto" }, current { "en" };
        std::vector<Text> engine;   // messages with %1 in the middle can't be looked up directly
        std::atomic<int> version { 0 };
    };
    State& state() { static State s; return s; }

    juce::File settingsFile() { return EngineRunner::dataFolder().getChildFile ("language.txt"); }
    juce::String testLanguage() { return juce::SystemStats::getEnvironmentVariable ("ALIENCOVERS_LANG", {}); }
    bool supported (const juce::String& c) { return c == "en" || c == "es" || c == "fr"; }

    // Called with the lock held.
    void apply (const juce::String& code)
    {
        auto& s = state();
        s.current = code;
        s.engine.clear();
        if (code == "en") { juce::LocalisedStrings::setCurrentMappings (nullptr); return; }

        const auto quoted = [] (const juce::String& t) { return "\"" + t.replace ("\"", "\\\"") + "\""; };
        const auto lines = juce::StringArray::fromLines (juce::String::fromUTF8 (BinaryData::strings_txt, BinaryData::strings_txtSize));
        juce::String table;
        table.preallocateBytes ((size_t) BinaryData::strings_txtSize);
        table << "language: " << code << "\n";
        bool engine = false;
        for (int i = 0; i < lines.size(); ++i)
        {
            const auto& en = lines[i];
            if (en.startsWith ("##")) { engine = engine || en.endsWith ("- engine"); continue; }
            if (en.isEmpty()) continue;
            const auto& other = lines[i + (code == "es" ? 1 : 2)];
            table << quoted (en) << " = " << quoted (other) << "\n";
            if (engine) s.engine.push_back ({ en, other });
            i += 2;
        }
        juce::LocalisedStrings::setCurrentMappings (new juce::LocalisedStrings (table, false));
    }

    // "Loading %1 (%2)" against a real message; gives what stood in for each %n
    bool match (const juce::String& pattern, const juce::String& text, juce::StringArray& found)
    {
        found.clear();
        int p = 0, t = 0;
        for (;;)
        {
            const int at = pattern.indexOfChar (p, '%');
            const auto piece = at < 0 ? pattern.substring (p) : pattern.substring (p, at);
            if (text.substring (t, t + piece.length()) != piece) return false;
            t += piece.length();
            if (at < 0) return t == text.length();
            p = at + 2;
            const int next = pattern.indexOfChar (p, '%');
            const auto after = next < 0 ? pattern.substring (p) : pattern.substring (p, next);
            const int end = after.isEmpty() ? text.length() : next < 0 ? text.length() - after.length() : text.indexOf (t, after);
            if (end < t) return false;
            found.add (text.substring (t, end));
            t = end;
        }
    }
}

juce::String automatic()
{
    auto code = testLanguage();
    if (code.isEmpty()) code = juce::SystemStats::getDisplayLanguage();
    code = code.substring (0, 2).toLowerCase();
    return supported (code) ? code : juce::String ("en");
}

void initialise()
{
    auto& s = state();
    const juce::ScopedLock sl (s.lock);
    if (s.ready) return;
    s.ready = true;
    const auto saved = settingsFile().loadFileAsString().trim();
    if (supported (saved) && testLanguage().isEmpty()) s.preference = saved;
    apply (s.preference == "auto" ? automatic() : s.preference);
}

juce::String preference() { auto& s = state(); const juce::ScopedLock sl (s.lock); return s.preference; }
juce::String current()    { auto& s = state(); const juce::ScopedLock sl (s.lock); return s.current; }
int version()             { return state().version.load(); }

void setPreference (const juce::String& code)
{
    auto& s = state();
    const juce::ScopedLock sl (s.lock);
    s.ready = true;
    s.preference = supported (code) ? code : juce::String ("auto");
    if (testLanguage().isEmpty())   // a test must not change the user's own choice
    {
        if (s.preference == "auto") settingsFile().deleteFile();
        else { settingsFile().getParentDirectory().createDirectory(); settingsFile().replaceWithText (s.preference); }
    }
    const auto wanted = s.preference == "auto" ? automatic() : s.preference;
    if (wanted == s.current) return;
    apply (wanted);
    ++s.version;
}

juce::String nameOf (const juce::String& code)
{
    return code == "es" ? juce::String::fromUTF8 ("Espa\xc3\xb1ol") : code == "fr" ? juce::String::fromUTF8 ("Fran\xc3\xa7" "ais") : juce::String ("English");
}

juce::String engineMessage (const juce::String& message)
{
    auto& s = state();
    const juce::ScopedLock sl (s.lock);
    const auto msg = message.startsWith ("RuntimeError: ") ? message.substring (14) : message;
    juce::StringArray v;
    for (auto& t : s.engine)
        if (match (t.english, msg, v))
        {
            for (auto& one : v) one = keyLabel (trackLabel (one));
            return fillIn (t.translated, v[0], v[1], v[2]);
        }
    return juce::translate (msg);
}

juce::String trackLabel (const juce::String& name)
{
    const auto whole = juce::translate (name);
    if (whole != name) return whole;
    const auto number = name.fromLastOccurrenceOf (" ", false, false);   // "Bass 2"
    if (! name.containsChar (' ') || number.isEmpty() || ! number.containsOnly ("0123456789")) return name;
    return juce::translate (name.upToLastOccurrenceOf (" ", false, false)) + " " + number;
}

juce::String keyLabel (const juce::String& name)
{
    const auto mode = name.fromFirstOccurrenceOf (" ", false, false);
    return mode == "major" || mode == "minor" ? name.upToFirstOccurrenceOf (" ", true, false) + juce::translate (mode) : name;
}
} // namespace ac::lang