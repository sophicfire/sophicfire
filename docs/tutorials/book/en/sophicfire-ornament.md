---
book: Sophicfire Guide
chapter: 30
title: Ornament: tracery, arches, mouldings
kicker: Ornament drawn by compass-and-straightedge steps; you edit the steps, never the control points
---

::lead
The quatrefoil in a Gothic window, the turning petals of a rose window, the volute of a capital, the profile of a cornice: all were drawn with compass and straightedge, one step at a time. Draw a circle, mark points on it, strike new circles from those points, take where they cross … The ornament commands in Sophicfire work the same way. Every design is a chain of construction steps, and the result is exact arcs and lines. To change a design you change a number in its steps (the foils, a width, a depth) and the whole design is drawn again by its steps. A finished design can be repeated into a pattern, cut to a shape, wrapped onto a surface and grown into a solid, for jewellery, a pierced panel on a product, or a building's ornament.
::

::learn In this chapter
- `Tracery`: a frame (circle, pointed arch, rectangle) holding a motif (foils, petals, mouchettes, a star …)
- `TraceryField` repeats it by a symmetry group; `TraceryCut` cuts it with a curve
- `TraceryMap` wraps it onto a surface, `TracerySolid` grows it into a solid, `TraceryCheck` says whether it can be made
- `TraceryDrawing`: a plate of the construction
- `Arch` (nine arches), `Volute`, `Moulding`
::

::hero ornament/drawing.png
A plate drawn by `TraceryDrawing`: the construction on the left (the helper circles and lines fine dashed red, the points found lettered), the finished rose of turning petals on the right.
::

## One design: Tracery

::pair
ornament/rosette.png | `Tracery Example=Rosette`: twelve half circles from the centre to the rim, all turning one way
ornament/foils.png | `Frame=Circle Motif=Foils Count=4 Cusps=Yes`: a ring of four cusped foils in a circle
::

::step ornament/rosette.png
The tracery commands are on the Tracery toolbar tab and in Curve > Tracery and Arches, and can be typed on the command line. Start with a ready-made example:

```
Tracery Example=Rosette 0,0,0
```

The answer:

```
Petals in a circle (n = 12, bars 3): ... 25 steps, 26 curves
```

The dashed circles are construction lines on the Tracery::Construction layer; the bars are on Tracery::Bars. `Example=` also takes Window, Panel, Circles6, Mouchettes2, Whirl3, Star5 and Fill.
::

::step ornament/foils.png
Your own:

```
Tracery Frame=Circle Motif=Foils Count=4 Cusps=Yes Size=100 BarWidth=6 0,0,0
```

- `Frame`: `Circle`, `Arch` (a pointed arch; `Lights=2` gives two lancets with an oculus above), `Rectangle`
- `Motif`: `Foils` (3 to 8), `Petals` (turning), `Mouchettes` (fish bladders), `Star`, `Polygon`, `Fill` (tangent circles filling the gaps level by level)
- `Count` the number of foils, `Size`, `BarWidth`, `Cusps=Yes` for points growing inside the foils
::

::step ornament/window.png
`Tracery Example=Window`: an equilateral pointed arch with two lancet lights and a cusped quatrefoil in the oculus above. The bars are trimmed clean from the centre lines: the openings drawn in by half a bar, neighbouring foils meeting in a sharp point.
::

::tip The Tracery panel
`TraceryPanel` opens a panel on the right: click an example picture to make a design, then choose its pattern and drag the sliders while the views follow. The tracery already in the model is listed there too, to pick up again or delete; the construction can be replayed step by step and checked for whether it can be made.
::

::tip Edit the steps, not the control points
Every design is a graph of construction steps (TraceryGraph), and its options are the graph's roots. To change the number of foils or the bar width, select it and use `Tracery`'s options (or `TraceryGraph`, step by step): the design is drawn again by its steps, and every arc stays an exact arc. Do not drag control points: then it would no longer be drawn by compass.
::

## Patterns and cut shapes

::pair
ornament/field.png | `TraceryField Symmetry=Wallpaper Group=P4m`: a square cell repeated into a 4 × 3 pattern
ornament/cut.png | `TraceryCut Mode=Frame`: cut by a circle, with a bar along the circle holding it all in one piece
::

::step ornament/field.png
Make a cell, then repeat it:

```
Tracery Example=Panel 0,0,0
TraceryField Symmetry=Wallpaper Group=P4m CountX=4 CountY=3 0,300,0
```

The answer:

```
p4m wallpaper ... 96 copies; 1 piece, 108 openings
```

`Symmetry` is `Rotation` (n-fold round a centre, with mirrors if you like, in rings), `Wallpaper` (ten plane groups: P1, P2, Pm, Pg, Pmm, P4, P4m, P3, P6, P6m), `Roll` (a strip rolled into a ring) or `Unroll` (the reverse). The copies are turns, mirrors and moves, so the pattern is still exact arcs and lines, and shared sides merge.
::

::step ornament/cut.png
Draw a closed curve, select it and cut:

```
Circle 150,380,0 130
TraceryCut Mode=Frame
```

`Mode=Frame` puts a bar along the curve and joins every cut centre line to it, so the whole stays one piece (`1 piece, 58 openings`). `Cut` just cuts, `Whole` keeps only the cells wholly inside, `Fade` narrows the bars towards the edge (or a point) until they vanish.
::

## Onto a surface, into a solid

::pair
ornament/map.png | `TraceryMap Mode=Ring`: a band of the pattern wrapped round a cylinder, its seam closed
ornament/solid.png | `TracerySolid Method=Steps`: the rose grown into a solid of two steps
::

::step ornament/map.png
Select the pattern (repeated, and cut if you like) and a surface:

```
Cylinder 400,0,0 150 220
TraceryMap Mode=Ring
```

`Ring` wraps a whole number of cells round a closed surface (a cylinder, a surface of revolution), closing the seam; `Rims=Yes` adds a bar along each edge. `Fit` spreads the pattern over the whole surface. Lampshades, bangles and bands round columns are made this way.
::

::step ornament/solid.png
```
Tracery Example=Rosette 0,0,0
TracerySolid Method=Steps Steps=2 Height=6
```

The answer:

```
steps: 2 rings of 3 rising ... closed, 1 piece, volume 2.801e+04
```

`Method=Steps` sets each ring in and raises it a step, all in exact arcs and lines; `Sweep` sweeps a section along the bars (flat, bevel, round, groove, ridge, or a moulding); `SDF` makes one soft, rounded piece from a distance field.
::

::step
`TraceryCheck` with `Use=Jewellery` says whether it will cast: the narrowest wire against `MinWire`, the smallest hole, sharp cusps, whether it is one piece, and the volume and weight. `Use=Panel` checks for laser or router cutting: the narrowest rib, gaps the cutter cannot enter, inside corners it will round, the open-area ratio.
::

## The plate: TraceryDrawing

::step ornament/drawing.png
```
TraceryDrawing File=rosette.png Width=2400
```

Without `Target=` it draws the last design made. On the left the construction: helper circles and lines in fine dashed red, only the used part of a big circle drawn, points lettered A, B, C … in order, new centres a, b, c …, a legend saying which step found each letter. On the right the finished design. `Stage=` draws only up to one step, to explain a construction one step at a time.
::

## Arches, volutes, mouldings

::hero ornament/arches.png
`Arch Type=All Span=100`: nine arches on the same 100 span: semicircular, equilateral, lancet, drop, segmental, three-centred, five-centred, ogee, Tudor.
::

::step
```
Arch Type=All Span=100 0,0
```

Each is drawn by its own geometric construction; the answer gives its rise and how many arcs it is made of, for example:

```
three-centred, span 100, rise 33.3333,
3 arcs (tangent at 2 joints)
```

`Type=` draws one.
::

::pair
ornament/volute.png | `Volute Turns=3 Radius=80 Eye=10`: three turns, twelve quarter arcs chained tangent into the eye
ornament/moulding.png | `Moulding Profile=cornice` and `Profile=base`: the sections of a cornice and a base
::

::step ornament/volute.png
```
Volute Turns=3 Radius=80 Eye=10 0,0
```

Like `Tracery`, it is a graph of construction steps and can be edited with `TraceryGraph`.
::

::step ornament/moulding.png
```
Moulding Profile=cornice Module=10 0,0
Moulding Profile=base Module=10 80,0
```

A moulding is stacked from the bottom up out of members (fillet, band, bevel, ovolo, cavetto, cyma recta, cyma reversa, torus, scotia), each built in module units, into one closed curve. `Stack=` stacks your own; `Path=` with a curve's id sweeps the section along it into a solid (a cornice, a furniture edge, the edge of a ring).
::

::ai Letting AI do it
`get_guide topic=tracery` is the ornament method written for AI: edit by construction steps, never by control points. An AI works with the options of `Tracery` and `TraceryField`, then checks with `TraceryCheck`; everything it does is commands that replay.
::

::recap Recap
- A design: `Tracery Frame= Motif= Count= ...` or `Example=`; it is a chain of construction steps, drawn again when an option changes.
- Patterns: `TraceryField` (rotation, wallpaper groups, roll, unroll), `TraceryCut` (Cut, Frame, Whole, Fade).
- Using them: `TraceryMap` onto a surface, `TracerySolid` into a solid, `TraceryCheck` for casting or cutting.
- The plate: `TraceryDrawing`; arches: `Arch`; volutes: `Volute`; mouldings: `Moulding`.
::

**Try it**: make five cusped foils in a circle (`Count=5 Cusps=Yes`), repeat them round a centre with `TraceryField Symmetry=Rotation Count=6`, grow the result with `TracerySolid Method=Steps`, and finally run `TraceryCheck Use=Jewellery Metal=Silver` to see whether it would cast.
