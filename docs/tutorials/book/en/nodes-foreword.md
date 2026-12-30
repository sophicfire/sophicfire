---
book: Sophicfire Nodes
chapter: Foreword
title: Sophicfire: 3D modelling infrastructure for AI
kicker: Why a modeller built for AI first, and how it differs from the modellers on the market
---

## In one sentence

Sophicfire is a NURBS, SubD and mesh modeller built for AI first and for people second. AI calls its commands, reads its models and checks its own results over MCP; people watch every step in the same window and can take over or undo at any time.

## Why a modeller built for AI

AI can already understand a brief, read a reference image and write code. What it still lacks is **a place where it can reliably build** — where those ideas turn into a usable 3D model.

Today AI reaches 3D in roughly three ways, and each hits a wall:

- **Generative text- or image-to-3D**: makes a lump of mesh. The catch: Sizes are off and topology is messy; it can't be edited to dimension, so it can't serve designs that must be made, drawn or revised
- **AI writing scripts for an existing modeller**: makes real geometry. The catch: The AI codes blind and guesses the result from screenshots; the software was designed for a person with a mouse, and many operations only work by looking and clicking
- **An MCP bridge on an existing modeller**: makes real geometry. The catch: The bridge exposes a small part of the software; what a command needs, what is in the model and whether the result is right are still mostly guesswork

The trouble is not that AI isn't clever enough. These programs were **built for people**: people see with their eyes, point with a mouse and know the next step from experience, so the software never had to spell any of it out. AI has none of that; it needs the software to say everything.

Sophicfire has been designed to that requirement from the start. All work is judged by one question: **afterwards, does the AI guess less, understand more and get it right more often?**

## How it differs from the modellers on the market

### 1. Every command is readable by AI

- Each of the 1296 commands has its structure exported from the command itself: which inputs, in what order, whether each step wants a point, a number, a curve, a face or an edge, and every option's kind, values, default and whether it is remembered. When a command changes, its description follows; they never disagree.
- On top sit hand-written guides: one for each of the 1281 commands and 1246 node kinds open to AI, plus 44 modelling topics, all with examples that have really been run.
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
- Every command, node and topic is scored one by one (3242 items): commands average 4.31 / 5, nodes 4.50, topics 4.13. The sticking points become the next work.

## The difference at a glance

- **Geometry**: Modeller built for people + MCP: Exact NURBS / solids; Generative 3D: Mesh, sizes inexact; Sophicfire: Exact NURBS / SubD / solids / mesh
- **How AI knows what a command needs**: Modeller built for people + MCP: Reads human help, or trial and error; Generative 3D: n/a; Sophicfire: Structure exported from every command + guides
- **How AI knows what's in the model**: Modeller built for people + MCP: Screenshots, a few queries; Generative 3D: n/a; Sophicfire: Every object, face and edge queryable; faces and edges have stable names
- **How AI knows it got it right**: Modeller built for people + MCP: Looks at screenshots; Generative 3D: Looks at pictures; Sophicfire: `check` answers in numbers
- **Changing the design**: Modeller built for people + MCP: Often delete and redraw; Generative 3D: Generate again; Sophicfire: Change parameters and re-run; edit faces and edges by name
- **Can a person take over**: Modeller built for people + MCP: Yes; Generative 3D: Hardly; Sophicfire: Every step visible, undoable, editable
- **How AI ability is measured**: Modeller built for people + MCP: Not at all; Generative 3D: Subjective look; Sophicfire: Fixed task set, scored by fresh sessions

## What isn't good enough yet

Saying this matters more than listing strengths:

- Booleans, fillets, trims and blends now pass a fixed set of 79 hard cases, but some shapes still fail: a fillet that has to stop in the middle of a smooth surface, shelling a surface that has creases in it, and cutting a smooth SubD with a free shape (a plane works; for anything else, turn it into NURBS first). When Sophicfire can't make something, it is meant to say so and leave the model as it was.
- Exchange with other programs has gaps: STEP and IGES carry no meshes, and a SubD goes out as NURBS surfaces; a few kinds of IFC shapes can't be read; USD comes in without animation, cameras or lights; FBX is not supported.
- A single reference image lacks information, so modelling from one image can't be exact. An AI can compare its work with a reference model and correct it over several rounds; from one picture, aim for likeness first, then accuracy.
- A few commands have been tried only in part: Print to PDF only, ImportOSM from a local file only, and the writing in ExportLinkedBlocks by a unit test only.
- The Mac version needs macOS 26 or later (Apple silicon), the Windows version Windows 10 or 11 (64-bit), the Linux version Ubuntu 24.04 or another distribution as recent (64-bit). Shortcuts are given for the Mac first, with the Windows and Linux keys in brackets.

## Why "infrastructure"

Modelling software used to be a tool for people. With AI here, it should also be a tool for AI — one AI can truly master. Sophicfire is that layer: AI uses it to turn ideas into accurate, editable, manufacturable 3D models, and people use it to watch, guide and take over. Above it, any AI client and any domain application can connect; below it are open source code (MPL-2.0) and open file formats.

How AI understands people, reads references and finds material is mainly the AI's own job. Sophicfire's job is that once the AI knows what to make, it can make it **accurately, reliably and verifiably**.
