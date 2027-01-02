#pragma once

#include "mealkit/core/TextFormat.h"

#include <string>
#include <string_view>
#include <vector>

// Dialogue scripts (docs/index.md "Writing scripts"): assets/dialogue/*.dialogue, written like a play. This header only parses text
// (no files: the game reads them at match start, see docs); build() in Dialogue.h turns the parsed conversations into a Script.
//   @format dialogue 1
//   === guard.ask                                  a conversation (target of <<jump>>)
//   Guard: What business do you have here?         "Speaker: text"; ": text" or text without "Name: " is narration
//   -> I have a pass. <<if has_pass>>              choices of the line above, up to 4: <<if flag>> <<if !flag>> <<set flag>>
//       Guard: Very well. <<event open_gate>>      the choice's lines, indented; afterwards the script goes on after the choices
//       <<end>>                                    a command line applies to the line above it (or to the choice before its first line)
//   -> Never mind.
//   Guard: Then move along. <<set met_guard>>      <<event name>> <<set flag>> <<set !flag>> <<jump conversation>> <<end>> <<voice sound>>
// A conversation ends at its last line; it never runs into the next ===.
//
// Portraits are declared before the first === of any file, and count for every file. The path is under assets/ (no spaces); `right`
// puts that speaker on the right side of the screen. A line picks the picture with <<face name>> and <<pose name>>:
//   portrait Guard = textures/portraits/guard.png
//   portrait Guard [angry] = textures/portraits/guard_angry.png
//   portrait Hero = textures/portraits/hero.png right
namespace dialogue {

using mealkit::u32;

namespace src {

struct Choice;

struct Line {
    std::string where; // "path(line)" for problems
    u32 row = 0;              // where the line is in its file, 1-based, for the editor
    std::vector<u32> commands; // the command lines under it that apply to it
    std::string speaker, text, event, set, voice, face, pose;
    std::string jump; // conversation name, "end", or "" (go on)
    std::vector<Choice> choices;
};

struct Choice {
    std::string where;
    u32 row = 0;
    std::vector<u32> commands;
    std::string text, need, set, jump;
    std::vector<Line> body;
};

struct Conversation {
    std::string name, where;
    u32 row = 0;
    std::vector<Line> lines;
};

// One picture of a speaker
struct Portrait {
    std::string where;
    std::string speaker; // as the lines write it
    std::string look;    // "", "<face>", "<pose>" or "<pose> <face>"
    std::string path;    // under assets/
    bool right = false;
};

} // namespace src

// Parsed conversations of every file, in the order the files were added (add them in listAssetFiles order: the same on every peer)
struct Sources {
    std::vector<src::Conversation> conversations;
    std::vector<src::Portrait> portraits;
};

namespace detail {

struct Row {
    std::string where;
    u32 number = 0;
    u32 indent = 0;
    std::string_view text;
};

inline bool validName(std::string_view s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
    return true;
}
inline bool validFlag(std::string_view s) { return validName(!s.empty() && s[0] == '!' ? s.substr(1) : s); }

struct Command {
    std::string name, value;
};

// "text <<a b>> <<c>>" → text "text", commands {a b}, {c}
inline std::string splitCommands(std::string_view s, const std::string& where, std::vector<Command>& cmds, std::vector<std::string>& errors) {
    cmds.clear();
    std::string text;
    size_t i = 0;
    while (i < s.size()) {
        const size_t open = s.find("<<", i);
        if (open == std::string_view::npos) {
            text += s.substr(i);
            break;
        }
        text += s.substr(i, open - i);
        const size_t close = s.find(">>", open + 2);
        if (close == std::string_view::npos) {
            errors.push_back(where + ": unclosed <<");
            break;
        }
        std::string_view value;
        const std::string_view name = mealkit::text::firstWord(s.substr(open + 2, close - open - 2), value);
        if (name.empty()) errors.push_back(where + ": empty <<>>");
        else cmds.push_back({std::string(name), std::string(value)});
        i = close + 2;
    }
    if (text.find(">>") != std::string::npos) errors.push_back(where + ": >> without <<");
    return std::string(mealkit::text::trim(text));
}

inline void target(const std::string& where, const Command& c, std::string& out, std::vector<std::string>& errors) {
    if (c.name == "end") {
        if (!c.value.empty()) errors.push_back(where + ": <<end>> takes nothing");
        out = "end";
    } else if (!validName(c.value)) {
        errors.push_back(where + ": bad jump target '" + c.value + "'");
    } else {
        out = c.value;
    }
}

inline void applyLine(const std::string& where, src::Line& line, const std::vector<Command>& cmds, std::vector<std::string>& errors) {
    for (const Command& c : cmds) {
        if (c.name == "event") {
            if (!validName(c.value)) errors.push_back(where + ": bad event name '" + c.value + "'");
            else if (!line.event.empty()) errors.push_back(where + ": a line has one event");
            else line.event = c.value;
        } else if (c.name == "set") {
            if (!validFlag(c.value)) errors.push_back(where + ": bad flag name '" + c.value + "'");
            else if (!line.set.empty()) errors.push_back(where + ": a line sets one flag");
            else line.set = c.value;
        } else if (c.name == "voice") {
            if (!validName(c.value)) errors.push_back(where + ": bad sound name '" + c.value + "'");
            else if (!line.voice.empty()) errors.push_back(where + ": a line has one voice");
            else line.voice = c.value;
        } else if (c.name == "face" || c.name == "pose") {
            std::string& out = c.name == "face" ? line.face : line.pose;
            if (!validName(c.value)) errors.push_back(where + ": bad " + c.name + " name '" + c.value + "'");
            else if (!out.empty()) errors.push_back(where + ": a line has one " + c.name);
            else out = c.value;
        } else if (c.name == "jump" || c.name == "end") {
            target(where, c, line.jump, errors);
        } else {
            errors.push_back(where + ": <<" + c.name + ">> doesn't go on a line (event, set, jump, end, voice, face, pose)");
        }
    }
}

inline void applyChoice(const std::string& where, src::Choice& choice, const std::vector<Command>& cmds, std::vector<std::string>& errors) {
    for (const Command& c : cmds) {
        if (c.name == "if") {
            if (!validFlag(c.value)) errors.push_back(where + ": bad flag name '" + c.value + "'");
            else if (!choice.need.empty()) errors.push_back(where + ": a choice has one <<if>>");
            else choice.need = c.value;
        } else if (c.name == "set") {
            if (!validFlag(c.value)) errors.push_back(where + ": bad flag name '" + c.value + "'");
            else if (!choice.set.empty()) errors.push_back(where + ": a choice sets one flag");
            else choice.set = c.value;
        } else if (c.name == "jump" || c.name == "end") {
            target(where, c, choice.jump, errors);
        } else {
            errors.push_back(where + ": <<" + c.name + ">> doesn't go on a choice (if, set, jump, end)");
        }
    }
}

// "portrait Guard [angry] = textures/guard_angry.png right"
inline bool portrait(const Row& r, Sources& sources, std::vector<std::string>& errors) {
    std::string_view rest;
    if (mealkit::text::firstWord(r.text, rest) != "portrait") return false;
    const size_t equals = rest.find('=');
    src::Portrait p;
    p.where = r.where;
    std::string_view who = equals == std::string_view::npos ? std::string_view() : mealkit::text::trim(rest.substr(0, equals));
    if (const size_t open = who.find('['); open != std::string_view::npos && who.back() == ']') {
        std::string_view look = mealkit::text::trim(who.substr(open + 1, who.size() - open - 2)), second;
        const std::string_view first = mealkit::text::firstWord(look, second);
        p.look = std::string(first);
        if (!second.empty()) p.look += " " + std::string(second);
        if (!validName(first) || (!second.empty() && !validName(second))) errors.push_back(r.where + ": bad look name in [" + std::string(look) + "]");
        who = mealkit::text::trim(who.substr(0, open));
    }
    std::string_view side;
    const std::string_view path = equals == std::string_view::npos ? std::string_view() : mealkit::text::firstWord(mealkit::text::trim(rest.substr(equals + 1)), side);
    if (who.empty() || path.empty() || (!side.empty() && side != "left" && side != "right")) {
        errors.push_back(r.where + ": write 'portrait Speaker [look] = path/under/assets.png' (then 'right' for the right side)");
        return true;
    }
    p.speaker = std::string(who);
    p.path = std::string(path);
    p.right = side == "right";
    sources.portraits.push_back(std::move(p));
    return true;
}

// rows[a, b) at one indentation; owner = the choice whose body this is (nullptr at the top)
inline std::vector<src::Line> parseBlock(const std::vector<Row>& rows, size_t a, size_t b, src::Choice* owner, std::vector<std::string>& errors) {
    std::vector<src::Line> block;
    const u32 base = a < b ? rows[a].indent : 0;
    std::vector<Command> cmds;
    size_t i = a;
    while (i < b) {
        const Row& r = rows[i];
        if (r.indent != base) {
            errors.push_back(r.where + ": unexpected indentation");
            ++i;
            continue;
        }
        if (r.text.rfind("->", 0) == 0) {
            if (block.empty()) {
                errors.push_back(r.where + ": a choice needs a line above it");
                ++i;
                continue;
            }
            src::Choice choice;
            choice.where = r.where;
            choice.row = r.number;
            choice.text = splitCommands(r.text.substr(2), r.where, cmds, errors);
            if (choice.text.empty()) errors.push_back(r.where + ": a choice needs text");
            applyChoice(r.where, choice, cmds, errors);
            size_t j = i + 1;
            while (j < b && rows[j].indent > base) ++j;
            if (j > i + 1) choice.body = parseBlock(rows, i + 1, j, &choice, errors);
            src::Line& line = block.back();
            if (line.choices.size() == 4) errors.push_back(r.where + ": more than 4 choices");
            else line.choices.push_back(std::move(choice));
            i = j;
            continue;
        }
        std::string text = splitCommands(r.text, r.where, cmds, errors);
        if (text.empty()) { // a command line
            if (!block.empty()) {
                if (!block.back().choices.empty()) errors.push_back(r.where + ": a command after choices belongs on a line or inside a choice");
                else applyLine(r.where, block.back(), cmds, errors), block.back().commands.push_back(r.number);
            } else if (owner) {
                owner->commands.push_back(r.number);
                applyChoice(r.where, *owner, cmds, errors);
            } else {
                errors.push_back(r.where + ": a command needs a line above it");
            }
            ++i;
            continue;
        }
        src::Line line;
        line.where = r.where;
        line.row = r.number;
        if (text[0] == ':') {
            line.text = std::string(mealkit::text::trim(std::string_view(text).substr(1)));
        } else {
            const size_t k = text.find(": ");
            if (k != std::string::npos && k > 0) {
                line.speaker = std::string(mealkit::text::trim(std::string_view(text).substr(0, k)));
                line.text = std::string(mealkit::text::trim(std::string_view(text).substr(k + 2)));
            } else {
                line.text = text;
            }
        }
        if (line.text.empty()) errors.push_back(r.where + ": a line needs text");
        applyLine(r.where, line, cmds, errors);
        block.push_back(std::move(line));
        ++i;
    }
    return block;
}

} // namespace detail

// Parses one file's text into sources. Problems go to errors as "path(line): message". Returns false if there were problems.
inline bool parse(Sources& sources, std::string_view text, const std::string& path, std::vector<std::string>& errors) {
    const size_t before = errors.size();
    mealkit::text::LineReader reader(text, mealkit::text::kDialogue, path);
    std::vector<detail::Row> rows;
    mealkit::text::Line line;
    while (reader.next(line)) rows.push_back({path + "(" + std::to_string(line.number) + ")", line.number, line.indent, line.text});
    errors.insert(errors.end(), reader.errors().begin(), reader.errors().end());
    size_t i = 0;
    while (i < rows.size()) {
        if (rows[i].text.rfind("===", 0) != 0) {
            if (detail::portrait(rows[i], sources, errors)) {
                ++i;
                continue;
            }
            errors.push_back(rows[i].where + ": text before the first '=== name'");
            ++i;
            continue;
        }
        src::Conversation c;
        c.where = rows[i].where;
        c.row = rows[i].number;
        c.name = std::string(mealkit::text::trim(rows[i].text.substr(3)));
        if (!detail::validName(c.name)) errors.push_back(c.where + ": bad conversation name '" + c.name + "' (letters, digits, _ - .)");
        size_t j = i + 1;
        while (j < rows.size() && rows[j].text.rfind("===", 0) != 0) ++j;
        c.lines = detail::parseBlock(rows, i + 1, j, nullptr, errors);
        if (c.lines.empty()) errors.push_back(c.where + ": '" + c.name + "' has no lines");
        sources.conversations.push_back(std::move(c));
        i = j;
    }
    return errors.size() == before;
}

} // namespace dialogue
