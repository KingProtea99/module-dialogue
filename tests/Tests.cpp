// Dialogue module tests: script parsing and building, lines, choices with flags, events, errors, hashing, typewriter and view model.
#include "dialogue/sim/Dialogue.h"
#include "dialogue/view/DialogueView.h"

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

int main() {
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

    std::printf(g_failed ? "dialogue tests: %d failed\n" : "dialogue tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
