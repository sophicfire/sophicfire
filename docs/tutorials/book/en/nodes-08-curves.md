---
book: Sophicfire Nodes
chapter: 8
title: Curves
kicker: Making, reading, dividing and changing curves, then turning them into surfaces and solids
---

::lead
Curves are the bridge between points and surfaces: points are threaded into curves, and curves are lofted, extruded and swept into surfaces and solids. This chapter goes through the curve nodes in four groups (making curves, reading data from them, dividing them into points, changing them into other curves) and ends with a pipe along one curve and a prism extruded from a hexagon.
::

::learn In this chapter
- Circles, rounded rectangles, polygons and arcs; curves through points and polylines
- Reading a curve: its length, its ends, a point part of the way, the point nearest another point
- Dividing a curve by count and by length
- Offsetting a curve several times at once
- Pipe and Extrude: from curves to surfaces and solids
::

::fig {lang}/nodes-08/diagram.svg
Four things to do with a curve: make it from numbers, read a point and a direction on it, divide it into points, offset it into other curves.
::

## Making curves

::hero nodes-08/make_view.png
From left to right: a circle, a rounded rectangle, a hexagon and a half-circle arc; behind them, a smooth curve and a polyline through the same five points.
::

::step {lang}/nodes-08/make.png
mark 1010,59,44 1
mark 866,384,25 2
mark 866,611,25 3
mark 866,900,25 4
The basic shapes each sit on a plane, here the XY plane of a point:

- ((1)) Circle on Plane, radius 14;
- ((2)) Rectangle, 26 × 18 with corner Radius 3 (0 gives square corners);
- ((3)) Polygon, Radius 15 and 6 Segments: a hexagon;
- ((4)) Arc, radius 14, Start Angle 0 and End Angle 3.1416: angles are in radians, so this is a half circle.
::

::step
Another group makes curves from points: a panel holds five points, one a line. Curve through Points passes smoothly through them; Polyline joins them with straight segments. The same five points, two curves.

A curve through points goes through every one of them. If the points should only pull the curve without it passing through them, use NURBS Curve: the points become its control points.
::

## Reading curves

::hero nodes-08/read_view.png
The curve's start and end, the point 35% of the way along it, and a line from a point beside it to the nearest place on the curve.
::

::fig {lang}/nodes-08/read.png
mark 753,44,25 1
mark 753,169,25 2
mark 645,365,14 3
mark 753,486,25 4
::
::step
One curve through points goes into four nodes that read it:

((1)) Curve Length gives its length. ((2)) End Points gives its start and end. ((3)) Point along Curve takes a point by length; with Normalized on, the length is a share from 0 to 1, so 0.35 is 35% of the way along.

((4)) Closest Point on Curve gives the place on the curve nearest a point, with its parameter and distance. A Line from the point to that place is the perpendicular from the point to the curve.
::

::tip Shares beat lengths
Change the curve and its length changes. Take points by a normalized share (0 to 1) and the middle is always 0.5, whatever the curve becomes.
::

## Dividing curves

::hero nodes-08/divide_view.png
One curve: the points cutting it into 12 equal parts, and a small circle standing every 7 units.
::

::fig {lang}/nodes-08/divide.png
mark 514,74,14 1
mark 514,210,14 2
mark 844,35,25 3
mark 1087,35,25 4
::
::step
Two ways to divide:

((1)) Divide Curve divides by count: 12 parts give 13 points (12 on a closed curve), all parts the same length.

((2)) Divide by Length puts a point every so far along, here 7. The curve's length is rarely a whole number of 7s, so the last part is shorter.

Both give each point's tangent and parameter too. ((3)) Planes with the tangents as normals ((4)) each carry a circle of radius 3, just as the ring was made in chapter 3.
::

## Offsetting curves

::hero nodes-08/offset_view.png
A rounded rectangle offset outwards by 3, 6, 9, 12 and 15.
::

::fig {lang}/nodes-08/offset.png
mark 250,418,21 1
mark 600,165,12 2
::
::step
Offset Curve pushes a planar curve outwards in its plane (inwards with a negative distance).

((1)) The distance is a Series: 3, 6, 9, 12, 15. ((2)) Each distance makes one offset, so five rings come at once. The node also has a Round Corners switch: on, the outer corners are rounded with arcs.
::

## From curves to surfaces and solids

::hero nodes-08/solid_view.png
A pipe along the curve, and a hexagonal prism extruded 25 high.
::

::fig {lang}/nodes-08/solid.png
mark 645,93,14 1
mark 645,116,14 2
mark 951,93,14 3
::
::step
Pipe makes a round tube along a curve, ((1)) its radius on a slider, ((2)) its Caps 0 for none, 1 for flat, 2 for round.

Extrude pushes the hexagon along ((3)) a vector (Unit Z times 25). The base is a closed curve, so the extrusion is a closed solid.

These two results are already surfaces and solids that can be baked into the model. Chapter 12 goes on from curves to surfaces.
::

::ai Let an AI do it
Most curve nodes take a curve and a few numbers, so an AI client builds them in one `nodes op=build`; `nodes op=data name=len` reads back a length to check sizes against. To start from a curve already in the model, use the Pick from Model node.
::

::recap Recap
- Basic shapes sit on planes: circle, rectangle (rounded or not), polygon, arc (angles in radians).
- Curve through Points passes smoothly through points; Polyline joins them straight.
- Reading a curve: length, end points, a point by share, the closest point.
- Divide by count gives equal parts; by length, the last part may be shorter.
- Offset Curve can offset several times at once; Pipe and Extrude turn curves into surfaces and solids.
::

**Try it**: in the offset graph, wire the offsets into an Extrude whose heights come from another Series (5, 10, 15, 20, 25), for rings that step up one after another.

Next chapter: What a list is, and how lists match.
