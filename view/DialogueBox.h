#pragma once

#include "dialogue/sim/DialogueSystem.h"
#include "dialogue/view/DialogueSpeech.h"
#include "dialogue/view/DialogueView.h"

#include "mealkit/platform/Paths.h"
#include "mealkit/ui/Ui.h"

#include <map>
#include <optional>

// The dialogue box of a game that composes `dialogue` (game.compose, `kind Match`): opens the screen when a conversation starts,
// fills it every frame and turns button presses into the command the game sends. One per GameSession, reset at match end:
//   if (const auto press = m_dialogue.update(ctx.ui, ctx.strings, world.systems, world.state.parts, dt)) sim::sendCommand(session, *press);
//   const dialogue::Speech& speech = m_dialogue.speak(ctx.audio, world.systems, world.state.parts, viewTime);   // voices and the speaker's face
//   m_dialogue.stop(ctx.ui);                 // when the match ends: closes the box and forgets the log
// The box has [Log] and [Skip] buttons; toggleLog() and toggleSkip() do the same for a key of the game's own.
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
        if (!t || !s || !tuning) {
            stop(ui);
            return std::nullopt;
        }
        m_log.update(t->talk, *s);
        const bool talking = isOpen(t->talk) && t->talk.line < s->nodes.size();
        std::optional<DialogueInput> out;
        for (const mealkit::ui::Action& a : ui.actions()) { // pressed on what the last frame showed
            if (a.screen != m_screen) continue;
            if (a.name == "dialogue.log") toggleLog();
            if (!talking || m_logOpen) continue;
            if (a.name == "dialogue.skip" && tuning->skip) toggleSkip();
            if (a.name == "dialogue.next") {
                if (m_skip.on) m_skip.on = false; // a press on the box stops skipping
                else if (press(m_reveal, t->talk, *s, t->story) == Press::Advance) out = pressed(t->talk.line, kMaxChoices);
            }
            if (a.name == "dialogue.choose" && a.listIndex >= 0) out = pressed(t->talk.line, static_cast<u32>(a.listIndex));
        }
        if (!talking) {
            m_skip = {};
            m_reveal = {};
        }
        if (!talking && !m_logOpen) {
            close(ui);
            return out;
        }
        if (!tuning->skip) m_skip.on = false;
        fill(m_vm, m_reveal, t->talk, *s, t->story, strings, static_cast<float>(dt), tuning->charsPerSecond);
        m_stage.update(m_vm, t->talk, *s, [this](const std::string& path) { return has(path); });
        if (m_skip.update(t->talk, *s, t->story, m_reveal, static_cast<float>(dt))) out = pressed(t->talk.line, kMaxChoices);
        m_vm.canSkip = talking && tuning->skip && !m_vm.hasChoices;
        m_vm.skipping = m_skip.on;
        const bool scroll = m_logOpen && m_logShown != m_log.changes() + 1u; // just opened, or a new line
        if (scroll) {
            m_log.fill(m_vm, strings);
            m_logShown = m_log.changes() + 1u;
            m_scrollIn = 6; // to the newest line: over a few frames, while the new rows get their places
        }
        m_vm.logOpen = m_logOpen;
        if (!ui.isOpen(m_screen)) {
            m_screen = ui.open("modules/dialogue/ui/dialogue_box.ui", 1); // above the HUD
            ui.bind(m_screen, m_vm);
        }
        if (m_scrollIn && m_logOpen && --m_scrollIn < 4) ui.runtime().scrollTo(m_screen, "logEnd", false);
        return out;
    }
    void toggleLog() {
        m_logOpen = !m_logOpen;
        m_logShown = 0;
        m_skip.on = false;
    }
    void toggleSkip() {
        if (m_skip.on) m_skip.on = false;
        else m_skip.start();
    }
    const Log& log() const { return m_log; }
#if MEALKIT_HAS_AUDIO
    // After update(): plays the line's <<voice>> and says how the speaker's mouth moves (DialogueSpeech.h). at: where the speaker stands, for a
    // sound with a place. Call it every frame, also while nothing is open: a voice stops when its conversation closes
    const Speech& speak(mealkit::audio::Engine& audio, const mealkit::systems::Runner& systems, const mealkit::systems::ComponentStore& parts,
                        mealkit::f64 seconds, const mealkit::Vec3* at = nullptr) {
        const Talk* t = talkOf(parts);
        const Script* s = systems.fileData<Script>("dialogue");
        if (t && s) m_speech.update(audio, t->talk, *s, m_reveal, seconds, at);
        else m_speech.stop(audio);
        return m_speech;
    }
#endif
    // The match ended: closes the box and forgets the log
    void stop(mealkit::ui::System& ui) {
        close(ui);
        m_reveal = {};
        m_log.clear();
        m_logOpen = false;
        m_missing.clear();
    }
    // The box is on screen: text, a choice or the log (a game may stop the character while it is)
    bool open() const { return m_screen != 0; }

private:
    void close(mealkit::ui::System& ui) {
        if (m_screen) ui.close(m_screen);
        m_screen = 0;
        m_vm = {};
        m_stage = {};
        m_skip = {};
        m_logShown = 0;
        m_scrollIn = 0;
    }
    // Pictures are looked for once; a missing one is left out (the editor's Scripts window names it)
    bool has(const std::string& path) {
        const auto [it, added] = m_missing.try_emplace(path, false);
        if (added) it->second = mealkit::findAssetFile(path).empty();
        return !it->second;
    }
    static DialogueInput pressed(u32 line, u32 choice) {
        DialogueInput in;
        in.line = line;
        in.choice = choice;
        return in;
    }

    mealkit::ui::ScreenId m_screen = 0;
    DialogueVm m_vm;
    Reveal m_reveal;
    Stage m_stage;
    Log m_log;
    Skip m_skip;
    bool m_logOpen = false;
    u32 m_logShown = 0;                   // Log::changes() + 1 that the view model holds
    u32 m_scrollIn = 0;
    std::map<std::string, bool> m_missing; // asset path → not there
#if MEALKIT_HAS_AUDIO
    Speech m_speech;
#endif
};

} // namespace dialogue
