---
book: Sophicfire Nodes
chapter: 20
title: Meshes and subdivision
kicker: Subdivision levels, frames thickened, spikes on a wave, an inflated canopy
---

::lead
The four examples of this last chapter all use meshes. They come from the author's own parametric course and were tidied for this book. Meshes are fast, and they can be subdivided step by step: a very coarse cage, subdivided a few times, becomes a smooth form. The chapter first looks at what subdivision actually does, then opens a smooth mesh into frames and thickens it, raises a spike on every face, and finally inflates a canopy by physics form-finding and stands it on columns.
::

::learn In this chapter
- What each level of quad (Catmull-Clark) subdivision does, and how Crease Angle keeps edges sharp
- A coarse box as a cage, subdivided into a smooth form
- Every face opened into a frame, then thickened into something that can be made
- A pyramid on every face, its height from an attractor's wave
- Form-finding: springs, an upward push and a held edge, solved into a canopy
::

::fig {lang}/nodes-20/diagram.svg
From cage to building part in four steps: a coarse mesh, subdivided smooth, every face opened into a frame, thickened.
::

## Subdivision levels

::hero nodes-20/levels_view.png
One six-sided pyramid at subdivision levels 0, 1, 2 and 3: at each level every face becomes four and the form grows rounder.
::

::fig {lang}/nodes-20/levels.png
mark 162,102,26 1
mark 747,102,26 2
mark 1061,151,20 3
::
::step
((1)) Mesh Pyramid makes a closed pyramid in one node: six sides, radius 5, height 10. It used to take four nodes: a polygon, drawn to a point, meshed, welded.

((2)) Move with four motions (X at 0, 12, 24 and 36) turns one pyramid into four in a row.

((3)) Catmull-Clark Subdivision's Level is typed as `0;1;2;3`: four meshes, four levels, item by item (chapter 9). Level 0 is the mesh as it is; each level more cuts every face into four quads and moves the points toward the average of their neighbours, so the sharp corners round off level by level.
::

::step nodes-20/levels_var.png
**Change this**: set Crease Angle to 60. Edges where two faces meet more sharply than 60° stay creases, and only what lies between them is rounded: the pyramid keeps its outline while its faces fill out. The default, 0, rounds everything.
::

## A smooth frame, thickened

::hero nodes-20/frame_view.png
A 40 × 30 × 12 box subdivided three times, every face opened into a frame 0.2 of the face wide, then thickened by 0.3.
::

::fig {lang}/nodes-20/frame.png
mark 94,59,26 1
mark 434,59,26 2
mark 773,59,26 3
mark 780,127,20 4
mark 1113,59,26 5
::
::step
((1)) Mesh Box is the cage: 40 × 30 × 12, divided 3, 2 and 1 times. The simpler the cage, the cleaner the subdivided form.

((2)) Three levels of Catmull-Clark Subdivision turn the cage into a rounded cushion, every face a quad.

((3)) Face Frames hollows out the middle of every face and leaves a frame round it. With By Ratio on, a Width of 0.2 is the frame's share of the face: wide frames on big faces, narrow ones on small. ((4)) Joints set to Node: the frames stop short of each point and meet a small face there, so sharp corners don't grow long spikes.

((5)) Thicken Mesh gives the framed mesh a thickness of 0.3: a closed solid that can be printed or machined.
::

::step nodes-20/frame_var.png
**Change this**: two levels and a frame width of 0.32. A quarter as many cells and thicker frames: it reads more as a structure than a net.
::

::tip Read the warning before thickening
Where frames are too thin or fold too sharply, the two sides of a thickened mesh touch. Thicken Mesh then gives one line of warning saying how many places are thin and suggesting the largest thickness that stays clean. Take its suggestion, or make the frames wider.
::

## Spikes on a wave

::hero nodes-20/spikes_view.png
The same box subdivided into triangles, a spike on every triangle. Their heights ripple out from the attractor in rings, some growing out, some sinking in.
::

::fig {lang}/nodes-20/spikes.png
mark 502,68,26 1
mark 706,68,26 2
mark 895,68,26 3
mark 1099,68,26 4
mark 1027,116,15 5
::
::step
((1)) This time Loop Subdivision: the result is all triangles. The box's faces are quads, so it first does one level of Catmull-Clark and cuts each quad along its shorter diagonal; after that every level makes each triangle four.

((2)) Face Properties gives each face's centre, normal and area, one item per face, in the mesh's face order.

((3)) The Attractor node works out a value at every face centre: 4 at the attractor, then rising and falling every 9 down to −1, no more ripples beyond 60 (chapter 4).

((4)) Stellate raises a pyramid on every face along its normal. ((5)) Its Heights input takes the whole list, one height per face, in face order. Positive heights grow out, negative ones sink in.
::

::step nodes-20/spikes_var.png
**Change this**: a wavelength of 20, and the attractor moved to a corner of the box. The ripples widen and spread out in rings from that corner.
::

## An inflated canopy

::hero nodes-20/canopy_view.png
20 random circles merged into a free plan, raised 3, meshed and blown up like a cushion; the roof framed and smoothed, a column at every other point of its edge.
::

::fig {lang}/nodes-20/canopy_1.png
mark 231,53,26 1
mark 231,150,26 2
mark 524,53,26 3
mark 671,53,26 4
mark 1122,53,26 5
::
::step
((1)) Populate 2D scatters 20 random points in a 20 × 40 rectangle and ((2)) Random gives 20 radii between 3.2 and 5.9: a circle at each point.

((3)) Region Union merges the 20 circles into one outline (it may leave holes inside), ((4)) moved up 3.

Boundary Surfaces fills the outline, Mesh Brep turns it into a mesh, and ((5)) Even Triangles remeshes it into even triangles with edges of about 1.2. Form-finding wants an even mesh like this.
::

::fig {lang}/nodes-20/canopy_2.png natural=0.55
mark 223,140,29 1
mark 369,238,16 2
mark 608,140,29 3
mark 223,396,29 4
mark 994,140,29 5
::
::step
Form-finding doesn't draw the form. It sets rules for the mesh and lets a solver find a shape that keeps them all.

((1)) Mesh Springs makes every edge a spring that wants to keep its length (Factor 0.8: a little tighter). ((2)) Its Naked output is the points on the mesh's border, and ((3)) Anchor pins them where they are, very strongly.

((4)) Load gives every point a small upward force, `0,0,0.14`, like air blown in from below.

((5)) Solver works on these sets of rules together, round after round, until the mesh comes to rest: the border still, the middle risen, the springs pulling it into a smooth bulge.
::

::fig {lang}/nodes-20/canopy_3.png
mark 1050,35,26 1
mark 1148,35,26 2
mark 252,182,26 3
mark 350,182,26 4
mark 545,182,26 5
::
::step
Loop Subdivision first refines the inflated mesh one level. ((1)) Face Frames opens every triangle into a frame, 0.3 of the face, and ((2)) one level of Catmull-Clark Subdivision rounds the frames off.

The columns come from the raised outline: Divide Curve takes 14 points on it, ((3)) Cull Pattern with `true;false` keeps every other one, ((4)) Project to Plane drops those points straight down onto the ground (the XY plane), and ((5)) a line from each top to its foot is piped, radius 0.3.
::

::step nodes-20/canopy_var.png
**Change this**: seed 5 for the scattered points and a frame width of 0.18. A wholly new plan, a new canopy inflated over it, the columns placed again; with thinner frames the roof is more open.
::

::ai Let AI do it
Whether a form-found shape is good has to be seen. After changing a slider an AI client can read the Solver's outputs: `nodes op=data name=solver port=Converged` says whether it came to rest and `Iterations` how many rounds it took; if it did not converge, lower the upward force or make the Anchor stronger. Then `screenshot` from the side shows how high it rose.
::

::recap Recap
- Each level of subdivision makes every face four; Catmull-Clark gives quads, Loop gives triangles; Crease Angle keeps sharp edges.
- A coarse cage plus subdivision: a smooth form, quickly.
- Face Frames opens every face, Joints Node keeps sharp corners from growing spikes, Thicken Mesh makes it a solid.
- Face Properties gives one item per face, ready for inputs that take one value per face, like Stellate's Heights.
- Form-finding: springs keep lengths, anchors hold the edge, a load pushes up, and the solver finds the balance.
::

**Try it**: in the canopy graph, make the Load's force point down, `0,0,-0.14`: with the edge still pinned, the mesh sags into a hanging net. Then turn it back up and raise it to 0.3: how much higher is the bulge, and does the solver still converge?

Next chapter: Form finding: hanging, tension, inflation.
