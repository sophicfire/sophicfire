# Sophicfire

**3D modelling infrastructure for AI.** · [中文](README.zh-CN.md)

Licence: [MPL 2.0](LICENSE). Ideas and bug reports are welcome, code from outside is not taken: see [CONTRIBUTING.md](CONTRIBUTING.md). Third-party libraries: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Why it exists and how it differs from other software: [positioning](docs/Sophicfire-positioning.md).

## In one sentence

Sophicfire is a NURBS, SubD and mesh modeller built for AI first and for people second. AI calls its commands, reads its models and checks its own results over MCP; people watch every step in the same window and can take over or undo at any time.

## Why a modeller built for AI

AI can already understand a brief, read a reference image and write code. What it still lacks is **a place where it can reliably build** — where those ideas turn into a usable 3D model.

Today AI reaches 3D in roughly three ways, and each hits a wall:

| Route | What it makes | Where it gets stuck |
|---|---|---|
| Generative text- or image-to-3D | A lump of mesh | Sizes are off and topology is messy; it can't be edited to dimension, so it can't serve designs that must be made, drawn or revised |
| AI writing scripts for an existing modeller | Real geometry | The AI codes blind and guesses the result from screenshots; the software was designed for a person with a mouse, and many operations only work by looking and clicking |
| An MCP bridge on an existing modeller | Real geometry | The bridge exposes a small part of the software; what a command needs, what is in the model and whether the result is right are still mostly guesswork |

The trouble is not that AI isn't clever enough. These programs were **built for people**: people see with their eyes, point with a mouse and know the next step from experience, so the software never had to spell any of it out. AI has none of that; it needs the software to say everything.

Sophicfire has been designed to that requirement from the start. All work is judged by one question: **afterwards, does the AI guess less, understand more and get it right more often?**

![A mid-engine sports car built in Sophicfire by AIs through MCP](docs/tutorials/book/img/ai/gt_model.jpg)

*A mid-engine sports car built in Sophicfire by AIs through MCP, shown in the modelling window with its wires on. Every part is NURBS, with no mesh among them.*

![The same car in Sophicfire's Render Window](docs/tutorials/book/img/ai/gt_render_window.jpg)

*The same document in the Render Window, which follows the modelling view and draws it live.*

![An AI rendering of the same car on a coast road](docs/tutorials/book/img/ai/gt_render.jpg)

*An AI rendering from the same view: the car's shape and angle come from the model; the AI made the setting and the light.*

![A car modelled by an AI through MCP: the finished model on the left, its surfaces on the right](docs/tutorials/book/img/ai/car_mcp.png)

*A late-1960s American sports car, modelled in Sophicfire by an AI through MCP from reference photos. On the left the finished model, on the right the same model's surfaces: its nine hundred or so parts are all NURBS, with no mesh among them, and each can be picked and changed on its own. (The badges and lettering are hidden in the picture.)*

![An AI rendering of the same car, parked in front of a concrete house](docs/tutorials/book/img/ai/car_render.jpg)

*An AI rendering of the same model: AI Render hands a clean picture of the view and a prompt to an AI image tool. The car's shape and angle come from the model; the AI made the setting and the light. (The badges and lettering are removed from the picture.)*

## How it differs from the modellers on the market

### 1. Every command is readable by AI

- Each of the 1314 commands has its structure exported from the command itself: which inputs, in what order, whether each step wants a point, a number, a curve, a face or an edge, and every option's kind, values, default and whether it is remembered. When a command changes, its description follows; they never disagree.
- On top sit hand-written guides: one for each of the 1297 commands and 1246 node kinds open to AI, plus 48 modelling topics, all with examples that have really been run.
- AI looks things up with `describe_command`, `find_commands` (find a command by plain words) and `get_guide`, not by reading help pages written for people.

### 2. A model is a design you can read, not just geometry

- `get_scene` and `get_object` give every object's size, whether it is closed and its volume.
- `list_faces` and `list_edges` list each face and edge of a solid: type, position, neighbours, tangency, fillets. Each also has a **name** (`top`, `hole1.wall`, `side.north|top`) that survives edits — indices change, names don't.
- AI can say "fillet the edge between top and side.north at R2" without computing coordinates or clicking the screen.

### 3. Plan, then build, then check

- `batch` sends a series of operations as one undo step; if one fails, the whole series is taken back. With `dry_run=true` it rehearses on a copy and reports what each step would make, leaving the model unchanged.
- `check` answers in numbers: is the solid valid and closed, where is the thinnest wall, do parts collide or keep their clearance, is it printable, is it symmetric, are surface seams G0 / G1 / G2, are the dimensions what was asked for. AI checks its own work before handing it over — no screenshots needed.
- `run_command` replies with what was made, what was changed and what went wrong.

### 4. Speak in intent; the software works out coordinates

- Tools such as `intent`, `push_face` and `select_parts` let AI act by intent — "a through hole in the centre of this face", "make this tower a twisting mass" — while Sophicfire works out the coordinates and steps.
- The plain commands an intent expands into are visible, so the AI can learn them and change them.

### 5. Compute with code, land as commands

- AI can compute geometry in JavaScript or Python (`run_code`), but the result lands in the model as **replayable commands**: one undo step, recorded, re-run with new parameters, savable as a generator with sliders.
- The node editor and code use the same commands, so both AI and people can carry on from each other.

### 6. Domain knowledge is data, not just tutorials for people

- Architecture: from mass to floors, façades and structure, with styles and design moves organised into callable libraries (79 design-move files).
- Surfaces, hard surface, organic hard surface, sculpting, SDF, voxels, jewellery, terrain, ornament: each has methods AI can look up and examples that run.
- The method of modelling is written for AI too: first read proportions and relations from the reference, then the big forms, then details; build a clean base surface first and project details onto it.

### 7. A person is always there

- Every AI step shows in Sophicfire, marked [AI], and can be undone.
- Three permission tiers — read, modelling, full (including code generators) — set by the person in the app.
- AI never edits files behind your back; the model is the one in front of you.

### 8. Ability is measured with scores, not impressions

- **Fresh AI sessions that have never seen the answers** work through a fixed task set; they are scored and their sticking points recorded.
- The last full scoring went through every command, node and topic one by one (3242 items): commands average 4.31 / 5, nodes 4.50, topics 4.13. The sticking points become the next work.

## The difference at a glance

| | Modeller built for people + MCP | Generative 3D | Sophicfire |
|---|---|---|---|
| Geometry | Exact NURBS / solids | Mesh, sizes inexact | Exact NURBS / SubD / solids / mesh |
| How AI knows what a command needs | Reads human help, or trial and error | n/a | Structure exported from every command + guides |
| How AI knows what's in the model | Screenshots, a few queries | n/a | Every object, face and edge queryable; faces and edges have stable names |
| How AI knows it got it right | Looks at screenshots | Looks at pictures | `check` answers in numbers |
| Changing the design | Often delete and redraw | Generate again | Change parameters and re-run; edit faces and edges by name |
| Can a person take over | Yes | Hardly | Every step visible, undoable, editable |
| How AI ability is measured | Not at all | Subjective look | Fixed task set, scored by fresh sessions |

## What isn't good enough yet

Saying this matters more than listing strengths:

- Booleans, fillets, trims and blends now pass a fixed set of 79 hard cases, but some shapes still fail: a fillet that has to stop in the middle of a smooth surface, shelling a surface that has creases in it, and cutting a smooth SubD with a free shape (a plane works; for anything else, turn it into NURBS first). When Sophicfire can't make something, it is meant to say so and leave the model as it was.
- Exchange with other programs has gaps: STEP and IGES carry no meshes, and a SubD goes out as NURBS surfaces; a few kinds of IFC shapes can't be read; USD comes in without animation, cameras or lights; FBX is not supported.
- A single reference image lacks information, so modelling from one image can't be exact. An AI can compare its work with a reference model and correct it over several rounds; from one picture, aim for likeness first, then accuracy.
- A few commands have been tried only in part: Print to PDF only, ImportOSM from a local file only, and the writing in ExportLinkedBlocks by a unit test only.
- macOS 26 or later (Apple silicon), and Windows 10 or 11 (64-bit, graphics with OpenGL 4.1; the environment scenes need a Direct3D 12 graphics card). New in 0.6.1: Linux (64-bit, Ubuntu 24.04 or another distribution as recent), so far without the render window. The Windows and Linux versions are not signed and do not look for updates themselves.

## Why "infrastructure"

Modelling software used to be a tool for people. With AI here, it should also be a tool for AI — one AI can truly master. Sophicfire is that layer: AI uses it to turn ideas into accurate, editable, manufacturable 3D models, and people use it to watch, guide and take over. Above it, any AI client and any domain application can connect; below it are open source code (MPL-2.0) and open file formats.

How AI understands people, reads references and finds material is mainly the AI's own job. Sophicfire's job is that once the AI knows what to make, it can make it **accurately, reliably and verifiably**.

## What's there now

| | |
|---|---|
| For AI | `Sophicfire --mcp`: 70+ MCP tools — read the model (objects, faces, edges, vertices, by index and by name), run commands, rehearse and undo a series of operations, check in numbers, intents, nodes, scripts; 1297 command guides, 1246 node guides and 48 modelling topics whose examples have really been run; three permission tiers (read, modelling, full). See [mcp.md](docs/mcp.md) |
| Modelling | 1314 commands (NURBS curves, surfaces and solids, SubD, mesh, SDF, direct modelling, sculpting, voxels, jewellery, sketch and architecture tools); how each is used: [docs/commands](docs/commands), or `CommandHelp` in the app |
| Nodes | Node editor and player, over 1,900 node kinds |
| Tutorials | *Sophicfire Guide* (36 chapters; PDF: [English](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Guide-en.pdf), [中文](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Guide-zh.pdf)) and *Sophicfire Nodes* (23 chapters; PDF: [English](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Nodes-en.pdf), [中文](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Nodes-zh.pdf)); contents and sources in [docs/tutorials/book](docs/tutorials/book) |
| Files | Reads and writes `.3dm`, STEP, IGES, IFC, SketchUp's `.skp`, STL, OBJ, glTF and USD; imports DXF |

## Download

Installers are on the [Releases](https://github.com/sophicfire/sophicfire/releases) page; for macOS (26 or later, Apple silicon) open the `.dmg` and drag Sophicfire into Applications. For Windows (10 or 11, 64-bit) run the `.exe`, or unpack the `.zip` and start `Sophicfire.exe`; the Windows version is not signed yet, so Windows warns the first time: choose "More info", then "Run anyway". For Linux (64-bit, Ubuntu 24.04 or as recent) unpack the `.tar.xz` anywhere and start `Sophicfire` in it; `add-to-menu.sh` puts it in the applications menu. To connect an AI client, see [mcp.md](docs/mcp.md).

## Build and run

Needs macOS, CMake, Ninja, Qt 6 and OpenCASCADE (`brew install cmake ninja qt opencascade`).

```bash
git submodule update --init --depth 1
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/opt/homebrew
cmake --build build
open build/Sophicfire.app
```

- Read the registry from disk while developing, without rebuilding: `build/Sophicfire.app/Contents/MacOS/Sophicfire --registry registry`
- Save a picture of the window and quit: `... --screenshot out.png` (with `QT_QPA_PLATFORM=offscreen` no window appears)
- Type commands at start: `... --run "Line;0,0,0;10,0,0"`; add `--save-as out.3dm` to save the result
- Tests: `ctest --test-dir build`
- The default build is optimized (RelWithDebInfo). For debugging use `cmake -B build -DCMAKE_BUILD_TYPE=Debug`; surfaces are then computed and shown several times slower.
- Measure how fast the view turns: `... file.3dm --bench-orbit 30` (turns the perspective view 30 times, prints the time of each frame and its parts, then quits)

## Folders

| Folder or file | What it holds |
|---|---|
| `src/` | The app's interface (C++20 + Qt 6 Widgets) |
| `src/core/` | The core library, without Qt: documents, `.3dm` reading and writing, the command system, the commands |
| `tests/` | Automated tests |
| `assets/icons/` | Sophicfire's own icons (SVG), one for each finished command |
| `third_party/opennurbs/` | McNeel's official openNURBS (a git submodule, fixed at a release) |
| `registry/` | The command registry: `commands.json` (commands and their status), `actions.json` (command + options), `layouts/default.json` (menus, toolbars, sidebar) |
| `data/` | Guides, styles, design moves, components, examples and other data, built into the app |
| `tools/registry/` | `check_registry.py` checks that the registry is complete |
| `docs/` | Tutorials, how commands are used, MCP (some `docs/commands` files named in source comments are internal work notes and are not here) |

## Adding a command

1. Write it: a class in `src/core/commands/`, then an entry in `src/core/CommandTable.cpp`.
2. In `registry/commands.json` change its `status` from `planned` to `done` (`partial` when only part of it works).
3. Draw its icon yourself (SVG; never use or trace somebody else's) and save it as `assets/icons/<command ID>.svg`; it replaces the grey placeholder on the buttons. `--icon-sheet out.png` draws every icon at several sizes for checking.
4. Run `python3 tools/registry/check_registry.py`.

## Sources and compliance

- Every icon is drawn by this project; none is taken or traced from Rhino, McNeel or a third-party icon set.
- Command names and the menu order follow the habits of people who use NURBS modellers; the interface text, descriptions, icons and code are written and drawn by this project and contain no text, icons or program resources of McNeel's.
- Rhino is a trademark of Robert McNeel & Associates. Sophicfire is not affiliated with McNeel; it reads and writes `.3dm` with McNeel's public openNURBS.
- SketchUp is a trademark of Trimble Inc. Sophicfire is not affiliated with Trimble; it reads and writes `.skp` with the open-source OpenSKP.

## Licence and trademark

- Copyright (c) 2026 Wendong Wang. Sophicfire is open source under the [Mozilla Public License 2.0](LICENSE) (MPL-2.0); authors in [AUTHORS](AUTHORS).
- The name "Sophicfire" and its logo are trademarks of Wendong Wang. MPL-2.0 grants no trademark rights (section 2.3): modified or separately distributed versions must use a different name and logo; they may truthfully say "based on Sophicfire" and must keep [NOTICE](NOTICE) and the copyright lines in source files.
- Third-party components and their licences: [NOTICE](NOTICE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md); in the app, Help > About Sophicfire. Copyright lines, build numbers and the marks written into files: [docs/legal/provenance.md](docs/legal/provenance.md).
