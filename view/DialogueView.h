#pragma once

#include "dialogue/sim/Dialogue.h"

#include <string>
#include <string_view>

// Dialogue box view: the typewriter reveal (view-only, per screen) and the view model for assets/ui/dialogue_box.ui.
// The reveal never reaches the simulation: pressing "next" while text is still appearing only finishes it here; only a press
// on fully shown text becomes a command for dialogue::advance (see press()).
namespace dialogue {

MEALKIT_STRUCT(ChoiceVm) {
    MEALKIT_FIELD(std::string, text, {}, "Choice text");
};

MEALKIT_VIEWMODEL(DialogueVm) {
    MEALKIT_FIELD(bool, open, false, "A conversation is shown");
    MEALKIT_FIELD(bool, hasSpeaker, false, "The line has a speaker (else narration)");
    MEALKIT_FIELD(std::string, speaker, {}, "Speaker name");
    MEALKIT_FIELD(std::string, text, {}, "Line text, revealed so far");
    MEALKIT_FIELD(bool, revealed, false, "The whole line is shown");
    MEALKIT_FIELD(bool, canContinue, false, "Shown in full and no choice: next goes on");
    MEALKIT_FIELD(bool, hasChoices, false, "Choices are shown");
    MEALKIT_LIST(ChoiceVm, choices, kMaxChoices, "Choices");
};

// Typewriter state, kept by the view (one per dialogue box). Speed 0 = show at once.
struct Reveal {
    u32 line = kEnd;
    u32 shownAt = 0;
    float chars = 0.0f; // code points shown so far
    u32 total = 0;      // code points in the current text
    bool done() const { return chars >= static_cast<float>(total); }
};

namespace detail {
// Style tags <1>...</1> (ui text spans) take no time and are never cut in half.
inline bool tagAt(std::string_view s, size_t i, size_t& len) {
    if (s[i] != '<') return false;
    size_t j = i + 1;
    if (j < s.size() && s[j] == '/') ++j;
    const size_t digits = j;
    while (j < s.size() && s[j] >= '0' && s[j] <= '9') ++j;
    if (j == digits || j >= s.size() || s[j] != '>') return false;
    len = j + 1 - i;
    return true;
}
inline bool continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0u) == 0x80u; }
} // namespace detail

// Visible characters (UTF-8 code points, tags excluded)
inline u32 countChars(std::string_view s) {
    u32 n = 0;
    for (size_t i = 0; i < s.size();) {
        size_t len = 0;
        if (detail::tagAt(s, i, len)) { i += len; continue; }
        if (!detail::continuation(s[i])) ++n;
        ++i;
    }
    return n;
}

// The first `count` visible characters of `s`, closing a style tag left open.
inline void prefix(std::string_view s, u32 count, std::string& out) {
    out.clear();
    std::string_view open;
    u32 n = 0;
    size_t i = 0;
    while (i < s.size()) {
        size_t len = 0;
        if (detail::tagAt(s, i, len)) {
            const std::string_view tag = s.substr(i, len);
            open = tag[1] == '/' ? std::string_view{} : tag;
            out.append(tag);
            i += len;
            continue;
        }
        if (!detail::continuation(s[i])) {
            if (n == count) break;
            ++n;
        }
        out.push_back(s[i++]);
    }
    if (!open.empty()) {
        out.append("</");
        out.append(open.substr(1));
    }
}

// Text of a key: the strings file line when there is one, otherwise the text itself (as written in the script).
// `strings` is anything with has(key) and get(key), such as ctx.strings (mealkit::loc::Strings).
template <class Strings>
inline std::string_view textOf(const Strings& strings, const std::string& key) {
    if (key.empty()) return {};
    if (strings.has(key)) return strings.get(key);
    return key;
}

// What a "next" press (dialogue.next, a key, a click) should do
enum class Press { None, Finish, Advance };

// Finishes the reveal if it is still running (handled here, nothing to send), or tells the game to send its advance command.
inline Press press(Reveal& r, const Dialogue& d, const Script& s, const Flags& f) {
    if (!isOpen(d)) return Press::None;
    if (r.line != d.line || r.shownAt != d.shownAt || !r.done()) {
        r.chars = static_cast<float>(r.total);
        return Press::Finish;
    }
    return waitingForChoice(d, s, f) ? Press::None : Press::Advance;
}

// Fills the view model every frame. `charsPerSecond` 0 shows each line at once.
template <class Strings>
inline void fill(DialogueVm& vm, Reveal& r, const Dialogue& d, const Script& s, const Flags& f,
                 const Strings& strings, float dt, float charsPerSecond = 40.0f) {
    vm.open = isOpen(d) && d.line < s.nodes.size();
    if (!vm.open) {
        r = {};
        vm.hasSpeaker = vm.revealed = vm.canContinue = vm.hasChoices = false;
        vm.choicesCount = 0;
        return;
    }
    const Node& node = s.nodes[d.line];
    const std::string_view text = textOf(strings, node.text);
    if (r.line != d.line || r.shownAt != d.shownAt) { // a new line (or the same line entered again)
        r.line = d.line;
        r.shownAt = d.shownAt;
        r.chars = 0.0f;
        r.total = countChars(text);
    }
    if (charsPerSecond <= 0.0f) r.chars = static_cast<float>(r.total);
    else if (!r.done()) r.chars += charsPerSecond * dt;

    const std::string_view speaker = textOf(strings, node.speaker);
    vm.hasSpeaker = !speaker.empty();
    vm.speaker.assign(speaker);
    vm.revealed = r.done();
    if (vm.revealed) vm.text.assign(text);
    else prefix(text, static_cast<u32>(r.chars), vm.text);

    u8 slots[kMaxChoices];
    const u32 count = vm.revealed ? visibleChoices(d, s, f, slots) : 0;
    vm.choicesCount = count;
    for (u32 i = 0; i < count; ++i) vm.choices[i].text.assign(textOf(strings, node.choices[slots[i]].text));
    vm.hasChoices = count > 0;
    vm.canContinue = vm.revealed && !waitingForChoice(d, s, f);
}

} // namespace dialogue
