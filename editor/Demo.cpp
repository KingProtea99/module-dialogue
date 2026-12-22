// The guard at the gate, with the script beside the box it plays in.
#include "dialogue/editor/Player.h"

#include "mealkit/editor/ModuleDemo.h"

namespace {

constexpr const char* kGuard = R"(@format dialogue 1

=== guard.ask
Guard: Halt. What business do you have here?
-> I have a pass. <<if has_pass>>
    Guard: Very well. Go on through. <<event open_gate>>
    <<end>>
-> Just looking around.
-> (Bribe him) <<if !tried_bribe>> <<set tried_bribe>>
    Guard: Put that away before I arrest you.
    <<jump guard.ask>>
Guard: Then move along. <<set met_guard>>
)";

} // namespace

MEALKIT_MODULE_DEMO(dialogue_demo, "dialogue", "Talk to a guard and change what he says") {
    static mealkit::editor::ModuleDemo demo;
    static dialogue::editor::Player player;
    static char text[4096];

    demo.begin(window, "Conversations written like a play, with choices, flags and events. The game keeps only small numbers (which line, which flags), so they are the same for "
                       "everyone in the match; the letters appearing one by one are only for the eye.");
    const auto read = [&] {
        dialogue::Sources sources;
        std::vector<std::string> errors;
        dialogue::parse(sources, text, "script", errors);
        player.load(sources, std::move(errors));
        player.start(0);
    };
    if (demo.restarted()) {
        std::snprintf(text, sizeof(text), "%s", kGuard);
        read();
    }

    demo.beginMain();
    demo.section("The box");
    player.drawBox(window.dt, [&](const char* event) { demo.event("event %s: the game opens the gate, gives an item ...", event); });
    demo.section("The script (change it)");
    if (ImGui::InputTextMultiline("##script", text, sizeof(text), ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 16.0f))) read();
    demo.endMain();
    demo.beginSide();
    player.drawState();
    demo.endSide();

    demo.lookFor({{"Tick has_pass before choosing", "A choice appears that only shows with the pass, and the gate opens."},
                  {"Try to bribe him, twice", "Once only: choosing it sets tried_bribe, and <<if !tried_bribe>> hides it."},
                  {"Change a line of the script", "Mistakes are named with their line. Files in assets/dialogue/ play in the module's Scripts window."}});
    demo.events(4.0f);
    demo.code("dialogue::parse(sources, text, path, errors);                    // match start, every file of assets/dialogue/\n"
              "dialogue::build(world.script, sources, &errors);\n"
              "MEALKIT_FIELD(dialogue::Dialogue, talk, {}, \"Conversation\");    // state, with dialogue::Flags\n"
              "\n"
              "dialogue::start(p.talk, world.script, world.state.flags, world.script.line(\"guard.ask\"), tick, npcId);\n"
              "const dialogue::Step step = dialogue::choose(p.talk, world.script, world.state.flags, command.index, tick);\n"
              "if (step.event == world.openGate) { ... }\n"
              "// view: dialogue::fill(vm, reveal, ...) feeds modules/dialogue/ui/dialogue_box.ui");
}
