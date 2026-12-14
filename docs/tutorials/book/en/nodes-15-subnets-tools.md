---
book: Sophicfire Nodes
chapter: 15
title: Subnets, node tools and examples
kicker: When a graph grows: notes, packing, saving, tidying and finding what is slow
---

::lead
Once a graph gets long, the question changes from how to build it to how to read it: come back after six months and even its author is lost; the same piece of logic is copied into three graphs; the graph gets slower and nobody knows where. Using the attractor blocks of chapter 4 as the example, this chapter covers the tools for keeping graphs in order: comment frames, subnets, saving to My Nodes, tidying by data flow, timing, and the built-in node examples.
::

::learn In this chapter
- Comment frames: a title and a note on a group of nodes
- Make Subnet: a group of nodes packed into one node
- Save as My Node: a subnet becomes a kind in the library
- Tidy (by data flow): the graph laid out in one go
- Timing: which node is slowest
- Node examples: small ready-made graphs
::

::fig {lang}/nodes-15/diagram.svg
One graph: divided into parts by frames, one part packed into a subnet and saved in My Nodes, then tidied and timed.
::

## Comment frames

::hero nodes-15/blocks.png
Chapter 4's attractor blocks: the further from the attractor, the taller the block.
::

::fig {lang}/nodes-15/framed.png
Three comment frames divide ten nodes into three parts: Field, Height and Blocks.
::

::step
Select some nodes, choose Comment Frame… from the right-click menu (or press [[Ctrl]] [[G]]), and give it a title and a line of description. This graph has three parts:

- **Field**: a grid and the point that drives it;
- **Height**: distance remapped to 3 … 36;
- **Blocks**: a square on every point, pushed up.

A frame moves with its nodes: drag the frame and the whole part comes along. A graph read this way is like an article with subheadings, far easier than a heap of nodes.
::

## Subnets

::fig {lang}/nodes-15/subnet.png
mark 513,27,25 1
::
::step
The Height part has only two nodes but one complete meaning: turn distance into height. Select the two, right-click, choose Make Subnet and name it Distance to Height.

The distance still comes in from outside, and ((1)) the two nodes have become one subnet node (with a brown title bar), with one input and one output. Double-click the subnet to go inside and change it: the two original nodes are there.

Subnets make the graph shorter and let each node say one thing.
::

## Save as My Node

::fig {lang}/nodes-15/editor_subnet.png
::
::step
A subnet belongs to its graph. To use it in other graphs, right-click it and choose Save as My Node….

Once saved, the settings on the right say "Saved node (My Nodes), version 1", with the buttons Look Inside and Unlock. A saved node is locked: unlock it to change it; save again under the same name for version 2, and everywhere it is used follows.

The node library's My Nodes category now holds Distance to Height, next to the script node saved in chapter 14.
::

## Tidying and timing

::fig {lang}/nodes-15/tidy.png
::
::step
Graphs get messy as they change. Right-click the canvas, and under Arrange choose Tidy (by data flow), shortcut [[L]]: the nodes are laid out left to right by the flow of data, inputs on the left and outputs on the right, with the frames rearranged to match.

Turn on Timing in the toolbar and each node gets a band across its top, coloured by its share of the graph's time, with its milliseconds at the top right; the drop-down beside Timing lists the slowest nodes. Here the slowest is Rectangle: 169 rounded rectangles take more than half the time.
::

::tip What to do about a slow node
First look at how many times it runs: does it have more results than it needs? (Wrong pairing often makes a node run dozens of times too many.) Then see whether it can do less: rectangles with corner radius 0 are much quicker. Last, freeze it for now (chapter 2) and thaw it when the rest is tuned.
::

## Node examples

::fig {lang}/nodes-15/examples.png
::
::step
The last item of the node editor's Templates menu is Node Examples…. The examples are listed by category; each is a small graph showing one kind of node, with comment frames saying what it does.

Select one and the right side says what it shows; click Open and it is placed on the canvas. Dragging its sliders and taking it apart is the quickest way to get to know a new node.
::

::ai Let an AI do it
An AI client has all these tools too: `nodes op=build` can carry `frames` to make comment frames in the same call; `nodes op=subnet ids=[...] name=...` packs a subnet; `nodes op=asset` saves it to My Nodes; `nodes op=align mode=tidy` tidies; `nodes op=profile` gives each node's time and share, slowest first. With a large graph, an AI should tidy it and add frames before handing it to you.
::

::recap Recap
- A comment frame gives a group of nodes a title and a note; drag the frame to move the group.
- Make Subnet turns a group of nodes into one; double-click to go inside.
- Save as My Node puts a subnet in the library, updated by version.
- Tidy (by data flow) lays out the graph in one go; Timing finds the slowest nodes.
- The node examples in the Templates menu are a short cut to new nodes.
::

**Try it**: pack the Blocks part into a subnet too, called Block, with two inputs (size and height). Save it as a My Node, and in a new graph use it with chapter 12's surface division points to lay out a field of blocks.

Next chapter: The environment-analysis pack.
