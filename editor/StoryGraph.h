#pragma once

// What the Story window draws, worked out from the files (StoryText.h) and the flow rows: boxes for stretches of conversation, quests, story
// flags and what starts or follows them, and the lines between. And what pulling or deleting a line means. No Dear ImGui: tests/Tests.cpp runs it.
#include "dialogue/editor/StoryText.h"

#include "mealkit/core/Composition.h"

#include <map>
#include <optional>
#include <set>

namespace dialogue::story {

using FlowRow = mealkit::systems::FlowRow;
struct Flow {
    std::string id;
    FlowRow row;
};

enum class NodeKind { Talk, Passage, Quest, Event, Action, Flag, Missing };
enum class RowKind { Say, Pick, About, Objective, Started, Completed, Failed };
enum class EdgeKind {
    Next,      // the line after it, after its answers too
    Answer,    // to the lines said after an answer
    Otherwise, // when no answer can be picked
    Jump,
    Flow,      // a flow row
    After,     // a quest waits for another
    Sets,      // a line or an answer sets a flag
    Needs,     // an answer is there only with (or without) a flag
};

struct Row {
    RowKind kind = RowKind::Say;
    u32 id = 0; // of the text line; an objective's number from 0
    std::string lead, text, note;
    bool in = false, out = false;
    std::string need; // "flag" or "!flag"
};
struct Node {
    std::string key;
    NodeKind kind = NodeKind::Talk;
    std::string name; // the conversation, quest, flag, "system.event" or "system.action"
    std::string title, badge, problem, tooltip;
    size_t file = 0;
    bool elsewhere = false; // in a file that isn't shown: only its title
    bool in = false, out = false;
    std::vector<Row> rows;
    std::string from; // Event: what the event is from ("" any)
};
struct End {
    std::string node;
    int row = -1;
    bool operator==(const End&) const = default;
};
struct Edge {
    End from, to;
    EdgeKind kind = EdgeKind::Next;
    std::string label;
    std::string flow; // the flow row's id
};
struct Mistake {
    std::string text, node; // node "": not in a box
    int row = -1;
};
struct Graph {
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::vector<Mistake> mistakes;
    std::vector<u32> reading; // the text line of every line of the built Script, by its number

    const Node* find(const std::string& key) const {
        for (const Node& n : nodes)
            if (n.key == key) return &n;
        return nullptr;
    }
    // The box and row that show a text line (a line or an answer)
    bool where(u32 id, std::string& node, int& row) const {
        for (const Node& n : nodes)
            for (size_t r = 0; r < n.rows.size(); ++r)
                if ((n.rows[r].kind == RowKind::Say || n.rows[r].kind == RowKind::Pick) && n.rows[r].id == id) {
                    node = n.key, row = static_cast<int>(r);
                    return true;
                }
        return false;
    }
};
struct Shown {
    std::string file;  // only what is in this one ("dialogue/guide.dialogue") and what it is linked with; "": everything
    bool flags = true; // flags as boxes
};

inline std::string talkKey(const std::string& conversation) { return "talk " + conversation; }
inline std::string questKey(const std::string& quest) { return "quest " + quest; }
inline std::string flagKey(const std::string& flag) { return "flag " + flag; }

namespace detail {

inline std::string plainFlag(const std::string& f) { return std::string(dialogue::detail::flagName(f)); }

struct Builder {
    const Files& files;
    const Parsed& parsed;
    const std::vector<Flow>& flows;
    Graph g;
    std::map<std::string, std::vector<End>> events; // <<event name>> -> the lines that have it
    size_t file = 0;
    std::string conversation;
    u32 passages = 0;

    size_t add(Node n) {
        g.nodes.push_back(std::move(n));
        return g.nodes.size() - 1;
    }
    void edge(End from, End to, EdgeKind kind, std::string label = {}, std::string flow = {}) { g.edges.push_back({std::move(from), std::move(to), kind, std::move(label), std::move(flow)}); }

    static std::string tags(const src::Line& l) {
        std::string out;
        const auto tag = [&](const char* what, const std::string& value) {
            if (!value.empty()) out += (out.empty() ? "" : ", ") + std::string(what) + value;
        };
        tag("event ", l.event);
        if (!l.set.empty()) tag(l.set[0] == '!' ? "clears " : "sets ", plainFlag(l.set));
        tag("voice ", l.voice), tag("face ", l.face), tag("pose ", l.pose);
        if (l.jump == "end") tag("", "ends here");
        return out;
    }
    static std::string tags(const src::Choice& c, bool ends) {
        std::string out;
        if (!c.need.empty()) out = (c.need[0] == '!' ? "only without " : "only with ") + plainFlag(c.need);
        if (!c.set.empty()) out += (out.empty() ? "" : ", ") + std::string(c.set[0] == '!' ? "clears " : "sets ") + plainFlag(c.set);
        if (ends) out += (out.empty() ? "" : ", ") + std::string("ends here");
        return out;
    }

    // Where a stretch of conversation goes: a box, or nothing (it ends)
    struct Goal {
        std::string key; // "" the end
    };
    void leave(End from, const std::string& jump, const Goal& next, EdgeKind kind) {
        if (jump == "end") return;
        if (!jump.empty()) edge(std::move(from), {talkKey(jump), -1}, EdgeKind::Jump);
        else if (!next.key.empty()) edge(std::move(from), {next.key, -1}, kind);
    }
    std::string passageKey(u32 number) const { return "part " + conversation + "/" + std::to_string(number); }

    // The lines of one level, cut into boxes after every line with answers. `into`: the box the first ones go in. `after`: where the last one goes on
    void block(const std::vector<src::Line>& lines, size_t into, const Goal& after) {
        const File& f = files.files[file];
        size_t node = into;
        for (size_t i = 0; i < lines.size(); ++i) {
            const src::Line& l = lines[i];
            const u32 id = idOf(f, l.row);
            g.reading.push_back(id);
            const int row = static_cast<int>(g.nodes[node].rows.size());
            const std::string key = g.nodes[node].key;
            g.nodes[node].rows.push_back({RowKind::Say, id, l.speaker, l.text, tags(l), false, true, {}});
            if (!l.event.empty()) events[l.event].push_back({key, row});
            if (!l.set.empty()) flagEdges.push_back({{key, row}, {flagKey(plainFlag(l.set)), -1}, EdgeKind::Sets, l.set[0] == '!' ? "clears" : "", {}});
            const bool more = i + 1 < lines.size();
            if (l.choices.empty() && l.jump.empty() && more) continue; // the next line is in the same box
            size_t nextNode = 0;
            Goal next = after;
            if (more) {
                Node n;
                n.key = passageKey(++passages), n.kind = NodeKind::Passage, n.name = conversation, n.title = "...", n.file = file, n.in = true;
                next.key = n.key;
                nextNode = add(std::move(n));
            }
            bool always = false;
            for (const src::Choice& c : l.choices) {
                always = always || c.need.empty();
                const int pick = static_cast<int>(g.nodes[node].rows.size());
                const bool ends = c.jump == "end" || (c.jump.empty() && c.body.empty() && next.key.empty());
                g.nodes[node].rows.push_back({RowKind::Pick, idOf(f, c.row), ">", c.text, tags(c, ends), !c.need.empty(), true, c.need});
                if (!c.need.empty()) flagEdges.push_back({{flagKey(plainFlag(c.need)), -1}, {key, pick}, EdgeKind::Needs, c.need[0] == '!' ? "without" : "", {}});
                if (!c.set.empty()) flagEdges.push_back({{key, pick}, {flagKey(plainFlag(c.set)), -1}, EdgeKind::Sets, c.set[0] == '!' ? "clears" : "", {}});
                if (!c.jump.empty()) leave({key, pick}, c.jump, next, EdgeKind::Jump);
                if (!c.body.empty()) {
                    Node n;
                    n.key = passageKey(++passages), n.kind = NodeKind::Passage, n.name = conversation, n.title = c.text, n.file = file, n.in = true;
                    if (c.jump.empty()) edge({key, pick}, {n.key, -1}, EdgeKind::Answer);
                    const size_t body = add(std::move(n));
                    block(c.body, body, next);
                } else if (c.jump.empty()) {
                    leave({key, pick}, {}, next, EdgeKind::Next);
                }
            }
            if (l.choices.empty()) leave({key, row}, l.jump, next, EdgeKind::Next);
            else if (!always) {
                if (!l.jump.empty()) leave({key, row}, l.jump, next, EdgeKind::Jump);
                else if (!next.key.empty()) edge({key, row}, {next.key, -1}, EdgeKind::Otherwise, "no answer possible");
            }
            if (more) node = nextNode;
        }
    }
    std::vector<Edge> flagEdges;

    void quest(size_t at) {
        const auto& [inFile, q] = parsed.quests[at];
        Node n;
        n.key = questKey(q.name), n.kind = NodeKind::Quest, n.name = q.name, n.file = inFile, n.in = true;
        n.title = q.get("title").empty() ? q.name : q.get("title");
        n.badge = q.name;
        if (q.get("autoStart") == "true") n.badge += ", starts by itself";
        if (!q.get("timeLimit").empty() && q.get("timeLimit") != "0") n.badge += ", " + q.get("timeLimit") + " s";
        if (q.get("inOrder") == "true") n.badge += ", in order";
        if (!q.get("about").empty()) n.rows.push_back({RowKind::About, 0, {}, q.get("about"), {}, false, false, {}});
        bool needed = false;
        for (u32 o = 0; o < q.objectives(); ++o) {
            const std::string &count = q.get(QuestText::objective(o, "count")), &text = q.get(QuestText::objective(o, "text"));
            const bool optional = q.get(QuestText::objective(o, "optional")) == "true";
            needed = needed || !optional;
            n.rows.push_back({RowKind::Objective, o, count == "1" ? std::string() : count + "x", text.empty() ? "Objective " + std::to_string(o + 1) : text, optional ? "optional" : "", true, true, {}});
        }
        n.rows.push_back({RowKind::Started, 0, {}, "When it starts", {}, false, true, {}});
        n.rows.push_back({RowKind::Completed, 0, {}, "When it is completed", {}, false, true, {}});
        n.rows.push_back({RowKind::Failed, 0, {}, "When it fails", {}, false, true, {}});
        if (!needed) n.problem = "It needs an objective with a count that isn't optional";
        for (size_t other = 0; other < at; ++other)
            if (parsed.quests[other].second.name == q.name) n.problem = "Another quest has this name too";
        if (at >= 16) n.problem = "More than 16 quests"; // quest::kMaxQuests
        if (const std::string& after = q.get("after"); !after.empty()) {
            bool known = false;
            for (const auto& [_, o] : parsed.quests) known = known || o.name == after;
            if (known) afterEdges.emplace_back(after, q.name);
            else n.problem = "It waits for a quest that isn't there: " + after;
        }
        if (!n.problem.empty()) g.mistakes.push_back({n.name + ": " + n.problem, n.key, -1});
        add(std::move(n));
    }
    std::vector<std::pair<std::string, std::string>> afterEdges;

    static int rowOfKind(const Node& n, RowKind kind, u32 id = 0) {
        for (size_t r = 0; r < n.rows.size(); ++r)
            if (n.rows[r].kind == kind && (kind != RowKind::Objective || n.rows[r].id == id)) return static_cast<int>(r);
        return -1;
    }
    Node& event(const std::string& when, const std::string& from) {
        const std::string key = "on " + when + (from.empty() ? "" : " " + from);
        for (Node& n : g.nodes)
            if (n.key == key) return n;
        Node n;
        n.key = key, n.kind = NodeKind::Event, n.name = when, n.from = from, n.title = when, n.badge = from.empty() ? "" : "from " + from, n.out = true;
        return g.nodes[add(std::move(n))];
    }
    // "first_quest" or "first_quest.2" -> its box, row -1 without a number
    bool questEnd(const std::string& name, RowKind whole, End& out) const {
        const size_t dot = name.find('.');
        for (const Node& n : g.nodes) {
            if (n.kind != NodeKind::Quest || n.name != name.substr(0, dot)) continue;
            if (dot != std::string::npos) {
                if (dot + 2 != name.size() || name[dot + 1] < '1' || name[dot + 1] > '4') return false;
                const int row = rowOfKind(n, RowKind::Objective, static_cast<u32>(name[dot + 1] - '1'));
                if (row < 0) return false;
                out = {n.key, row};
            } else {
                out = {n.key, whole == RowKind::About ? -1 : rowOfKind(n, whole)};
            }
            return true;
        }
        return false;
    }

    void flow(const Flow& f) {
        const FlowRow& r = f.row;
        const auto ours = [](const std::string& name) { return name.rfind("dialogue.", 0) == 0 || name.rfind("quest.", 0) == 0; };
        if (!ours(r.when) && !ours(r.also) && !ours(r.run)) return;
        // Where it comes from
        std::vector<End> from;
        End one;
        if (r.when == "dialogue.event" && !r.from.empty()) {
            if (const auto it = events.find(r.from); it != events.end()) from = it->second;
        } else if (r.when.rfind("quest.", 0) == 0 && !r.from.empty()) {
            const RowKind kind = r.when == "quest.started" ? RowKind::Started : r.when == "quest.completed" ? RowKind::Completed : r.when == "quest.failed" ? RowKind::Failed : RowKind::Objective;
            if (questEnd(r.from, kind, one) && one.row >= 0) from.push_back(one);
        }
        if (from.empty()) {
            Node& n = event(r.when, r.from);
            if (!r.from.empty() && (r.when == "dialogue.event" || r.when.rfind("quest.", 0) == 0) && n.problem.empty()) {
                n.problem = r.when == "dialogue.event" ? "No line has <<event " + r.from + ">>" : "There is no quest " + r.from;
                g.mistakes.push_back({"Flow row " + f.id + ": " + n.problem, n.key, -1});
            }
            from.push_back({n.key, -1});
        }
        // Where it goes
        std::string label = r.also.empty() ? std::string() : "and " + r.also;
        const auto note = [&](const std::string& text) { label += (label.empty() ? "" : ", ") + text; };
        End to;
        if (r.run == "dialogue.start") {
            to = {talkKey(r.with), -1};
        } else if (r.run.rfind("quest.", 0) == 0 && questEnd(r.with, RowKind::About, to)) {
            if (r.run == "quest.count") {
                if (r.amount != 1.0f) { // const-ok: written in a table
                    char text[32];
                    std::snprintf(text, sizeof(text), "+%g", static_cast<double>(r.amount));
                    note(text);
                } else if (to.row < 0) note("counts");
            } else if (r.run != "quest.start") note(r.run.substr(6));
        } else if (r.run == "dialogue.set" || r.run == "dialogue.clear") {
            to = {flagKey(r.with), -1};
            if (r.run == "dialogue.clear") note("clears");
            wantedFlags.insert(r.with);
        } else {
            Node n;
            n.key = "do " + f.id, n.kind = NodeKind::Action, n.name = r.run, n.title = r.run, n.in = true;
            n.badge = r.with;
            if (r.run.rfind("quest.", 0) == 0) n.problem = "There is no quest " + r.with, g.mistakes.push_back({"Flow row " + f.id + ": " + n.problem, n.key, -1});
            to = {n.key, -1};
            add(std::move(n));
        }
        for (const End& e : from) edge(e, to, EdgeKind::Flow, label, f.id);
    }
    std::set<std::string> wantedFlags;
};

} // namespace detail

inline Graph buildGraph(const Files& files, const Parsed& parsed, const std::vector<Flow>& flows, const Shown& shown = {}) {
    detail::Builder b{files, parsed, flows, {}, {}, 0, {}, 0, {}, {}, {}};
    std::set<std::string> seen;
    for (size_t i = 0; i < parsed.sources.conversations.size(); ++i) {
        const src::Conversation& c = parsed.sources.conversations[i];
        b.file = parsed.fileOf[i], b.conversation = c.name, b.passages = 0;
        Node n;
        n.key = talkKey(c.name), n.kind = NodeKind::Talk, n.name = c.name, n.title = c.name, n.file = b.file, n.in = true;
        if (!seen.insert(c.name).second) n.key += "#" + std::to_string(i); // twice: build() says so
        b.block(c.lines, b.add(std::move(n)), {});
    }
    for (size_t i = 0; i < parsed.quests.size(); ++i) b.quest(i);
    for (const auto& [from, to] : b.afterEdges) {
        End completed;
        if (b.questEnd(from, RowKind::Completed, completed)) b.edge(completed, {questKey(to), -1}, EdgeKind::After, "then");
    }
    for (const Flow& f : flows) b.flow(f);

    Graph& g = b.g;
    // Flags that something waits for: the others are only noted on their lines
    std::set<std::string> flags = b.wantedFlags;
    for (const Edge& e : b.flagEdges)
        if (e.kind == EdgeKind::Needs) flags.insert(e.from.node.substr(5));
    for (const std::string& f : flags) {
        Node n;
        n.key = flagKey(f), n.kind = NodeKind::Flag, n.name = f, n.title = f, n.badge = "story flag", n.in = n.out = true;
        b.add(std::move(n));
    }
    for (Edge& e : b.flagEdges)
        if (flags.count((e.kind == EdgeKind::Needs ? e.from.node : e.to.node).substr(5))) g.edges.push_back(std::move(e));

    // Jumps and rows to a conversation that isn't there
    std::set<std::string> keys, arrived;
    for (const Node& n : g.nodes) keys.insert(n.key);
    for (size_t i = 0; i < g.edges.size(); ++i) {
        const Edge e = g.edges[i];
        arrived.insert(e.to.node);
        if (keys.count(e.to.node)) continue;
        Node n;
        n.key = e.to.node, n.kind = NodeKind::Missing, n.name = e.to.node.substr(5), n.title = n.name.empty() ? "?" : n.name, n.in = true;
        n.problem = n.name.empty() ? "The flow row names no conversation" : "There is no conversation with this name";
        g.mistakes.push_back({(e.flow.empty() ? "" : "Flow row " + e.flow + ": ") + n.problem + (n.name.empty() ? "" : ": " + n.name), n.key, -1});
        keys.insert(n.key);
        g.nodes.push_back(std::move(n));
    }
    for (Node& n : g.nodes) {
        if (arrived.count(n.key)) continue;
        if (n.kind == NodeKind::Passage) {
            n.problem = "Nothing leads here: what stands before it always goes somewhere else";
            g.mistakes.push_back({n.name + ": nothing leads to \"" + (n.rows.empty() ? n.title : n.rows.front().text) + "\"", n.key, -1});
        } else if (n.kind == NodeKind::Talk) {
            n.tooltip = "No flow row and no other conversation starts it. The game's code may";
        } else if (n.kind == NodeKind::Flag) {
            n.tooltip = "No line, answer or flow row sets it. The game's code may";
        }
    }
    // What the parser and build() found, at the line they name
    std::vector<std::string> errors = parsed.errors;
    Script script;
    build(script, parsed.sources, &errors);
    for (const std::string& e : errors) {
        if (e.find("jump to unknown conversation") != std::string::npos) continue; // has a box of its own
        Mistake m{e, {}, -1};
        const size_t open = e.find('('), close = e.find("):");
        if (open != std::string::npos && close != std::string::npos && open < close)
            for (const File& f : files.files) {
                if (e.compare(0, open, f.asset) != 0 || f.asset.size() != open) continue;
                const u32 row = static_cast<u32>(std::strtoul(e.c_str() + open + 1, nullptr, 10));
                if (f.quest) {
                    for (const auto& [inFile, q] : parsed.quests)
                        if (&files.files[inFile] == &f && row >= q.row && row <= q.last) m.node = questKey(q.name);
                } else {
                    for (u32 r = row; r > 0 && m.node.empty(); --r) { // a command line belongs to the one above it
                        g.where(idOf(f, r), m.node, m.row);
                        for (size_t c = 0; c < parsed.sources.conversations.size() && m.node.empty(); ++c)
                            if (&files.files[parsed.fileOf[c]] == &f && parsed.sources.conversations[c].row == r) m.node = talkKey(parsed.sources.conversations[c].name);
                    }
                }
            }
        if (!m.node.empty())
            for (Node& n : g.nodes)
                if (n.key == m.node) n.problem += (n.problem.empty() ? "" : "\n") + e;
        g.mistakes.push_back(std::move(m));
    }

    if (!shown.flags) {
        std::erase_if(g.nodes, [](const Node& n) { return n.kind == NodeKind::Flag; });
        std::erase_if(g.edges, [](const Edge& e) { return e.to.node.rfind("flag ", 0) == 0 || e.from.node.rfind("flag ", 0) == 0; });
        for (Node& n : g.nodes)
            for (Row& r : n.rows)
                if (r.kind == RowKind::Pick) r.in = false;
    }
    if (!shown.file.empty()) { // this file whole, its neighbours, and conversations of other files as names
        const auto here = [&](const Node& n) { return (n.kind == NodeKind::Talk || n.kind == NodeKind::Passage || n.kind == NodeKind::Quest) && files.files[n.file].asset == shown.file; };
        std::set<std::string> in, beside;
        for (const Node& n : g.nodes)
            if (here(n)) in.insert(n.key);
        for (const Edge& e : g.edges) {
            if (in.count(e.from.node)) beside.insert(e.to.node);
            if (in.count(e.to.node)) beside.insert(e.from.node);
        }
        std::erase_if(g.edges, [&](const Edge& e) { return !in.count(e.from.node) && !in.count(e.to.node); });
        std::erase_if(g.nodes, [&](const Node& n) { return !in.count(n.key) && !beside.count(n.key); });
        for (Node& n : g.nodes) {
            if (in.count(n.key) || (n.kind != NodeKind::Talk && n.kind != NodeKind::Passage && n.kind != NodeKind::Quest)) continue;
            n.elsewhere = n.out = n.in = true;
            n.badge = files.files[n.file].asset;
            if (n.kind == NodeKind::Passage) n.title = n.name;
            n.rows.clear();
            for (Edge& e : g.edges) {
                if (e.from.node == n.key) e.from.row = -1;
                if (e.to.node == n.key) e.to.row = -1;
            }
        }
    }
    return std::move(b.g);
}

// ---------------------------------------------------------------- Lines pulled and deleted

// What an edit did to the files and wants done to the flow table
struct Change {
    std::string why;  // it can't be done, and the files are as they were
    std::string name; // for the undo step
    std::optional<Flow> add;
    std::string remove; // a flow row's id
    explicit operator bool() const { return why.empty(); }
};

inline std::vector<std::string> eventNames(const Parsed& p) {
    std::vector<std::string> flags, events;
    for (const src::Conversation& c : p.sources.conversations) dialogue::detail::collectNames(c.lines, flags, events);
    std::sort(events.begin(), events.end());
    return events;
}
inline std::vector<std::string> flagNames(const Parsed& p, const std::vector<Flow>& flows) {
    std::vector<std::string> flags, events;
    for (const src::Conversation& c : p.sources.conversations) dialogue::detail::collectNames(c.lines, flags, events);
    for (const Flow& f : flows)
        if (f.row.run == "dialogue.set" || f.row.run == "dialogue.clear") dialogue::detail::addName(flags, f.row.with);
    std::sort(flags.begin(), flags.end());
    return flags;
}

namespace detail {
inline std::string rowId(std::string base, const std::vector<Flow>& flows) {
    for (char& c : base)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) c = '_';
    std::vector<std::string> taken;
    for (const Flow& f : flows) taken.push_back(f.id);
    return freeName(base, taken);
}
} // namespace detail

// A line from one dot to another. Changes the files, or says why not
inline Change connect(Files& files, const Parsed& p, const Graph& g, const std::vector<Flow>& flows, const End& from, const End& to) {
    Change out;
    const auto no = [&](const char* why) {
        out.why = why;
        return out;
    };
    const Node *a = g.find(from.node), *b = g.find(to.node);
    if (!a || !b) return no("It is gone");
    const Row* const ra = from.row >= 0 && from.row < static_cast<int>(a->rows.size()) ? &a->rows[static_cast<size_t>(from.row)] : nullptr;
    const Row* const rb = to.row >= 0 && to.row < static_cast<int>(b->rows.size()) ? &b->rows[static_cast<size_t>(to.row)] : nullptr;
    const bool spoken = ra && (ra->kind == RowKind::Say || ra->kind == RowKind::Pick);
    Place at;
    if (spoken) {
        if (!find(files, p, ra->id, at)) return no("It is gone");
        if (files.files[at.file].readOnly) return no("A module's own file isn't changed here");
    }
    const auto commands = [&]() -> const std::vector<u32>& { return at.choice ? at.choice->commands : at.line->commands; };
    const auto row = [&] { return at.choice ? at.choice->row : at.line->row; };
    if (b->kind == NodeKind::Passage) return no("Lines lead to the start of a conversation. Right-click this part to give it a name of its own");
    if (a->kind == NodeKind::Flag) {
        if (!rb || rb->kind != RowKind::Pick) return no("A flag opens an answer: pull it to one");
        if (!find(files, p, rb->id, at) || !at.choice) return no("It is gone");
        if (files.files[at.file].readOnly) return no("A module's own file isn't changed here");
        setCommand(files.files[at.file], at.choice->row, at.choice->commands, "if", a->name);
        out.name = "Wait for " + a->name;
        return out;
    }
    if (rb && rb->kind == RowKind::Pick) return no("An answer waits for a flag: pull from one");
    if (b->kind == NodeKind::Flag && spoken) {
        const std::string& has = at.choice ? at.choice->set : at.line->set;
        if (!has.empty() && detail::plainFlag(has) != b->name) return no("It sets another flag already, and it can set one");
        setCommand(files.files[at.file], row(), commands(), "set", b->name);
        out.name = "Set " + b->name;
        return out;
    }
    if (b->kind == NodeKind::Talk && spoken) { // the conversation goes on there
        if (at.choice && !at.choice->body.empty()) return no("Something is said after this answer: pull from its last line");
        if (!at.choice && !at.line->choices.empty()) return no("It has answers: pull from each of them");
        if (!at.choice && at.at + 1 < at.block->size()) return no("Only the last line of a box goes on somewhere else");
        setCommand(files.files[at.file], row(), commands(), "jump", b->name);
        out.name = "Go to " + b->name;
        return out;
    }
    if (b->kind == NodeKind::Quest && !rb && ra && ra->kind == RowKind::Completed) { // one quest after the other
        if (a == b) return no("A quest can't wait for itself");
        for (const auto& [file, q] : p.quests) {
            if (q.name != b->name) continue;
            if (files.files[file].readOnly) return no("A module's own file isn't changed here");
            std::string before = a->name; // a circle would never start
            for (size_t steps = 0; steps <= p.quests.size() && !before.empty(); ++steps) {
                if (before == b->name) return no("They would wait for each other");
                std::string next;
                for (const auto& [_, other] : p.quests)
                    if (other.name == before) next = other.get("after");
                before = next;
            }
            setQuestField(files, files.files[file], q, "after", a->name);
            out.name = b->name + " after " + a->name;
            return out;
        }
        return no("It is gone");
    }

    // Everything else is a flow row
    Flow f;
    if (b->kind == NodeKind::Talk) {
        f.row.run = "dialogue.start", f.row.with = b->name;
    } else if (b->kind == NodeKind::Flag) {
        f.row.run = "dialogue.set", f.row.with = b->name;
    } else if (b->kind == NodeKind::Quest) {
        f.row.run = rb ? "quest.count" : "quest.start";
        f.row.with = b->name + (rb ? "." + std::to_string(rb->id + 1) : "");
    } else {
        return no("It can't go there");
    }
    f.id = detail::rowId(f.row.run.substr(f.row.run.find('.') + 1) + "_" + f.row.with, flows);
    if (spoken) {
        if (at.choice) return no("An answer reports no event: pull from a line said after it");
        f.row.when = "dialogue.event";
        f.row.from = at.line->event;
        if (f.row.from.empty()) {
            f.row.from = freeName(f.id, eventNames(p));
            setCommand(files.files[at.file], row(), commands(), "event", f.row.from);
        }
    } else if (a->kind == NodeKind::Quest && ra) {
        f.row.when = ra->kind == RowKind::Started ? "quest.started" : ra->kind == RowKind::Completed ? "quest.completed" : ra->kind == RowKind::Failed ? "quest.failed" : "quest.objectiveDone";
        f.row.from = a->name + (ra->kind == RowKind::Objective ? "." + std::to_string(ra->id + 1) : "");
    } else if (a->kind == NodeKind::Event) {
        f.row.when = a->name, f.row.from = a->from;
    } else {
        return no("Nothing can start here");
    }
    for (const Flow& other : flows)
        if (other.row.when == f.row.when && other.row.from == f.row.from && other.row.run == f.row.run && other.row.with == f.row.with && other.row.also.empty()) return no("They are connected already");
    out.name = f.row.run + " " + f.row.with;
    out.add = f;
    return out;
}

inline bool canDelete(const Edge& e) { return e.kind != EdgeKind::Next && e.kind != EdgeKind::Answer && e.kind != EdgeKind::Otherwise; }

// Makes the part of a conversation in one box, up to the end of its level, a conversation of its own, so other lines can lead to it. Whatever led
// to it jumps there now
inline Change split(Files& files, const Parsed& p, const Graph& g, const std::string& node, const std::string& name) {
    Change out;
    out.name = "Make " + name;
    Place at;
    const Node* n = g.find(node);
    if (!n || n->kind != NodeKind::Passage || n->rows.empty() || !find(files, p, n->rows.front().id, at)) {
        out.why = "It is gone";
        return out;
    }
    File& f = files.files[at.file];
    if (f.readOnly) {
        out.why = "A module's own file isn't changed here";
        return out;
    }
    const u32 first = at.line->row, last = lastRow(at.block->back());
    const auto inside = [&](u32 id) {
        const u32 row = rowOf(f, id);
        return row >= first && row <= last;
    };
    const auto idAt = [&](const End& e) {
        const Node* from = g.find(e.node);
        return from && e.row >= 0 && e.row < static_cast<int>(from->rows.size()) ? from->rows[static_cast<size_t>(e.row)].id : 0u;
    };
    std::vector<u32> sources;
    for (const Edge& e : g.edges) {
        if (canDelete(e)) continue; // only the order of the lines
        const u32 id = idAt(e.from);
        const Node* to = g.find(e.to.node);
        if (e.to.node == node) sources.push_back(id);
        else if (at.owner && inside(id) && to && !to->rows.empty() && !inside(to->rows.front().id)) {
            out.why = "It goes on to a part without a name. Make that one a conversation first";
            return out;
        }
    }
    if (at.owner) { // out of the answer it is in, to behind this conversation
        const src::Conversation& c = p.sources.conversations[at.conversation];
        u32 end = c.row;
        for (const src::Line& l : c.lines) end = std::max(end, lastRow(l));
        const size_t indent = detail::indentOf(f.lines[first - 1].text).size();
        std::vector<TextLine> moved(f.lines.begin() + (first - 1), f.lines.begin() + last);
        for (TextLine& l : moved) l.text.erase(0, std::min(indent, detail::indentOf(l.text).size()));
        moved.insert(moved.begin(), {{++files.lastId, ""}, {++files.lastId, "=== " + name}});
        f.lines.insert(f.lines.begin() + end, moved.begin(), moved.end());
        eraseRows(f, first, last);
    } else {
        insertAfter(files, f, first - 1, {"", "=== " + name});
    }
    for (const u32 id : sources) {
        const Parsed now = parseAll(files);
        Place source;
        if (!find(files, now, id, source)) continue;
        setCommand(f, source.choice ? source.choice->row : source.line->row, source.choice ? source.choice->commands : source.line->commands, "jump", name);
    }
    return out;
}

inline Change disconnect(Files& files, const Parsed& p, const Graph& g, const Edge& e) {
    Change out;
    out.name = "Delete the line";
    if (!canDelete(e)) {
        out.why = "This is the order the lines stand in: move or delete the lines";
        return out;
    }
    if (e.kind == EdgeKind::Flow) {
        out.remove = e.flow;
        return out;
    }
    if (e.kind == EdgeKind::After) {
        for (const auto& [file, q] : p.quests)
            if (questKey(q.name) == e.to.node) {
                if (files.files[file].readOnly) out.why = "A module's own file isn't changed here";
                else setQuestField(files, files.files[file], q, "after", "");
                return out;
            }
    }
    const End& end = e.kind == EdgeKind::Needs ? e.to : e.from;
    const Node* n = g.find(end.node);
    Place at;
    if (!n || end.row < 0 || end.row >= static_cast<int>(n->rows.size()) || !find(files, p, n->rows[static_cast<size_t>(end.row)].id, at)) {
        out.why = "It is gone";
        return out;
    }
    if (files.files[at.file].readOnly) {
        out.why = "A module's own file isn't changed here";
        return out;
    }
    setCommand(files.files[at.file], at.choice ? at.choice->row : at.line->row, at.choice ? at.choice->commands : at.line->commands, e.kind == EdgeKind::Jump ? "jump" : e.kind == EdgeKind::Sets ? "set" : "if", "");
    return out;
}

// ---------------------------------------------------------------- Names in flow rows

enum class Named { Conversation, Flag, Event, Quest };

// The rows that name it, with the new name
inline std::vector<Flow> renameInFlows(const std::vector<Flow>& flows, Named what, const std::string& from, const std::string& to) {
    std::vector<Flow> out;
    for (const Flow& f : flows) {
        Flow now = f;
        const auto quest = [&](std::string& name) { // "first" and "first.2"
            if (name == from) name = to;
            else if (name.rfind(from + ".", 0) == 0) name = to + name.substr(from.size());
        };
        switch (what) {
        case Named::Conversation:
            if (f.row.run == "dialogue.start" && f.row.with == from) now.row.with = to;
            break;
        case Named::Flag:
            if ((f.row.run == "dialogue.set" || f.row.run == "dialogue.clear") && f.row.with == from) now.row.with = to;
            break;
        case Named::Event:
            if (f.row.when == "dialogue.event" && f.row.from == from) now.row.from = to;
            break;
        case Named::Quest:
            if (f.row.run.rfind("quest.", 0) == 0) quest(now.row.with);
            if (f.row.when.rfind("quest.", 0) == 0) quest(now.row.from);
            break;
        }
        if (now.row.with != f.row.with || now.row.from != f.row.from) out.push_back(now);
    }
    return out;
}

// An objective was taken out: rows for the ones after it count one less, rows for it have nothing to be about
inline void withoutObjective(const std::vector<Flow>& flows, const std::string& quest, u32 objective, std::vector<Flow>& changed, std::vector<std::string>& gone) {
    for (const Flow& f : flows) {
        Flow now = f;
        bool lost = false, moved = false;
        for (std::string* name : {&now.row.with, &now.row.from}) {
            if ((name == &now.row.with ? f.row.run : f.row.when).rfind("quest.", 0) != 0) continue;
            if (name->size() != quest.size() + 2 || name->rfind(quest + ".", 0) != 0) continue;
            const u32 at = static_cast<u32>(name->back() - '1');
            if (at == objective) lost = true;
            else if (at > objective && at < 9) --name->back(), moved = true;
        }
        if (lost) gone.push_back(f.id);
        else if (moved) changed.push_back(now);
    }
}

} // namespace dialogue::story
