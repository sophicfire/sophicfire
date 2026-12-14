---
book: Sophicfire Nodes
chapter: 22
title: Fabrication: ribs and unfolding
kicker: From a form to sheets you can cut: sections, slots, unrolling, layout, numbers
---

::lead
A form on screen often has to become flat parts before it can be made: laser cutters, CNC routers and a knife on card all want flat drawings. This chapter shows two ways. One is the egg crate: sets of planes cut the form into ribs, slots are cut where ribs cross, and the ribs slot together into the form again. The other is folded panels: a surface is split into small units, each folded into relief, then unrolled flat, numbered and laid out on sheets. The six examples come from the author's own parametric course, rebuilt and tidied in Sophicfire, each with one thing to change.
::

::learn In this chapter
- A set of cutting planes along guide curves, and radially round an axis
- Polysurface | Plane for sections, Boundary Surfaces to fill them, Offset Surface to make boards
- Region Slits: matching slots where ribs cross
- Lay Out Flat: parts on sheets, numbered
- Folded units: triangles, a ridge point and flaps, varied by an attractor
- Unroll Surface: the folded units laid flat
::

::fig {lang}/nodes-22/diagram.svg
Planes cut a solid; each section filled and thickened into a rib; slots where two ribs cross; every rib laid flat and numbered.
::

## An egg crate along guides

::hero nodes-22/guides_view.png
A lofted form cut by two sets of sections along two guide curves, thickened into ribs 0.5 thick.
::

::fig {lang}/nodes-22/guides.png
mark 1076,79,25 1
mark 599,327,25 2
mark 837,327,25 3
mark 121,1166,25 4
mark 360,1007,25 5
mark 599,1007,25 6
::
::step
((1)) The form is a capped loft through three ellipses: only a stand-in, so pick your own solid in its place (Pick from Model).

Two guide curves cross the form. ((2)) Perp Frames takes planes at equal steps along each guide (14 on one, 6 on the other), each square to its guide. ((3)) Merge puts both sets of planes into one list, so one chain does the rest.

((4)) Polysurface | Plane cuts once per plane and gives the section curves. ((5)) Boundary Surfaces fills each section flat (its input grafted: one surface per curve). ((6)) Offset Surface with Solid and Both Sides on thickens it half the thickness to each side: a solid board.
::

::step nodes-22/guides_change.png
**Change this**: the two counts 20 and 9 instead of 14 and 6. Denser ribs read the form better, and there are half as many parts again to cut.
::

## A radial egg crate

::hero nodes-22/radial_view.png
The same form: a vertical plane turned half a turn about the axis cuts 20 radial ribs, and 6 level rings cross them.
::

::fig {lang}/nodes-22/radial.png
mark 360,459,25 1
mark 837,327,25 2
mark 837,477,25 3
mark 1076,327,25 4
mark 599,822,25 5
::
::step
The radial planes: ((1)) Range gives 20 numbers from 0 to 1, times Pi they are angles from 0 to π. ((2)) An XZ Plane (upright) turned by Rotate through these angles gives 20 planes fanned round the axis. Half a turn is enough: each plane cuts the form on both sides of the axis.

((3)) The rings: 6 heights made into 6 XY planes. ((4)) Both sets merged, and ((5)) the rest is the section before: cut, fill, thicken.
::

::step nodes-22/radial_change.png
**Change this**: 10 spokes instead of 20. The cells grow, and the long thin cells between spokes and rings become nearly square.
::

## Slots where ribs cross

::hero nodes-22/notches_view.png
5 ribs one way and 3 the other, each pair slotted where they cross, the slots as wide as the board.
::

::fig {lang}/nodes-22/notches.png
mark 837,327,25 1
mark 837,442,25 2
mark 360,1007,25 3
mark 837,1007,25 4
::
::step
The two families of sections ((1)) ((2)) are kept apart this time: one across, one along.

((3)) Region Slits takes one family in Regions and the other in Others; Width is the board's thickness. Two ribs meet along a line: the upper one is slotted from its top edge down to the middle, the lower one from the middle to its bottom edge, so neither is cut in two and they slide together.

((4)) The slotted outlines, merged and grafted, go into Boundary Surfaces and are filled, so the slots show as gaps.
::

::step nodes-22/notches_change.png
**Change this**: the board 2 thick instead of 0.6. The slots widen with it: another material, one number.
::

::tip Leave a little play
Slots exactly as wide as the board make a tight fit. Gap on Region Slits gives each slot a little extra length, and a Width a touch over the real thickness (0.1 more, say) lets the parts slide in.
::

## Layout and numbers

::hero nodes-22/layout_view.png
16 slotted ribs laid flat on a sheet 120 wide, numbered 1 to 16.
::

::fig {lang}/nodes-22/layout.png
mark 360,1007,25 1
mark 121,1608,25 2
mark 121,1449,25 3
mark 360,1290,25 4
::
::step
Carrying on from the last section: ((1)) the two families of slotted outlines are ((2)) merged into one list (both flattened).

((3)) The sheet slider is 120, the spacing 1. ((4)) Lay Out Flat turns each part onto the XY plane, squares it up (the long side of its smallest enclosing rectangle along X) and lays the parts in rows no wider than the sheet, starting a new row when one is full; each part gets a number at its middle.

The numbers follow the list's order: the ribs across first, then the ribs along. Labels gives the numbers as dots; Label Planes and Numbers can go to Text Curves to engrave them on the parts.
::

::step nodes-22/layout_change.png
**Change this**: a sheet 180 wide. Each row holds more parts and there are fewer rows: put in the size of the board you have.
::

## Folded panels

::hero nodes-22/folded_view.png
A wavy surface split into 12 x 20 cells, two triangles to a cell, each triangle folded up along a ridge, the relief and colour following an attractor's wave.
::

::fig {lang}/nodes-22/folded.png
mark 300,369,25 1
mark 499,369,25 2
mark 300,914,25 3
mark 1096,914,25 4
mark 101,1563,25 5
mark 101,1814,25 6
mark 499,1563,25 7
mark 698,1563,25 8
::
::step
((1)) Cell Corners splits the surface into 12 x 20 cells and gives each cell's corners A, B, C, D. ((2)) Three Merge nodes arrange them into the corners of triangles: v0 = A, C; v1 = B, D; v2 = C, A, so each cell has two triangles, (A, B, C) and (C, D, A).

((3)) Attractor (chapter 4) gives each triangle a wave value from -1 to 1. ((4)) The ridge point: the middle of v0–v1, raised along Z by the wave times the height, then drawn towards v2 (scaled to 0.75).

((5)) Four Point Surface with only three points makes a triangle: one from v2, the ridge and v0, another from v2, the ridge and v1. ((6)) A flap on each side (for gluing), its tip the middle of the side set out by 0.2. ((7)) The four pieces are joined into one unit and ((8)) Custom Preview colours it by the wave.
::

::step nodes-22/folded_change.png
**Change this**: height 4 instead of 1.5. The ridges stand taller and the relief is stronger, most of all near the attractor.
::

## Unroll, number, lay out

::hero nodes-22/unfold_view.png
48 folded units (4 x 6 cells) each unrolled flat and laid out on a sheet 60 wide, numbered U1 to U48.
::

::fig {lang}/nodes-22/unfold.png
mark 499,1563,25 1
mark 101,2145,25 2
mark 101,2389,25 3
mark 300,2145,25 4
::
::step
One more stretch after the folded-panel graph (the surface split 4 x 6 here, so there are fewer parts and the numbers can be read):

((1)) Each joined unit goes into ((2)) Unroll Surface: its faces are laid flat on the XY plane along their folds, every length kept. Cut card or sheet to that outline and fold it back and you have the unit again.

Every unit is unrolled from the origin, on top of the others, so ((3)) a sheet 60 wide and ((4)) Lay Out Flat spread them out; with Prefix `U` the numbers run U1, U2 …
::

::step nodes-22/unfold_change.png
**Change this**: a sheet 90 wide. Longer rows, fewer of them.
::

::tip Faces that won't unroll
Flat faces, and faces folded along straight lines, unroll exactly. A twisted face (a saddle, a twisted loft) cannot: Unroll Surface cuts it into narrow strips that lie nearly flat and says in a warning how much any length stretched; the Stretch output gives the same number. Folded units are made of flat triangles, so their Stretch is 0.
::

::ai Let an AI do it
A fabrication graph has to add up: an AI client can `nodes op=data name=laid_out port=Numbers` to read every number back and check the part count (48 here), and `port=Sheet` to see which sheet each part is on. For another material, `nodes op=params values={"thickness": 3, "sheet": 600}`, then `nodes op=problems` to see whether a section failed to close or a slot could not be cut.
::

::recap Recap
- A set of planes (Perp Frames along a guide, a plane rotated about an axis, level planes) cuts the sections; filled and thickened they are ribs.
- Two families of sections into Region Slits get matching slots, as wide as the board.
- Lay Out Flat squares up, rows and numbers the parts; give it the sheet's width.
- A folded unit: a triangle's three corners, a raised ridge point and two flaps, put together with Four Point Surface.
- Unroll Surface lays each unit flat, ready to be laid out and numbered.
::

**Try it**: in the radial egg crate, make 10 rings instead of 6, add Region Slits (the radial family in Regions, the rings in Others) and lay the parts out. Count how many parts there are.

Next chapter: A few works by the author.
