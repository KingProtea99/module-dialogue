# Dialogue

Conversations for NPCs, signs and story scenes, written as scripts like a play (`assets/dialogue/*.dialogue`): lines with a speaker, choices that depend on story flags, events the game reacts to, a typewriter reveal and a dialogue box `.ui`.

- Version 0.3.1, engine 0.9.28 or later (the `dialogue` kind folder and its content hash), no required modules
- Scripts: `assets/dialogue/*.dialogue` (subfolders too), example `docs/examples/guard.dialogue`
- State: `dialogue::Dialogue` (one conversation), `dialogue::Flags` (64 story flags)
- Simulation: `sim/DialogueScript.h` (parsing), `sim/Dialogue.h` (script, playing), screen: `view/DialogueView.h`
- UI: `modules/dialogue/ui/dialogue_box.ui` (view model `dialogue::DialogueVm`, actions `dialogue.next`, `dialogue.choose`)

## In the editor

[Modules] > dialogue > **Demo**, once the project's game code is built. A conversation beside its script. Change the script and it plays the new one; the line, flags and events the game would keep are listed. The window ends with the code a game needs for it.

![The dialogue demo](images/demo.png)

**Scripts** plays the conversations of your own project (`assets/dialogue/*.dialogue`) without starting the game. It reads a file again when it is saved, and names the file and line of a mistake.

![The Scripts window](images/scripts.png)

## Writing scripts

```
@format dialogue 1
=== guard.ask                                   a conversation: the name <<jump>> uses
Guard: What business do you have here?          "Speaker: text"; ": text" (or text without "Name: ") is narration
-> I have a pass. <<if has_pass>>               choices of the line above, up to 4
    Guard: Very well. <<event open_gate>> <<set met_guard>>
    <<end>>                                     a command line applies to the line above it
-> Just looking around.                         no lines: goes on after the choices
-> (Bribe him) <<if !tried_bribe>> <<set tried_bribe>>
    Guard: Put that away.
    <<jump guard.ask>>
Guard: Then move along.                         where every choice without a jump or end goes on
```

- On a line: `<<event name>>`, `<<set flag>>` / `<<set !flag>>`, `<<jump conversation>>`, `<<end>>`. On a choice: `<<if flag>>` / `<<if !flag>>`, `<<set flag>>`, `<<jump>>`, `<<end>>` (also as the first line of its body).
- A choice's lines are indented under it (tabs count as 4 spaces) and may have choices of their own. A conversation ends at its last line; it never runs into the next `===`.
- Speakers and texts are looked up in `assets/strings/<lang>.txt`; one that isn't there is shown as written. Text may use the UI's style tags (`<1>red</1>`); the reveal never cuts a tag in half.
- Double-click a script in the editor's asset browser to edit it; saving checks it and lists problems as `file(line): message`.
- The files are in the content hash (`game::hashSimFiles`): players whose scripts differ are refused when they join.

## Adding

```
tools\module.ps1 add -Project <your project> dialogue
```

```cpp
// sim/World.h
MEALKIT_FIELD(dialogue::Flags, story, {}, "Story flags");
MEALKIT_FIELD(dialogue::Dialogue, talk, {}, "Conversation");    // or one per Pawn
// World (not WorldState):
dialogue::Script dialogueScript;

// app/Headless.cpp startWorld (match start, headless too): every script, in listAssetFiles order
dialogue::Sources sources;
std::vector<std::string> errors;
for (const mealkit::AssetFile& f : mealkit::listAssetFiles("dialogue", ".dialogue")) {
    std::string text;
    if (mealkit::readTextFile(f.path, text)) dialogue::parse(sources, text, f.asset, errors);
}
dialogue::build(world.dialogueScript, sources, &errors);
for (const std::string& e : errors) MEALKIT_WARN("dialogue: %s", e.c_str());

// sim/, from commands (Talk, DialogueNext, DialogueChoose) in World::step()
dialogue::Step r = dialogue::start(state.talk, script, state.story, script.line("guard.hello"), tick, npcId);
r = dialogue::advance(state.talk, script, state.story, tick);
r = dialogue::choose(state.talk, script, state.story, cmd.choice, tick);
if (r.event == script.event("open_gate")) openGate();
```

```cpp
// view/: every frame
dialogue::fill(vm, reveal, state.talk, script, state.story, ctx.strings, dt, 40.0f); // chars per second, 0 = at once
for (const mealkit::ui::Action& a : ctx.ui.actions()) {
    if (a.name == "dialogue.next" && dialogue::press(reveal, state.talk, script, state.story) == dialogue::Press::Advance)
        sendCommand(DialogueNext{});
    if (a.name == "dialogue.choose") sendCommand(DialogueChoose{static_cast<mealkit::u32>(a.listIndex)});
}
```

## Rules

- The state holds only integers (line index, tick, who), so it hashes and rolls back. The reveal is view-only: a press while text is still appearing finishes it locally and sends nothing, so peers never disagree about it.
- `advance` is refused while a choice is shown; `choose` takes the index among the **visible** choices (the list index the box sends).
- Flags and events are numbered in sorted name order and conversations stay in file order, so the same files give the same script on every peer.
- `build` reports unknown jump targets, conversations defined twice and more than 64 flags; a bad jump closes the conversation there.

## Reference

| Function | What it does |
|---|---|
| `parse(sources, text, path, errors)` | One file's text → conversations (match start) |
| `build(script, sources, errors)` | Conversations → script |
| `Script::line`, `Script::flag`, `Script::event` | First line of a conversation, flag bit, event id by name |
| `start`, `advance`, `choose`, `close` | Moving through a conversation; return `Step {ok, ended, event}` |
| `isOpen`, `waitingForChoice`, `visibleChoices` | Queries |
| `test`, `put` (`Flags`) | The game's own flag checks and changes |
| `fill`, `press` (`DialogueView.h`) | View model and the "next" press |
| `countChars`, `prefix`, `textOf` | Reveal helpers |

## Version history

- 0.3.1: short summary, features, Korean text, cover and demo clip for the registry site
- 0.3.0: demo in the editor, and the Scripts window (`editor/`)
