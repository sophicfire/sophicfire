---
book: Sophicfire Nodes
chapter: 2
title: Anatomy of a graph: parts, data types, wires
kicker: What flows in a wire, what can be wired to what, and how it is worked out
---

::lead
Chapter 1 built a ring of beads. This chapter takes that kind of graph apart: what sort of data each wire carries, whether a wire holds one thing or a whole list, which ends fit together and what happens when they do not, and what the four switches on every node do: preview, collapse, freeze and bypass.
::

::learn In this chapter
- The common data types and their colours
- A wire can carry one item or a list
- Which types convert by themselves, and which give an error
- One output into many inputs, many wires into one input, reroute dots
- The preview, collapse, freeze and bypass switches
::

::fig {lang}/nodes-02/diagram.svg
The small graphs of this chapter start from one point and grow into a line, a polyline and a surface. Red is what each step makes.
::

## Data types

::hero nodes-02/line.png
Two points and a line. The line's length is worked out, turned into text and put in a panel.
::

::fig {lang}/nodes-02/types.png
mark 165,47,14 1
mark 368,47,14 2
mark 570,47,14 3
mark 165,294,14 4
mark 975,47,14 5
::
::step
Place these nodes and wire them: a Slider into the X of the second Point; both points into the Start and End of a Line; the line into Curve Length; the length into Number to Text, and that into a Panel. Put a Boolean beside them, wired into a Not.

Look at the colours: ((1)) **blue** is a number, ((2)) **purple** a point, ((3)) **green** geometry (curves, surfaces, solids), ((4)) **red** a Yes/No, ((5)) **ochre** text. A port's dot has its wire's colour, so even an empty port tells you what it wants. Integers, vectors, planes and colours have colours of their own; Keys on the node editor's toolbar lists them all.
::

::step {lang}/nodes-02/node_point.png natural
mark 60,125,10 1
mark 269,165,14 2
mark 440,125,10 3
Each input has a value box after its name. With no wire, the node uses the box: here ((2)) Y is 20 and Z is 10. ((1)) X is wired to the slider, and the box shows the value the wire brings, 30.

((3)) Each output shows its current result before its name: `30,20,10 · Point`. You can read what a node has worked out at a glance.
::

::tip Rest the pointer on a port
Hold the pointer still on a port and a tip appears: the type it takes, how many items it has now and the first few of them. When the data looks wrong, look here first.
::

## A list in one wire

::hero nodes-02/list.png
Six numbers become six points, then one polyline.
::

::fig {lang}/nodes-02/list_wire.png
mark 539,191,22 1
mark 866,95,14 2
::
::step
Series gives six numbers: 0, 8, 16 and so on; Random gives six numbers between 0 and 20. Wire them into the X and Z of a Point and type 10 for Y.

((1)) The Point's footer says **6 results**: six Xs and six Zs in, it ran six times and gives a list of six points. The panel lists them one a line; the number in front is the index, counted from 0.
::

::step
Wire that list into the ((2)) Points input of a Polyline. This input takes the **whole list**, so the polyline runs once and joins the six points into one line.

The same list runs a node many times when the input works item by item, and once when the input takes the whole list. Chapter 9 is about exactly this.
::

## Conversions

::step {lang}/nodes-02/convert.png
mark 600,125,21 1
mark 980,385,21 2
mark 980,605,21 3
When the two ends of a wire are of different types, Sophicfire first tries to convert:

- the text `30,20,10` from a panel, wired into ((1)) a point input of Mid Point, is read as a point;
- the number 0 wired into the Yes/No input of Not is read as No (any other number is Yes), so ((2)) the result is Yes;
- a number wired into Text Length becomes the text `0`, ((3)) one character long.
::

::step {lang}/nodes-02/error.png natural
Some conversions make no sense. A number wired into the Curve input of Curve Length turns the node red, and its reason is written underneath: **Curve takes Geometry, not Number ("0")**.

A red node gives no result, and the nodes after it get nothing. Fix its input and the red goes away at once.
::

::tip Start with the first red node
When one node fails, the whole chain after it is left without data. Fix the furthest upstream red node first: its message says which input, what it wants and what it got.
::

## Ways of wiring

::hero nodes-02/loft.png
One radius slider drives two circles: the lower one takes it as it is, the upper one half of it. The two circles are lofted into a surface.
::

::fig {lang}/nodes-02/wires.png
mark 198,56,14 1
mark 1002,56,14 2
mark 356,270,25 3
::
::step
**One output into many inputs**: ((1)) the radius slider goes both to the lower circle's Radius and to input A of a Multiplication. An output can have as many wires as you like.

**Many wires into one input**: both circles go into ((2)) the Curves input of the Loft. That input takes a whole list; the two wires' data become one list, in the order they were wired.

((3)) **Reroute dots**: the small dot between the Point and the XY Plane. It does not change the data; it only steers the wire round other nodes so the graph reads better.
::

::step
By default a new wire into an input that already has one **replaces** it. To add a wire instead, hold [[Shift]] as you let go of the mouse.

Right-click a wire to disconnect it, or to draw it Faint (thin and see-through, drawn in full while a node at either end is selected) or Hidden (a short stub at each end with the other node's name). In a big graph, faint wires for the minor links make the main flow stand out.
::

## The four switches of a node

::hero nodes-02/loft_only.png
With the two circles' previews off, the viewport shows only the lofted surface.
::

::fig {lang}/nodes-02/switches.png
mark 356,152,25 1
mark 113,198,25 2
mark 356,35,25 3
mark 1087,35,25 4
::
::step
The same graph with one switch on in each of four nodes:

- ((1)) **Preview**: the eye on the two circle nodes is crossed out. Their results are no longer drawn in the viewport, but their data still flows on.
- ((2)) **Collapse**: the Point node shows only its title bar (▶), which keeps the graph compact.
- ((3)) **Bypass**: the Multiplication is hatched and says **Bypassed: inputs pass through**. It no longer runs; it passes its first matching input straight on, so the upper circle now has radius 20 too.
- ((4)) **Freeze**: the Loft is hatched and says **Frozen**. It keeps the result it has and is not worked out again, however the nodes before it change.
::

::tip When to freeze, when to bypass
When a slow node has many things after it still to tune, freeze it while you tune them and thaw it afterwards. To see what the graph does without a step, bypass that step: quicker than deleting it and wiring it back.
::

::ai Let an AI do it
An AI client building a graph with `nodes op=build` writes each wire as one line such as `"r.Value -> c1.Radius"`; two lines into the same input are two wires. `nodes op=problems` lists every node that fails or warns, upstream first, each with its reasons; `nodes op=preview`, `op=freeze` and `op=bypass` are this chapter's switches.
::

::recap Recap
- A wire's colour is its data type: blue number, purple point, green geometry, red Yes/No, ochre text.
- A wire can carry a list; a node runs once per item, or once with the whole list.
- Text can be read as a point, a number as Yes/No or text; what cannot be read turns the node red with the reason.
- An output can have many wires; wires into one input are joined into a list in order; hold [[Shift]] on release to add.
- Preview, collapse, freeze and bypass change only display, look, recomputing and whether the node takes part.
::

**Try it**: in the "list in one wire" graph, set Random's Count to 4 and leave Series at 6. How many points does the Point node give? Rest the pointer on its Z input and read what the tip says.

Next chapter: Points, planes and vectors.
