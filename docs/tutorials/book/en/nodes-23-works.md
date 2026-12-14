---
book: Sophicfire Nodes
chapter: 23
title: A few works by the author
kicker: A gyroid block, a melted frame, random sections, a ring of twisting fins, bricks on a curved wall
---

::lead
The last chapter is a handful of small works the author made. They are no longer one idea to an example: each puts the nodes of earlier chapters together, fields, meshes, cutting planes, transforms and data trees. Look at the result first, then read the graph frame by frame, then change one number and see what happens. These pieces also come from the author's own parametric course, rebuilt and tidied in Sophicfire; where something cannot be done yet, the text says so.
::

::learn In this chapter
- A triply periodic minimal surface: one node fills a box
- Several shapes melted into one (SDF blending), remeshed and opened into a frame
- A form cut by planes in random directions
- A ring of twisting, stretching lines lofted into a band, and why it cannot be thickened
- Staggered courses of bricks on a curved wall: data-tree matching put to work
::

::fig {lang}/nodes-23/diagram.svg
A field in space; charges melted into a blob and opened into a frame; planes in random directions cutting a form; courses of bricks on a curved wall.
::

## A gyroid block

::hero nodes-23/gyroid_view.png
A gyroid sheet 2 thick, its cell 20, filling an 80 x 40 x 40 box.
::

::fig {lang}/nodes-23/gyroid.png
mark 300,148,25 1
mark 300,258,25 2
mark 300,391,25 3
mark 499,67,25 4
mark 698,67,25 5
mark 897,67,25 6
mark 1096,67,25 7
::
::step
A gyroid is a surface without edges that splits space into two halves, the points where cos x sin y + cos y sin z + cos z sin x = 0. It repeats every cell in all three directions, hence "triply periodic".

SDF TPMS does it in one node: ((1)) the box's size, ((2)) how big a cell is (the period), ((3)) the sheet's thickness, and ((4)) Type gyroid. It gives an SDF (the distance to the surface at every point of space).

((5)) SDF To Mesh draws the mesh out of it, and its Resolution has to be enough: 120 along the longest side is 30 per cell, so the thin sheet does not break up. ((6)) Smooth Mesh twice and ((7)) Loop Subdivision once smooth the surface.
::

::step nodes-23/gyroid_change.png
**Change this**: Type schwarz p instead of gyroid. The same box and the same cell become rounded chambers, each opening six ways. Try diamond, neovius and lidinoid too.
::

## A melted blob, opened into a frame

::hero nodes-23/blob_view.png
Three spheres and a tube along a curve melted into one blob, cut off at the ground, remeshed into even triangles and opened into holes.
::

::fig {lang}/nodes-23/blob.png
mark 599,79,25 1
mark 599,194,25 2
mark 1076,79,25 3
mark 599,716,25 4
mark 837,716,25 5
mark 360,1087,25 6
mark 599,1087,25 7
::
::step
((1)) Three SDF Spheres, their radii picked by Random between 3 and 6; ((2)) SDF from Curve makes a tube of radius 2.5 along a curve. Like charges, they are ((3)) melted by SDF Smooth Union All with a blend of 2.5: where they come close they swell and join, with no seam.

((4)) Split Mesh by Plane cuts it at the ground and keeps the top. ((5)) Even Triangles remeshes it into triangles about 1.5 long; its Dual output is the dual mesh, each vertex turned into a roughly hexagonal cell.

((6)) Face Frames opens each cell into a frame (width 0.3 as a share), and ((7)) Catmull-Clark subdivision, twice, rounds the frames into soft holes.
::

::step nodes-23/blob_change.png
**Change this**: blend 6 instead of 2.5. The shapes melt further into each other, the waists thicken and the blob looks more like a pebble.
::

::tip This frame is not thickened
Thicken Mesh on this frame gives a one-line warning: the frame's bars are only about 0.05 wide and fold sharply, so at any thickness some places have no room. That is the geometry, not a bug. To make it, widen the frames, or thicken the blob first and open the holes after.
::

## Sections in random directions

::hero nodes-23/sections_view.png
A lofted form cut by 46 planes through its centre in random directions, each section piped.
::

::fig {lang}/nodes-23/sections.png
mark 897,67,25 1
mark 698,273,25 2
mark 897,273,25 3
mark 1096,273,25 4
mark 101,583,25 5
mark 300,583,25 6
::
::step
((1)) The form is again a capped loft through three ellipses (a stand-in for your own).

((2)) Populate 3D scatters 46 points in a ball of radius 75. ((3)) Vector from Points points from the centre to each, and ((4)) Plane from Normal makes a plane through the centre square to that direction. Random points, so random directions.

((5)) Polysurface | Plane cuts once per plane and ((6)) the sections become pipes of radius 0.4. Forty-six loops cross each other: the form's outline is still there, but it has become a cage.
::

::step nodes-23/sections_change.png
**Change this**: 16 points instead of 46. The cage thins out and each loop's path reads clearly. Change the Seed of Populate 3D for another set of directions.
::

## A ring of twisting fins

::hero nodes-23/ring_view.png
45 lines from a small circle to a large one, each turned about its middle and stretched by a sine, lofted into a closed band.
::

::fig {lang}/nodes-23/ring.png
mark 941,59,25 1
mark 599,335,25 2
mark 428,499,25 3
mark 941,335,25 4
mark 941,442,25 5
mark 1111,335,25 6
mark 87,664,25 7
::
::step
((1)) 45 lines, from points on a circle of radius 5 to the matching points on a circle 8 times larger, like spokes.

((2)) Each line's turning axis: the cross product of the line's direction and Unit Z, a level axis across the line at its middle. ((3)) Range gives 45 angles from 0 to 6π and ((4)) each line turns about its own axis by its angle: round the ring the lines turn over three whole times.

((5)) The sines of the same angles, remapped to 1 … 2, ((6)) stretch each line about its middle. ((7)) Loft (Closed on) through the 45 lines gives a closed, twisting band.
::

::step nodes-23/ring_change.png
**Change this**: 2π instead of 6π (the turns slider at 2). The band turns over only once and looks like one leaf swinging round the centre.
::

::tip What doesn't work: the band can't be thickened
The original work gave this band a thickness. In Sophicfire, Offset Surface refuses the band and says its tightest bend radius is smaller than the thickness; Thicken Mesh does make a closed mesh, but where neighbouring lines nearly coincide the band folds so sharply that it reports well over a thousand thin places and suggests a thickness of only 0.005. So the band stays a surface here. To make it, turn it less (as in the change above), or skip the loft and pipe each line.
::

## Bricks on a curved wall

::hero nodes-23/bricks_view.png
A curved wall 2.6 m long, 18 courses of 9 bricks, every other course moved on by half a brick.
::

::fig {lang}/nodes-23/bricks.png
mark 360,79,25 1
mark 360,309,25 2
mark 360,424,25 3
mark 1076,1043,25 4
mark 121,1458,25 5
mark 360,1299,25 6
mark 599,1299,25 7
mark 360,1741,25 8
mark 599,1741,25 9
::
::step
This wall is in millimetres: bricks 240 x 53 x 115, joints 10.

((1)) The wall's plan is a curve through four points. ((2)) Brick length plus joint is the module along the wall, 250; ((3)) brick height plus joint is one course, 63.

((4)) Courses: a Series 0 to 17 times 63 makes 18 upward vectors, and Move copies the plan curve 18 times, one centre line per course.

((5)) The stagger: Expression `(x - 2*floor(x/2)) * a/2` is 0 for even courses and half a module, 125, for odd ones. Its x input is the course numbers grafted, so the result is 18 branches of one number each. ((6)) A Series starts at that number, steps 250 and takes 9: 18 branches of 9 distances along the wall.

((7)) Point along Curve: the curves grafted too, 18 branches matched branch for branch, so each course takes points and tangents at its own distances. ((8)) Plane with the tangent as X and Unit Z as Y: along the wall, standing up. ((9)) Center Box with half the brick's sizes puts a brick on every plane: 162 in all.
::

::step nodes-23/bricks_change.png
**Change this**: the expression `(x - 4*floor(x/4)) * a/4`. Each course moves on by a quarter brick, repeating every four courses: a raking bond, with diagonal lines across the wall.
::

::tip How this differs from the full version
The ends of this wall are ragged (toothed), and every brick is whole. The author's full brick wall asks more: whole bricks to finish both ends, bricks cut where needed in between, head joints that must not close up on the inside of the curve, no joint straight above another. Each brick then depends on the one before it (where the last brick stopped tells the next where to start), which in nodes takes a Loop or a script node (chapter 14). This graph sets out the basic idea cleanly: courses, a stagger, a brick at each place.
::

::ai Let an AI do it
Each of these works has a few numbers that carry it: the gyroid's Type and cell, the blend, the number of sections and their Seed, the ring's turns, the wall's stagger expression. Have an AI change one at a time with `nodes op=params` and take a picture each time, then lay them side by side: you soon see which number is worth turning. For a graph with many results such as the wall, first `nodes op=data name=brick port=Box count=5` to check the count (162) and the branches (18).
::

::recap Recap
- One SDF node makes a triply periodic minimal surface; the mesh's resolution must suit the sheet's thickness.
- SDF blending melts shapes into one; a dual mesh opened into frames gives the holes.
- Random directions: scatter points, point from the centre, Plane from Normal.
- Each line turned and stretched on its own, then lofted; a band twisted too tightly cannot be thickened, and the text says so.
- The brick wall: grafted course numbers give each course its own stagger, matched branch for branch along the courses.
::

**Try it**: give the brick wall a slider for its curvature (the Y of the plan curve's two middle points), and work out the bricks per course from the curve: Curve Length divided by the module, rounded down. When the wall bends more, do the ends still line up?

This is the end of the book. The appendix lists every node and the chapters it appears in.
