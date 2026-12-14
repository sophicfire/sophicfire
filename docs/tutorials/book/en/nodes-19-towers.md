---
book: Sophicfire Nodes
chapter: 19
title: Towers and space structures
kicker: A twisting tower, a hexagon net and a space truss, random panels hung from a diagrid
---

::lead
The three examples in this chapter also come from the author's own parametric course, tidied again for this book. The first builds a tower from nothing: floors, plans, skin, diagrid, slabs and openings in one graph, so that moving one slider changes the whole tower. The other two go back to a surface and make structures with depth: a one-layer hexagon net, a two-layer space truss, and a layer of random panels hung from the nodes of a diagrid by their nearest points.
::

::learn In this chapter
- A list of planes as floors: an ellipse on each, turned more the higher it is, lofted into a skin
- A diagrid, slabs and openings on that one skin
- A hexagon net and a two-layer space truss (top chords, bottom chords, web) on a surface
- Making a pattern in the unit square and carrying it onto a surface by U and V
- Tying panel corners to the structure's nodes with Closest Point
::

::fig {lang}/nodes-19/diagram.svg
The tower in four steps: a plane at every floor, a turned ellipse on each plane, the ellipses lofted into a skin, a diagrid on the skin.
::

## A twisting tower

::hero nodes-19/tower_view.png
26 floors, an ellipse on each, the top turned 1.1 radians from the bottom. A diagrid on the skin, a slab at every floor, and round openings whose size rises and falls with an attractor's wave.
::

::fig {lang}/nodes-19/tower_1.png
mark 334,47,26 1
mark 592,47,26 2
mark 862,47,26 3
mark 862,122,26 4
mark 991,47,26 5
mark 1131,47,26 6
::
::step
This tower needs no input geometry: everything starts from sliders.

((1)) Range spreads 26 heights evenly from 0 to 78 (floors × floor height). They go into a point's Z, and ((2)) XY Plane puts a level plane at each height: 26 floor planes.

((3)) Ellipse draws a 24 × 16 ellipse (radii 12 and 8) on every plane. ((4)) A second Range, 0 to 1.1 in 26 steps, and ((5)) Rotate turns each floor's ellipse in its own plane by its own angle: the bottom not at all, higher floors more. Radians is on, so 1.1 is in radians, about 63°.

((6)) Loft joins the 26 ellipses in order into the skin (chapter 12).
::

::fig {lang}/nodes-19/tower_2.png
mark 944,60,26 1
mark 1111,60,26 2
mark 263,285,26 3
mark 367,300,15 4
mark 597,285,26 5
::
::step
((1)) Diagrid makes diagonal members on the skin, 12 × 13 cells, and ((2)) Pipe turns them into tubes of radius 0.15.

((3)) The slabs start from the same 26 turned ellipses: Offset Curve moves each 0.5 inward in its floor plane, so the slab sits inside the skin. ((4)) Boundary Surfaces' input is grafted: each curve in a branch of its own, each filled as one slab (chapter 13). ((5)) Extrude's direction is `0,0,0.3`: slabs 0.3 thick.
::

::fig {lang}/nodes-19/tower_3.png
mark 169,106,26 1
mark 461,106,26 2
mark 461,393,26 3
mark 752,106,26 4
mark 1044,106,26 5
::
::step
The openings use the last chapter's Cell Corners: ((1)) the skin cut into 24 × 26 diamonds, each with its corners, middle and normal.

((2)) The Attractor node works out a value at each middle: the attractor is outside the tower's side, the wavelength 12, the values between 0.4 and 0.05, no more ripples beyond 80.

((3)) The distance from A to C is the size of the diamond, and ((4)) that times the value is the opening's radius, so each opening stays in proportion to its cell. ((5)) Circle on Plane draws it on a Plane from Normal: origin at the middle, facing along the skin's normal, so the circle lies on the skin.
::

::step nodes-19/tower_var.png
**Change this**: a twist of 2.6 and a short radius of 5. Flatter plans turned further make the skin a wrung ribbon, and the diagrid, the slabs and the openings are all worked out again.
::

::tip The skeleton first, then what hangs on it
The order of this graph is the order of making a tower: the floor planes are the skeleton, and plans, skin, diagonals, slabs and openings all hang on them. To taper the tower, add a Scale after Rotate, centred on each floor plane's origin, its factor going from 1 down to 0.6 floor by floor. Nothing after it needs to change.
::

## Hexagon net and space truss

::hero nodes-19/truss_view.png
Left: a 10 × 16 hexagon net, tubes of radius 0.2. Right: a 6 × 10 two-layer space truss, the layers 2 apart, chords 0.2 and web 0.1.
::

::fig {lang}/nodes-19/truss.png
mark 903,70,26 1
mark 709,475,26 2
mark 903,475,26 3
mark 976,524,15 4
::
::step
((1)) The hexagon net is Surface Structure again, with the pattern `hexagon`: every member once, so one Pipe finishes it.

((2)) The second group moves the surface 45 aside and hands it to ((3)) Space Truss. It makes two layers: the top nodes on the surface's grid points, the bottom nodes at the middle of each cell, moved the Depth of 2 against the normal, half a cell off the top layer.

It has three member outputs: Top and Bottom chords and ((4)) the Web, which joins each bottom node to the four corners of the cell above it, an upside-down pyramid per cell. Each set goes to a Pipe of its own, the web thinner.
::

::step nodes-19/truss_var.png
**Change this**: depth 4, the truss 4 × 7, the hexagons 6 × 10. Bigger cells need a deeper truss: about half the cell width is a common proportion. A negative depth puts the bottom layer on the other side of the surface.
::

## Random panels on a diagrid

::hero nodes-19/ties_view.png
Below, a 12 × 20 diagrid; above, randomly cut panels, each lofted from a straight-edged and a smooth outline; every panel corner tied by a thin rod to the nearest diagrid node.
::

::fig {lang}/nodes-19/ties_1.png
mark 1000,47,26 1
mark 1049,80,15 2
mark 337,203,26 3
mark 467,203,26 4
mark 728,203,26 5
::
::step
((1)) Diagrid makes 12 × 20 cells of diagonals on the surface, piped. ((2)) Its Nodes output, the points where members meet, is used later.

The panel pattern is made first in a 1 × 1 square: ((3)) Populate 2D scatters 60 random points in it and ((4)) Voronoi cuts the square into 60 cells.

((5)) Control Points of each cell's polyline are its corners, and Deconstruct Point splits them into X and Y. As the square runs from 0 to 1, these two numbers serve directly as U and V on a surface.
::

::fig {lang}/nodes-19/ties_2.png
mark 85,359,26 1
mark 231,359,26 2
mark 524,359,26 3
mark 671,359,26 4
mark 829,53,26 5
mark 975,53,26 6
::
::step
((1)) The panels go on a copy of the surface moved up 3. ((2)) Evaluate Surface finds where each corner lands at its U, V (chapter 12): the flat pattern is carried onto the surface, its cells stretching with it.

Each cell's corners are a branch. Each branch becomes a polyline and also a smooth NURBS curve; ((3)) Merge puts the two in the same branch and ((4)) Loft makes one panel per branch: the straight edge outside, the rounded one inside, like a plate with an opening.

((5)) Closest Point finds, among the diagrid nodes, the one nearest each corner, and ((6)) Line joins them, piped as a rod of radius 0.08.
::

::step nodes-19/ties_var.png
**Change this**: seed 7, 30 points. Fewer, bigger panels, and every seed is a new division; the rods always find the nearest node below, so nothing has to be rewired.
::

::ai Let AI do it
A graph driven only by sliders, like the tower, is the easiest kind to hand to an AI: `nodes op=params` lists every slider with its range, the AI changes several at once, then looks with `screenshot`. When you ask it to find a good twist, say what to look for (diagonals not too flat, say) and it can check as it goes rather than just answering with a number.
::

::recap Recap
- A list of heights, a list of planes, an outline on each, lofted: a tower's skeleton. Turns and scales are a list of numbers, one per floor.
- A diagrid, slabs (offset, fill, extrude) and openings (Cell Corners and circles on normal planes) all hang on one skin.
- Surface Structure makes one-layer nets; Space Truss gives top chords, bottom chords and web.
- Make a pattern in the 0-to-1 square, read its coordinates as U and V, and Evaluate Surface carries it onto any surface.
- Closest Point ties each point of one set to the nearest point of another.
::

**Try it**: taper the tower: add Scale after Rotate, its centre the floor planes' origins and its factor a Range from 1 to 0.6 in 26 steps. Check that the diagonals and openings follow.

Next chapter: Meshes and subdivision.
