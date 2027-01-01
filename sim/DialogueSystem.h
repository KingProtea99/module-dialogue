#pragma once

#include "dialogue/sim/Dialogue.h"

#include "mealkit/core/Composition.h"

// The registered system's types (sim/DialogueSystem.cpp, docs/index.md "Designer surface"): what a game needs when it runs
// dialogue through module composition. One conversation for the whole match, the same on every screen. Its scripts are the
// project's assets/dialogue/*.dialogue, read when the match is set up.
namespace dialogue {

// Designer numbers
MEALKIT_STRUCT(Tuning) {
    MEALKIT_FIELD(mealkit::Ticks, lineTime, {}, "A line goes on by itself after this long (s, 0: a player presses next)");
    MEALKIT_FIELD(mealkit::Ticks, choiceTime, {}, "The first choice is picked after this long (s, 0: wait for a player)");
    MEALKIT_FIELD(mealkit::f32, charsPerSecond, 40.0f, "Letters shown per second (0: the whole line at once)");
    MEALKIT_FIELD(bool, skip, true, "Players can skip to the next choice or the end");
};

// What the composed system keeps
MEALKIT_STRUCT(Talk) {
    MEALKIT_FIELD(Dialogue, talk, {}, "Conversation");
    MEALKIT_FIELD(Flags, story, {}, "Story flags");
    MEALKIT_FIELD(u32, scripts, 0, "Which scripts the lines and flags belong to (edited ones close the conversation)");
};

// A player's press in the dialogue box, sent as a confirmed command (mealkit/sim/Commands.h). `line` is the line it was
// pressed on: when two players press at once, the second press is for a line that is gone and does nothing.
MEALKIT_STRUCT(DialogueInput) {
    MEALKIT_FIELD(u32, line, kEnd, "Line shown when it was pressed");
    MEALKIT_FIELD(u32, choice, kMaxChoices, "Choice picked (kMaxChoices: next)");
};

// Someone who wants to know that a conversation is open (mealkit::services, view/DialogueShown.cpp: warns when the game draws none). Called every
// tick while one is. Nothing comes back from it, so the simulation is the same with and without it
struct Watcher {
    void (*open)() = nullptr;
};

inline const Talk* talkOf(const mealkit::systems::ComponentStore& parts) { return parts.find<Talk>(mealkit::systems::kMatchKind, 0, "dialogue"); }

// The game's command handler calls this (World::step, before the systems step). false: nothing to do for this press
inline bool input(mealkit::systems::Runner& systems, mealkit::systems::ComponentStore& parts, const DialogueInput& in, u32 tick) {
    const Talk* t = talkOf(parts);
    if (!t || !isOpen(t->talk) || t->talk.line != in.line) return false;
    if (in.choice < kMaxChoices) return systems.actMatch(parts, "dialogue", "choose", static_cast<mealkit::f32>(in.choice), tick);
    return systems.actMatch(parts, "dialogue", "next", 1.0f, tick);
}

} // namespace dialogue
