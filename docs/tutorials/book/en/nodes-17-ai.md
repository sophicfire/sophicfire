---
book: Sophicfire Nodes
chapter: 17
title: Letting AI build graphs
kicker: Say one sentence and an AI builds the graph; you can read it and change it
---

::lead
Sophicfire is a modeller made for AI to use: an AI client such as Claude connects to it through MCP and can read graphs, build them and change their parameters. Unlike asking an AI to "generate a model", what it builds is an ordinary node graph: you can see every step, drag the sliders, and change whatever is wrong yourself. In this chapter an AI builds a twisted tower; then we see how it reads the graph, changes parameters and checks for problems, and what happens when it makes a mistake.
::

::learn In this chapter
- An AI builds a whole graph with one `nodes op=build`
- explain: how an AI reads a graph
- params: changing named sliders, with a report of how much the shape changed
- problems and data: finding errors, reading values
- A wrong request is refused whole, and the graph is untouched
::

::fig {lang}/nodes-17/diagram.svg
The AI loop: build, read back, change parameters, check; every step can be seen in the node editor, and every step can be undone.
::

## Building a twisted tower

::hero nodes-17/tower.png
An 18-storey twisted tower: on every floor a slab 30 × 18 with corners of radius 3, turning 90° from bottom to top, lofted into one surface 72 high.
::

::fig {lang}/nodes-17/built.png
mark 60,27,25 1
mark 60,124,25 2
mark 1127,27,25 3
The graph the AI built in one go: 12 nodes, 13 wires, 3 comment frames.
::

::step
Tell the AI: "Build an 18-storey twisted tower, a rounded rectangular slab on every floor, turning 90° at the top; make the number of floors and the twist sliders."

The AI first finds the nodes it needs with `nodes_kinds`, then sends one `nodes op=build`: the list of nodes (each with a name, a kind and its settings), the wires (written like `floors.Value -> levels.Count`) and the comment frames, all made at once.

It is built the way chapters 4 and 8 taught: ((1)) the floor count goes to a Range, 18 numbers from 0 to 1; times 72 gives each floor's height, times ((2)) the twist gives each floor's angle; on every height a plane and a rounded rectangle, rotated by its angle; ((3)) and last a loft.

The frames are written by the AI for you: Inputs, Floors and Shape, each with one line of explanation.
::

::fig {lang}/nodes-17/editor.png
::
::step
In the node editor this graph is no different from one you built: every change the AI makes is marked [AI], and one build is one undo step. Drag a slider or change a node, and the AI sees your change the next time it reads the graph.
::

## How an AI reads a graph

::step
To change a graph that already exists, the AI must first understand it. `nodes op=explain` answers in stages, following the flow of data:

- **inputs**: which sliders and numbers, and their values: here 18 floors, a twist of 90 and a base point (40, 40, 0);
- **stages**: where each node takes its data from and what it gives, with its first few values; Range, for instance, gives 18 numbers: 0, 0.0588, 0.1176 …;
- **outputs**: the lofted surface;
- the **frames**' titles and notes, the author's own words;
- the **slowest nodes**: here the loft, about two thirds of the time.

Its one-line summary: "12 nodes: 3 inputs, 8 stages after them, 1 output; 3 frames; no problems."
::

## Changing parameters with sliders

::hero nodes-17/tower_params.png
30 floors and a twist of 150: a denser tower, turned further.
::

::step
The sliders were named at build time (`floors`, `twist`), and the AI changes both at once with `nodes op=params values={"floors": 30,` `"twist": 150}`.

Besides the new values, the answer reports how the shape changed: "skin.Surface: area 6598.62 → 6699.61, extent 32.8 × 32.9 × 72". Without looking at a picture the AI knows whether the change took effect and by how much, then takes a screenshot for you to confirm.
::

::tip Name your sliders
Graphs you build yourself are worth naming too: give the key sliders a Name in their settings. An AI finds them by name, and you can see at a glance which ones are meant to be dragged.
::

## Checking problems and reading data

::step
`nodes op=problems` lists every node that fails or warns, with the reason; for this graph the answer is "No node failed or warns."

`nodes op=data id=levels port=Range count=6` reads an output's data a page at a time: with 30 floors, Range gives 0, 0.0345, 0.0690 …, each item with its path in the tree.

`nodes op=watch` has the AI keep an eye on one output: after every later change, what happened to it is written into the answer.
::

## When the AI gets it wrong

::step
An AI makes mistakes too. Say it wires something to the `Size` input of a Circle, an input a circle doesn't have. Then the whole request is refused:

> Nothing was changed: links[0]: c (crv.circle) has no input "Size" (its inputs: Plane, Radius)

"Nothing was changed" is what matters: a build either succeeds entirely or does nothing at all, so a graph is never left half built. The error lists the right input names, and the AI corrects the request and sends it again.
::

::ai Let an AI do it
This chapter is the AI's way of working. Keep a few habits: find nodes with `nodes_kinds` and check their inputs and outputs with `describe_node` before building; name the sliders and write clear frames; after a change, run `problems` and show a screenshot. An AI may not put code into a Python script node by itself (chapter 14); JavaScript nodes it may.
::

::recap Recap
- An AI builds a whole graph with one `nodes op=build`: nodes, wires and frames.
- `explain` reads a graph along its data flow: inputs, stages, outputs, notes and the slowest nodes.
- `params` changes sliders by name and reports how much the shape changed.
- `problems` finds errors, `data` reads values, `watch` keeps an eye on an output.
- A wrong request is refused whole; the graph does not change, and the error says how to fix it.
::

**Try it**: ask the AI to add a taper slider to the tower, shrinking the slabs from bottom to top so the top floor is 60% of the bottom one. See which nodes it adds and where they are wired, then drag the taper to 30% yourself.

Next come three chapters of whole examples, starting with skins and panels.
