// Registers dialogue for module composition (docs/index.md "Designer surface"): a match system, one conversation at a time
#include "dialogue/sim/DialogueSystem.h"

#include "mealkit/core/Hash.h"
#include "mealkit/core/Services.h"
#include "mealkit/core/SystemRegistry.h"

namespace dialogue {

namespace {

using mealkit::f32;
using mealkit::systems::Components;
using mealkit::systems::Context;
using mealkit::systems::FileNames;
using mealkit::systems::kNoObject;
using mealkit::systems::SourceFile;

enum Event : u32 { kStart, kEvent, kEnded };
enum Action : u32 { kStartNamed, kNext, kChoose, kClose, kSet, kClear };

// Lines and flags are kept by number, so a running match has to notice that edited scripts number them differently
u32 numberingOf(const Script& s) {
    mealkit::Hasher h;
    for (const std::string& id : s.ids) h.bytes(id.data(), id.size() + 1);
    h.add(static_cast<u32>(s.ids.size()));
    for (const std::string& flag : s.flags) h.bytes(flag.data(), flag.size() + 1);
    return static_cast<u32>(h.value ^ (h.value >> 32));
}

bool load(Script& script, const std::vector<SourceFile>& files, FileNames& names, std::vector<std::string>& errors) {
    Sources sources;
    for (const SourceFile& f : files) parse(sources, f.text, f.asset, errors);
    const size_t before = errors.size();
    build(script, sources, &errors);
    script.numbering = numberingOf(script);
    for (const src::Conversation& c : sources.conversations) names.with.push_back(c.name);
    for (const std::string& flag : script.flags) names.with.push_back(flag); // for set and clear
    names.events = script.events;
    return errors.size() == before;
}

// Scripts edited while the match runs (solo play) may number lines and flags differently: the conversation and its story start over
void followScripts(Talk& t, const Script& s) {
    if (t.scripts == s.numbering) return;
    t = {};
    t.scripts = s.numbering;
}

void report(Context& c, u32 slot, const Script& s, const Step& r) {
    if (r.event) c.emit(kEvent, slot, kNoObject, 1.0f, s.events[r.event - 1u].c_str());
    if (r.ended) c.emit(kEnded, slot);
}

void init(Context& c, Talk& t, u32) { t.scripts = c.dataAs<Script>().numbering; }

void step(Context& c, Components<Talk> all) {
    const Script& s = c.dataAs<Script>();
    const Tuning& tuning = c.tuningAs<Tuning>();
    all.forEach([&](Talk& t, u32 slot) {
        if (t.scripts != s.numbering && isOpen(t.talk)) c.emit(kEnded, slot);
        followScripts(t, s);
        if (!isOpen(t.talk)) return;
        if (const Watcher* w = mealkit::services::find<Watcher>()) w->open();
        const u32 shown = c.tick - t.talk.shownAt;
        if (waitingForChoice(t.talk, s, t.story)) {
            if (tuning.choiceTime.value && shown >= tuning.choiceTime.value) report(c, slot, s, choose(t.talk, s, t.story, 0, c.tick));
        } else if (tuning.lineTime.value && shown >= tuning.lineTime.value) {
            report(c, slot, s, advance(t.talk, s, t.story, c.tick));
        }
    });
}

bool act(Context& c, Talk& t, u32 slot, u32 action, f32 amount) {
    const Script& s = c.dataAs<Script>();
    followScripts(t, s);
    Step r;
    switch (action) {
    case kStartNamed:
        if (!c.name) return false;
        r = start(t.talk, s, t.story, s.line(c.name), c.tick);
        if (r.ok) c.emit(kStart, slot, kNoObject, 1.0f, nullptr);
        break;
    case kNext: r = advance(t.talk, s, t.story, c.tick); break;
    case kChoose: r = choose(t.talk, s, t.story, amount < 0.0f ? kMaxChoices : static_cast<u32>(amount), c.tick); break;
    case kClose:
        r.ok = r.ended = isOpen(t.talk);
        close(t.talk);
        break;
    case kSet:
    case kClear: { // a choice waiting on the flag shows or goes at once
        const u8 bit = c.name ? s.flag(c.name) : u8{0};
        if (!bit || test(t.story, bit) == (action == kSet)) return false;
        put(t.story, bit, action == kSet);
        return true;
    }
    }
    if (r.ok) report(c, slot, s, r);
    return r.ok;
}

} // namespace

MEALKIT_SYSTEM(dialogue, "dialogue") {
    system.match = true;
    system.component<Talk>();
    system.tuningType<Tuning>();
    system.files<Script, &load>("dialogue", ".dialogue");
    system.events = {"start", "event", "end"};
    system.actions = {"start", "next", "choose", "close", "set", "clear"};
    system.named = {"start", "set", "clear"};
    system.onInit<Talk, &init>();
    system.onStep<Talk, &step>();
    system.onAct<Talk, &act>();
}

} // namespace dialogue
