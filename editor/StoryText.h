#pragma once

// The files behind the Story window: assets/dialogue/*.dialogue and assets/quest/*.quest as lines of text. The text is what is edited: an
// edit changes, adds or removes only the lines it is about, so comments, blank lines and the way somebody writes stay as they are. Every line
// has a number of its own (`id`) that stays while lines around it come and go: boxes and the selection go by it.
// No Dear ImGui here: tests/Tests.cpp runs it.
#include "dialogue/sim/Dialogue.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace dialogue::story {

struct TextLine {
    u32 id = 0;
    std::string text; // without the line ending
    bool operator==(const TextLine&) const = default;
};

struct File {
    std::string asset; // "dialogue/guide.dialogue"
    std::string path;
    bool quest = false, readOnly = false; // readOnly: a module's own file
    bool crlf = false;
    std::vector<TextLine> lines;
    bool operator==(const File&) const = default;
};

struct Files {
    std::vector<File> files;
    u32 lastId = 0;
    bool operator==(const Files&) const = default;
};

// ---------------------------------------------------------------- Text to lines and back

inline std::vector<std::string> splitLines(std::string_view text) {
    std::vector<std::string> out;
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        out.emplace_back(line);
    }
    return out;
}
inline std::string textOf(const File& f) {
    std::string out;
    for (const TextLine& l : f.lines) out += l.text + (f.crlf ? "\r\n" : "\n");
    return out;
}

// Takes a file's text. Lines that were there keep their ids: the same ones at the start and the end, and in between those with the same text in
// the same order
inline void setText(Files& all, File& f, std::string_view text) {
    f.crlf = text.find("\r\n") != std::string_view::npos;
    const std::vector<std::string> now = splitLines(text);
    const std::vector<TextLine> was = std::move(f.lines);
    f.lines.assign(now.size(), {});
    for (size_t i = 0; i < now.size(); ++i) f.lines[i].text = now[i];
    size_t head = 0, tail = 0;
    while (head < was.size() && head < now.size() && was[head].text == now[head]) f.lines[head].id = was[head].id, ++head;
    while (tail < was.size() - head && tail < now.size() - head && was[was.size() - 1 - tail].text == now[now.size() - 1 - tail]) {
        f.lines[now.size() - 1 - tail].id = was[was.size() - 1 - tail].id;
        ++tail;
    }
    const size_t wasEnd = was.size() - tail, nowEnd = now.size() - tail;
    size_t from = head;
    for (size_t i = head; i < nowEnd; ++i) {
        for (size_t k = from; k < wasEnd && !f.lines[i].id; ++k)
            if (was[k].text == now[i]) f.lines[i].id = was[k].id, from = k + 1;
    }
    if (wasEnd - head == nowEnd - head) // one line for one line: it was edited
        for (size_t i = head; i < nowEnd; ++i)
            if (!f.lines[i].id && std::none_of(f.lines.begin(), f.lines.end(), [&](const TextLine& l) { return l.id == was[i].id; })) f.lines[i].id = was[i].id;
    for (TextLine& l : f.lines)
        if (!l.id) l.id = ++all.lastId;
}

// ---------------------------------------------------------------- What the lines say

struct QuestField {
    std::string key, value;
    u32 row = 0;
};
struct QuestText {
    std::string name;
    u32 row = 0, last = 0; // its lines, 1-based and both inside
    std::vector<QuestField> fields;

    const std::string& get(std::string_view key) const {
        static const std::string none;
        for (const QuestField& f : fields)
            if (f.key == key) return f.value;
        return none;
    }
    static std::string objective(u32 index, const char* field) { return "objective[" + std::to_string(index) + "]." + field; }
    u32 objectives() const { // those in use, which come first
        u32 n = 0;
        while (n < 4 && !get(objective(n, "count")).empty() && get(objective(n, "count")) != "0") ++n;
        return n;
    }
};

struct Parsed {
    Sources sources;            // of every dialogue file, in the files' order as the game reads them
    std::vector<size_t> fileOf; // per conversation
    std::vector<std::pair<size_t, QuestText>> quests; // with their file
    std::vector<std::string> errors;                  // "asset(line): message"
};

inline constexpr mealkit::text::Format kQuestFormat{"quest", 1};

inline std::vector<QuestText> parseQuests(const File& f, std::vector<std::string>& errors) {
    std::vector<QuestText> out;
    const std::string text = textOf(f);
    mealkit::text::LineReader reader(text, kQuestFormat, f.asset);
    mealkit::text::Line line;
    while (reader.next(line)) {
        std::string_view rest;
        const std::string_view word = mealkit::text::firstWord(line.text, rest);
        if (line.indent == 0) {
            if (word != "quest" || rest.empty()) {
                reader.error(line, "expected \"quest <name>\"");
                continue;
            }
            std::string_view more;
            out.push_back({std::string(mealkit::text::firstWord(rest, more)), line.number, line.number, {}});
        } else if (!out.empty()) {
            out.back().fields.push_back({std::string(word), std::string(rest), line.number});
            out.back().last = line.number;
        }
    }
    errors.insert(errors.end(), reader.errors().begin(), reader.errors().end());
    return out;
}

inline Parsed parseAll(const Files& all) {
    Parsed p;
    for (size_t i = 0; i < all.files.size(); ++i) {
        const File& f = all.files[i];
        if (f.quest) {
            for (QuestText& q : parseQuests(f, p.errors)) p.quests.emplace_back(i, std::move(q));
        } else {
            parse(p.sources, textOf(f), f.asset, p.errors);
            p.fileOf.resize(p.sources.conversations.size(), i);
        }
    }
    return p;
}

// Of a line: the last row of it with its command lines, its choices and their lines. Of a choice: with its lines
inline u32 lastRow(const src::Line& l);
inline u32 lastRow(const src::Choice& c) {
    u32 row = c.row;
    for (const u32 r : c.commands) row = std::max(row, r);
    for (const src::Line& l : c.body) row = std::max(row, lastRow(l));
    return row;
}
inline u32 lastRow(const src::Line& l) {
    u32 row = l.row;
    for (const u32 r : l.commands) row = std::max(row, r);
    for (const src::Choice& c : l.choices) row = std::max(row, lastRow(c));
    return row;
}

// Where a line or a choice is among the parsed ones
struct Place {
    size_t file = 0, conversation = 0;
    const src::Line* line = nullptr;           // the line; for a choice the line it belongs to
    const src::Choice* choice = nullptr;       // nullptr: it is a line
    const std::vector<src::Line>* block = nullptr; // the lines at the same level as `line`
    size_t at = 0;                             // of `line` in `block`, and of `choice` in the line's choices below
    size_t choiceAt = 0;
    const src::Choice* owner = nullptr;        // the choice whose lines `block` is, nullptr: the conversation's own
};

namespace detail {

inline bool findIn(const File& f, const std::vector<src::Line>& block, const src::Choice* owner, u32 id, Place& out) {
    for (size_t i = 0; i < block.size(); ++i) {
        const src::Line& l = block[i];
        const auto is = [&](u32 row) { return row >= 1 && row <= f.lines.size() && f.lines[row - 1].id == id; };
        out.line = &l, out.block = &block, out.at = i, out.owner = owner, out.choice = nullptr;
        if (is(l.row)) return true;
        for (size_t c = 0; c < l.choices.size(); ++c) {
            out.line = &l, out.block = &block, out.at = i, out.owner = owner;
            out.choice = &l.choices[c], out.choiceAt = c;
            if (is(l.choices[c].row)) return true;
            if (findIn(f, l.choices[c].body, &l.choices[c], id, out)) return true;
        }
    }
    return false;
}

inline std::string indentOf(const std::string& text) { return text.substr(0, std::min(text.find_first_not_of(" \t"), text.size())); }

// One line of text without what would mean something else in a script
inline std::string cleaned(std::string_view text) {
    std::string out;
    for (const char c : text) out += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
    for (const char* mark : {"<<", ">>"})
        for (size_t at = out.find(mark); at != std::string::npos; at = out.find(mark)) out.erase(at, 1);
    return std::string(mealkit::text::trim(out));
}

} // namespace detail

inline bool find(const Files& all, const Parsed& p, u32 id, Place& out) {
    for (size_t c = 0; c < p.sources.conversations.size(); ++c) {
        out = {};
        out.file = p.fileOf[c], out.conversation = c;
        if (detail::findIn(all.files[out.file], p.sources.conversations[c].lines, nullptr, id, out)) return true;
    }
    return false;
}

// ---------------------------------------------------------------- Changing text. Rows are 1-based, as in Parsed; parse again after each call

inline u32 idOf(const File& f, u32 row) { return row >= 1 && row <= f.lines.size() ? f.lines[row - 1].id : 0; }
inline u32 rowOf(const File& f, u32 id) {
    for (size_t i = 0; i < f.lines.size(); ++i)
        if (f.lines[i].id == id) return static_cast<u32>(i + 1);
    return 0;
}
// New lines after `row` (0: at the start); returns the id of the first
inline u32 insertAfter(Files& all, File& f, u32 row, const std::vector<std::string>& texts) {
    std::vector<TextLine> made;
    for (const std::string& t : texts) made.push_back({++all.lastId, t});
    f.lines.insert(f.lines.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(row, f.lines.size())), made.begin(), made.end());
    return made.empty() ? 0 : made.front().id;
}
inline void eraseRows(File& f, u32 first, u32 last) {
    if (first < 1 || first > last || last > f.lines.size()) return;
    f.lines.erase(f.lines.begin() + (first - 1), f.lines.begin() + last);
}

// Sets, replaces or (value empty) takes off a command of a line or choice: where it stands, be it on the line or on one below it.
// "end" has no value: pass "end" as the value to have it. A jump and an end exclude each other
inline void setCommand(File& f, u32 row, const std::vector<u32>& commands, std::string_view name, std::string_view value) {
    const bool leave = name == "jump" || name == "end";
    const auto wanted = [&] {
        if (value.empty()) return std::string();
        if (leave && value == "end") return std::string("<<end>>");
        return "<<" + std::string(name) + " " + std::string(value) + ">>";
    }();
    bool written = wanted.empty();
    std::vector<u32> rows = {row};
    rows.insert(rows.end(), commands.begin(), commands.end());
    std::vector<u32> emptied;
    for (const u32 r : rows) {
        if (r < 1 || r > f.lines.size()) continue;
        std::string& text = f.lines[r - 1].text;
        for (size_t at = text.find("<<"); at != std::string::npos; at = text.find("<<", at)) {
            const size_t close = text.find(">>", at + 2);
            if (close == std::string::npos) break;
            std::string_view rest;
            const std::string_view word = mealkit::text::firstWord(std::string_view(text).substr(at + 2, close - at - 2), rest);
            if (leave ? word != "jump" && word != "end" : word != name) {
                at = close + 2;
                continue;
            }
            size_t from = at, to = close + 2;
            if (written) { // with the space in front of it
                while (from > 0 && text[from - 1] == ' ' && text.find_first_not_of(" \t") < from) --from;
                text.erase(from, to - from);
                at = from;
            } else {
                text.replace(from, to - from, wanted);
                at = from + wanted.size();
                written = true;
            }
        }
        if (r != row && mealkit::text::trim(text).empty()) emptied.push_back(r);
    }
    if (!written && row >= 1 && row <= f.lines.size()) f.lines[row - 1].text += " " + wanted;
    std::sort(emptied.begin(), emptied.end());
    for (size_t i = emptied.size(); i-- > 0;) eraseRows(f, emptied[i], emptied[i]);
}

// "Speaker: text" as the parser reads it back, whatever was typed
inline std::string sayText(std::string_view speaker, std::string_view text) {
    std::string who = detail::cleaned(speaker), what = detail::cleaned(text);
    for (size_t at = who.find(": "); at != std::string::npos; at = who.find(": ")) who.erase(at, 1);
    while (!who.empty() && (who.back() == ':' || who.back() == ' ')) who.pop_back();
    while (!who.empty() && std::string_view("#=@:->").find(who.front()) != std::string_view::npos) who.erase(0, 1);
    if (what.empty()) what = "...";
    if (!who.empty()) return who + ": " + what;
    const bool plain = what.find(": ") == std::string::npos && std::string_view("#=@:-").find(what.front()) == std::string_view::npos;
    return plain ? what : ": " + what;
}
inline std::string commandsOf(const std::string& line) { // " <<a b>> <<c>>" in the order they are in
    std::string out;
    for (size_t at = line.find("<<"); at != std::string::npos;) {
        const size_t close = line.find(">>", at);
        if (close == std::string::npos) break;
        out += " " + line.substr(at, close + 2 - at);
        at = line.find("<<", close);
    }
    return out;
}
inline void setSay(File& f, u32 row, std::string_view speaker, std::string_view text) {
    if (row < 1 || row > f.lines.size()) return;
    std::string& line = f.lines[row - 1].text;
    line = detail::indentOf(line) + sayText(speaker, text) + commandsOf(line);
}
inline void setChoice(File& f, u32 row, std::string_view text) {
    if (row < 1 || row > f.lines.size()) return;
    std::string& line = f.lines[row - 1].text;
    const std::string what = detail::cleaned(text);
    line = detail::indentOf(line) + "-> " + (what.empty() ? "..." : what) + commandsOf(line);
}

// A line after another one and its choices; returns its id. A jump or end of that line goes to the new one, which is the last now
inline u32 addSayAfter(Files& all, const Place& p, std::string_view speaker, std::string_view text) {
    File& f = all.files[p.file];
    const std::string indent = detail::indentOf(f.lines[p.line->row - 1].text), jump = p.line->jump;
    const u32 id = insertAfter(all, f, lastRow(*p.line), {indent + sayText(speaker, text)});
    if (!jump.empty() && p.line->choices.empty()) {
        setCommand(f, p.line->row, p.line->commands, "jump", "");
        setCommand(f, rowOf(f, id), {}, "jump", jump);
    }
    return id;
}
inline u32 addSayBefore(Files& all, const Place& p, std::string_view speaker, std::string_view text) {
    File& f = all.files[p.file];
    return insertAfter(all, f, p.line->row - 1, {detail::indentOf(f.lines[p.line->row - 1].text) + sayText(speaker, text)});
}
// An answer under a line, after the ones it has. 0: it has all it can have
inline u32 addChoice(Files& all, const Place& p, std::string_view text) {
    if (p.line->choices.size() >= kMaxChoices) return 0;
    File& f = all.files[p.file];
    return insertAfter(all, f, lastRow(*p.line), {detail::indentOf(f.lines[p.line->row - 1].text) + "-> " + (detail::cleaned(text).empty() ? "..." : detail::cleaned(text))});
}
// The first line said after an answer that has none. Where the answer went, the new line goes
inline u32 addBody(Files& all, const Place& p, std::string_view speaker, std::string_view text) {
    if (!p.choice || !p.choice->body.empty()) return 0;
    File& f = all.files[p.file];
    const std::string jump = p.choice->jump, indent = detail::indentOf(f.lines[p.choice->row - 1].text);
    const u32 owner = idOf(f, p.choice->row);
    setCommand(f, p.choice->row, p.choice->commands, "jump", "");
    u32 row = rowOf(f, owner);
    for (const u32 r : p.choice->commands) // those that are left stay between the two
        if (r > row && r <= f.lines.size() && mealkit::text::trim(f.lines[r - 1].text).substr(0, 2) == "<<") row = r;
    const u32 id = insertAfter(all, f, row, {indent + "    " + sayText(speaker, text)});
    if (!jump.empty()) setCommand(f, rowOf(f, id), {}, "jump", jump);
    return id;
}
// Why it can't go (nullptr: gone). A line goes with its choices, a choice with its lines
inline const char* remove(Files& all, const Place& p) {
    File& f = all.files[p.file];
    if (p.choice) {
        eraseRows(f, p.choice->row, lastRow(*p.choice));
        return nullptr;
    }
    if (p.block->size() == 1 && !p.owner) return "It is the only line of the conversation: delete the conversation instead";
    const std::string jump = p.line->jump;
    const u32 before = p.at > 0 ? idOf(f, (*p.block)[p.at - 1].row) : 0, owner = p.owner ? idOf(f, p.owner->row) : 0;
    const bool last = p.at + 1 == p.block->size(), plainBefore = p.at > 0 && (*p.block)[p.at - 1].choices.empty() && (*p.block)[p.at - 1].jump.empty();
    eraseRows(f, p.line->row, lastRow(*p.line));
    // Where the last line went, the one before it goes now
    if (last && !jump.empty()) {
        if (plainBefore) setCommand(f, rowOf(f, before), {}, "jump", jump);
        else if (p.block->size() == 1 && owner && p.owner->jump.empty()) setCommand(f, rowOf(f, owner), p.owner->commands, "jump", jump);
    }
    return nullptr;
}
// Swaps with the one above or below it at the same level. false: there is none
inline bool move(Files& all, const Place& p, bool up) {
    File& f = all.files[p.file];
    u32 a0, a1, b0, b1; // the upper, the lower
    if (p.choice) {
        const auto& list = p.line->choices;
        if (up ? p.choiceAt == 0 : p.choiceAt + 1 >= list.size()) return false;
        const src::Choice &a = list[up ? p.choiceAt - 1 : p.choiceAt], &b = list[up ? p.choiceAt : p.choiceAt + 1];
        a0 = a.row, a1 = lastRow(a), b0 = b.row, b1 = lastRow(b);
    } else {
        const auto& list = *p.block;
        if (up ? p.at == 0 : p.at + 1 >= list.size()) return false;
        const src::Line &a = list[up ? p.at - 1 : p.at], &b = list[up ? p.at : p.at + 1];
        a0 = a.row, a1 = lastRow(a), b0 = b.row, b1 = lastRow(b);
        // The jump belongs to the end of the block, not to who stands there
        if (b.choices.empty() && a.choices.empty() && a.jump.empty() && !b.jump.empty() && b.commands.empty() && a.commands.empty()) {
            const std::string jump = b.jump;
            setCommand(f, b0, {}, "jump", "");
            setCommand(f, a0, {}, "jump", jump);
        }
    }
    std::vector<TextLine> upper(f.lines.begin() + (a0 - 1), f.lines.begin() + a1), between(f.lines.begin() + a1, f.lines.begin() + (b0 - 1)),
        lower(f.lines.begin() + (b0 - 1), f.lines.begin() + b1);
    auto at = f.lines.begin() + (a0 - 1);
    for (const auto* part : {&lower, &between, &upper}) at = std::copy(part->begin(), part->end(), at);
    return true;
}

// ---- Conversations
inline std::string freeName(std::string base, const std::vector<std::string>& taken) {
    std::string name = base;
    for (u32 n = 2; std::find(taken.begin(), taken.end(), name) != taken.end(); ++n) name = base + "_" + std::to_string(n);
    return name;
}
inline std::vector<std::string> conversationNames(const Parsed& p) {
    std::vector<std::string> out;
    for (const src::Conversation& c : p.sources.conversations) out.push_back(c.name);
    return out;
}
// At the end of a file, a blank line before it. Returns the id of the "===" line
inline u32 addConversation(Files& all, size_t file, const std::string& name, std::string_view speaker, std::string_view text) {
    File& f = all.files[file];
    std::vector<std::string> lines = {"=== " + name, sayText(speaker, text)};
    if (!f.lines.empty() && !mealkit::text::trim(f.lines.back().text).empty()) lines.insert(lines.begin(), "");
    const size_t first = lines.size() - 2;
    insertAfter(all, f, static_cast<u32>(f.lines.size()), lines);
    return f.lines[f.lines.size() - lines.size() + first].id;
}
inline void eraseBlock(File& f, u32 first, u32 last) { // with the blank lines after it, so none pile up
    while (last < f.lines.size() && mealkit::text::trim(f.lines[last].text).empty()) ++last;
    eraseRows(f, first, last);
}
inline void removeConversation(Files& all, const Parsed& p, size_t conversation) {
    const src::Conversation& c = p.sources.conversations[conversation];
    u32 last = c.row;
    for (const src::Line& l : c.lines) last = std::max(last, lastRow(l));
    eraseBlock(all.files[p.fileOf[conversation]], c.row, last);
}
// In its own line and in every <<jump>> to it
inline void renameConversation(Files& all, const Parsed& p, size_t conversation, const std::string& to) {
    const src::Conversation& c = p.sources.conversations[conversation];
    const std::string from = c.name;
    std::string& head = all.files[p.fileOf[conversation]].lines[c.row - 1].text;
    head = "=== " + to;
    for (File& f : all.files) {
        if (f.quest || f.readOnly) continue;
        for (TextLine& l : f.lines) {
            if (mealkit::text::trim(l.text).substr(0, 1) == "#") continue;
            for (size_t at = l.text.find("<<"); at != std::string::npos; at = l.text.find("<<", at + 2)) {
                const size_t close = l.text.find(">>", at);
                if (close == std::string::npos) break;
                std::string_view rest;
                if (mealkit::text::firstWord(std::string_view(l.text).substr(at + 2, close - at - 2), rest) == "jump" && rest == from) l.text.replace(at, close - at, "<<jump " + to);
            }
        }
    }
}
// A flag or event name, in every <<set>>, <<if>> (with or without "!") or <<event>>
inline void renameInCommands(Files& all, std::string_view from, const std::string& to, bool event) {
    for (File& f : all.files) {
        if (f.quest || f.readOnly) continue;
        for (TextLine& l : f.lines) {
            if (mealkit::text::trim(l.text).substr(0, 1) == "#") continue;
            for (size_t at = l.text.find("<<"); at != std::string::npos; at = l.text.find("<<", at + 2)) {
                const size_t close = l.text.find(">>", at);
                if (close == std::string::npos) break;
                std::string_view rest;
                const std::string word(mealkit::text::firstWord(std::string_view(l.text).substr(at + 2, close - at - 2), rest));
                if (event ? word != "event" : word != "set" && word != "if") continue;
                const bool no = !event && !rest.empty() && rest[0] == '!';
                if (rest.substr(no ? 1 : 0) == from) l.text.replace(at, close - at, "<<" + word + " " + (no ? "!" : "") + to);
            }
        }
    }
}

// ---- Quests
inline std::string cleanedValue(std::string_view text) { return std::string(mealkit::text::trim(detail::cleaned(text))); }

// Sets a field, or takes its line away when the value is empty. New ones go where a reader looks for them: an objective's beside the objective
// before it, the rest above the objectives
inline void setQuestField(Files& all, File& f, const QuestText& q, const std::string& key, std::string_view given) {
    const std::string value = cleanedValue(given);
    for (const QuestField& field : q.fields) {
        if (field.key != key) continue;
        if (value.empty()) eraseRows(f, field.row, field.row);
        else f.lines[field.row - 1].text = detail::indentOf(f.lines[field.row - 1].text) + key + " " + value;
        return;
    }
    if (value.empty()) return;
    const bool objective = key.rfind("objective[", 0) == 0;
    u32 after = q.row;
    for (const QuestField& field : q.fields) {
        const bool other = field.key.rfind("objective[", 0) == 0;
        if (objective ? !other || field.key.substr(0, 11) <= key.substr(0, 11) : !other) after = std::max(after, field.row);
    }
    insertAfter(all, f, after, {(q.fields.empty() ? std::string("  ") : detail::indentOf(f.lines[q.fields.front().row - 1].text)) + key + " " + value});
}
inline u32 addQuest(Files& all, size_t file, const std::string& name, std::string_view title) {
    File& f = all.files[file];
    std::vector<std::string> lines = {"quest " + name, "  title " + cleanedValue(title), "  objective[0].text Something to do", "  objective[0].count 1"};
    if (!f.lines.empty() && !mealkit::text::trim(f.lines.back().text).empty()) lines.insert(lines.begin(), "");
    insertAfter(all, f, static_cast<u32>(f.lines.size()), lines);
    return f.lines[f.lines.size() - 4].id;
}
inline void removeQuest(Files& all, size_t file, const QuestText& q) { eraseBlock(all.files[file], q.row, q.last); }
// In its own line and in the `after` of the others
inline void renameQuest(Files& all, const Parsed& p, size_t quest, const std::string& to) {
    const std::string from = p.quests[quest].second.name;
    for (size_t i = 0; i < p.quests.size(); ++i) {
        File& f = all.files[p.quests[i].first];
        if (i == quest) f.lines[p.quests[i].second.row - 1].text = "quest " + to;
        for (const QuestField& field : p.quests[i].second.fields)
            if (field.key == "after" && field.value == from) f.lines[field.row - 1].text = detail::indentOf(f.lines[field.row - 1].text) + "after " + to;
    }
}
// false: it has all it can have
inline bool addObjective(Files& all, size_t file, const QuestText& q) {
    const u32 n = q.objectives();
    if (n >= 4) return false;
    File& f = all.files[file];
    setQuestField(all, f, q, QuestText::objective(n, "text"), "Something to do");
    std::vector<std::string> errors;
    for (const QuestText& again : parseQuests(f, errors))
        if (again.name == q.name) {
            setQuestField(all, f, again, QuestText::objective(n, "count"), "1");
            break;
        }
    return true;
}
// The ones after it move up. false: it is the only one
inline bool removeObjective(File& f, const QuestText& q, u32 index) {
    if (q.objectives() <= 1) return false;
    std::vector<u32> gone;
    for (const QuestField& field : q.fields) {
        if (field.key.rfind("objective[", 0) != 0 || field.key.size() < 12) continue;
        const u32 at = static_cast<u32>(field.key[10] - '0');
        if (at == index) gone.push_back(field.row);
        else if (at > index && at < 10) {
            std::string& text = f.lines[field.row - 1].text;
            text[text.find("objective[") + 10] = static_cast<char>('0' + at - 1);
        }
    }
    std::sort(gone.begin(), gone.end());
    for (size_t i = gone.size(); i-- > 0;) eraseRows(f, gone[i], gone[i]);
    return true;
}

} // namespace dialogue::story
