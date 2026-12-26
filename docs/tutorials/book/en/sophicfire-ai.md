---
book: Sophicfire Guide
chapter: 33
title: MCP and modelling with AI
kicker: An AI client sees the model and runs commands; you watch it work in Sophicfire and can undo any step
---

::lead
Sophicfire is first of all a modelling tool for AI. Once an AI client is connected (Claude Desktop, Claude Code, or any program that speaks MCP) it can read the scene, look at screenshots, look up how commands are used, read modelling methods written for it, and then run commands one line at a time, just as you would. Every step it takes shows in your window, marked [AI] in the command history, and every step can be undone. What it may do is up to you, set in Sophicfire: read only, modelling, or full. This chapter covers connecting, setting the permission, the tools an AI uses, and a method that helps an AI get the form right.
::

::learn In this chapter
- The AI row under the viewports: what its seventeen buttons are
- Connecting an AI client: Allow AI Control, Connect an AI Client
- Three permission tiers: Read Only, Modeling, Full
- The main MCP tools an AI uses
- The method: image → relations → masses → details → commands; base surface first; likeness first
- Computing with code, landing it as commands that replay: `run_code`
- Talking with the AI: Callout, Markup, Modeling Strategy
::

::hero ai/code_tower.png
Twelve floor plates stepping in as they rise, computed by an AI in one `run_code` script: one call, one undo step, and what lands in the model is ordinary boxes.
::

## What an AI can make

::pair
ai/car_front.png | A late-1960s American sports car, modelled by an AI from reference photos
ai/car_rear.png | The same model from behind: louvres, wing, lamps and exhausts are separate parts
::

An AI built this car through MCP. Its nine hundred or so parts are all NURBS surfaces and solids, with no mesh among them. The rest of this chapter is about the tools an AI has and how it uses them. (The badges and lettering are hidden in these pictures.)

## The AI row

::fig {lang}/ai/ai_row.png
The row of buttons under the viewports is the AI row: tools for working with AI and with other programs, and a few large tool windows.
mark 48,42,26 1
mark 124,42,26 2
mark 199,42,26 3
mark 275,42,26 4
mark 350,42,26 5
mark 426,42,26 6
mark 502,42,26 7
mark 577,42,26 8
mark 653,42,26 9
mark 728,42,26 10
mark 804,42,26 11
mark 880,42,26 12
mark 955,42,26 13
mark 1031,42,26 14
mark 1106,42,26 15
mark 1182,42,26 16
mark 1258,42,26 17
::

::step
Left to right:

- ((1)) Allow AI Control: only while it is on can an AI client on this computer see and work this window
- ((2)) Connect an AI Client: adds Sophicfire to Claude Desktop, or copies a line for Claude Code
- ((3)) Markup: captures the window to draw marks and write notes on, for an AI or for reporting a problem
- ((4)) Callout: a numbered note on a face, an object or a region in the scene
- ((5)) Modeling Strategy: the storyboard of how the model will be built, confirmed before anything is built
- ((6)) Diagram, ((7)) Analysis: diagrams and analysis sheets (chapter 31)
- ((8)) Architecture Tools (chapter 29), ((9)) Form Language (chapter 28)
- ((10)) Asset Library: objects, blocks, node groups and styles to drag onto the model or the node editor
- ((11)) Image to 3D: opens an image-to-3D platform in the browser; the mesh it makes comes back as a reference
- ((12)) ((13)) Capture to a file, to the clipboard; ((14)) AI Render: a clean picture of the view and a prompt, handed to an AI for a rendering
- ((15)) Live Sync: keeps a folder in step with the model, for Blender or Unreal
- ((16)) Save a named view; ((17)) Where Is: type a command's name and it is marked in the menus and toolbars
::

::tip The render window and AI Render
The button after AI Render in the AI row opens the render window: the model in a live three.js scene with materials, daylight and night, a walk, presentations and physics (chapter 35). For a photo-like rendering, still fix a camera with a named view, and AI Render hands a clean picture of that view and a prompt to an AI image tool.
::

## Connecting an AI client

::fig {lang}/ai/window.png frame
The first two buttons on the AI row: ((1)) Allow AI Control; ((2)) Connect an AI Client. Once an AI is connected, the AI mark at the bottom right of the status bar gains a dot.
mark 143,398,30 1
mark 196,398,30 2
::

::step
Three steps:

- 1. Tools > Allow AI Control (or the first button on the AI row). While it is off, no AI can touch this window.
- 2. Tools > Connect an AI Client…: one click adds `sophicfire` to Claude Desktop's settings (restart Claude Desktop to use it); or copy a line for Claude Code, which runs (the path is wherever you installed Sophicfire):

```
claude mcp add sophicfire -- /Applications/Sophicfire.app/Contents/MacOS/Sophicfire --mcp
```

- 3. Tell the client what to make. At its first request the status bar's AI mark becomes "AI ●", its tooltip naming the client and the permission.

`Sophicfire --mcp` is a small relay process: the client starts it, and it passes the requests to the Sophicfire window you have open.
::

## Three permission tiers

::fig {lang}/diagram_ai_tiers.svg
Three tiers, each inside the next: Read Only can look; Modeling can also change the model; Full can also read and write files, and asks you before every write.
::

::step
Choose under Tools > MCP Permissions. Sophicfire remembers the choice, and nothing in the client's settings can change it.

- **Read Only**: looking only: the scene, objects, screenshots, command descriptions, guides.
- **Modeling** (the default): also modelling commands, selecting, undo, running code. A refused call says which tier it needs.
- **Full**: also file commands such as save, export, import and open. Before writing a file it asks you each time (naming the path and whether it overwrites), and goes on only once you have answered.
::

## The tools an AI uses

::step
The MCP tools fall into a few groups (`describe_tool` gives each one's arguments and an example that runs):

- **Looking**: `get_state` (units, a command waiting), `get_scene` (every object's size), `get_object`, `list_faces` / `list_edges` (faces and edges with lasting names such as `top` or `hole1.wall`), `screenshot`
- **Finding out**: `find_commands` (commands by plain words), `describe_command` (a command's structure, what each step wants, its options and defaults, and an example that runs), `get_guide` (modelling methods written for AI, by topic)
- **Doing**: `run_command` (one line, as typed on the command line), `send_input` (a value, a click or a face for a waiting command), `select` / `select_parts`, `push_face`, `set_history_value`, `undo` / `redo`
- **Computing**: `run_code` (next section), `intent` (one whole job by intent, such as a curved building's mass and the building on it), `plan`
- **Checking**: `check` (does it read right, can it be made), `relations` (alignment, tangency, symmetry between objects)
::

::tip Every step in view
Every call an AI makes is marked [AI] in the command history, and every change to the model is one undo step. You can orbit the view and read the history while it works, and [[Cmd]]+[[Z]] anything you do not like.
::

## The method: from an image to commands

::fig {lang}/diagram_ai_method.svg
The order to follow when an AI is given a reference image: image → relations → masses → details → commands.
::

::step
`get_guide topic=methods` (and `topic=logic`) spells this order out for the AI:

- 1. **Image**: read the picture first; do not rush to build.
- 2. **Relations**: what lines up, what is symmetric, what is the same size, what the proportions are.
- 3. **Masses**: the big masses first; go on only when their proportions are right.
- 4. **Details**: fillets, grooves and holes come last.
- 5. **Commands**: every step lands as a command that replays.

It is a method, not a recipe for one kind of thing: the same order works for a building, a product or a piece of jewellery.
::

::step
Two more rules:

- **Base surface first** (`topic=base_surface`): make a clean base surface or base mesh with few control points, then put the details onto it (`ConformTo`, `SectionCage`). Curved architecture too.
- **Likeness first** (`topic=likeness`): as in sketching, first get the form right, until it looks like the thing, then the details. `view_proportions` and `reference_image` lay the model over the reference to compare.
::

## Compute with code, land with commands

::step ai/code_tower.png
An AI may write code: `run_code` runs JavaScript inside Sophicfire, with a global `dn` holding the modelling functions. This tower is:

```
const floors = 12, h = 3600, w = 18000, d = 12000;
for (let i = 0; i < floors; i++) {
  const s = 1 - 0.35 * i / (floors - 1);
  const x = (w - w * s) / 2, y = (d - d * s) / 2;
  dn.box([x, y, i * h], [x + w * s, y + d * s, i * h + h - 400]);
}
```

The whole script is one undo step, and the answer lists what it made (12 Breps with their sizes). `dry_run` tries it without landing anything; `save_as` keeps the script with its parameters, to run again with other values. Code cannot read or write files or reach the network. `describe_script_api` lists every function of `dn`.
::

::step
What to use when: a single clear operation is a command; anything to be computed (a series, a layout, generation by rules) is code; something to be tuned over and over, or handed to others, is a node graph (chapter 32). Whichever you use, what lands in the model is ordinary objects and steps that replay.
::

## Talking with the AI: Callout, Markup, Modeling Strategy

::step
- **Callout** (Tools > Callout, or button 4 on the AI row): pick a face, an object or a region and write one line. The kinds are "change" (orange) and "keep" (green); an AI can also ask a question (purple), and marks a callout "done" (grey) once it has made the change. Callouts are not objects in the model and are never exported; with the `callouts` tool an AI reads which object, which faces, which region, rather than guessing from pixels. View > Callouts shows or hides them.
- **Markup**: captures the whole window to draw rings and write on, saved as a picture; `get_markup` reads the latest.
- **Modeling Strategy**: the storyboard. The AI (or you) writes out how the model will be built step by step, and nothing is built until you confirm; every frame built can be drawn as a step diagram (chapter 31).
::

::ai A whole conversation
You: "Make a lamp base like this picture; show me the masses first." The AI reads the image, calls `get_guide topic=methods`, finds commands with `find_commands`, places masses with `run_command` and shows you a `screenshot`. You put a Callout on the base: "5 mm lower here". The AI reads it with `callouts`, changes the height with `set_history_value`, and marks the callout done. You watch all of it in the window, and every step can be undone.
::

::recap Recap
- Connecting: Allow AI Control → Connect an AI Client → AI ● in the status bar.
- Permission: Read Only, Modeling (default), Full (asks before every file write); set only in Sophicfire.
- Tools: looking (get_scene, screenshot), finding out (describe_command, get_guide), doing (run_command, send_input), computing (run_code), checking (check).
- Method: image → relations → masses → details → commands; base surface first; likeness first.
- Code is one call and one undo step, and lands as commands that replay.
::

**Try it**: connect an AI client and leave the permission at Modeling. Ask it to "make a 60 × 40 × 20 box with R8 fillets on its four vertical edges" and read the [AI] lines in the history. Then ask it to "save this as a file" and see what it says when it is refused. Finally switch Tools > MCP Permissions to Full, ask again, and see the question that pops up.
