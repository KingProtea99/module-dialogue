# Dialogue

Conversations for NPCs, signs and story scenes, written as scripts like a play (`assets/dialogue/*.dialogue`): lines with a speaker, choices that depend on story flags, events the game reacts to, portraits with faces and poses, a typewriter reveal, and a dialogue box `.ui` with a log and skip.

- Version 0.8.3, engine 0.9.122 or later (the Story window), requires the engine modules `ui` and `asset`. Voices and moving lips also need `audio`: a game without it has the same conversations, and no `Speech`
- Scripts: `assets/dialogue/*.dialogue` (subfolders too), example `docs/examples/guard.dialogue`
- State: `dialogue::Dialogue` (one conversation), `dialogue::Flags` (64 story flags)
- Simulation: `sim/DialogueScript.h` (parsing), `sim/Dialogue.h` (script, playing), `sim/DialogueSystem.h` (the system `dialogue` for `game.compose`), screen: `view/DialogueView.h`, `view/DialogueBox.h`, voices and faces: `view/DialogueSpeech.h`
- UI: `modules/dialogue/ui/dialogue_box.ui` (view model `dialogue::DialogueVm`, actions `dialogue.next`, `dialogue.choose`)

## In the editor

[Modules] > dialogue > **Demo**, once the project's game code is built. A conversation beside its script. Change the script and it plays the new one; the line, flags and events the game would keep are listed. The window ends with the code a game needs for it.

![The dialogue demo](images/demo.png)

**Scripts** plays the conversations of your own project (`assets/dialogue/*.dialogue`) without starting the game. It reads a file again when it is saved, and names the file and line of a mistake.

![The Scripts window](images/scripts.png)

### Story: conversations and quests as a graph

**Story** shows every conversation as a box with its lines and choices, the lines said after a choice as a box of their own, and the quests of the `quest` module beside them. Lines between the boxes say where a choice goes, which event starts a conversation or a quest, and which choice waits for a story flag.

![The Story window](images/story.png)

- **Change**: click a line, a choice, a quest or a connection and change it on the right. A text that is a key of `assets/strings` shows its words in the language picked above the graph, and changing them changes that language's file.
- **Connect**: pull from the dot at the right edge of a line, a choice or a quest step to a conversation, a quest or a flag. Let go over the empty canvas to make a new one there. Which text that writes depends on the two ends: `<<jump>>`, `<<if flag>>`, `<<set flag>>`, a quest's `after`, or a row of `tables/flow.table` with an event on the line.
- **Right-click** adds, deletes and plays from a line; **Del** deletes what is selected; Ctrl+Z and Ctrl+Y undo and redo. **Problems** lists names that lead nowhere.
- **Play from here** plays a conversation in the window. While the game runs, the line on screen, active quests with their counts, and the flow rows that just ran light up.

The `.dialogue` and `.quest` files stay what the game reads. The window writes them at once, only the lines an edit is about: comments, order and blank lines stay, and a file changed by hand shows up in the graph within a second. Changed rows of the flow table wait in the editor until the table is saved. Where the boxes stand is kept in `build/editor/dialogue/` and is not part of the project. Files of modules (`modules/<name>/assets`) can be looked at, not changed.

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

- On a line: `<<event name>>`, `<<set flag>>` / `<<set !flag>>`, `<<jump conversation>>`, `<<end>>`, `<<voice sound>>` ("Voices and faces"), `<<face name>>`, `<<pose name>>` ("Portraits"). On a choice: `<<if flag>>` / `<<if !flag>>`, `<<set flag>>`, `<<jump>>`, `<<end>>` (also as the first line of its body).
- A choice's lines are indented under it (tabs count as 4 spaces) and may have choices of their own. A conversation ends at its last line; it never runs into the next `===`.
- Speakers and texts are looked up in `assets/strings/<lang>.txt`; one that isn't there is shown as written. Text may use the UI's style tags (`<1>red</1>`); the reveal never cuts a tag in half.
- Double-click a script in the editor's asset browser to edit it; saving checks it and lists problems as `file(line): message`.
- The files are in the content hash (`game::hashSimFiles`): players whose scripts differ are refused when they join.

## Portraits

Declare the pictures of a speaker before the first `===` of any dialogue file; they count for every file:

```
@format dialogue 1
portrait Guard = textures/portraits/guard.png
portrait Guard [angry] = textures/portraits/guard_angry.png
portrait Guard [salute angry] = textures/portraits/guard_salute_angry.png
portrait Hero = textures/portraits/hero.png right

=== guard.hello
Guard: Halt. <<pose salute>> <<face angry>>
Hero: Easy. <<face smile>>
```

- The speaker is written as in the lines. The path is under `assets/`, without spaces. `right` puts that speaker on the right side, otherwise left.
- `[look]` is a face, a pose, or `pose face`. A line shows the picture for its pose and face, else for the pose, else for the face, else the plain one. A line without `<<face>>` and `<<pose>>` shows the plain picture: nothing carries over from the line before.
- A `<<face>>` or `<<pose>>` that none of the speaker's pictures shows is a mistake (`Hero` above would need a `[smile]`). A speaker without any picture may use both freely: `Speech::face()` and `Speech::pose()` give them to the game, for a 3D character's shape keys and animation.
- The pictures stand above the box, drawn whole in up to 520 units of width; the one not speaking is darker. Their space starts below the top corners of the screen (and 340 units in from the left), so a player list or buttons there stay readable. Transparent PNGs, taller than wide, work best; `MkEditor --project <folder> --portrait <model> <png>` makes one from a 3D model. The Scripts window names files that are missing; the game leaves such a picture out.
- A shipped build packs the pictures because the script names them.

## Log and skip

The box has two buttons. **Log** shows the lines and picked answers so far in the match (up to 100), on this screen only: what was said before a player joined is not in it. **Skip** goes on line by line until a choice or the end; a press on the box stops it. The conversation is shared, so skipping skips for everyone; set `skip false` in the system's numbers to leave the button out. Events of skipped lines happen as usual. For keys of your own: `m_dialogue.toggleLog()`, `m_dialogue.toggleSkip()`.

## Designer surface

System `dialogue`, a match system: one conversation for the whole match, the same on every screen. Any player can press next or choose; with two presses at once the first one counts and the other does nothing. The scripts are every file in `assets/dialogue`, read when a match starts (and again when a file is saved during solo play in the editor).

| | |
|---|---|
| Attaches to | `kind Match` |
| Numbers | `lineTime`: a line goes on by itself after this many seconds (0: a player presses). `choiceTime`: the first choice is taken after this many (0: wait). `charsPerSecond`: letters shown per second (0: the whole line at once). `skip`: players can skip (on) |
| Rows | `assets/dialogue/*.dialogue` ("Writing scripts" below) |
| Scene objects | none |
| Events | `dialogue.start`, `dialogue.event` (an `<<event name>>` of a script; `from` names which one), `dialogue.end` |
| Actions | `dialogue.start` (`with` names the conversation), `dialogue.next`, `dialogue.choose` (`amount`: 0 is the first choice), `dialogue.close`, `dialogue.set` and `dialogue.clear` (`with` names a story flag of the scripts) |
| UI bindings | `dialogue::DialogueVm`, actions `dialogue.next`, `dialogue.choose`, `dialogue.skip` and `dialogue.log`, in `modules/dialogue/ui/dialogue_box.ui` |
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

Without the `view/` line a conversation runs but nobody sees it: after two seconds the log says so once.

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
| `Box::speak`, `Speech` (`DialogueSpeech.h`) | A line's voice, who speaks, their face and pose, and how the mouth moves |
| `Script::portrait`, `Stage`, `Log`, `Skip` (`DialogueView.h`) | Portraits, the log and skipping, for a box of your own |
| `countChars`, `prefix`, `textOf` | Reveal helpers |

## Version history

- 0.8.3: clearer tooltips in the Story window
- 0.8.2: includes only headers that are open to games (`editor/Icons.h`)
- 0.8.1: a shorter feature text, which the registry's check asks for
- 0.8.0: the **Story** window: conversations, quests and the flow rows between them as one graph. Needs engine 0.9.122
- 0.7.4: portraits keep clear of the top corners of the screen, where games have a player list and buttons
- 0.7.3: the log says so when a conversation is open and the game draws no dialogue box (`view/DialogueShown.cpp`)
- 0.7.2: the game text in Japanese, Chinese (Simplified and Traditional), Spanish, French, German and Brazilian Portuguese (machine translated)
- 0.7.1: a game with the box links again in the Windows editor. Needs engine 0.9.104 (module `ui` 0.10.2)
- 0.7.0: portraits (`portrait` lines, `<<face>>`, `<<pose>>`), a log and skip in the box. `Dialogue` has a new field (`picked`), so recordings of games with dialogue have to be made again
- 0.6.2: a game without the `audio` module can use dialogue again (0.6.0 and 0.6.1 needed it)
- 0.6.1: the dialogue box grows with a long line and its choices; before, three choices covered the line
- 0.6.0: `<<voice sound>>` plays a recording with a line, and the speaker's mouth moves (`view/DialogueSpeech.h`)
- 0.5.0: actions `set` and `clear`, so flow rows can change story flags (a finished quest opens a choice)
- 0.4.0: the system `dialogue` for module composition (`sim/DialogueSystem.h`), the dialogue box as one object (`view/DialogueBox.h`)
- 0.3.1: short summary, features, Korean text, cover and demo clip for the registry site
- 0.3.0: demo in the editor, and the Scripts window (`editor/`)
