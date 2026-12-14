---
book: Sophicfire Guide
chapter: 4
title: Curves
kicker: Lines, arcs and free curves: drawing them, editing them, and taking them from other objects
---

::lead
Curves come first. Almost every surface is made from curves: a profile pushed, a section turned, a few sections lofted. Good curves give good surfaces. This chapter draws the basic kinds, shows the difference between a control-point curve and a curve through points, then edits curves into a clean outline and takes curves off solids.
::

::learn In this chapter
- Drawing: `Line`, `Polyline`, `Rectangle`, `Circle`, `Arc`, `Ellipse`, `Polygon`, `Curve`, `InterpCrv`, `Helix`
- Control points: what `Curve` and `InterpCrv` each do with the points you give
- The Curve Tools tab: `CurveBoolean`, `FilletCorners`, `Offset`, `Rebuild`
- Curves from objects: `Contour` and `Intersect`
::

::hero sf04/draw_all.png
One of each: a line, a polyline, a rectangle, a circle, an arc, an ellipse, a hexagon; behind them a curve through points, a control-point curve and a helix.
::

## Drawing curves

All the drawing commands are in the sidebar, and each one asks for points in order. The row of curves above was drawn with:

```
Line 0,0,0 30,0,0
Polyline 40,0,0 50,20,0 60,0,0 70,20,0 Enter
Rectangle 80,0,0 110,20,0
Circle 130,10,0 10
Arc 160,0,0 170,0,0 180
Ellipse 195,10,0 210,10,0 195,17,0
Polygon NumSides=6 235,10,0 245,10,0
Helix Turns=4 175,50,0 175,50,30 10
```

- `Line` takes two ends. `Polyline` takes any number of points; [[Return]] ends it, `Close` closes it.
- `Rectangle` takes two opposite corners, `Circle` a centre and a radius.
- `Arc` takes a centre, a start point and an angle (here half a turn).
- `Ellipse` takes a centre, the end of one axis, then the end of the other.
- `Polygon` takes a centre and a corner; `NumSides` sets the number of sides.
- `Helix` takes the bottom and the top of its axis, then a radius; `Turns` sets how many times it winds.

## Control points or points on the curve

::fig {lang}/sf04/diagram_curve.svg
The same five points used two ways. `Curve` treats them as control points that pull the curve; `InterpCrv` passes through every one.
::

::step sf04/interp_vs_curve.png
Below, `InterpCrv` through five points; above, `Curve` with the same five points moved up 40:
::

```
InterpCrv 0,0,0 15,20,0 30,0,0 45,20,0 60,0,0 Enter
Curve 0,40,0 15,60,0 30,40,0 45,60,0 60,40,0 Enter
```

Use `InterpCrv` when a curve must pass through definite places (a profile measured off a drawing). Use `Curve` when you are shaping by eye: its control points give smoother, more even curves, and moving one changes the curve gently nearby.

## Editing an outline

A plate outline in four steps: two simple curves, one outline, rounded corners, an offset.

::step sf04/edit_1.png
A rectangle and a circle that overlaps its corner:

```
Rectangle 0,0,0 80,50,0
Circle 80,50,0 20
```
::

::step sf04/edit_2.png
Select both and run `CurveBoolean`. The two curves cut the plane into three regions: the rectangle alone, the circle alone, and the part where they overlap. Click inside each region you want to keep (here all three), then [[Return]]: the outline round them becomes one closed curve. Click only the overlap and you get the shape they share.
::

```
CurveBoolean DeleteInput=Yes 40,25,0 75,45,0 90,60,0 Enter
```

::step sf04/edit_3.png
Select the outline and round every corner at once:

```
FilletCorners 6
```

`Fillet` does the same for one corner between two curves you pick.
::

::step sf04/edit_4.png
`Offset` makes a parallel copy at a distance. The point says which side: inside here.

```
Offset 5 40,25,0
```
::

Other everyday edits: `Join` joins curves that meet end to end into one; `Explode` breaks one apart; `Trim` cuts away the parts of a curve beyond other curves; `Split` cuts a curve without removing anything.

## Fewer points

::pair
sf04/rebuild_1.png | A wavy `InterpCrv` through nine points, its control points shown with `PointsOn`
sf04/rebuild_2.png | After `Rebuild PointCount=6 Degree=3`: six control points, a calmer curve
::

`Rebuild` remakes a curve with the number of control points and the degree you ask for. Fewer points mean a smoother curve and, later, lighter surfaces. `PointsOn` shows a curve's control points so you can drag them; `PointsOff` (or [[Esc]]) hides them again.

::fig {lang}/sf04/tab.png frame
((1)) The Curve Tools tab: ((2)) `Fillet`; ((3)) `Offset`; ((4)) `Rebuild`; ((5)) `CurveBoolean`; ((6)) `Project`, which lays curves onto surfaces.
mark 528,36,21 1
mark 20,61,18 2
mark 288,61,18 3
mark 557,61,18 4
mark 1094,61,18 5
mark 1124,61,18 6
::

## Curves from objects

::step sf04/contour.png
`Contour` cuts a set of evenly spaced sections through objects. Select a sphere, then give a base point, a direction and a spacing:

```
Sphere 0,0,20 20
SelAll
Contour 0,0,0 0,0,1 5
```
::

::step sf04/intersect.png
`Intersect` makes curves where objects meet. Here a box and a cylinder that runs through its corner:

```
Box -20,-20,0 20,20,0 30
Cylinder 20,20,-5 15 40
SelAll
Intersect
```
::

::tip Closed and open
Many commands ask whether a curve is closed: `PlanarSrf`, `ExtrudeCrv` with `Solid=Yes`, `CurveBoolean`. If one refuses a curve, select it and look at the Properties panel: it says whether the curve is closed. A tiny gap usually comes from a corner that was clicked twice; `Join` or `CloseCrv` fixes it.
::

::ai Let an AI do it
An AI client draws curves with the same lines, for example `InterpCrv 0,0,0 15,20,0 30,0,0 Enter`. `get_object` tells it a curve's length, degree, number of control points and whether it is closed. For several curves it can write one script and run it with `run_script`, or work out the points in code and run the resulting lines.
::

::recap Recap
- Each drawing command asks for points in order: ends, corners, centres, radii.
- `Curve` uses control points, `InterpCrv` passes through its points.
- `CurveBoolean`, `FilletCorners`, `Offset`, `Join` and `Trim` turn rough curves into a clean outline.
- `Rebuild` gives a curve fewer points; `PointsOn` shows them.
- `Contour` and `Intersect` take curves off solids and surfaces.
::

**Try it**: draw the outline of a keyhole: a circle of radius 10 at `0,20` and a rectangle from `-5,-20` to `5,15`. Combine them with `CurveBoolean`, round the two corners at the bottom with `Fillet` (radius 2), then offset the whole outline 3 outward.
