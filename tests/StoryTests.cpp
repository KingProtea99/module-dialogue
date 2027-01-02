// The Story window without its window: editing scripts and quests as text, and the graph made of them
#include "dialogue/editor/StoryGraph.h"
#include "dialogue/editor/StoryWords.h"

#include <cstdio>
#include <random>

using namespace dialogue::story;
using dialogue::Script;
using dialogue::u32;

static int g_failed = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("%s(%d): FAIL %s\n", __FILE__, __LINE__, #x);                                                  \
            ++g_failed;                                                                                                \
        }                                                                                                              \
    } while (0)

static const char* kGuide = R"(@format dialogue 1
# The guide gives a quest.

=== guide.offer
Guide: Can you do me a small favor?   <<face smile>>
# what a player may say
-> Of course.
    Guide: Stay until the round is over. <<event accept_first>>
-> I already did. <<if first_done>>
    Guide: So you did.
    <<set thanked>>
    <<jump guide.thanks>>
-> Not now.
Guide: Maybe next time.

=== guide.thanks
Guide: Thank you!
)";
static const char* kQuests = R"(@format quest 1
# texts may be keys

quest first
  title A small favor
  inOrder true
  objective[0].text Talk
  objective[0].count 1
  objective[1].text Wait
  objective[1].count 3

quest second
  title Another
  after first
  objective[0].count 1
)";

namespace {

Files project(const char* talk = kGuide, const char* quests = kQuests) {
    Files all;
    all.files.resize(2);
    all.files[0].asset = "dialogue/guide.dialogue";
    all.files[1].asset = "quest/a.quest";
    all.files[1].quest = true;
    setText(all, all.files[0], talk);
    setText(all, all.files[1], quests);
    return all;
}
u32 idWith(const Files& all, const char* text) {
    for (const File& f : all.files)
        for (const TextLine& l : f.lines)
            if (l.text.find(text) != std::string::npos && l.text[0] != '#') return l.id;
    return 0;
}
Place placeOf(const Files& all, const Parsed& p, const char* text) {
    Place at;
    CHECK(find(all, p, idWith(all, text), at));
    return at;
}
bool has(const Files& all, const char* text) { return textOf(all.files[0]).find(text) != std::string::npos || textOf(all.files[1]).find(text) != std::string::npos; }
size_t problems(const Files& all) {
    Parsed p = parseAll(all);
    Script s;
    build(s, p.sources, &p.errors);
    return p.errors.size();
}
std::vector<Flow> flows() {
    std::vector<Flow> out(5);
    out[0].id = "offer", out[0].row.when = "matchflow.roundStart", out[0].row.run = "dialogue.start", out[0].row.with = "guide.offer";
    out[1].id = "accepted", out[1].row.when = "dialogue.event", out[1].row.from = "accept_first", out[1].row.run = "quest.start", out[1].row.with = "first";
    out[2].id = "waited", out[2].row.when = "matchflow.roundEnd", out[2].row.run = "quest.count", out[2].row.with = "first.2";
    out[3].id = "done", out[3].row.when = "quest.completed", out[3].row.from = "first", out[3].row.run = "dialogue.set", out[3].row.with = "first_done";
    out[4].id = "other", out[4].row.when = "door.open", out[4].row.run = "effects.apply";
    return out;
}
const Edge* edgeOf(const Graph& g, EdgeKind kind, const std::string& from, const std::string& to) {
    for (const Edge& e : g.edges)
        if (e.kind == kind && e.from.node == from && e.to.node == to) return &e;
    return nullptr;
}

void text() {
    Files all = project();
    CHECK(textOf(all.files[0]) == kGuide && textOf(all.files[1]) == kQuests && problems(all) == 0);
    File windows = all.files[0];
    setText(all, windows, "a\r\nb\r\n");
    CHECK(textOf(windows) == "a\r\nb\r\n");
    // Ids stay with their lines when somebody edits the file
    const u32 maybe = idWith(all, "Maybe"), thanks = idWith(all, "Thank you!"), course = idWith(all, "Of course");
    std::string edited = kGuide;
    edited.insert(edited.find("-> Of course"), "-> New one.\n");
    edited.replace(edited.find("Maybe next time"), 15, "Another time");
    setText(all, all.files[0], edited);
    CHECK(textOf(all.files[0]) == edited && idWith(all, "Of course") == course && idWith(all, "Thank you!") == thanks);
    setText(all, all.files[0], kGuide);
    all = project();
    edited = kGuide;
    edited.replace(edited.find("Maybe next time"), 15, "Another time");
    const u32 same = idWith(all, "Maybe");
    setText(all, all.files[0], edited);
    CHECK(maybe && idWith(all, "Another time") == same);
}

void lines() {
    Files all = project();
    Parsed p = parseAll(all);
    Place at = placeOf(all, p, "small favor?");
    setSay(all.files[0], at.line->row, "Guide", "Hello: you there?\nYes <<you>>");
    CHECK(has(all, "Guide: Hello: you there? Yes <you> <<face smile>>\n# what a player may say\n-> Of course."));
    // Commands where they stand, on the line or below it
    p = parseAll(all), at = placeOf(all, p, "So you did");
    CHECK(at.owner && at.line->commands.size() == 2);
    setCommand(all.files[0], at.line->row, at.line->commands, "set", "!thanked");
    CHECK(has(all, "So you did.\n    <<set !thanked>>\n    <<jump guide.thanks>>\n"));
    p = parseAll(all), at = placeOf(all, p, "So you did");
    setCommand(all.files[0], at.line->row, at.line->commands, "jump", "end");
    p = parseAll(all), at = placeOf(all, p, "So you did");
    setCommand(all.files[0], at.line->row, at.line->commands, "set", "");
    setCommand(all.files[0], at.line->row, {}, "event", "x");
    CHECK(has(all, "So you did. <<event x>>\n    <<end>>\n"));
    // What was typed can't turn into something else
    CHECK(sayText("", "Note: this") == ": Note: this" && sayText("", "# no") == ": # no" && sayText("", "plain") == "plain" && sayText("-> A: b:", "x") == " A b: x");

    all = project(), p = parseAll(all), at = placeOf(all, p, "Maybe");
    addSayAfter(all, at, "Guide", "Bye.");
    CHECK(has(all, "Guide: Maybe next time.\nGuide: Bye.\n\n=== guide.thanks"));
    p = parseAll(all), at = placeOf(all, p, "small favor?");
    addSayAfter(all, at, "Guide", "After the answers.");
    CHECK(has(all, "-> Not now.\nGuide: After the answers.\nGuide: Maybe"));
    p = parseAll(all), at = placeOf(all, p, "small favor?");
    CHECK(addChoice(all, at, "Fourth") != 0);
    p = parseAll(all), at = placeOf(all, p, "small favor?");
    CHECK(addChoice(all, at, "Fifth") == 0 && at.line->choices.size() == 4);
    at = placeOf(all, p, "Fourth");
    addBody(all, at, "Guide", "Said after it.");
    CHECK(has(all, "-> Fourth\n    Guide: Said after it.\nGuide: After"));
    CHECK(problems(all) == 0);
    // The jump is the end's, whoever stands there
    p = parseAll(all), at = placeOf(all, p, "So you did");
    const u32 more = addSayAfter(all, at, "", "He smiles.");
    CHECK(more && has(all, "    <<set thanked>>\n    He smiles. <<jump guide.thanks>>\n"));
    p = parseAll(all), at = placeOf(all, p, "He smiles");
    CHECK(move(all, at, true) && has(all, "    He smiles.") && problems(all) == 0);
    all = project(), p = parseAll(all), at = placeOf(all, p, "So you did");
    CHECK(!remove(all, at) && has(all, "-> I already did. <<if first_done>> <<jump guide.thanks>>\n-> Not now."));
    p = parseAll(all), at = placeOf(all, p, "Of course");
    CHECK(move(all, at, false) && has(all, "<<jump guide.thanks>>\n-> Of course.\n    Guide: Stay"));
    p = parseAll(all), at = placeOf(all, p, "Thank you!");
    CHECK(remove(all, at) != nullptr);

    renameConversation(all, p, 1, "guide.bye");
    CHECK(has(all, "=== guide.bye") && has(all, "<<jump guide.bye>>") && !has(all, "guide.thanks"));
    renameInCommands(all, "first_done", "done", false);
    renameInCommands(all, "accept_first", "yes", true);
    CHECK(has(all, "<<if done>>") && has(all, "<<event yes>>"));
    p = parseAll(all);
    addConversation(all, 0, "new", "Guide", "Hi");
    CHECK(has(all, "Guide: Thank you!\n\n=== new\nGuide: Hi\n"));
    p = parseAll(all);
    removeConversation(all, p, 1);
    CHECK(!has(all, "guide.bye\n") && has(all, "next time.\n\n=== new"));
}

void quests() {
    Files all = project();
    Parsed p = parseAll(all);
    setQuestField(all, all.files[1], p.quests[0].second, "timeLimit", "90");
    CHECK(has(all, "  inOrder true\n  timeLimit 90\n  objective[0].text Talk"));
    p = parseAll(all);
    setQuestField(all, all.files[1], p.quests[0].second, "objective[0].optional", "true");
    CHECK(has(all, "  objective[0].count 1\n  objective[0].optional true\n  objective[1]"));
    p = parseAll(all);
    CHECK(addObjective(all, 1, p.quests[0].second) && has(all, "  objective[1].count 3\n  objective[2].text Something to do\n  objective[2].count 1\n\nquest second"));
    p = parseAll(all);
    CHECK(removeObjective(all.files[1], p.quests[0].second, 0) && has(all, "  timeLimit 90\n  objective[0].text Wait\n  objective[0].count 3\n  objective[1].text Something"));
    p = parseAll(all);
    CHECK(!removeObjective(all.files[1], p.quests[1].second, 0));
    renameQuest(all, p, 0, "favor");
    CHECK(has(all, "quest favor\n") && has(all, "after favor"));
    addQuest(all, 1, "third", "Third");
    p = parseAll(all);
    CHECK(p.quests.size() == 3 && p.quests[2].second.objectives() == 1 && p.errors.empty());
    removeQuest(all, 1, p.quests[1].second);
    CHECK(!has(all, "second") && has(all, "\n\nquest third"));
}

void graph() {
    Files all = project();
    Parsed p = parseAll(all);
    std::vector<Flow> rows = flows();
    Graph g = buildGraph(all, p, rows);
    // offer, two answers' lines, the line after the answers, thanks; two quests; two events; the flag
    CHECK(g.nodes.size() == 10 && g.mistakes.empty());
    CHECK(!g.find("on door.open")); // not about the story
    const Node* offer = g.find("talk guide.offer");
    CHECK(offer && offer->rows.size() == 4 && offer->rows[2].need == "first_done" && offer->rows[2].in);
    CHECK(edgeOf(g, EdgeKind::Flow, "on matchflow.roundStart", "talk guide.offer"));
    CHECK(edgeOf(g, EdgeKind::Jump, "part guide.offer/3", "talk guide.thanks") && edgeOf(g, EdgeKind::Next, "talk guide.offer", "part guide.offer/1"));
    const Edge* accepted = edgeOf(g, EdgeKind::Flow, "part guide.offer/2", "quest first");
    CHECK(accepted && accepted->from.row == 0 && accepted->to.row == -1 && accepted->flow == "accepted");
    const Edge* waited = edgeOf(g, EdgeKind::Flow, "on matchflow.roundEnd", "quest first");
    CHECK(waited && waited->to.row == 1);
    CHECK(edgeOf(g, EdgeKind::Needs, "flag first_done", "talk guide.offer") && edgeOf(g, EdgeKind::Flow, "quest first", "flag first_done"));
    CHECK(edgeOf(g, EdgeKind::After, "quest first", "quest second"));
    // Lines are numbered as the game numbers them
    Script s;
    build(s, p.sources);
    CHECK(g.reading.size() == s.nodes.size());
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        std::string node;
        int row = -1;
        CHECK(g.where(g.reading[i], node, row) && g.find(node)->rows[static_cast<size_t>(row)].text == s.nodes[i].text);
    }
    // One file, without flags
    Graph some = buildGraph(all, p, rows, {.file = "quest/a.quest", .flags = false});
    CHECK(some.find("quest first") && some.find("part guide.offer/2")->elsewhere && !some.find("talk guide.thanks") && !some.find("flag first_done"));

    // Mistakes are on their box
    Files bad = project("@format dialogue 1\n=== a\nx <<jump b>>\ny\n-> c <<if>>\n", "@format quest 1\nquest q\n  after none\n");
    const Graph wrong = buildGraph(bad, parseAll(bad), {});
    CHECK(wrong.find("talk b") && wrong.find("talk b")->kind == NodeKind::Missing && !wrong.find("quest q")->problem.empty() && !wrong.find("part a/1")->problem.empty());

    // Pulling lines
    const auto pull = [&](End from, End to) {
        p = parseAll(all), g = buildGraph(all, p, rows);
        Change c = connect(all, p, g, rows, from, to);
        if (c.add) rows.push_back(*c.add);
        return c;
    };
    Change c = pull({"talk guide.offer", 3}, {"talk guide.thanks", -1});
    CHECK(c && has(all, "-> Not now. <<jump guide.thanks>>"));
    CHECK(!pull({"talk guide.offer", 1}, {"talk guide.thanks", -1}) && !pull({"talk guide.offer", 0}, {"talk guide.thanks", -1}));
    CHECK(!pull({"talk guide.thanks", 0}, {"part guide.offer/2", -1}));
    c = pull({"talk guide.thanks", 0}, {"quest second", -1});
    CHECK(c && c.add && c.add->id == "start_second" && c.add->row.from == "start_second" && has(all, "Thank you! <<event start_second>>"));
    CHECK(!pull({"talk guide.thanks", 0}, {"quest second", -1})); // connected
    c = pull({"quest first", 3}, {"talk guide.thanks", -1});       // about isn't there: two objectives, started, completed
    CHECK(c && c.add && c.add->row.when == "quest.completed" && c.add->row.from == "first" && c.add->row.run == "dialogue.start");
    c = pull({"quest first", 1}, {"quest second", 0});
    CHECK(c && c.add && c.add->row.when == "quest.objectiveDone" && c.add->row.from == "first.2" && c.add->row.run == "quest.count" && c.add->row.with == "second.1");
    CHECK(!pull({"quest second", 2}, {"quest first", -1})); // a circle
    c = pull({"talk guide.offer", 3}, {"flag first_done", -1});
    CHECK(c && has(all, "-> Not now. <<jump guide.thanks>> <<set first_done>>"));
    c = pull({"flag first_done", -1}, {"talk guide.offer", 1});
    CHECK(c && has(all, "-> Of course. <<if first_done>>"));
    // And deleting them
    p = parseAll(all), g = buildGraph(all, p, rows);
    CHECK(disconnect(all, p, g, *edgeOf(g, EdgeKind::After, "quest first", "quest second")) && !has(all, "after first"));
    CHECK(disconnect(all, p, g, *edgeOf(g, EdgeKind::Jump, "talk guide.offer", "talk guide.thanks")) && has(all, "-> Not now. <<set first_done>>"));
    p = parseAll(all), g = buildGraph(all, p, rows);
    CHECK(!disconnect(all, p, g, *edgeOf(g, EdgeKind::Next, "talk guide.offer", "part guide.offer/1")));
    CHECK(disconnect(all, p, g, *edgeOf(g, EdgeKind::Flow, "on matchflow.roundStart", "talk guide.offer")).remove == "offer");

    // A part gets a name
    all = project(), p = parseAll(all), g = buildGraph(all, p, rows);
    CHECK(!split(all, p, g, "part guide.offer/2", "guide.yes")); // goes on to the line after the answers
    c = split(all, p, g, "part guide.offer/1", "guide.later");
    CHECK(c && has(all, "-> Not now. <<jump guide.later>>\n\n=== guide.later\nGuide: Maybe") && has(all, "<<event accept_first>> <<jump guide.later>>") && problems(all) == 0);
    p = parseAll(all), g = buildGraph(all, p, rows);
    std::string node;
    int row = -1;
    CHECK(g.where(idWith(all, "Stay until"), node, row));
    c = split(all, p, g, node, "guide.yes");
    CHECK(c && has(all, "-> Of course. <<jump guide.yes>>\n-> I already") && has(all, "=== guide.yes\nGuide: Stay until the round is over. <<event accept_first>> <<jump guide.later>>\n") && problems(all) == 0);
}

void names() {
    const std::vector<Flow> rows = flows();
    CHECK(renameInFlows(rows, Named::Conversation, "guide.offer", "a").size() == 1 && renameInFlows(rows, Named::Flag, "first_done", "a").size() == 1);
    CHECK(renameInFlows(rows, Named::Event, "accept_first", "a").at(0).row.from == "a");
    const std::vector<Flow> quests = renameInFlows(rows, Named::Quest, "first", "q");
    CHECK(quests.size() == 3 && quests[0].row.with == "q" && quests[1].row.with == "q.2" && quests[2].row.from == "q");
    std::vector<Flow> changed;
    std::vector<std::string> gone;
    withoutObjective(rows, "first", 0, changed, gone);
    CHECK(changed.size() == 1 && changed[0].row.with == "first.1" && gone.empty());
    withoutObjective(rows, "first", 1, changed, gone);
    CHECK(gone.size() == 1 && gone[0] == "waited");
}

// Whatever is done in whatever order, the files stay readable and comments stay
void anyOrder() {
    for (u32 seed = 1; seed <= 300; ++seed) {
        std::mt19937 random(seed);
        const auto any = [&](size_t n) { return n ? static_cast<size_t>(random()) % n : 0; };
        Files all = project();
        std::vector<Flow> rows = flows();
        std::string last;
        bool comment = true; // until the line it is under is deleted
        for (int step = 0; step < 40; ++step) {
            const Parsed p = parseAll(all);
            const Graph g = buildGraph(all, p, rows);
            std::vector<u32> ids;
            for (const Node& n : g.nodes)
                for (const Row& r : n.rows)
                    if (r.kind == RowKind::Say || r.kind == RowKind::Pick) ids.push_back(r.id);
            Place at;
            if (ids.empty() || !find(all, p, ids[any(ids.size())], at)) break;
            const std::string before = textOf(all.files[0]) + textOf(all.files[1]);
            const size_t what = any(12);
            last = std::to_string(what);
            const auto end = [&](bool out) {
                const Node& n = g.nodes[any(g.nodes.size())];
                std::vector<int> dots;
                if (out ? n.out : n.in) dots.push_back(-1);
                for (size_t r = 0; r < n.rows.size(); ++r)
                    if (out ? n.rows[r].out : n.rows[r].in) dots.push_back(static_cast<int>(r));
                return End{n.key, dots.empty() ? -1 : dots[any(dots.size())]};
            };
            switch (what) {
            case 0: addSayAfter(all, at, any(2) ? "Guide" : "", "Line " + std::to_string(step)); break;
            case 1: addSayBefore(all, at, "Guide", "Before"); break;
            case 2: if (!at.choice) addChoice(all, at, "Answer"); break;
            case 3: addBody(all, at, "Guide", "Body"); break;
            case 4:
                if (any(2)) break;
                remove(all, at);
                comment = comment && has(all, "# what a player may say");
                break;
            case 5: move(all, at, any(2) != 0); break;
            case 6:
            case 7:
            case 8: {
                const Change c = connect(all, p, g, rows, end(true), end(false));
                if (c.add) rows.push_back(*c.add);
                if (!c) CHECK(before == textOf(all.files[0]) + textOf(all.files[1]));
                break;
            }
            case 9:
                if (!g.edges.empty()) {
                    const Change c = disconnect(all, p, g, g.edges[any(g.edges.size())]);
                    std::erase_if(rows, [&](const Flow& f) { return f.id == c.remove; });
                }
                break;
            case 10: {
                const Change c = split(all, p, g, g.nodes[any(g.nodes.size())].key, freeName("part", conversationNames(p)));
                if (!c) CHECK(before == textOf(all.files[0]) + textOf(all.files[1]));
                break;
            }
            case 11: renameConversation(all, p, any(p.sources.conversations.size()), freeName("c", conversationNames(p))); break;
            }
            for (Flow& f : rows) { // a renamed conversation: the window renames it in the rows too
                const std::vector<std::string> names = conversationNames(parseAll(all));
                if (f.row.run == "dialogue.start" && std::find(names.begin(), names.end(), f.row.with) == names.end()) f.row.with = names.front();
            }
            if (problems(all) != 0 || (comment && !has(all, "# what a player may say")) || !has(all, "# texts may be keys")) {
                std::printf("seed %u step %d what %s:\n%s\n%s\n", seed, step, last.c_str(), before.c_str(), textOf(all.files[0]).c_str());
                for (const std::string& e : parseAll(all).errors) std::printf("%s\n", e.c_str());
                CHECK(!"readable");
                return;
            }
        }
    }
}

void words() {
    Words w;
    w.read("# texts\r\n@format strings 1\r\na.b = One = 1\r\n  c=Two \r\n");
    CHECK(w.get("a.b") == "One = 1" && w.get("c") == "Two" && !w.get("texts") && !w.get("@format strings 1"));
    w.set("c", "Three\nlines"), w.set("d", "New");
    CHECK(w.write() == "# texts\r\n@format strings 1\r\na.b = One = 1\r\nc = Three\\nlines\r\nd = New\r\n");
    w.set("a.b", std::nullopt);
    CHECK(!w.get("a.b") && w.get("d") == "New" && w.lines.size() == 4);
}

} // namespace

int storyTests() {
    words();
    text();
    lines();
    quests();
    graph();
    names();
    anyOrder();
    return g_failed;
}
