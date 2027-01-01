#pragma once

#include "mealkit/core/Reflect.h"
#include "dialogue/sim/DialogueScript.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// Dialogue (docs/index.md): conversations written as scripts (assets/dialogue/*.dialogue, sim/DialogueScript.h), with choices,
// flags and events. At match start the game parses the files and build() turns them into a Script of line indices, flag bits and
// event ids, kept in the World next to its tables (not in WorldState); the files are in the content hash (game::hashSimFiles).
// The state (Dialogue, Flags) holds only integers, so it hashes, snapshots and rolls back like any other field. The typewriter reveal
// is view work (view/DialogueView.h): the simulation never knows how far the text has been revealed.
namespace dialogue {

using mealkit::u16;
using mealkit::u32;
using mealkit::u8;

constexpr u32 kEnd = 0xFFFFFFFFu; // no line: the conversation is closed
constexpr u32 kMaxChoices = 4;
constexpr u32 kMaxFlags = 64;
constexpr u32 kFlagWords = kMaxFlags / 32;

// ---------------------------------------------------------------- Script (built once from the parsed files)

// A flag reference: bit index + 1 (0 = none); `on` is what it is compared with or set to.
struct FlagRef {
    u8 bit = 0;
    bool on = true;
};

struct Choice {
    u32 next = kEnd;
    FlagRef need;
    FlagRef set;
    std::string text;
};

struct Node {
    u32 next = kEnd;
    u16 event = 0; // 1..N, index + 1 into Script::events (sorted names)
    FlagRef set;
    u8 choiceCount = 0;
    Choice choices[kMaxChoices];
    std::string speaker, text; // as written (string keys or the text itself; the view resolves them)
    std::string voice;         // sound event with the recording of the line, "" = none. The view plays it
    std::string face, pose;    // how the speaker looks, "" = as usual. The view picks the portrait or poses the model
};

struct Script {
    std::vector<Node> nodes;          // reading order: conversations in file order, a choice's lines right after its line
    std::vector<std::string> ids;     // "<conversation>", "<conversation>-2", ... per node
    std::vector<std::string> flags;   // sorted names, bit = index
    std::vector<std::string> events;  // sorted names, id = index + 1
    std::vector<src::Portrait> portraits; // pictures of the speakers, in the order they were declared
    u32 numbering = 0;                // changes when lines or flags are numbered differently (set by the composed system)

    u32 line(std::string_view conversation) const { // first line of a conversation, or kEnd
        for (u32 i = 0; i < ids.size(); ++i)
            if (ids[i] == conversation) return i;
        return kEnd;
    }
    u8 flag(std::string_view name) const { // bit + 1, 0 if unknown (for the game's own flag checks)
        for (u32 i = 0; i < flags.size(); ++i)
            if (flags[i] == name) return static_cast<u8>(i + 1);
        return 0;
    }
    // The picture of a speaker (as written in the script) for a line's pose and face: the one declared for both, else for the pose,
    // else for the face, else the plain one. nullptr: this speaker has no picture
    const src::Portrait* portrait(std::string_view speaker, std::string_view pose, std::string_view face) const {
        const std::string both = !pose.empty() && !face.empty() ? std::string(pose) + " " + std::string(face) : std::string();
        const std::string_view looks[] = {both, pose, face, {}};
        for (u32 i = 0; i < 4; ++i) {
            if (i < 3 && looks[i].empty()) continue;
            for (const src::Portrait& p : portraits)
                if (p.speaker == speaker && p.look == looks[i]) return &p;
        }
        return nullptr;
    }
    bool onRight(std::string_view speaker) const { // any of the speaker's pictures says so
        for (const src::Portrait& p : portraits)
            if (p.speaker == speaker && p.right) return true;
        return false;
    }
    u16 event(std::string_view name) const { // event id, 0 if unknown
        for (u32 i = 0; i < events.size(); ++i)
            if (events[i] == name) return static_cast<u16>(i + 1);
        return 0;
    }
};

namespace detail {

inline std::string_view flagName(std::string_view s) { return !s.empty() && s[0] == '!' ? s.substr(1) : s; }
inline void addName(std::vector<std::string>& names, std::string_view s) {
    if (s.empty()) return;
    if (std::find(names.begin(), names.end(), s) == names.end()) names.emplace_back(s);
}

inline void collectNames(const std::vector<src::Line>& block, std::vector<std::string>& flags, std::vector<std::string>& events) {
    for (const src::Line& l : block) {
        addName(flags, flagName(l.set));
        addName(events, l.event);
        for (const src::Choice& c : l.choices) {
            addName(flags, flagName(c.need));
            addName(flags, flagName(c.set));
            collectNames(c.body, flags, events);
        }
    }
}

// Node index of each line in reading order (a line, then its choices' lines)
inline void assignIds(const std::vector<src::Line>& block, const std::string& name, std::vector<std::string>& ids, u32& count) {
    for (const src::Line& l : block) {
        ++count;
        ids.push_back(count == 1 ? name : name + "-" + std::to_string(count));
        for (const src::Choice& c : l.choices) assignIds(c.body, name, ids, count);
    }
}

struct Emit {
    Script& s;
    const std::vector<std::pair<std::string, u32>>& starts; // conversation → first node
    std::vector<std::string>& errors;
    u32 cursor = 0;

    // A misspelled <<face>> would quietly show the plain picture. Speakers without pictures are the game's own business (3D faces)
    void checkLook(const src::Line& l, const std::string& name, const char* kind) const {
        if (name.empty()) return;
        bool pictured = false;
        for (const src::Portrait& p : s.portraits) {
            if (p.speaker != l.speaker) continue;
            pictured = true;
            std::string_view other;
            if (mealkit::text::firstWord(p.look, other) == name || other == name) return;
        }
        if (pictured) errors.push_back(l.where + ": no portrait of " + l.speaker + " shows the " + kind + " '" + name + "'");
    }
    FlagRef flagRef(const std::string& text) const {
        FlagRef f;
        if (text.empty()) return f;
        f.on = text[0] != '!';
        f.bit = s.flag(flagName(text));
        return f;
    }
    u32 target(const std::string& where, const std::string& jump, u32 otherwise) const {
        if (jump.empty()) return otherwise;
        if (jump == "end") return kEnd;
        for (const auto& [name, node] : starts)
            if (name == jump) return node;
        errors.push_back(where + ": jump to unknown conversation '" + jump + "'");
        return kEnd;
    }
    // The block's lines get nodes [cursor, ...); `cont` is where the block goes when it runs out
    void block(const std::vector<src::Line>& lines, u32 cont) {
        std::vector<u32> at(lines.size());
        u32 c = cursor;
        for (size_t k = 0; k < lines.size(); ++k) { // first node of each line, skipping its choices' bodies
            at[k] = c;
            c += 1 + bodyCount(lines[k]);
        }
        for (size_t k = 0; k < lines.size(); ++k) {
            const src::Line& l = lines[k];
            const u32 after = k + 1 < lines.size() ? at[k + 1] : cont;
            Node& n = s.nodes[at[k]];
            n.speaker = l.speaker;
            n.text = l.text;
            n.voice = l.voice;
            n.face = l.face;
            n.pose = l.pose;
            checkLook(l, l.face, "face");
            checkLook(l, l.pose, "pose");
            n.next = target(l.where, l.jump, after);
            n.event = s.event(l.event);
            n.set = flagRef(l.set);
            u32 body = at[k] + 1;
            for (const src::Choice& ch : l.choices) {
                Choice& out = n.choices[n.choiceCount++];
                out.text = ch.text;
                out.need = flagRef(ch.need);
                out.set = flagRef(ch.set);
                out.next = !ch.jump.empty() ? target(ch.where, ch.jump, after) : !ch.body.empty() ? body : after;
                cursor = body;
                block(ch.body, after);
                body += countLines(ch.body);
            }
        }
        cursor = c;
    }
    static u32 countLines(const std::vector<src::Line>& lines) {
        u32 n = 0;
        for (const src::Line& l : lines) n += 1 + bodyCount(l);
        return n;
    }
    static u32 bodyCount(const src::Line& l) {
        u32 n = 0;
        for (const src::Choice& ch : l.choices) n += countLines(ch.body);
        return n;
    }
};

} // namespace detail

// Builds the script from the parsed files (match start). Same files → same script on every peer: conversations stay in file order,
// flags and events are numbered in sorted name order. Problems go to errors; a bad jump closes the conversation there.
// Returns false if there were problems.
inline bool build(Script& s, const Sources& sources, std::vector<std::string>* errorsOut = nullptr) {
    s = {};
    std::vector<std::string> local;
    std::vector<std::string>& errors = errorsOut ? *errorsOut : local;
    const size_t before = errors.size();

    std::vector<std::pair<std::string, u32>> starts;
    for (const src::Conversation& c : sources.conversations) {
        for (const auto& [name, node] : starts)
            if (name == c.name) errors.push_back(c.where + ": conversation '" + c.name + "' is defined twice");
        starts.emplace_back(c.name, static_cast<u32>(s.ids.size()));
        u32 count = 0;
        detail::assignIds(c.lines, c.name, s.ids, count);
        detail::collectNames(c.lines, s.flags, s.events);
    }
    for (const src::Portrait& p : sources.portraits) {
        for (const src::Portrait& other : s.portraits)
            if (other.speaker == p.speaker && other.look == p.look) errors.push_back(p.where + ": this portrait of " + p.speaker + " is declared twice");
        s.portraits.push_back(p);
    }
    std::sort(s.flags.begin(), s.flags.end());
    std::sort(s.events.begin(), s.events.end());
    if (s.flags.size() > kMaxFlags) {
        errors.push_back("more than " + std::to_string(kMaxFlags) + " flags: the rest are ignored");
        s.flags.resize(kMaxFlags);
    }
    s.nodes.resize(s.ids.size());
    detail::Emit emit{s, starts, errors};
    for (size_t i = 0; i < sources.conversations.size(); ++i) {
        emit.cursor = starts[i].second;
        emit.block(sources.conversations[i].lines, kEnd);
    }
    return errors.size() == before;
}

// ---------------------------------------------------------------- State

// Story flags shared by all conversations (usually one in WorldState, or one per player).
MEALKIT_STRUCT(Flags) {
    MEALKIT_ARRAY(u32, kFlagWords, bits, "Flag bits (Script::flags order)");
};

// One conversation in progress (per player, per NPC, or one for the world).
MEALKIT_STRUCT(Dialogue) {
    MEALKIT_FIELD(u32, line, kEnd, "Current line (row index, kEnd = closed)");
    MEALKIT_FIELD(u32, shownAt, 0, "Tick the line was shown");
    MEALKIT_FIELD(u32, with, 0, "Who the conversation is with (game id, 0 = none)");
    MEALKIT_FIELD(u32, picked, 0, "Choice that led here (its place among the line's choices + 1, 0 = none), for the log");
};

inline bool test(const Flags& f, u8 bit) { return bit && bit <= kMaxFlags && (f.bits[(bit - 1u) / 32u] >> ((bit - 1u) % 32u)) & 1u; }
inline void put(Flags& f, u8 bit, bool on) {
    if (!bit || bit > kMaxFlags) return;
    const u32 mask = 1u << ((bit - 1u) % 32u);
    u32& w = f.bits[(bit - 1u) / 32u];
    w = on ? (w | mask) : (w & ~mask);
}
inline bool passes(const Flags& f, FlagRef need) { return !need.bit || test(f, need.bit) == need.on; }

inline bool isOpen(const Dialogue& d) { return d.line != kEnd; }

// What a step did. `event` is the event id of the line now shown (0 = none); the game reacts to it (open a door, give an item).
struct Step {
    bool ok = false;     // false: refused (closed, waiting for a choice, bad index)
    bool ended = false;  // the conversation closed on this step
    u16 event = 0;
};

// Visible choices of the current line, in script order (the dialogue box list shows exactly these). Returns the count and
// fills `slots` with indices into Node::choices.
inline u32 visibleChoices(const Dialogue& d, const Script& s, const Flags& f, u8 (&slots)[kMaxChoices]) {
    if (d.line >= s.nodes.size()) return 0;
    const Node& node = s.nodes[d.line];
    u32 count = 0;
    for (u8 c = 0; c < node.choiceCount; ++c)
        if (passes(f, node.choices[c].need)) slots[count++] = c;
    return count;
}
inline bool waitingForChoice(const Dialogue& d, const Script& s, const Flags& f) {
    u8 slots[kMaxChoices];
    return visibleChoices(d, s, f, slots) > 0;
}

namespace detail {
inline Step enter(Dialogue& d, const Script& s, Flags& f, u32 line, u32 tick, u32 picked = 0) {
    d.picked = picked; // kept when the conversation ends, so the log has the last answer too
    Step r;
    r.ok = true;
    if (line >= s.nodes.size()) {
        d.line = kEnd;
        d.with = 0;
        r.ended = true;
        return r;
    }
    d.line = line;
    d.shownAt = tick;
    const Node& node = s.nodes[line];
    put(f, node.set.bit, node.set.on);
    r.event = node.event;
    return r;
}
} // namespace detail

// Opens a conversation at row index `line` (Script::line("guard.hello") at load time). Replaces one in progress.
inline Step start(Dialogue& d, const Script& s, Flags& f, u32 line, u32 tick, u32 with = 0) {
    if (line >= s.nodes.size()) return {};
    d.with = with;
    return detail::enter(d, s, f, line, tick);
}

// Next line. Refused while a choice is shown (use choose) or when closed.
inline Step advance(Dialogue& d, const Script& s, Flags& f, u32 tick) {
    if (!isOpen(d) || d.line >= s.nodes.size() || waitingForChoice(d, s, f)) return {};
    return detail::enter(d, s, f, s.nodes[d.line].next, tick);
}

// Picks visible choice `index` (the list index the dialogue box sends with dialogue.choose).
inline Step choose(Dialogue& d, const Script& s, Flags& f, u32 index, u32 tick) {
    u8 slots[kMaxChoices];
    const u32 count = visibleChoices(d, s, f, slots);
    if (index >= count) return {};
    const Choice& c = s.nodes[d.line].choices[slots[index]];
    put(f, c.set.bit, c.set.on);
    return detail::enter(d, s, f, c.next, tick, slots[index] + 1u);
}

inline void close(Dialogue& d) {
    d.line = kEnd;
    d.with = 0;
    d.picked = 0;
}

} // namespace dialogue
