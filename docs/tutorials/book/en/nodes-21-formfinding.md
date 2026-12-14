---
book: Sophicfire Nodes
chapter: 21
title: Form finding: hanging, tension, inflation
kicker: Don't draw the shape; say what you want, and let the solver find it
---

::lead
Every form so far has been drawn: points, curves and surfaces given, the shape fixed. This chapter thinks the other way round. You tell Sophicfire how long each bar wants to be, which points stay put and where the forces push, and a solver finds the shape. Hanging chains, upturned arches, inflated cushions and tensioned membranes are all found like this. The six examples come from the author's own parametric course, rebuilt and tidied in Sophicfire, each with one thing to change.
::

::learn In this chapter
- How goals (springs, anchors, loads, pressure) and the solver work together
- A chain and an arch: one graph, the load turned round
- A net hung from a meshed surface, and turned over into a shell
- A Voronoi net found as a gridshell and piped
- Tension (springs that want length 0), inflation (pressure), a membrane pulled to anchor lines
- Solving once (Solver) against watching it move (Live Solver)
::

::fig {lang}/nodes-21/diagram.svg
Springs keep their lengths, anchors hold the ends, a load pulls every point; the solver moves the points again and again until it comes to rest: a hanging chain, or with the load turned round, an arch.
::

## How the solver thinks

::step
The form-finding nodes live in the Physics category, and come in two sorts.

**Goals**: each goal is a small wish. Length: this line wants a certain length, like a spring; Mesh Springs puts one on every edge of a mesh; Anchor: this point stays where it is; Load: a force pushes this point; Pressure: every face of a mesh is pushed out along its normal.

**The Solver** takes all the goals and moves the points so that every wish is met as well as it can be. The wishes pull against each other: a load drags points down, springs refuse to stretch, anchors refuse to let the ends go. The solver moves the points again and again (each pass is an iteration) until they hardly move any more, and that shape is the answer.

Its Converged output says whether it came to rest, Iterations how many passes it took, and Stopped By why it stopped.
::

::tip Solve once, or watch it move
The Solver starts again from scratch whenever an input changes and runs until it is at rest: right for a graph you steer with sliders. The Live Solver runs a few iterations each frame: turn Play on and watch the net sink, and drag particles in the viewport; Reset in the inspector starts it again. Feel your way with the Live Solver, then go back to the Solver once you know what you want.
::

## A chain and an arch

::hero nodes-21/chain_view.png
A chain 40 long, both ends held, a little weight on every point: a catenary.
::

::fig {lang}/nodes-21/chain.png
mark 360,194,25 1
mark 1076,79,25 2
mark 837,451,25 3
mark 599,565,25 4
mark 1076,451,25 5
mark 121,795,25 6
::
::step
First the chain: a straight line divided by Divide Curve into ((1)) 30 links, threaded into a polyline and taken apart by Explode Curve into ((2)) 30 short segments, one per link.

Then three wishes. List Item with Index `0;-1` takes the first and the last point in one go for ((3)) Anchor: the ends stay put. ((4)) Load gives each of the 31 points a force of 0.2 downwards (Unit Z times -0.2). ((5)) Length makes every link keep its own length.

All three go into ((6)) the Solver. Its Geometry output is the 30 segments where they ended up: a hanging chain.
::

::step nodes-21/chain_change.png
**Change this**: drag the load slider from -0.2 to 0.2. The force points up, the chain "hangs" into the sky, and you have an arch.

Every link of the hanging chain is only pulled; every link of the upturned arch is only pushed, with no bending. Many masonry arches and thin shells were found exactly so: hang it, then turn it over.
::

## A hanging net

::hero nodes-21/net_view.png
A 30 x 30 surface meshed into triangles, held at its four corners, hanging.
::

::fig {lang}/nodes-21/net.png
mark 599,79,25 1
mark 360,265,25 2
mark 837,495,25 3
mark 599,592,25 4
mark 1076,79,25 5
::
::step
Plane Surface gives a 30 x 30 sheet, Mesh Brep meshes it, and ((1)) Triangle Split splits it three times, until the triangles are fine enough to act as a net.

((2)) The four corners come from Evaluate Surface (chapter 12): U `0;1;0;1` and V `0;0;1;1` give all four in one node, for the Anchor.

((3)) Mesh Springs puts a spring on every edge (Factor 1: keep its length), every vertex carries a downward Load, ((4)) the corners are held, and everything goes into ((5)) the Solver. Out comes the hanging mesh.
::

::tip Why not Mesh Springs' Corners?
The Corners output of Mesh Springs gives the boundary points with only two edges. A quad mesh has four; once it is triangulated, a diagonal adds an edge at two of the corners and only two are left, so the net hangs from two opposite corners and drops into a column. That is why the corners come from the surface here.
::

::step nodes-21/net_change.png
**Change this**: turn the load from -0.6 to 0.6. The net bulges up into a shell standing on four corners: the same move as turning the chain into an arch.
::

## A Voronoi gridshell

::hero nodes-21/voronoi_view.png
The Voronoi cells of 200 random points as a net, found upwards and piped: a gridshell.
::

::fig {lang}/nodes-21/voronoi.png
mark 599,79,25 1
mark 837,79,25 2
mark 1076,79,25 3
mark 360,645,25 4
mark 837,618,25 5
mark 360,892,25 6
::
::step
((1)) Populate 2D scatters 200 points in a 30 x 30 square and ((2)) Voronoi finds each point's cell, clipped to the square. ((3)) Explode Curve takes the cells apart into single edges (its input flattened: every cell's edges in one list).

The goals are those of the net, with another net: a Length spring on every edge ((5)), an upward load on every cell corner, and ((4)) the square's four corners held.

The found net goes into ((6)) Pipe, radius 0.2.
::

::step nodes-21/voronoi_change.png
**Change this**: 60 points instead of 200. The cells grow and the net thins out, but the overall form hardly changes: the form comes from the loads and supports, not from the cells.
::

## Tension

::hero nodes-21/tension_view.png
An open tube between two circles, every edge wanting length 0: the waist pulls in a little.
::

::fig {lang}/nodes-21/tension.png
mark 599,59,25 1
mark 941,59,25 2
mark 87,259,25 3
mark 258,259,25 4
mark 428,259,25 5
::
::step
Two circles of radius 10 (at Z 0 and 20) are ((1)) lofted into a tube, meshed, ((2)) smoothed by Catmull-Clark Subdivision twice and welded into one connected mesh.

((3)) Mesh Springs' Factor is 0: every spring wants to shrink to nothing, so the whole net is in tension, like a membrane. ((4)) Its Naked output, the points on the open edges, goes to ((5)) an Anchor.

At rest every point sits in the middle of its neighbours. A cylinder is nearly that already, so the waist pulls in only a little.
::

::step nodes-21/tension_change.png
**Change this**: make the top circle radius 4 (the circle's Radius `10;4`). The straight cone is drawn into a curved trumpet: tension turns the creased shape into a smooth one.
::

## Inflation

::hero nodes-21/inflate_view.png
A 30 x 20 sheet held at its edge, pressure 0.05: a cushion.
::

::fig {lang}/nodes-21/inflate.png
mark 746,99,25 1
mark 151,452,25 2
mark 449,452,25 3
mark 449,617,25 4
mark 746,452,25 5
::
::step
The sheet is meshed, ((1)) subdivided three times and welded.

((2)) A pressure slider goes into ((3)) Pressure: every face is pushed along its normal by its area times the pressure. ((4)) Mesh Springs keeps the edges at their length and ((5)) the open edge is held. Pressure pushes out, springs pull back, and they settle in a cushion.
::

::step nodes-21/inflate_change.png
**Change this**: pressure 0.2 instead of 0.05. The cushion rises to 11, and its sides bulge a little past the held edge.

Go further (say 0.4) and the Solver stops with an error, "The solver diverged": the points flew off. Raise pressure in small steps; for a set volume use the Volume goal, which cannot blow up.
::

## A tensioned membrane

::hero nodes-21/membrane_view.png
The four corners pulled to the ends of two anchor lines, two high and two low: a saddle-shaped membrane.
::

::fig {lang}/nodes-21/membrane.png
mark 499,67,25 1
mark 897,303,25 2
mark 897,413,25 3
mark 300,553,25 4
mark 499,435,25 5
mark 1096,67,25 6
::
::step
The sheet is ((1)) triangulated three times and welded. ((2)) Every point carries a little gravity (-0.1). ((3)) Every edge is a spring with Factor 0.5: it wants half its length, which stretches the membrane tight.

Each anchor line has a high end and a low end. ((4)) The four corners come off the surface again, and ((5)) Snap to Points pulls each to the nearest end of an anchor line. ((6)) At rest a saddle spans between the two high and two low corners: the classic shape of a tensioned membrane.
::

::step nodes-21/membrane_change.png
**Change this**: lift the high ends from 8 to 16. The saddle steepens and the membrane curves harder in the middle.
::

::tip Two things changed from the course graph
In the course graph the anchor ends lay at 0…30 x 0…20 while the sheet was centred on the origin, so two corners snapped to the same end and the membrane collapsed into a strip; and a triangulated mesh has only two Corners anyway. Here the anchor lines sit over the sheet's corners and the corners come from the surface. When you build a form-finding graph, check first that the anchors really land on points of the net.
::

::ai Let an AI do it
Form-finding graphs are good to hand to an AI for tuning: `nodes op=params values={"load": 0.6}` changes the load, then `nodes op=data name=solver port=Converged` says whether the solver came to rest, and `port="Stopped By"` why it stopped. When the solver fails (points flying off), `nodes op=problems` gives the reason and what to do (lower the pressure or load).
::

::recap Recap
- Goals are wishes (length, anchor, load, pressure, snap); the solver moves the points to meet them as well as it can.
- A chain and an arch are one graph with the load turned round; a hanging net turned over is a shell.
- Mesh Springs' Factor: 1 keeps lengths, 0 is pure tension; a triangulated mesh has only two Corners, so take the corners elsewhere.
- Raise pressure in small steps: too much and it diverges.
- The Solver runs to rest; the Live Solver shows it moving and lets you drag.
::

**Try it**: in the hanging net, hold only two neighbouring corners and add one point held in the middle (link one more mesh vertex into the Anchor's Point), and see how it hangs. Then turn the load round and see what shell it becomes.

Next chapter: Fabrication: ribs and unfolding.
