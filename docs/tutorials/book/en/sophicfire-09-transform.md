---
book: Sophicfire Guide
chapter: 9
title: Transform, array, deform
kicker: Moving, copying, turning and sizing objects; making many copies in order; bending, twisting and tapering
---

::lead
Most models are made of a few parts placed many times. The transform commands put a part where it belongs: move it, copy it, turn it, size it, mirror it. The array commands make many copies in a grid, round a centre or along a curve. And the deform commands change an object's shape as a whole: twist it, taper it, bend it.
::

::learn In this chapter
- `Move`, `Copy`, `Rotate`, `Scale`, `Mirror`
- Arrays: `Array`, `ArrayPolar`, `ArrayCrv`
- Deforming: `Twist`, `Taper`, `Bend`
- The Transform tab, and transforming with the gumball
::

::hero sf09/arraypolar.png
Twelve seats round a table: one box and `ArrayPolar`.
::

::fig {lang}/sf09/diagram_transforms.svg
The four basic transforms. Black dashes are where the object was, red is where it ends up.
::

## The basic transforms

All of them work on the selected objects, and all of them ask for points: from where to where, round which centre, across which line.

::step sf09/block.png
The part for this section: an L-shaped block, a profile extruded into a solid.
::

```
Polyline 0,0,0 20,0,0 20,8,0 8,8,0 8,20,0 0,20,0 Close
SelLast
ExtrudeCrv Solid=Yes DeleteInput=Yes 25
```

::step sf09/basic.png
From left to right: a mirrored copy, the original, a copy turned 45°, and a copy at 60 %.

```
Copy 0,0,0 40,0,0 Enter
SelLast
Rotate 50,10,0 45
Copy 0,0,0 80,0,0 Enter
SelLast
Scale 80,0,0 0.6
Mirror -10,0,0 -10,10,0
```

Select the original before each `Copy` and before `Mirror`.
::

- `Move` takes a base point and a target point. `Copy` is the same but leaves the original, and keeps asking for targets until [[Return]], so one `Copy` can place many copies.
- `Rotate` takes a centre and an angle (or a reference point and a second point), turning about an axis square to the construction plane. `Rotate3D` turns about any axis.
- `Scale` takes an origin and a factor; `Scale1D` and `Scale2D` stretch in one or two directions.
- `Mirror` takes two points of the mirror line and makes a mirrored copy.

## Arrays

::step sf09/array.png
`Array` copies the selection in rows, columns and levels: the number in X, Y and Z, then the spacing in each.

```
Cylinder 0,0,0 3 20
SelLast
Array 5 3 1 15 15 Enter
```
::

::step sf09/arraypolar.png
`ArrayPolar` copies round a centre: the centre, the number of items, the angle to fill.

```
Box 30,-6,0 42,6,0 8
SelLast
ArrayPolar 0,0,0 12 360 Enter
Cylinder 0,0,0 10 12
```

Each copy is turned with its position, so the seats all face the table.
::

::step sf09/arraycrv.png
`ArrayCrv` copies along a curve. Select the box, run `ArrayCrv`, click the curve, type `Items=12` and press [[Return]]:
::

```
InterpCrv 0,0,0 40,30,0 80,0,0 120,30,0 Enter
Box -3,-3,0 3,3,0 12
```

The copies are spaced evenly along the curve and turned to follow it.

## Deforming

::grid4
sf09/block.png | (For comparison: a block before deforming)
sf09/twist.png | `Twist`: turned 90° from bottom to top
sf09/taper.png | `Taper`: from 10 at the bottom to 3 at the top
sf09/bend.png | `Bend`: the axis bent through a point
::

The three blocks were a box 20 × 20 × 80, `Box 0,0,0 20,20,0 80`, selected, then one of:

```
Twist 10,10,0 10,10,80 90
Taper 10,10,0 10,10,80 10 3
Bend 10,10,0 10,10,80 40,10,80
```

Each takes an axis (its two ends) first. `Twist` then takes an angle, `Taper` the size at the start and at the end, `Bend` a point the bent axis must pass through. Solids are rebuilt with enough control points to follow the deformation, so they stay smooth.

::fig {lang}/sf09/tab.png frame
((1)) The Transform tab: ((2)) `Move`; ((3)) `Copy`; ((4)) `Rotate`; ((5)) `Mirror`; ((6)) `Array`; ((7)) `ArrayPolar`; ((8)) `Twist`; ((9)) `Bend`.
mark 677,42,30 1
mark 29,79,26 2
mark 161,79,26 3
mark 205,79,26 4
mark 293,79,26 5
mark 601,79,26 6
mark 645,79,26 7
mark 820,79,26 8
mark 864,79,26 9
::

::tip The gumball
Turn on Gumball in the status bar, and a selected object carries arrows, arcs and small squares. Drag an arrow to move along it, an arc to turn, a square to scale; hold [[Option]] while you drag to copy. Click an arrow (without dragging) to type an exact distance. It is the fastest way to place things by eye.
::

::ai Let an AI do it
An AI client selects by id and runs the same lines: `Move 0,0,0 10,0,5`, `ArrayPolar 0,0,0 12 360 Enter`. When an array is driven by a number it works out (a count from a length, an angle from a count), `run_code` lets it compute the numbers first and then run the command with them.
::

::recap Recap
- `Move`, `Copy`, `Rotate`, `Scale`, `Mirror`: select, then give points, angles or factors.
- `Array` in a grid, `ArrayPolar` round a centre, `ArrayCrv` along a curve.
- `Twist`, `Taper`, `Bend`: an axis first, then an angle, sizes or a point.
- The gumball moves, turns and sizes by dragging.
::

**Try it**: make a fence. Draw a post (`Box 0,0,0 4,4,0 60`) and copy it with `Array 10 1 1 20 0` into ten posts 20 apart. Add a rail (`Box 0,-1,45 184,5,45 6`) and copy it 25 down with `Copy 0,0,0 0,0,-25`. Then select everything and bend the fence into a curve with `Bend 0,0,0 184,0,0 92,40,0`.
