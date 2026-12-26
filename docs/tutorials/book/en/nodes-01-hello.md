---
book: Sophicfire Nodes
chapter: 1
title: Hello nodes
kicker: Your first node, your first wire, your first ring of beads
---

::lead
The node editor lays the steps of a model out as a picture: each node does one thing, and a wire hands its result on to the next. Change a number at the start and everything after it is worked out again. This chapter opens the editor and builds a small graph of five nodes, step by step: a ring of beads whose size and count you can drag.
::

::learn In this chapter
- The four parts of the node editor
- Three ways to place a node
- What a node is made of
- Wiring and unwiring, and what the wire colours mean
- A first small graph, and the viewport following a slider
- Comment frames, saving, and handing the work to an AI
::

## Opening the node editor

::hero {lang}/ne_full.png frame
Where this chapter ends: the node library on the left, five wired nodes in the middle, the selected node's settings on the right.
::

::step {lang}/ne_empty.png frame
Type `NodeEditor` on the command line and press Enter, or click the node editor button on the toolbar. The editor opens in a window of its own.

It has four parts: ((1)) the toolbar, with a box on the left for adding a node by name; ((2)) the node library, every node by category, with a filter on top; ((3)) the canvas, where the nodes go; ((4)) the settings of the selected node, empty while nothing is selected.
mark 120,14,30 1
mark 150,300,70 2
mark 630,400,80 3
mark 1135,400,80 4
::

::tip Two windows side by side
The node editor and the main window are separate windows. Keep the editor on one side of the screen and the viewport on the other, and you see every change as you make it.
::

## Placing a node

::hero {lang}/node_circle.png natural
A Circle on Plane node, just placed on the canvas.
::

::step {lang}/ne_quickadd.png frame
On an empty part of the canvas press [[Tab]], or tap [[Space]]: a search box opens where the pointer is.

((1)) Type `circle`. Every node with "circle" in its name is listed. ((2)) Pick Circle on Plane with [[↑]] [[↓]] and press [[Enter]] to place it.
mark 600,436,30 1
mark 610,480,26 2
::

::step
Two other ways do the same: drag a node from the library onto the canvas, or type its name in the box on the toolbar. Use whichever comes to hand.
::

::tip English or Chinese
Node names, the search box and the library filter all understand both English and Chinese, so a Chinese name finds the same node.
::

## What a node is made of

::hero {lang}/node_divide.png natural
A Divide Curve node: its Curve input is wired, its Count input is not.
mark 165,77,34 1
mark 60,164,18 2
mark 440,124,18 3
mark 208,164,30 4
mark 390,77,34 5
mark 165,256,26 6
::

Every node has the same parts. Take this one:

((1)) **Title bar**: the node's name. Its colour tells the family: inputs are blue, curves teal, surfaces rose, for example.

((2)) **Inputs**: the dots on the left. Curve is filled: a wire brings it. Count is hollow: no wire, so the node uses the value in its box.

((3)) **Outputs**: the dots on the right, what the node works out. Divide Curve gives three: Points, Tangents and Parameters.

((4)) **Value box**: an input without a wire is set here. Drag the number left or right to change it; hold [[Shift]] for small steps.

((5)) **Fold and preview**: ▼ folds the node to one line; the eye turns its preview in the viewport on or off. [[P]] does the same for the selected nodes.

((6)) **Footer**: how long the last run took and how many results it gave.

::tip Nothing to run
Back to Circle on Plane: a small circle of radius 1 has appeared in the middle of the viewport. A node's result is drawn straight away (teal is the colour of node previews); there is nothing to "run".
::

## Wiring

::hero nodes/circle_40.png
With a slider wired to its radius, the circle has a radius of 40.
::

::step {lang}/node_wire.png natural
Place a Slider. Set its Max to 60 and drag its Value to 40.

((1)) Press on the slider's output dot, drag to the circle's Radius input and let go. The wire is made. Radius is now filled and its value box has gone: the wire decides.
mark 500,150,34 1
::

::step
**Unwire or rewire**: right-click a wire and choose Disconnect; or drag the wire away from the input it goes into. Drop it on another input to rewire, on empty canvas to unwire.
::

::tip Wire colours
A wire's colour says what flows in it: blue for numbers, purple for points, green for geometry (curves and surfaces). When a wire will not connect, look at the colours at both ends first.
::

## A first graph: a ring of beads

::fig {lang}/diagram_node_steps.svg
The four steps of the graph. Red is what each step makes; the black dashes show the ring before the count was changed.
::

::step {lang}/graph_points.png
Place a Divide Curve. Wire the circle's output to its Curve; place a second slider (Max 30, Value 12) and wire it to Count.

Twelve evenly spaced points appear on the circle.
::

::step {lang}/graph_full.png
Place a Sphere. Wire the Points of Divide Curve to its Base and a third slider (Value 4) to its Radius.

One ball on every point. The Sphere's footer says 12 results: given 12 points, it ran 12 times.
::

::pair
nodes/points_12.png | After step 1: twelve points on the circle
nodes/beads_12.png | After step 2: a ball of radius 4 on every point
::

## Drag one number, everything follows

::hero nodes/beads_24.png
Count dragged to 24 and the ball radius to 2.5: the circle, the points and the balls are all worked out again.
::

::step nodes/beads_12.png
Drag the count slider. Divide Curve makes new points at once, the Sphere puts a ball on each, and the viewport always shows the latest result.

This is the heart of modelling with nodes: when a number at the start changes, everything after it follows. You describe how the thing is made; how many and how big is left to the sliders.
::

::tip Preview and bake
What the nodes draw in teal is a preview, not yet part of the model: it cannot be selected and is not saved as geometry. When you are happy with it, Bake on the toolbar turns the preview into real objects.
::

## Comments and saving

::step {lang}/graph_frame.png
Select the three sliders and press [[Cmd]]+[[G]]: a comment frame goes round them. Double-click its title to change the title, the note and the colour.

A good graph has a frame and a sentence for each part, so it still reads well when you come back to it.
::

::step
Press [[Cmd]]+[[S]] in the node editor to save the graph as a `.dnnodes` file; the graph is also saved inside the `.3dm` with the model.

For ready-made examples, the `NodeExamples` command opens the example library: pick one and press Open.
::

::ai Let an AI do it
An AI client connected through MCP can build and read graphs for you: `nodes op=build` builds a whole graph, comment frames included, in one call; `nodes op=explain` walks through any graph (its inputs, the data flow step by step, its outputs, problems, the slowest node); `nodes op=example` opens a graph from the example library.
::

::recap Recap
- The node editor has four parts: toolbar, library, canvas, settings.
- [[Tab]] or a tap of [[Space]] places a node; search in English or Chinese.
- A node is a title bar, inputs on the left, outputs on the right and a footer; a hollow input uses its box, a wired one listens to the wire.
- Wires go from an output to an input; their colour tells the kind of data.
- Change a number at the start and everything after it is worked out again.
::

**Try it**: set the count slider's Max to 100, drag it all the way and watch the time in the Sphere's footer; then select the circle node and press [[P]] to hide its preview, leaving only the beads.

Next chapter: data types, and wiring in more detail.
