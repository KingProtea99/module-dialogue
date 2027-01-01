#pragma once

#include "dialogue/sim/Dialogue.h"
#include "dialogue/view/DialogueShown.h"

#include <string>
#include <string_view>
#include <vector>

// Dialogue box view: the typewriter reveal (view-only, per screen) and the view model for assets/ui/dialogue_box.ui.
// The reveal never reaches the simulation: pressing "next" while text is still appearing only finishes it here; only a press
// on fully shown text becomes a command for dialogue::advance (see press()).
namespace dialogue {

MEALKIT_STRUCT(ChoiceVm) {
    MEALKIT_FIELD(std::string, text, {}, "Choice text");
};

MEALKIT_STRUCT(LogVm) {
    MEALKIT_FIELD(std::string, speaker, {}, "Speaker name");
    MEALKIT_FIELD(std::string, text, {}, "Line or answer");
    MEALKIT_FIELD(bool, hasSpeaker, false, "The line has a speaker");
    MEALKIT_FIELD(bool, isChoice, false, "An answer a player picked");
};

constexpr u32 kLogLines = 100; // the oldest go first

MEALKIT_VIEWMODEL(DialogueVm) {
    MEALKIT_FIELD(bool, open, false, "A conversation is shown");
    MEALKIT_FIELD(bool, hasSpeaker, false, "The line has a speaker (else narration)");
    MEALKIT_FIELD(std::string, speaker, {}, "Speaker name");
    MEALKIT_FIELD(std::string, text, {}, "Line text, revealed so far");
    MEALKIT_FIELD(bool, revealed, false, "The whole line is shown");
    MEALKIT_FIELD(bool, canContinue, false, "Shown in full and no choice: next goes on");
    MEALKIT_FIELD(bool, hasChoices, false, "Choices are shown");
    MEALKIT_LIST(ChoiceVm, choices, kMaxChoices, "Choices");
    // Portraits (Stage)
    MEALKIT_FIELD(std::string, leftPortrait, {}, "Picture on the left (asset path, empty = none)");
    MEALKIT_FIELD(std::string, rightPortrait, {}, "Picture on the right");
    MEALKIT_FIELD(mealkit::f32, leftShade, 0.0f, "Brightness of the left picture (darker while not speaking)");
    MEALKIT_FIELD(mealkit::f32, rightShade, 0.0f, "Brightness of the right picture");
    // Log and skip (dialogue::Box)
    MEALKIT_FIELD(bool, canSkip, false, "Skip is offered");
    MEALKIT_FIELD(bool, skipping, false, "Skipping to the next choice or the end");
    MEALKIT_FIELD(bool, logOpen, false, "The log is shown");
    MEALKIT_LIST(LogVm, log, kLogLines, "Lines so far, oldest first");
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
    gFills.fetch_add(1, std::memory_order_relaxed);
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

// Who stands where. A speaker with a picture takes their side and stays, darkened, while others talk, until the conversation
// closes. View only: a player who joins in the middle sees the speakers from then on.
struct Stage {
    std::string left, right; // asset paths
    // Every frame. has: whether a picture's file is there (a missing one shows nothing)
    template <class Has>
    void update(DialogueVm& vm, const Dialogue& d, const Script& s, Has&& has) {
        bool speakerLeft = false, speakerRight = false;
        if (!isOpen(d) || d.line >= s.nodes.size()) {
            left.clear();
            right.clear();
        } else {
            const Node& node = s.nodes[d.line];
            if (const src::Portrait* p = node.speaker.empty() ? nullptr : s.portrait(node.speaker, node.pose, node.face)) {
                const bool onRight = s.onRight(node.speaker);
                (onRight ? right : left) = has(p->path) ? p->path : std::string();
                (onRight ? speakerRight : speakerLeft) = true;
            }
        }
        vm.leftPortrait = left;
        vm.rightPortrait = right;
        vm.leftShade = speakerLeft ? 0.0f : -0.45f;
        vm.rightShade = speakerRight ? 0.0f : -0.45f;
    }
};

// The lines and answers of the conversations so far, for a log the player can read back. View only, kept by the dialogue box
// until the match ends. It holds what this screen saw: nothing from before the player joined.
class Log {
public:
    struct Entry {
        std::string speaker, text; // as the script writes them (the view looks them up, so a language change applies)
        u32 tick = 0;
        bool choice = false;
    };
    const std::vector<Entry>& entries() const { return m_entries; }
    u32 changes() const { return m_changes; }

    // Every frame, also while nothing is open (the answer that closed a conversation is noted then)
    void update(const Dialogue& d, const Script& s) {
        if (m_numbering != s.numbering) { // edited scripts: line numbers mean something else now
            m_numbering = s.numbering;
            m_line = kEnd;
        }
        const bool open = isOpen(d) && d.line < s.nodes.size();
        if (open && d.line == m_line && d.shownAt == m_shownAt) return;
        if (!open && m_line == kEnd) return;
        if (open && m_line == kEnd) rewind(d.shownAt); // a replay that went back
        else if (open && d.shownAt < m_shownAt) rewind(d.shownAt);
        else if (d.picked && m_line < s.nodes.size() && d.picked <= s.nodes[m_line].choiceCount)
            add({{}, s.nodes[m_line].choices[d.picked - 1u].text, open ? d.shownAt : m_shownAt, true});
        if (open) add({s.nodes[d.line].speaker, s.nodes[d.line].text, d.shownAt, false});
        m_line = open ? d.line : kEnd;
        m_shownAt = open ? d.shownAt : m_shownAt;
    }
    void clear() {
        m_entries.clear();
        m_line = kEnd;
        m_shownAt = 0;
        ++m_changes;
    }

    template <class Strings>
    void fill(DialogueVm& vm, const Strings& strings) const {
        const u32 count = static_cast<u32>(m_entries.size());
        vm.logCount = count;
        for (u32 i = 0; i < count; ++i) {
            const Entry& e = m_entries[i];
            vm.log[i].speaker.assign(textOf(strings, e.speaker));
            vm.log[i].text.assign(textOf(strings, e.text));
            vm.log[i].hasSpeaker = !vm.log[i].speaker.empty();
            vm.log[i].isChoice = e.choice;
        }
    }

private:
    void add(Entry e) {
        if (m_entries.size() >= kLogLines) m_entries.erase(m_entries.begin());
        m_entries.push_back(std::move(e));
        ++m_changes;
    }
    void rewind(u32 tick) {
        while (!m_entries.empty() && m_entries.back().tick >= tick) m_entries.pop_back();
        ++m_changes;
    }

    std::vector<Entry> m_entries;
    u32 m_line = kEnd, m_shownAt = 0, m_numbering = 0, m_changes = 0;
};

// Skips to the next choice or the end by pressing "next" for the player, a line at a time: every line still runs in the simulation
// (its events fire and the log has it). For everyone, like any press: the conversation is shared.
struct Skip {
    bool on = false;
    // Every frame while skipping. true: send "next" for the current line now
    bool update(const Dialogue& d, const Script& s, const Flags& f, Reveal& r, float dt) {
        if (!on) return false;
        if (!isOpen(d) || d.line >= s.nodes.size() || waitingForChoice(d, s, f)) {
            on = false;
            return false;
        }
        m_wait += dt;
        const bool sent = d.line == m_line && d.shownAt == m_shownAt;
        if (m_wait < (sent ? 1.0f : 0.06f)) return false; // one press per line; again if it got no answer
        m_wait = 0.0f;
        m_line = d.line;
        m_shownAt = d.shownAt;
        r.chars = static_cast<float>(r.total);
        return true;
    }
    void start() { on = true, m_line = kEnd, m_wait = 0.06f; }

private:
    u32 m_line = kEnd, m_shownAt = 0;
    float m_wait = 0.0f;
};

} // namespace dialogue
