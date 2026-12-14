---
book: Sophicfire Guide
chapter: 5
title: Surfaces
kicker: From curves to surfaces: extrude, loft, revolve, sweep and network, then fillets, offsets and a first look at smoothness
---

::lead
A NURBS surface is a stretchy sheet laid over curves. You rarely build one point by point: you draw a few curves and let a command spread the surface over them. Which command depends on what the curves are: a profile to push, sections to pass through, a profile to turn, a section and a path, or a whole net of curves. This chapter does each once, then joins surfaces with a fillet and checks how smooth they are.
::

::learn In this chapter
- Five ways from curves to surface: `ExtrudeCrv`, `Loft`, `Revolve`, `Sweep1`, `NetworkSrf`
- Flat surfaces with holes: `PlanarSrf`
- The Surface Tools tab: `FilletSrf`, `BlendSrf`, `OffsetSrf`, `Rebuild`
- Looking at smoothness: `Zebra` and `CurvatureAnalysis`
::

::hero sf05/revolve_2.png
A cup turned from one profile: one of the five surfaces of this chapter.
::

::fig {lang}/sf05/diagram_surfaces.svg
Four of the five ways. Black is the curve you draw, red is what the command makes from it.
::

## Extrude

::pair
sf05/extrude_1.png | A wave drawn on the ground with `InterpCrv`
sf05/extrude_2.png | `ExtrudeCrv 30`: the same wave pushed 30 straight up
::

```
InterpCrv 0,0,0 20,10,0 40,-10,0 60,10,0 80,0,0 Enter
ExtrudeCrv 30
```

`ExtrudeCrv` works on the selected curves and pushes them along the construction plane's Z. With a closed curve and `Solid=Yes` it caps both ends and makes a solid (chapter 6 does that).

## Loft

::pair
sf05/loft_1.png | Four circles at different heights and sizes
sf05/loft_2.png | `Loft`: one surface through all four, in order
::

```
Circle 0,0,0 15
Circle 0,0,20 22
Circle 0,0,45 10
Circle 0,0,60 14
SelAll
Loft Enter
```

`Loft` passes a surface through cross-sections in the order you select them. The sections may differ in shape and size, but they should run the same way round and have their seams lined up, or the surface twists. The options in the prompt (`Straight`, `Loose`, `Closed`) change how the surface goes between them.

## Revolve

::pair
sf05/revolve_1.png | A cup's profile: a short base and a curved wall, joined into one curve
sf05/revolve_2.png | `Revolve` round the Z axis, a full turn
::

```
Polyline 0,0,0 30,0,0 30,0,4 Enter
InterpCrv 30,0,4 34,0,25 40,0,50 Enter
SelAll
Join
Revolve 0,0,0 0,0,10 360
```

`Revolve` asks for two points on the axis, then an angle. Draw the profile in the Front view, on one side of the axis: anything turned round the axis that crosses it makes a surface that passes through itself.

## Sweep

::pair
sf05/sweep_1.png | A rail curve, and a circle standing at its start
sf05/sweep_2.png | `Sweep1`: the circle carried along the rail
::

The section has to stand across the rail. Draw it on a vertical construction plane:

```
InterpCrv 0,0,0 30,20,10 60,0,20 90,20,30 Enter
CPlane Vertical 0,0,0 -20,30,0
Circle 0,0 6
CPlane World Top
```

Then run `Sweep1`, click the rail, click the section, and press [[Return]] twice (once to finish the sections, once to accept the options). `Sweep2` does the same with two rails, for sections whose width changes.

## Network and planar surfaces

::pair
sf05/network_1.png | Five curves: two along X, three along Y, crossing one another
sf05/network_2.png | `NetworkSrf`: one surface through the whole net
::

```
InterpCrv 0,0,0 30,0,10 60,0,0 Enter
InterpCrv 0,60,0 30,60,-8 60,60,0 Enter
InterpCrv 0,0,0 0,30,15 0,60,0 Enter
InterpCrv 60,0,0 60,30,5 60,60,0 Enter
InterpCrv 30,0,10 30,30,20 30,60,-8 Enter
SelAll
NetworkSrf
```

`NetworkSrf` is the most flexible: curves in two directions, each crossing those of the other direction. When you have just four edges, `EdgeSrf` is simpler.

::step sf05/planar.png
`PlanarSrf` fills closed flat curves. A curve inside another makes a hole:

```
Rectangle 0,0,0 60,40,0
Circle 30,20,0 10
SelAll
PlanarSrf
```
::

## Editing surfaces

::step sf05/offset.png
`OffsetSrf` makes a copy of a surface at a distance along its normals. The network surface, offset 6:

```
OffsetSrf 6
```
::

::pair
sf05/fillet_1.png | Two flat surfaces meeting at an angle
sf05/fillet_2.png | `FilletSrf Radius=8`: a round between them, both trimmed back to it
::

```
Plane 0,0,0 60,40,0
CPlane Vertical 0,30,0 60,30,0
Plane 0,-10 60,30
CPlane World Top
FilletSrf Radius=8
```

After `FilletSrf`, click the first surface, then the second, near where the fillet should go. `BlendSrf` bridges two edges with a smooth surface instead, when the surfaces don't touch.

::fig {lang}/sf05/tab.png frame
((1)) The Surface Tools tab: ((2)) `FilletSrf`; ((3)) `BlendSrf`; ((4)) `OffsetSrf`; ((5)) `Rebuild`; ((6)) `CurvatureAnalysis`.
mark 619,36,21 1
mark 20,62,18 2
mark 173,62,18 3
mark 234,62,18 4
mark 509,62,18 5
mark 1120,62,18 6
::

## Is it smooth?

::pair
sf05/zebra.png | `Zebra`: black and white stripes reflected in the surface. Smooth stripes, a smooth surface
sf05/curvature.png | `CurvatureAnalysis Style=Mean`: red where it bends most, blue where it bends least
::

Select the surface and run `Zebra`; the stripes show in shaded views. Kinks in the stripes mark kinks in the surface. `ZebraOff` turns them off. Chapter 12 has more on analysis.

::tip Fewer, cleaner curves
A surface carries every wiggle of its curves. Before a loft or a network, look at the curves with `PointsOn`: if one has far more control points than the others, `Rebuild` it first. Light curves give light, smooth surfaces that are also quicker to work with.
::

::ai Let an AI do it
An AI client makes surfaces the same way: it draws the curves line by line, selects them by id, then runs `Loft`, `NetworkSrf` and the others. A command that waits for curves (`Sweep1`'s rail and sections) gets each one with `send_input object={"id": …}`, then `send_input key=Enter`. `get_object` reports the result's size and number of control points, and `screenshot` shows it.
::

::recap Recap
- A profile to push: `ExtrudeCrv`. Sections to pass through: `Loft`. A profile to turn: `Revolve`. A section along a path: `Sweep1` / `Sweep2`. A net of curves: `NetworkSrf`. Closed flat curves: `PlanarSrf`.
- `FilletSrf` rounds between two surfaces, `BlendSrf` bridges a gap, `OffsetSrf` makes a parallel copy.
- `Zebra` and `CurvatureAnalysis` show how smooth a surface is.
::

**Try it**: make a lampshade. Draw three circles: radius 30 at height 0, radius 22 at 25 and radius 12 at 45. Loft them, then offset the surface 1.5 inward. Look at it with `Zebra`, then try the same loft with the `Straight` option and compare.
