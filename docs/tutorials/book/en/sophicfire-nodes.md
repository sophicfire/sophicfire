---
book: Sophicfire Guide
chapter: 32
title: Nodes
kicker: Where the node editor is and what it is for; the full tutorial is a book of its own
---

::lead
Commands do one thing at a time; a node graph links the whole method into one picture. Inputs (numbers, sliders, points, curves) pass through node after node and become geometry in the model, and when you move a slider everything after it is worked out again. Sophicfire's node editor has its own tutorial, “Sophicfire Nodes”, which goes from the first graph to lists, data trees, script nodes and letting AI build graphs. This chapter only says where the editor is and how it works with the commands in this book.
::

::learn In this chapter
- Opening the node editor and its parts
- Opening a ready-made example; baking the result into the model
- A graph's own window; saving a graph as a tool
- Which chapter of the node book to read next
::

## The node editor

::fig {lang}/sfnodes/node_editor.png frame
Tools > Node Editor. ((1)) Type a node's name (English or Chinese) to add it; ((2)) the node library, in groups; ((3)) the graph on the canvas: the "tower from a mass" example, a rectangle and a slider making the mass on the left, Building Rules making it a building on the right; ((4)) the status line: how many nodes, and whether all are computed. Bake on the toolbar above adds the result to the model.
mark 180,13,26 1
mark 140,100,40 2
mark 700,185,50 3
mark 75,773,30 4
::

::step
A graph's results are first drawn in the viewports as a preview, not as objects in the model; when you are happy, Bake turns them into ordinary objects. A graph is saved as a `.dnnodes` file, or along with the 3dm file.
::

::step
There are many ready-made examples. In the Architecture Tools window of chapter 29, the cards marked Node graph open an example in the node editor (roofs, a tower, streets and lots, shading …): move its sliders, or drag its handles in the views.
::

## Graph windows and tools

::step
- Tools > Node Graph Window… (`NodeUI`): gives a graph a small window of its own, with chosen inputs laid out as sliders, lists and switches and chosen results as read-outs, so it can be used without opening the node editor.
- Tools > Save Node Graph as Tool… (`MakeNodeTool`): saves a graph as a tool you run like a command, from a menu, a toolbar or the command line; `ExportNodeTool` and `ImportNodeTool` pass tools on to others. A tool with Python script nodes asks you before it runs.
- Tools > Node Player (`NodePlayer`): runs a `.dnnodes` file without opening the editor.
::

::tip Commands, code, nodes
A single clear operation is a command; anything to compute is code (`run_code`, chapter 33); something to tune over and over, or hand to others, is a node graph. All three put ordinary objects in the model.
::

## Reading on

::step
In “Sophicfire Nodes”:

- Chapter 1: the interface and a first graph
- Chapter 2: the parts of a graph, data types, wires
- Chapters 9 to 11 and 13: lists and data trees, the most important ideas in node graphs
- Chapter 14: script nodes
- Chapter 15: subnets, node tools and examples
- Chapter 16: the environment-analysis pack
- Chapter 17: letting AI build graphs (the MCP `nodes` tool)
::

::ai Letting AI do it
An AI client builds graphs, wires them, moves sliders and bakes with the `nodes` tool, and looks up the nodes and their inputs and outputs with `nodes_kinds` and `describe_node`. The graph it builds is there in your node editor to go on editing by hand.
::

::recap Recap
- Tools > Node Editor; type a name to add a node, the library is on the left.
- Results are a preview until Bake puts them in the model.
- Node Graph Window gives a graph a window; Save Node Graph as Tool makes it a tool.
- The details are in “Sophicfire Nodes”.
::

**Try it**: open the Architecture Tools window, click a card marked Node graph, move one slider in the node editor and watch the preview change in the viewport, then Bake.
