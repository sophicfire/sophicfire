---
book: Sophicfire Nodes
chapter: 3
title: Points, planes and vectors
kicker: Where, which way and facing what: the three footings of geometry
---

::lead
Almost everything in a graph starts from points: curves pass through them, arrays sit on them, attractors measure distances from them. Two more things come with points. A **vector** says which way and how far; a **plane** says where and facing which way. This chapter makes each of the three a few times, then puts them together into a ring.
::

::learn In this chapter
- A point from three numbers, and back into three numbers
- A point from an angle, a radius and a height: a spiral
- Vectors: the direction and length between two points, used to move things
- Planes: a cross-section standing on every point of a curve
- The cross product: from two directions to a third, square to both
::

::fig {lang}/nodes-03/diagram.svg
A point is a place; a vector is an arrow with a direction and a length, which can be added to any point; a plane is a place with a facing.
::

## Points

::step {lang}/nodes-03/point.png
mark 456,95,25 1
mark 744,95,25 2
mark 1154,95,25 3
Three Sliders go into ((1)) X, Y and Z of a Point; its output ((2)) is the point `20,10,25`.

The other way round, Deconstruct Point takes a point apart into ((3)) X, Y and Z. You will often want one coordinate of a point to work something else out, such as Z as a height or X as a phase; this is the node for it.
::

::tip Text is a point too
As chapter 2 showed, text like `30,20,10` wired into a point input is read as a point. For a few fixed points, one panel with a point a line is tidier than several Point nodes.
::

## Points by angle: a spiral

::hero nodes-03/spiral_view.png
49 points, each turned 15° further and 0.8 higher than the last, threaded into a spiral.
::

::fig {lang}/nodes-03/spiral.png
mark 190,59,25 1
mark 190,287,25 2
mark 456,156,14 3
mark 866,95,14 4
::
::step
Point Cylindrical places a point by an **angle** (in degrees), a **radius** and a **height** instead of X and Y.

((1)) The first Series gives the angles: from 0 in steps of 15, 49 of them, exactly two turns. ((2)) The second gives the heights, in steps of 0.8. ((3)) The radius is a slider shared by every point.

49 angles with 49 heights run the node 49 times and give 49 points. ((4)) Curve through Points takes the whole list and threads them into one smooth curve.
::

::step
Drag the radius slider and the spiral grows and shrinks. Set the angle step to 30 and the same 49 points make four turns, more sparsely. For a tighter spiral, raise the Count and lower the step.
::

## Vectors: direction and length

::hero nodes-03/move.png
One vector added to a row of seven points: every point goes the same way, the same distance.
::

::fig {lang}/nodes-03/vector.png
mark 456,95,14 1
mark 744,95,14 2
mark 866,125,14 3
mark 1010,257,25 4
::
::step
Vector from Points gives the vector ((2)) from ((1)) Start to End; its other output is the vector's length. A vector has a direction and a length but no place: it can be added to any point.

Wired into the ((3)) Motion of a Move, it moves the geometry given to Move: here a row of seven points (a Series for X, Y typed as 10). All seven move by the same vector.

((4)) Vector Display draws a vector as an arrow, anchored here at the seven points, so the viewport shows where each one goes.
::

::tip Vectors look like points
Vectors and points are both written as three numbers, like `10,10,25`. The difference is the use: a point is where, a vector is which way and how far. Their wires differ too: points are purple, vectors magenta, planes blue-violet.
::

## Planes: a place and a facing

::hero nodes-03/torus.png
Sixteen planes round a circle, a small circle on each, lofted into a ring.
::

::fig {lang}/nodes-03/planes.png
mark 442,56,14 1
mark 442,74,14 2
mark 686,56,14 3
mark 758,56,14 4
::
::step
A circle of radius 30 is cut into 16 by Divide Curve. It gives ((1)) the points, and ((2)) the way the curve runs at each point, its tangent.

Plane from Normal makes a plane ((3)) from a point as its origin and a vector as its normal. With the division points as origins and the tangents as normals, every plane cuts straight across the ring.

((4)) These planes go into the Plane input of another Circle on Plane, radius 6, so each plane carries a small circle.
::

::step nodes-03/rings.png
The viewport shows sixteen small circles, each square to the big one. The Loft's preview is off here, to show only the sections.
::

::step
Turn the Loft's preview on and the small circles' off and you have the picture at the top of this section. The Loft's Closed is on, so the last section joins back to the first and the ring has no seam.

Replace the big circle with any curve and the same graph makes a tube along it; chapter 8 does this with the ready-made Pipe node.
::

## The cross product: a third direction

::hero nodes-03/hairs.png
Twenty-four points round a circle, a short line growing outwards from each.
::

::fig {lang}/nodes-03/cross.png
mark 645,71,14 1
mark 645,93,14 2
mark 951,241,14 3
mark 1058,44,25 4
::
::step
The tangents run round the circle and Unit Z points up. Cross Product gives the direction square to both ((1)) the tangent and ((2)) Z: on this circle, straight outwards.

((3)) Line from Direction draws a line 14 long from each point along that direction.

((4)) Angle Between works out the angle between each tangent and its cross product: every item is a right angle (π/2, that is 90°), which shows the cross product really is square to the tangent.
::

::tip The order of a cross product
Swap the two inputs of a cross product and its direction flips: Z × tangent here would point every line at the centre. When a direction comes out the wrong way, try swapping first.
::

::ai Let an AI do it
An AI client finds nodes by words with `nodes_kinds` (say `vector from points`) and reads a node's inputs and outputs with `describe_node`. The spiral is one `nodes op=build`: five nodes, four wires. After that, `nodes op=set name=r port=Value value=15` changes the radius and `nodes op=data name=spiral` reads back every point.
::

::recap Recap
- A point is three numbers; Deconstruct Point takes it apart again.
- Point Cylindrical places a point by angle (degrees), radius and height; with a Series, that makes a spiral.
- A vector is a direction and a length with no place; Move adds it to geometry.
- A plane is an origin and a normal; with the tangents as normals at a curve's division points, you get cross-sections.
- A cross product is square to both inputs; swap them and it flips.
::

**Try it**: in the ring graph, replace the small circles with a Polygon on the same planes, Segments 4, for a ring with a square section. Then raise the big circle's radius to 50 and the number of sections to 32.

Next chapter: Attractors: letting distance drive form.
