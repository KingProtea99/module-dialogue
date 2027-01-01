// The Scripts window: plays the conversations in the project's assets/dialogue/*.dialogue as they are written, and names their mistakes.
#include "dialogue/editor/Player.h"

#include "mealkit/platform/Paths.h"

MEALKIT_MODULE_WINDOW(dialogue_scripts, "dialogue", "Scripts", "Play the conversations in assets/dialogue/ and find their mistakes") {
    static dialogue::editor::Player player;
    static std::vector<unsigned long long> times;
    static double wait = 0.0;
    static bool loaded = false;
    static std::string lastEvent;

    // Read again when a file is saved. Conversations can jump into other files, so all of them are read together, as the game does
    wait -= window.dt;
    if (wait <= 0.0) {
        wait = 0.5;
        const std::vector<mealkit::AssetFile> files = mealkit::listAssetFiles("dialogue", ".dialogue");
        std::vector<unsigned long long> now;
        for (const mealkit::AssetFile& f : files) now.push_back(mealkit::fileWriteTime(f.path));
        if (!loaded || now != times) {
            loaded = true;
            times = now;
            dialogue::Sources sources;
            std::vector<std::string> errors;
            for (const mealkit::AssetFile& f : files) {
                std::string text;
                if (mealkit::readTextFile(f.path, text)) dialogue::parse(sources, text, f.asset, errors);
                else errors.push_back("can't read " + f.asset);
            }
            for (const dialogue::src::Portrait& p : sources.portraits) // the game leaves a missing picture out without a word on screen
                if (mealkit::findAssetFile(p.path).empty()) errors.push_back(p.where + ": there is no file assets/" + p.path);
            player.load(sources, std::move(errors));
            if (!player.script().nodes.empty()) player.start(0);
        }
    }
    if (times.empty()) {
        mkkit::emptyState("There are no conversations yet. Write one in assets/dialogue/<name>.dialogue; the module's Demo has an example.");
        return;
    }
    using Demo = mealkit::editor::ModuleDemo;
    Demo::beginMain();
    player.drawBox(window.dt, [&](const char* event) { lastEvent = event; });
    if (!lastEvent.empty()) ImGui::TextDisabled("Last event: %s", lastEvent.c_str());
    if (player.errors().empty()) ImGui::TextDisabled("%zu files, no mistakes", times.size());
    Demo::endMain();
    Demo::beginSide();
    player.drawState();
    if (Demo::button("Clear the flags")) player.clearFlags();
    Demo::endSide();
}
