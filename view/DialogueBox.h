#pragma once

#include "dialogue/sim/DialogueSystem.h"
#include "dialogue/view/DialogueView.h"

#include "mealkit/ui/Ui.h"

#include <optional>

// The dialogue box of a game that composes `dialogue` (game.compose, `kind Match`): opens the screen when a conversation starts,
// fills it every frame and turns button presses into the command the game sends. One per GameSession, reset at match end:
//   if (const auto press = m_dialogue.update(ctx.ui, ctx.strings, world.systems, world.state.parts, dt)) sim::sendCommand(session, *press);
//   m_dialogue.stop(ctx.ui);
namespace dialogue {

class Box {
public:
    Box() = default;
    Box(const Box&) = delete; // the screen points at m_vm
    Box& operator=(const Box&) = delete;

    // The press to send, if a button was used. Without `use dialogue` it does nothing
    template <class Strings>
    std::optional<DialogueInput> update(mealkit::ui::System& ui, const Strings& strings, const mealkit::systems::Runner& systems,
                                        const mealkit::systems::ComponentStore& parts, mealkit::f64 dt) {
        const Talk* t = talkOf(parts);
        const Script* s = systems.fileData<Script>("dialogue");
        const Tuning* tuning = systems.matchSettings<Tuning>("dialogue");
        if (!t || !s || !tuning || !isOpen(t->talk)) {
            stop(ui);
            return std::nullopt;
        }
        std::optional<DialogueInput> out;
        for (const mealkit::ui::Action& a : ui.actions()) { // pressed on what the last frame showed
            if (a.name == "dialogue.next" && press(m_reveal, t->talk, *s, t->story) == Press::Advance) out = pressed(t->talk.line, kMaxChoices);
            if (a.name == "dialogue.choose" && a.listIndex >= 0) out = pressed(t->talk.line, static_cast<u32>(a.listIndex));
        }
        fill(m_vm, m_reveal, t->talk, *s, t->story, strings, static_cast<float>(dt), tuning->charsPerSecond);
        if (!ui.isOpen(m_screen)) {
            m_screen = ui.open("modules/dialogue/ui/dialogue_box.ui", 1); // above the HUD
            ui.bind(m_screen, m_vm);
        }
        return out;
    }
    void stop(mealkit::ui::System& ui) {
        if (m_screen) ui.close(m_screen);
        m_screen = 0;
        m_reveal = {};
        m_vm = {};
    }
    // Text or a choice is on screen (a game may stop the character while it is)
    bool open() const { return m_screen != 0; }

private:
    static DialogueInput pressed(u32 line, u32 choice) {
        DialogueInput in;
        in.line = line;
        in.choice = choice;
        return in;
    }

    mealkit::ui::ScreenId m_screen = 0;
    DialogueVm m_vm;
    Reveal m_reveal;
};

} // namespace dialogue
