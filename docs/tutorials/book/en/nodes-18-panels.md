---
book: Sophicfire Nodes
chapter: 18
title: Skins and panels
kicker: Six examples: member grids, two kinds of panel, pyramids, louvres, flat plates, plates with holes
---

::lead
From here on, three chapters of whole examples. They come from the author's own parametric course, were rebuilt in Sophicfire nodes, and were tidied again for this book: grouped and described, sliders in model units with sensible ranges, and where a newer node does in one step what used to take several, that node is used. Each example shows the result first, then the graph, then the idea in a few steps, and ends by changing one thing to see what it becomes. This chapter is about skins on a surface: members, panels and their variations.
::

::learn In this chapter
- Surface structures: a grid and a diagrid on the same surface
- Diamond and hexagon panels, and making hexagons flat together
- Building from each cell's four corners A, B, C, D: pyramids and louvres
- Making quads flat, then opening them with an attractor's wave
- Round holes in flat plates, sized by an attractor
::

::fig {lang}/nodes-18/diagram.svg
A cell's four corners are where this chapter starts: lift the middle for a pyramid, turn half of it about an edge for a louvre, drop the fourth corner into the plane of the other three for a flat panel.
::

## Grid and diagrid

::hero nodes-18/diagrid_view.png
A 10 × 16 diagrid on a rolling surface, every member a pipe of radius 0.2.
::

::fig {lang}/nodes-18/diagrid.png
mark 425,60,26 1
mark 769,60,26 2
mark 775,115,20 3
mark 1112,60,26 4
::
::step
((1)) Every example starts with a Surface group on the left: two wavy curves make a Sum Surface, a sheet 40 × 30. It is only a stand-in. For your own surface, put Pick from Model in its place (chapter 15) and nothing after it needs to change. The four small nodes in the group are folded to their title bars; the small triangle on a title bar opens one.

((2)) Surface Structure divides the surface by a count along U and along V and gives every member of a pattern, each once, plus the nodes where members meet. ((3)) The pattern is typed into Pattern: `diamond` is a diagrid.

((4)) Pipe turns each member into a tube of radius 0.2. The members follow the surface's rise and fall because U and V are measured along the surface (chapter 12).
::

::step nodes-18/diagrid_var.png
**Change this**: set the pattern to `quad` and V to 12 and it is an orthogonal grid. Try `triangle`, `hexagon` and `staggered` too; hexagons come back in the next chapter.
::

## Diamond and hexagon panels

::hero nodes-18/panels_view.png
Left: 10 × 10 diamond panels. Right: hexagons at the same counts, made flat together: every panel is flat and neighbours still share their corners.
::

::fig {lang}/nodes-18/panels.png
mark 709,70,26 1
mark 709,377,26 2
mark 903,377,26 3
mark 1097,377,26 4
::
::step
This example uses a different stand-in, a vaulted one (two arches as a Sum Surface); step 3 says why.

((1)) Diamond Panels with Make set to 1 gives each diamond as a surface. The diamonds lie on the surface, so most of them are slightly bent.

((2)) The second group first moves the surface 45 to the side so the two kinds of panel don't overlap. ((3)) Hexagon Cells with Make 0 gives only outlines: closed polylines with six corners.
::

::step
((4)) Planarize Panels makes these outlines flat together: the corners two neighbours share move together, as little as they can, until every panel lies in its own plane; then each is filled as a flat surface. With Fix Borders on, the corners on the surface's edge stay put.

Hexagon Cells' own Planar switch flattens panels too, but one by one, so gaps open between neighbours. Flattening them together leaves no gaps.

Whether the hexagons keep their shape depends on how the surface bends. On a vault like this, curved the same way in both directions, they do. On a surface close to a cylinder, or a saddle, they are squeezed into narrow strips. That is why this example uses a vault.
::

::step nodes-18/panels_var.png
**Change this**: set U and V to 6. With bigger cells each panel has more bending to give up, and the corners move further. Planarize Panels' Worst output says how far the least flat panel still is.
::

## Diamond pyramids

::hero nodes-18/pyramids_view.png
Each diamond's middle lifted along the normal and four triangles drawn up to it. The nearer the attractor, the taller the pyramid.
::

::fig {lang}/nodes-18/pyramids_1.png
mark 1077,84,26 1
mark 1164,105,15 2
mark 1164,179,15 3
mark 1164,198,15 4
::
::step
The first two examples made their panels with one node each. This one builds them instead, from each cell's corners.

((1)) Cell Corners with Diamond on gives, for each diamond, ((2)) its four corners A, B, C, D (anticlockwise), ((3)) its middle and ((4)) the normal there. One item per cell: 10 × 10 diamonds have 41 whole cells, so every output holds 41 items, lined up cell by cell.
::

::fig {lang}/nodes-18/pyramids_2.png
mark 306,70,26 1
mark 500,70,26 2
mark 693,70,26 3
mark 887,70,26 4
mark 1097,70,26 5
::
::step
((1)) The Attractor node says how near each middle is to the attractor: 1 at the attractor, 0 from 30 away (chapter 4). ((2)) Times the tallest, 3, that is each pyramid's height.

((3)) Set Length stretches the normal to that height and ((4)) Move lifts the middle along it: the apex.

((5)) Four Four Point Surface nodes take three points each: A, B, apex; B, C, apex; C, D, apex; D, A, apex. Given three points it makes a triangle. All their inputs have 41 items, matched item by item: 164 triangles.
::

::step nodes-18/pyramids_var.png
**Change this**: move the attractor to the other corner and set the Attractor's Min to −0.3. Far cells are no longer flat but sink inward. Heights both up and down on one surface make the relief stronger.
::

::tip The same thing with meshes
Diamond Panels with Make 2 (meshes) followed by Stellate raises a pyramid on every face in one step, and its heights can take a list. This chapter uses Four Point Surface so you see how A, B, C, D are used; the spikes in chapter 20 use Stellate.
::

## Half-diamond louvres

::hero nodes-18/louvres_view.png
12 × 24 diamonds, half of each made into a blade and turned −55° about the edge A-D, like rows of louvres.
::

::fig {lang}/nodes-18/louvres_1.png
mark 1077,84,26 1
::
::step
((1)) As before, Cell Corners gives each diamond's corners. V is divided more finely this time: long, narrow cells make blades that look like louvres.
::

::fig {lang}/nodes-18/louvres_2.png
mark 165,104,26 1
mark 452,104,26 2
mark 761,104,26 3
mark 761,248,26 4
mark 1047,104,26 5
::
::step
((1)) Two Mid Point nodes find the middles of edges AB and DC. ((2)) Four Point Surface through A, the middle of AB, the middle of DC and D is half the diamond: one blade.

((3)) Vector from Points, from A to D is the axis the blade turns about. ((4)) The angle slider runs from −90° to 90°. ((5)) Rotate about Axis turns each blade about the axis through A along AD. Every blade uses the A and AD of its own cell.
::

::fig {lang}/nodes-18/louvres_attractor.png
::
::step nodes-18/louvres_var.png
**Change this**: drive the angle from an attractor instead of one slider. Add a point and an Attractor node, −85° at the attractor and 0° from 30 away, into the rotation's Angle. Blades near the attractor open, those far away close, and the skin gets a gradient.
::

## Flat quads opened by a wave

::hero nodes-18/flat_quads_view.png
10 × 12 flat quad panels. Each panel's third corner is pulled toward its B corner by an attractor's wave, so the panels open and close in rings.
::

::fig {lang}/nodes-18/flat_quads_1.png
mark 769,60,26 1
mark 947,60,26 2
mark 1112,60,26 3
::
::step
On a curved surface the four corners of a quad are usually not in one plane, and a plate through them would twist. For flat plates, one corner has to be moved into the plane of the other three.

((1)) This time Cell Corners has Diamond off: each cell is a quad. ((2)) Plane 3Pt makes a plane through A, B and D: origin at A, X toward B, D on it too. ((3)) Project to Plane drops C straight onto it. A, B, D and the new C now lie in one plane.

Each plate is flattened on its own, so thin gaps open between neighbours: you can see small triangular slivers in the picture. That is what a skin of flat plates looks like.
::

::fig {lang}/nodes-18/flat_quads_2.png
mark 452,104,26 1
mark 738,104,26 2
mark 1047,104,26 3
::
::step
((1)) The Attractor node's Wave input is 8: the value at each middle no longer just falls off but rises and falls every 8, between 1 and 0.5, and stops rippling 30 away (chapter 4).

((2)) Scale pulls the flattened C toward B by that value: 1 leaves it, 0.5 brings it halfway. C only moves inside the plane of A, B, D, so the plate stays flat.

((3)) Four Point Surface through A, B, the new C and D: four corners in one plane, a flat quad.
::

::step nodes-18/flat_quads_var.png
**Change this**: a wavelength of 14, a Min of 0.2, and the attractor moved to the front right. The rings are wider, the corners pulled in further, the openings bigger.
::

## Round holes in flat plates

::hero nodes-18/holes_view.png
A flat plate in every cell with a round hole in the middle: radius 1.1 near the attractor, shrinking to 0.25 further out.
::

::fig {lang}/nodes-18/holes_1.png
mark 731,136,15 1
mark 832,53,26 2
mark 977,53,26 3
mark 977,126,26 4
mark 1123,53,26 5
::
::step
This time it is not C that moves: the whole outline is flattened.

((1)) Cell Corners' Cells output is each cell's outline. ((2)) Plane 3Pt through A, B and D again, and ((3)) the outline projected onto it: a flat quad outline.

((4)) The middle is projected onto the same plane, as the hole's centre. ((5)) A second Plane 3Pt through that centre, B and D: all three are on the plane just made, so it is the same plane with its origin moved to the centre.
::

::fig {lang}/nodes-18/holes_2.png
mark 365,84,26 1
mark 596,84,26 2
mark 845,84,26 3
mark 758,105,15 4
mark 1077,84,26 5
::
::step
((1)) The Attractor node gives each cell's radius: 1.1 at the attractor, 0.25 from 30 away. ((2)) Circle on Plane draws the hole in each plate's plane.

((3)) Merge puts outlines and holes together. ((4)) Both its inputs are grafted: each outline and each hole goes into a branch of its own, and branches with the same path are joined, so every branch holds one plate's outline and its hole (chapter 13).

((5)) Boundary Surfaces runs once per branch: the outer curve is the plate, the circle inside it the hole. Without the grafts it would take 120 outlines and 120 circles as one set and sort out which is inside which: slower, and easier to get wrong.
::

::step nodes-18/holes_var.png
**Change this**: swap the Attractor's Min and Max (1.1 and 0.25). The holes turn around: plates near the attractor are almost solid and open up further away.
::

::ai Let AI do it
The course versions of these examples are in the example library (the Learn category, titles starting Course 3-2, Course 7-6 and so on), and an AI client opens them with `nodes op=example`. Their sliders have names, so `nodes op=params values={"u_count": 6}` changes the counts. To use your own surface, ask the AI to swap the Surface group for Pick from Model (`nodes op=reference`) and wire it to the Surface input of Surface Structure or Cell Corners.
::

::recap Recap
- Surface Structure gives the members and nodes of a pattern on a surface: quad, diamond, triangle, hexagon or staggered.
- Panel nodes (Diamond, Hexagon ...) make a whole set of panels in one node; Planarize Panels makes hexagons that share corners flat together, best on a vault.
- Cell Corners gives each cell's A, B, C, D, middle and normal, enough to build pyramids, louvres and flat plates yourself.
- Drop the fourth corner into the plane of the other three and a quad is flat.
- Graft outlines and holes and merge them, one plate per branch, and Boundary Surfaces makes plates with holes.
::

**Try it**: in the flat quads graph, replace Four Point Surface with a closed Polyline through A, B, C, D, then Boundary Surfaces and Extrude, to give every plate a thickness of 0.2. Plane 3Pt's normal can be the extrusion direction.

Next chapter: Towers and space structures.
