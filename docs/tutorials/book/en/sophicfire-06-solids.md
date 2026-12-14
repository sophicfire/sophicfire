---
book: Sophicfire Guide
chapter: 6
title: Solids
kicker: Closed shapes: primitives, Booleans, fillets and chamfers, holes, push and pull, shell
---

::lead
A solid is a closed set of faces with an inside and an outside, so it has a volume. Solids are what you print, machine and render. This chapter makes the primitive solids, combines them with Booleans, and builds a small bracket: a profile extruded to a solid, its edges rounded and chamfered, two holes drilled. Then it pushes a face and hollows out a box.
::

::learn In this chapter
- The primitives: `Box`, `Sphere`, `Cylinder`, `Cone`, `Torus`, `Pipe`
- Booleans: `BooleanUnion`, `BooleanDifference`, `BooleanIntersection`
- From a profile to a solid: `ExtrudeCrv Solid=Yes`
- Edges: `FilletEdge` and `ChamferEdge`
- Holes, faces and walls: `RoundHole`, `PushPull`, `Shell`
::

::hero sf06/bracket_3.png
The bracket of this chapter: an L profile extruded, the inside corner rounded, the outer edges chamfered, two counterbored holes.
::

## Primitives

::step sf06/primitives.png
Box, sphere, cylinder, cone, torus, and a pipe along a curve:
::

```
Box 0,0,0 30,30,0 30
Sphere 55,15,15 15
Cylinder 95,15,0 15 30
Cone 135,15,0 15 30
Torus 175,15,8 15 6
InterpCrv 205,0,0 215,15,10 225,0,20 235,15,30 Enter
SelLast
Pipe Flat 4 4 Enter
```

`Cylinder` and `Cone` take the centre of the base, a radius and a height. `Torus` takes a centre, the radius of the ring and the radius of the tube. `Pipe` puts a round tube of the given radii (at the start and at the end) along the selected curve; `Flat` closes its ends flat.

## Booleans

::fig {lang}/sf06/diagram_booleans.svg
Three ways of combining two solids. Red is what you keep; red dashes are what is taken away.
::

::step sf06/bool_before.png
A box with a cylinder standing through its corner:

```
Box 0,0,0 40,40,0 30
Cylinder 40,40,-5 18 40
```
::

::grid4
sf06/bool_before.png | The two solids
sf06/bool_union.png | `BooleanUnion`: one solid, the outside of both
sf06/bool_difference.png | `BooleanDifference`: the box with the cylinder cut out
sf06/bool_intersection.png | `BooleanIntersection`: only where both are
::

For `BooleanUnion`, select both and run it. For `BooleanDifference`, select what to keep (the box), run the command, click what to take away (the cylinder), and press [[Return]]. `BooleanIntersection` asks the same way. The inputs are replaced by the result.

## A bracket

::step sf06/bracket_1.png
Draw the L profile standing in the XZ plane (every point has y = 0), then extrude it 40 into a solid. `Solid=Yes` caps both ends; `DeleteInput=Yes` removes the curve:
::

```
Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close
SelLast
ExtrudeCrv Solid=Yes DeleteInput=Yes 40
```

::step sf06/bracket_2.png
Round the inside corner and chamfer the two outer vertical edges. Run the command, click the edges, press [[Return]]:

```
FilletEdge Radius=6
ChamferEdge Distance=3
```

`FilletEdge` gives a round of a radius, `ChamferEdge` a flat cut of a distance. Both trim the faces next to the edge and keep the solid closed. Pick edges that touch each other in one go, and their fillets run on into one another.
::

::step sf06/bracket_3.png
`RoundHole` drills holes: give the size and the head, then click on a face once for each hole and press [[Return]]:
::

```
RoundHole Diameter=8 Depth=Through Direction=Normal Head=Counterbore
```

Here two holes on the base plate, at `36,20` and `50,20`. `Head` can also be `Countersink` or `None`.

## Push, pull and shell

::step sf06/pushpull.png
`PushPull` moves one face along its normal and the solid follows. Run it, click the top face of a box, type a distance: 10 raises the top by 10, a negative number lowers it.
::

::step sf06/shell.png
`Shell` hollows a solid out. Give the wall thickness, click the faces that should be open (here the top), and press [[Return]]:

```
Box 0,0,0 50,40,0 30
Shell Thickness=3
```
::

::fig {lang}/sf06/tab.png frame
((1)) The Solid Tools tab: ((2)) `BooleanUnion`; ((3)) `BooleanDifference`; ((4)) `FilletEdge`; ((5)) `ChamferEdge`; ((6)) `Shell`; ((7)) `RoundHole`.
mark 862,37,23 1
mark 22,65,20 2
mark 54,65,20 3
mark 383,65,20 4
mark 416,65,20 5
mark 186,65,20 6
mark 777,65,20 7
::

::tip Is it closed?
Select a solid and look at the Properties panel: Geometry says "Closed" for a solid, or tells you it is open. `ShowEdges` shows the naked edges, the ones with a face on only one side, where a solid leaks. A Boolean that fails usually has an open input. Chapter 12 has the tools to find and close the gaps.
::

::ai Let an AI do it
An AI client does not click on edges or faces: `list_edges` and `list_faces` give a solid's parts with lasting names such as `top`, `side.east` and `side.south|top`, and `send_input part=` hands a named part to a waiting command, so `FilletEdge`, `ChamferEdge`, `PushPull` and `Shell` work by name. `get_object` then confirms the result is closed and gives its volume.
::

::recap Recap
- Primitives: `Box`, `Sphere`, `Cylinder`, `Cone`, `Torus`, `Pipe`. A closed profile with `ExtrudeCrv Solid=Yes` is a solid too.
- `BooleanUnion` adds, `BooleanDifference` takes away, `BooleanIntersection` keeps the overlap.
- `FilletEdge` rounds, `ChamferEdge` cuts flat, `RoundHole` drills.
- `PushPull` moves a face, `Shell` hollows the solid with walls of a thickness.
::

**Try it**: make a box 80 × 50 × 20. Round its four vertical edges with a radius of 5, shell it with a wall of 2 leaving the bottom open, then cut a round hole of radius 12 through the middle of the top with a cylinder and `BooleanDifference`. You have a lid.
