# Dialogue

Conversations for NPCs, signs and story scenes, written as scripts like a play (`assets/dialogue/*.dialogue`): lines with a speaker, choices that depend on story flags, events the game reacts to, a typewriter reveal and a dialogue box `.ui`.

- Version 0.6.2, engine 0.9.74 or later (named events and files of a system), requires the engine modules `ui` and `asset`. Voices and moving lips also need `audio`: a game without it has the same conversations, and no `Speech`
- Scripts: `assets/dialogue/*.dialogue` (subfolders too), example `docs/examples/guard.dialogue`
- State: `dialogue::Dialogue` (one conversation), `dialogue::Flags` (64 story flags)
- Simulation: `sim/DialogueScript.h` (parsing), `sim/Dialogue.h` (script, playing), `sim/DialogueSystem.h` (the system `dialogue` for `game.compose`), screen: `view/DialogueView.h`, `view/DialogueBox.h`, voices and faces: `view/DialogueSpeech.h`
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

- On a line: `<<event name>>`, `<<set flag>>` / `<<set !flag>>`, `<<jump conversation>>`, `<<end>>`, `<<voice sound>>` ("Voices and faces"). On a choice: `<<if flag>>` / `<<if !flag>>`, `<<set flag>>`, `<<jump>>`, `<<end>>` (also as the first line of its body).
- A choice's lines are indented under it (tabs count as 4 spaces) and may have choices of their own. A conversation ends at its last line; it never runs into the next `===`.
- Speakers and texts are looked up in `assets/strings/<lang>.txt`; one that isn't there is shown as written. Text may use the UI's style tags (`<1>red</1>`); the reveal never cuts a tag in half.
- Double-click a script in the editor's asset browser to edit it; saving checks it and lists problems as `file(line): message`.
- The files are in the content hash (`game::hashSimFiles`): players whose scripts differ are refused when they join.

## Designer surface

System `dialogue`, a match system: one conversation for the whole match, the same on every screen. Any player can press next or choose; with two presses at once the first one counts and the other does nothing. The scripts are every file in `assets/dialogue`, read when a match starts (and again when a file is saved during solo play in the editor).

| | |
|---|---|
| Attaches to | `kind Match` |
| Numbers | `lineTime`: a line goes on by itself after this many seconds (0: a player presses). `choiceTime`: the first choice is taken after this many (0: wait). `charsPerSecond`: letters shown per second (0: the whole line at once) |
| Rows | `assets/dialogue/*.dialogue` ("Writing scripts" below) |
| Scene objects | none |
| Events | `dialogue.start`, `dialogue.event` (an `<<event name>>` of a script; `from` names which one), `dialogue.end` |
| Actions | `dialogue.start` (`with` names the conversation), `dialogue.next`, `dialogue.choose` (`amount`: 0 is the first choice), `dialogue.close`, `dialogue.set` and `dialogue.clear` (`with` names a story flag of the scripts) |
| UI bindings | `dialogue::DialogueVm`, actions `dialogue.next` and `dialogue.choose`, in `modules/dialogue/ui/dialogue_box.ui` |
| Rule conditions and effects | none |

```
row host_hello
when matchflow.roundStart
run dialogue.start
with host.hello

row host_tough
when dialogue.event
from give_tough
run effects.apply
target All
amount 4
```

A story flag set by a row opens a choice that waits for it. With the `quest` module, this lets the guard offer a reward once the quest is done (`-> The logs are here. <<if wood_done>>` in the script):

```
row wood_reported
when quest.completed
from gather_wood
run dialogue.set
with wood_done
```

`pwsh tools/kit.ps1 add dialogue -Project <folder>` adds the system, a first conversation and the row that starts it.

The game's code does this once:

```cpp
// sim/, where commands are handled
if (dialogue::DialogueInput in; c.read(in)) dialogue::input(systems, state.parts, in, state.tick);
// view/, every frame (dialogue::Box m_dialogue)
if (const auto press = m_dialogue.update(ctx.ui, ctx.strings, world.systems, world.state.parts, dt)) sim::sendCommand(session, *press);
// and when the match ends
m_dialogue.stop(ctx.ui);
```

A conversation per character, or one that only some players see, isn't what the system does: use the functions under "Adding" for that.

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

## Voices and faces

`<<voice guard.halt>>` on a line plays the sound event `guard.halt` (assets/audio) when the line appears, and it fades out when the conversation goes on. With `mouth true` in the event, the lips take the shape of the vowels in the recording, in any language. A line without a voice moves the speaker's lips while its letters appear.

```cpp
// view/, every frame after m_dialogue.update(). guardPosition: nullptr if the sound has no place
const dialogue::Speech& speech = m_dialogue.speak(ctx.audio, world.systems, world.state.parts, viewTime, &guardPosition);
// where the guard is drawn (render::addDeformed takes the weights)
asset::restMorphs(model.morphs, weights);
asset::setMorph(model.morphs, weights, "blink", asset::blinkWeight(viewTime, id.slot));
if (speech.speaks("Guard")) asset::setMouth(model.morphs, weights, speech.mouth());
```

`speaks` takes the speaker as the script writes it. The model needs shape keys for a mouth: `asset::setMouth` knows the names of VRM, Oculus, VRChat, VRoid, MMD and ARKit faces, or takes one key called `mouthOpen`. Without the box, `dialogue::Speech::update` does the same for a game's own `Dialogue`.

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
| `Box::speak`, `Speech` (`DialogueSpeech.h`) | A line's voice, who speaks and how the mouth moves |
| `countChars`, `prefix`, `textOf` | Reveal helpers |

## Version history

- 0.6.2: a game without the `audio` module can use dialogue again (0.6.0 and 0.6.1 needed it)
- 0.6.1: the dialogue box grows with a long line and its choices; before, three choices covered the line
- 0.6.0: `<<voice sound>>` plays a recording with a line, and the speaker's mouth moves (`view/DialogueSpeech.h`)
- 0.5.0: actions `set` and `clear`, so flow rows can change story flags (a finished quest opens a choice)
- 0.4.0: the system `dialogue` for module composition (`sim/DialogueSystem.h`), the dialogue box as one object (`view/DialogueBox.h`)
- 0.3.1: short summary, features, Korean text, cover and demo clip for the registry site
- 0.3.0: demo in the editor, and the Scripts window (`editor/`)
