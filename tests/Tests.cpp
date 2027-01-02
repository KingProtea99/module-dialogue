// Dialogue module tests: script parsing and building, lines, choices with flags, events, errors, hashing, typewriter and view model.
#include "dialogue/sim/Dialogue.h"
#include "dialogue/sim/DialogueSystem.h"
#include "dialogue/view/DialogueView.h"

#include "mealkit/core/Services.h"
#include "mealkit/core/Hash.h"

#include <cstdio>
#include <map>

static int g_failed = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("%s(%d): FAIL %s\n", __FILE__, __LINE__, #x);                                                  \
            ++g_failed;                                                                                                \
        }                                                                                                              \
    } while (0)

using namespace dialogue;

struct FakeStrings {
    std::map<std::string, std::string, std::less<>> lines;
    bool has(std::string_view k) const { return lines.find(k) != lines.end(); }
    const std::string& get(std::string_view k) const { return lines.find(k)->second; }
};

static bool make(Script& s, const char* text, std::vector<std::string>& errors) {
    Sources src;
    const bool parsed = parse(src, text, "t.dialogue", errors);
    return build(s, src, &errors) && parsed;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& e : v) out += e + "\n";
    return out;
}

static const char* kGuard = R"(@format dialogue 1
=== guard.hello
Guard: Halt.
<<jump guard.ask>>

=== guard.ask
Guard: What business?
-> I have a pass. <<if has_pass>>
    Guard: Go on. <<event open_gate>> <<set met_guard>>
    <<end>>
-> Just looking.
-> (Bribe) <<if !tried_bribe>> <<set tried_bribe>>
    Guard: Put that away.
    <<jump guard.ask>>
Guard: Move along. <<set met_guard>>
)";

int storyTests(); // StoryTests.cpp

int main() {
    g_failed += storyTests();
    // ---- Parsing: speakers, narration, commands, ids in reading order
    {
        Script s;
        std::vector<std::string> errors;
        CHECK(make(s, "@format dialogue 1\n=== a\nGuard: Hello there. <<event wave>> <<set met>>\n: Note: this is narration.\nThe wind blows.\n<<set !met>>\n", errors));
        CHECK(errors.empty());
        CHECK(s.ids.size() == 3 && s.ids[0] == "a" && s.ids[1] == "a-2" && s.ids[2] == "a-3");
        CHECK(s.nodes[0].speaker == "Guard" && s.nodes[0].text == "Hello there." && s.nodes[0].event == s.event("wave"));
        CHECK(s.nodes[0].next == 1 && s.nodes[2].next == kEnd);
        CHECK(s.nodes[1].speaker.empty() && s.nodes[1].text == "Note: this is narration.");
        CHECK(s.nodes[2].set.bit == s.flag("met") && !s.nodes[2].set.on); // a command line applies to the line above
    }

    // ---- Nested choices, fall-through after the group, jumps across conversations
    {
        Script s;
        std::vector<std::string> errors;
        CHECK(make(s, R"(@format dialogue 1
=== q
A: Pick one.
-> Left <<if !x>> <<set x>>
    A: You went left.
    -> Again
        A: Deeper.
    -> Stop <<end>>
-> Right
    <<jump r>>
-> Skip
A: After the choices.

=== r
B: Right side.
)", errors));
        CHECK(errors.empty());
        const Node& q = s.nodes[s.line("q")];
        CHECK(q.choiceCount == 3 && q.choices[0].need.bit == s.flag("x") && !q.choices[0].need.on && q.choices[0].set.on);
        const u32 after = q.next;
        CHECK(after < s.nodes.size() && s.nodes[after].text == "After the choices.");
        const Node& left = s.nodes[q.choices[0].next];
        CHECK(left.text == "You went left.");
        const Node& deeper = s.nodes[left.choices[0].next];
        CHECK(deeper.text == "Deeper." && deeper.next == after); // nested body goes on after the outer choices
        CHECK(left.choices[1].next == kEnd);
        CHECK(q.choices[1].next == s.line("r"));
        CHECK(q.choices[2].next == after);
        CHECK(s.nodes[s.line("r")].next == kEnd); // a conversation doesn't run into the next
    }

    // ---- Problems are reported with file and line
    {
        Script s;
        std::vector<std::string> errors;
        CHECK(!make(s, R"(@format dialogue 1
Orphan line.
=== a
-> No line above
A: Hi <<jump nowhere>>
A: x <<frobnicate>>
-> 1
-> 2
-> 3
-> 4
-> 5
=== a
A: dup
)", errors));
        const std::string text = joined(errors);
        CHECK(text.find("t.dialogue(2): text before the first") != std::string::npos);
        CHECK(text.find("needs a line above") != std::string::npos);
        CHECK(text.find("unknown conversation 'nowhere'") != std::string::npos);
        CHECK(text.find("<<frobnicate>>") != std::string::npos);
        CHECK(text.find("t.dialogue(11): more than 4 choices") != std::string::npos);
        CHECK(text.find("defined twice") != std::string::npos);
        std::vector<std::string> fmt;
        CHECK(!make(s, "@format anim 1\n=== a\nA: x\n", fmt) && joined(fmt).find("'anim' file") != std::string::npos);
    }

    // ---- Playing the guard conversation: choices, flags, events
    Script s;
    std::vector<std::string> errors;
    CHECK(make(s, kGuard, errors) && errors.empty());
    CHECK(s.flags.size() == 3 && s.flag("has_pass") == 1 && s.flag("met_guard") == 2 && s.flag("tried_bribe") == 3);
    CHECK(s.event("open_gate") == 1 && s.event("x") == 0);

    Dialogue d;
    Flags f;
    CHECK(!isOpen(d) && !advance(d, s, f, 0).ok);
    Step r = start(d, s, f, s.line("guard.hello"), 10, 42);
    CHECK(r.ok && !r.ended && isOpen(d) && d.shownAt == 10 && d.with == 42);
    r = advance(d, s, f, 20);
    CHECK(r.ok && d.line == s.line("guard.ask") && d.shownAt == 20);

    u8 slots[kMaxChoices];
    CHECK(visibleChoices(d, s, f, slots) == 2 && slots[0] == 1 && slots[1] == 2); // "has_pass" hidden
    CHECK(waitingForChoice(d, s, f) && !advance(d, s, f, 21).ok);
    CHECK(!choose(d, s, f, 2, 21).ok);
    r = choose(d, s, f, 1, 22); // bribe
    CHECK(r.ok && s.nodes[d.line].text == "Put that away." && test(f, s.flag("tried_bribe")));
    advance(d, s, f, 23);
    CHECK(d.line == s.line("guard.ask") && visibleChoices(d, s, f, slots) == 1); // bribe gone

    put(f, s.flag("has_pass"), true);
    CHECK(visibleChoices(d, s, f, slots) == 2 && slots[0] == 0);
    r = choose(d, s, f, 0, 30);
    CHECK(r.ok && r.event == s.event("open_gate") && s.nodes[d.line].text == "Go on." && test(f, s.flag("met_guard")));
    r = advance(d, s, f, 31);
    CHECK(r.ok && r.ended && !isOpen(d) && d.with == 0);

    // "Just looking" goes on after the choices
    Flags f2;
    Dialogue d2;
    start(d2, s, f2, s.line("guard.ask"), 0);
    choose(d2, s, f2, 0, 1);
    CHECK(s.nodes[d2.line].text == "Move along." && test(f2, s.flag("met_guard")));

    put(f, 3, false);
    CHECK(!test(f, 3) && test(f, 1) && !test(f, 0) && !test(f, 65));
    put(f, 64, true);
    CHECK(test(f, 64) && f.bits[1] == 0x80000000u);

    // Same history → same hash
    Dialogue a, b;
    Flags fa, fb;
    start(a, s, fa, 0, 5);
    start(b, s, fb, 0, 5);
    mealkit::Hasher ha, hb, hc;
    mealkit::reflect::hashStruct(mealkit::reflect::typeOf<Dialogue>(), &a, ha);
    mealkit::reflect::hashStruct(mealkit::reflect::typeOf<Dialogue>(), &b, hb);
    CHECK(ha.value == hb.value);
    advance(b, s, fb, 6);
    mealkit::reflect::hashStruct(mealkit::reflect::typeOf<Dialogue>(), &b, hc);
    CHECK(ha.value != hc.value);

    // Typewriter helpers
    CHECK(countChars("안녕 hi") == 5 && countChars("<1>ab</1>c") == 3 && countChars("a<b") == 3);
    std::string out;
    prefix("안녕하세요", 2, out);
    CHECK(out == "안녕");
    prefix("<1>abc</1>d", 2, out);
    CHECK(out == "<1>ab</1>");
    prefix("<1>abc</1>d", 4, out);
    CHECK(out == "<1>abc</1>d");

    // View model: reveal over time, press finishes first, then advances; choices only after the text is shown
    FakeStrings strings;
    strings.lines["Guard"] = "경비병";
    Flags fv;
    Dialogue dv;
    DialogueVm vm;
    Reveal rv;
    fill(vm, rv, dv, s, fv, strings, 0.016f);
    CHECK(!vm.open);
    start(dv, s, fv, s.line("guard.hello"), 100);
    fill(vm, rv, dv, s, fv, strings, 0.05f, 40.0f); // 2 chars
    CHECK(vm.open && vm.hasSpeaker && vm.speaker == "경비병" && vm.text == "Ha" && !vm.revealed && !vm.canContinue);
    CHECK(press(rv, dv, s, fv) == Press::Finish);
    fill(vm, rv, dv, s, fv, strings, 0.0f);
    CHECK(vm.revealed && vm.text == "Halt." && vm.canContinue && !vm.hasChoices);
    CHECK(press(rv, dv, s, fv) == Press::Advance);
    advance(dv, s, fv, 101);
    fill(vm, rv, dv, s, fv, strings, 0.0f, 0.0f);
    CHECK(vm.revealed && vm.hasChoices && vm.choicesCount == 2 && vm.choices[0].text == "Just looking." && !vm.canContinue);
    CHECK(press(rv, dv, s, fv) == Press::None);

    // ---- Portraits, <<face>> and <<pose>>
    {
        Script p;
        std::vector<std::string> errors;
        CHECK(make(p, R"(@format dialogue 1
portrait Old Man = textures/man.png
portrait Old Man [angry] = textures/man_angry.png
portrait Old Man [wave] = textures/man_wave.png
portrait Old Man [wave angry] = textures/man_wave_angry.png right
portrait Hero = textures/hero.png
=== a
Old Man: One. <<face angry>>
Old Man: Two. <<pose wave>> <<face angry>>
Old Man: Three. <<pose wave>>
Hero: Four.
: Five.
Ghost: Six. <<face pale>>
)", errors));
        CHECK(errors.empty() && p.portraits.size() == 5 && p.onRight("Old Man") && !p.onRight("Hero") && p.nodes[1].pose == "wave" && p.nodes[1].face == "angry");
        const auto path = [&](u32 n) {
            const src::Portrait* q = p.portrait(p.nodes[n].speaker, p.nodes[n].pose, p.nodes[n].face);
            return q ? q->path : std::string();
        };
        CHECK(path(0) == "textures/man_angry.png" && path(1) == "textures/man_wave_angry.png" && path(2) == "textures/man_wave.png");
        CHECK(path(3) == "textures/hero.png" && path(4).empty() && path(5).empty()); // Ghost has no pictures: its face is the game's

        // The speakers take their sides, the one not talking is darker, a missing file is left out
        Stage stage;
        DialogueVm vm;
        Dialogue d;
        Flags f;
        const auto all = [](const std::string&) { return true; };
        start(d, p, f, 0, 1);
        stage.update(vm, d, p, all);
        CHECK(vm.rightPortrait == "textures/man_angry.png" && vm.leftPortrait.empty() && vm.rightShade == 0.0f);
        for (int i = 0; i < 3; ++i) advance(d, p, f, 2);
        stage.update(vm, d, p, all);
        CHECK(vm.leftPortrait == "textures/hero.png" && vm.rightPortrait == "textures/man_angry.png" && vm.leftShade == 0.0f && vm.rightShade < 0.0f);
        advance(d, p, f, 3); // narration
        stage.update(vm, d, p, all);
        CHECK(!vm.leftPortrait.empty() && vm.leftShade < 0.0f && vm.rightShade < 0.0f);
        close(d);
        stage.update(vm, d, p, all);
        CHECK(vm.leftPortrait.empty() && vm.rightPortrait.empty());
        start(d, p, f, 0, 4);
        stage.update(vm, d, p, [](const std::string&) { return false; });
        CHECK(vm.rightPortrait.empty());

        CHECK(!make(p, "@format dialogue 1\nportrait A = a.png\nportrait A [sad] = b.png\n=== a\nA: x <<face sda>>\n", errors) && joined(errors).find("shows the face 'sda'") != std::string::npos);
        errors.clear();
        CHECK(!make(p, "@format dialogue 1\nportrait A = a.png\nportrait A = b.png\nportrait B b.png\nportrait C = c.png up\n=== a\nA: x <<face>>\n", errors));
        CHECK(joined(errors).find("declared twice") != std::string::npos && joined(errors).find("t.dialogue(4): write 'portrait") != std::string::npos &&
              joined(errors).find("t.dialogue(5): write 'portrait") != std::string::npos && joined(errors).find("bad face name") != std::string::npos);
    }

    // ---- Log and skip
    {
        Flags f;
        Dialogue d;
        Log log;
        Reveal r;
        start(d, s, f, s.line("guard.hello"), 10);
        log.update(d, s);
        log.update(d, s);
        CHECK(log.entries().size() == 1 && log.entries()[0].speaker == "Guard" && log.entries()[0].text == "Halt.");

        // Skip presses once per line, stops at a choice
        Skip skip;
        skip.start();
        CHECK(skip.update(d, s, f, r, 0.0f));
        CHECK(!skip.update(d, s, f, r, 0.1f)); // waiting for the answer
        CHECK(skip.update(d, s, f, r, 1.0f));  // lost: again
        advance(d, s, f, 11);
        log.update(d, s);
        CHECK(!skip.update(d, s, f, r, 0.1f) && !skip.on);

        choose(d, s, f, 1, 20); // "(Bribe)"
        CHECK(d.picked == 3);
        log.update(d, s);
        CHECK(log.entries().size() == 4 && log.entries()[2].choice && log.entries()[2].text == "(Bribe)" && log.entries()[3].text == "Put that away.");

        // A replay that went back drops what came after
        d.shownAt = 11;
        d.line = s.line("guard.ask");
        d.picked = 0;
        log.update(d, s);
        CHECK(log.entries().size() == 2 && log.entries()[1].text == "What business?");

        // An answer that closes the conversation is kept
        Script one;
        std::vector<std::string> errors;
        CHECK(make(one, "@format dialogue 1\n=== a\nA: Bye?\n-> Bye <<end>>\n", errors));
        log.clear();
        Dialogue e;
        start(e, one, f, 0, 30);
        log.update(e, one);
        CHECK(choose(e, one, f, 0, 31).ended && e.picked == 1);
        log.update(e, one);
        log.update(e, one);
        CHECK(log.entries().size() == 2 && log.entries()[1].choice && log.entries()[1].text == "Bye");
        start(e, one, f, 0, 40);
        log.update(e, one);
        CHECK(e.picked == 0 && log.entries().size() == 3);

        FakeStrings strings;
        strings.lines["A"] = "에이";
        DialogueVm vm;
        log.fill(vm, strings);
        CHECK(vm.logCount == 3 && vm.log[0].speaker == "에이" && vm.log[1].isChoice && !vm.log[1].hasSpeaker);
        for (u32 i = 0; i < 2 * kLogLines; ++i) {
            start(e, one, f, 0, 100 + i);
            log.update(e, one);
        }
        CHECK(log.entries().size() == kLogLines);
    }

    // ---- Composed (game.compose `kind Match`, `use dialogue`): what a flow row and a player's press do
    {
        using namespace mealkit::systems;
        const Info* info = mealkit::systems::find("dialogue");
        CHECK(info && info->match && info->load);
        FileNames names;
        std::vector<std::string> problems;
        const auto loadText = [&](const char* text) {
            problems.clear();
            names = {};
            return std::static_pointer_cast<const Script>(info->load({{"dialogue/a.dialogue", text}}, names, problems));
        };
        const char* const text = "@format dialogue 1\n=== hello\nGuard: One. <<event wave>>\nGuard: Two?\n-> Yes <<set yes>>\n-> No\nGuard: Bye.\n";
        std::shared_ptr<const Script> script = loadText(text);
        CHECK(problems.empty() && (names.with == std::vector<std::string>{"hello", "yes"}) && names.events == std::vector<std::string>{"wave"});
        Tuning tuning;
        std::vector<mealkit::systems::Event> events;
        Context c;
        c.tuning = &tuning;
        c.events = &events;
        c.data = script.get();
        c.tick = 10;
        Talk t;
        const u8 live = 1;
        const auto act = [&](u32 action, float amount = 1.0f) { return info->act(c, &t, 0, action, amount); }; // start, next, choose, close
        const auto happened = [&](std::vector<const char*> expected) {
            bool same = events.size() == expected.size();
            for (size_t i = 0; same && i < events.size(); ++i) same = std::string(info->events[events[i].event]) == expected[i];
            events.clear();
            return same;
        };
        info->init(c, &t, 0);
        c.name = "nobody";
        CHECK(!act(0) && happened({})); // no such conversation
        c.name = "hello";
        CHECK(act(0) && isOpen(t.talk) && events.size() == 2 && std::string(events[1].name) == "wave" && happened({"start", "event"}));
        CHECK(act(1) && t.talk.line == 1 && !act(1)); // a choice waits
        CHECK(!act(2, 5.0f) && !act(2, -1.0f) && act(2, 0.0f) && test(t.story, script->flag("yes")) && happened({}));
        CHECK(act(1) && !isOpen(t.talk) && happened({"end"}) && !act(1) && !act(3));

        // Nobody presses: lineTime and choiceTime carry it on
        tuning.lineTime.value = 5;
        tuning.choiceTime.value = 8;
        CHECK(act(0));
        events.clear();
        const u32 from = c.tick;
        u32 lineTick = 0, choiceTick = 0;
        while (isOpen(t.talk) && c.tick < from + 100) {
            ++c.tick;
            info->step(c, &t, &live, 1);
            if (!lineTick && t.talk.line == 1) lineTick = c.tick;
            if (!choiceTick && t.talk.line == 2) choiceTick = c.tick;
        }
        CHECK(lineTick == from + 5 && choiceTick == lineTick + 8 && c.tick == choiceTick + 5 && happened({"end"}));

        // Flow rows turn story flags on and off (a finished quest opens a choice)
        const u8 yes = script->flag("yes");
        c.name = "yes";
        CHECK(!act(4) && act(5) && !test(t.story, yes) && !act(5) && act(4) && test(t.story, yes) && happened({}));
        c.name = "maybe";
        CHECK(!act(4) && !act(5));
        c.name = "hello";

        // The recording of a line: kept for the view, one per line
        {
            Script voiced;
            std::vector<std::string> problems;
            CHECK(make(voiced, "@format dialogue 1\n=== a\nGuard: Halt. <<voice guard.halt>> <<event stop>>\nGuard: Go.\n", problems) && problems.empty());
            CHECK(voiced.nodes.size() == 2 && voiced.nodes[0].voice == "guard.halt" && voiced.nodes[1].voice.empty() && voiced.nodes[0].text == "Halt.");
            CHECK(!make(voiced, "@format dialogue 1\n=== a\nGuard: Halt. <<voice a>> <<voice b>>\nGuard: Go. <<voice>>\n-> Yes <<voice a>>\n", problems) && problems.size() == 3);
        }

        // Scripts edited during the match: other line numbers close the conversation, other words don't
        tuning = {};
        CHECK(act(0));
        events.clear();
        const std::shared_ptr<const Script> reworded = loadText("@format dialogue 1\n=== hello\nGuard: 1. <<event wave>>\nGuard: 2?\n-> Yes <<set yes>>\n-> No\nGuard: Bye.\n");
        c.data = reworded.get();
        static int opens = 0; // the view's watcher hears of every tick with an open conversation, and of no other
        Watcher watcher;
        watcher.open = [] { ++opens; };
        {
            const mealkit::ServiceScope<Watcher> scope{watcher};
            info->step(c, &t, &live, 1);
            CHECK(opens == 1);
        }
        CHECK(isOpen(t.talk) && happened({}));
        const std::shared_ptr<const Script> longer = loadText("@format dialogue 1\n=== before\nA: New.\n=== hello\nGuard: One.\n");
        c.data = longer.get();
        info->step(c, &t, &live, 1);
        CHECK(!isOpen(t.talk) && happened({"end"}));
    }

    std::printf(g_failed ? "dialogue tests: %d failed\n" : "dialogue tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
