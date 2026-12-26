---
book: Sophicfire Guide
chapter: 22
title: Generative: growing lines, wavy ribbons, folded shells, equal distances, membranes, flat panels
kicker: Give it a start and a few rules, and let the form grow
---

::lead
Some forms are not drawn but grown: a line that keeps getting longer while pushing itself apart, until it winds like coral or the folds of a brain; a line lifted into a rippling wall; a few centre lines on a plane turned into strips folded back and forth, then pushed up into an arched shell; a surface striped at even distances from a few points; a coarse mesh held at a few anchors and stretched into a membrane; a curved roof covered with a few kinds of flat panel. The commands of the Generative tab all work this way: you give the start and the rules, watch it in the view, and press Enter to keep what you see.
::

::learn In this chapter
- `DiffGrowth`: differential growth, a line grown into a winding pattern
- `GrowthRibbon`: a line lifted into a wavy wall
- `FoldedShell`: centre lines into folded strips, arched into a shell
- `EqualDistance`: a surface divided at even distances into lines, colored strips or raised bands
- `Membrane`: a coarse mesh stretched into a membrane, with anchors, holes, cuts, bridges and joints to other surfaces
- `FlatPanels`: a curved surface covered with a few kinds of flat panel
- Using `MaxPoints` and `Seed` to make the result repeatable
::

::hero generative/hero.png
A line grown from a small circle, lifted by GrowthRibbon into a rippling wall 14 high: like a piece of coral, or the plan of a maze-like gallery.
::

## The Generative tab

::step {lang}/generative_tab.png frame
The Generative tab has six commands:

- ((1)) differential growth;
- ((2)) the growth ribbon;
- ((3)) equal distance;
- ((4)) flat panels;
- ((5)) the folded shell;
- ((6)) the membrane.
mark 42,82,26 1
mark 106,82,26 2
mark 170,82,26 3
mark 234,82,26 4
mark 298,82,26 5
mark 362,82,26 6
::

::tip The display in this chapter
The grown lines are shot from straight above in Pen; ribbons and shells are surfaces and are shot in the light grey Balloon display, so their relief shows.
::

## Differential growth

::grid4
generative/circle.png | The start: a circle of radius 30
generative/grow_short.png | Grown to 500 points
generative/grow_long.png | Grown to 1200 points, filling the picture
generative/hero.png | The 500-point line lifted into a wall
::

::step generative/grow_short.png
Draw a circle, select it, and start growing:

```
Circle 0,0,0 30
DiffGrowth InsertDistance=4 RepulsionRadius=14 MaxPoints=500 Seed=2
```

The line starts moving in the view at once: where two neighbouring points are further apart than `InsertDistance`, a point is added between them, so the line gets longer; and every point pushes away the points closer to it than `RepulsionRadius`, so the line folds without crossing itself. [[Enter]] keeps the moment as a curve.
::

::step generative/grow_long.png
The longer it grows, the larger and denser the pattern. `MaxPoints` caps the number of points and growth stops there: the same `Seed` and `MaxPoints` give the same result every time.

- a larger `RepulsionRadius` makes broader folds, further apart; a smaller `InsertDistance` makes a finer line;
- click the `Boundary` option on the command line, then a closed curve, and it grows only inside that curve; the `Obstacles` option makes it grow round other curves;
- open curves grow too, and `FixEnds=Yes` holds their ends;
- dragging in the view while it grows pushes, pulls or pinches it (`Disturb`), [[Space]] pauses;
- `Output=Curve` gives a smooth NURBS curve, `Polyline` a polyline.
::

## The growth ribbon

::pair
generative/ribbon.png | A ribbon on a circle: 40 high, two layers of waves
generative/hero.png | A ribbon on the grown line: 14 high
::

::step generative/ribbon.png
`GrowthRibbon` lifts a planar curve into a strip: its bottom edge stays where the curve is, its top edge rises to `Height` while swaying along the normal in two layers of sine waves:

```
Circle 0,0,0 70
GrowthRibbon Height=40 WaveAmplitude=12 Wavelength=70 Wave2Amplitude=4 Wavelength2=22
```

After starting it, click the circle (or give it) and press Enter. `WaveAmplitude` and `Wavelength` are the large wave's size and length, `Wave2...` the small wave on top of it. Where the line bends tightly the waves shrink by themselves, so the top edge does not cross itself.
::

::step generative/hero.png
On the grown line it makes the opening picture of this chapter:

```
GrowthRibbon Height=14 WaveAmplitude=3 Wavelength=24 Wave2Amplitude=1 Wavelength2=9
```

The result is one surface with its top and bottom edges as curves (`EdgeCurves=Yes`), ready to be thickened, lofted or cut.
::

## The folded shell

::pair
generative/folded_lines.png | Two crossing centre lines and the folded shell made from them (Pen: every fold shows)
generative/folded.png | The same shell in the Balloon display
::

::step generative/folded.png
`FoldedShell` starts from centre lines on a plane: each becomes a strip `Width` wide, divided across into `Folds` pieces with ridge and valley folds in turn; where lines cross, the strips are joined; then an upward force pushes the whole net up into an arched shell:

```
Line -120,0,0 120,0,0
Line 0,-90,0 0,90,0
FoldedShell Width=50 Folds=8 Segments=18 Iterations=300
```

Select both lines before running it, and press Enter to keep the result.

- the larger the `Force`, the higher it arches; the lower `RidgeStiffness` and `ValleyStiffness`, the more easily it rises;
- `Supports=Ends` fixes only the strips' free ends to the ground, `Pick` lets you click the supports;
- `Iterations=Live` keeps working so you can change things as you watch; a number works that many steps;
- `Output=SubD` (the default, the folds as SubD creases), `Mesh`, `Surfaces` or `Lines`.
::

## Equal distance

::grid4
generative/equal_base.png | The start: a rolling surface
generative/equal_lines.png | Lines: equal-distance lines lying on it
generative/equal_strips.png | Strips: red and white in turn
generative/equal_relief.png | Relief: raised bands with a round section
::

::step generative/equal_strips.png
First loft a rolling surface through three curves:

```
InterpCrv -100,-70,0 -40,-70,45 30,-70,10 100,-70,50 Enter
InterpCrv -100,0,35 -40,0,-10 30,0,50 100,0,5 Enter
InterpCrv -100,70,5 -40,70,50 30,70,0 100,70,40 Enter
SelAll
Loft Enter
```

Select the surface, run `EqualDistance` and click two or three start points on it. Rings spread from each start at even distances, measured **along the surface** rather than straight through space; where the rings of two starts meet they fold into a sharp corner.

- click a start again to take it out;
- drag the arrow in the view, or the panel's `Spacing` slider, to change the spacing;
- set `Output` to Lines, Strips or Relief;
- press [[Enter]] to make it.
::

::step generative/equal_relief.png
With `Strips` each strip is a mesh of its own, to select, delete or recolor by itself; neighbours share their edges exactly. `BandWidth` below 100 leaves gaps between them, `Thickness` makes each one a solid, and `Colors` takes up to 12 colors in turn.

`Relief` is one whole surface with every second band raised: `Height` is how far, and below 0 the bands become grooves; `Profile=Round` gives them a round section.
::

::tip Double-click to edit again
Double-click any piece of the result to go back to editing it: the starts, spacing and colors are all there, and Enter replaces the old set with the new one. It works after the file is saved and opened again too.
::

## Membranes

::grid4
generative/membrane_base.png | The start: a coarse mesh of 8 × 5 faces
generative/membrane_anchors.png | Four anchors added, two lifted by their arrows
generative/membrane_tent.png | After Enter: one smooth SubD
generative/membrane_holes.png | Edited again: two holes, straighter edges
::

::step generative/membrane_anchors.png
`Membrane` takes a coarse mesh, a SubD or a surface as an elastic cloth, holds it at a few anchors and lets the rest pull itself tight. Make a coarse mesh first:

```
MeshPlane XFaces=8 YFaces=5 0,0,0 160,100,0
```

Select it and run `Membrane`. Its four corners are anchors already. (A box is held at its eight corners; a tube all round both rims, so it draws in at the waist; turn `Hold round rims all along` off to hold only the points of the rims.) Then:

- click on the membrane to add an anchor: it goes to the nearest crossing of the grid lines, which keeps its tip even (turn off `Anchors at grid crossings` to put it anywhere); click an anchor to take it out;
- drag the blue dot to move an anchor, drag its arrow to lift or lower it;
- in the panel, a higher `Elasticity` draws it together more, `Edge tightness` makes the free edges straighter, and `Density` is how finely each coarse face is divided; `SubD faces per grid cell` is how finely the finished SubD is (2 by default: few faces, easy to edit on, and its flat and smooth views differ clearly);
- press [[Enter]] to make it; the coarse mesh is hidden.
::

::step generative/membrane_tubes.png
`Clicks`, at the top of the panel, sets what a click on the membrane does:

- `HoldEdge`: click sections of an outer edge, or of a line inside, to hold them, and again to let them go;
- `Hole`: a click on a face opens it, `HoleSize` wide; faces next to each other open as one large hole, and with `Take whole flat areas` ticked one click opens a whole flat part, such as the top of a cylinder;
- `Cut`: a click on an edge between two faces cuts the membrane open; both sides of the cut are open edges then, and can be bridged;
- `Bridge`: click the sections to join on one edge, then those on the other, and press [[Enter]]: they become one membrane. Holding and bridging both go section by section; with `Take whole edges` ticked a click takes the whole edge. A hole is always taken whole, and the second one bridges at once. Dashed lines show which end goes to which: `Join the Other Way Round` swaps them, and `Bridge rows` sets the rows of faces across. Here two meshes, one above the other, have two holes each; bridged, the holes become tubes.

For a second piece press `Add Another Piece...` and pick a mesh or surface, or just draw a new one: when it is drawn the membrane comes back with the new piece selected, and [[Enter]] takes it in.
::

::step generative/membrane_wall.png
`Attach` joins an edge of the membrane to a surface, SubD or mesh that is already there: click the membrane's edge, then the open edge of that object. The membrane leaves it in the direction of its surface and bends over into its own shape within `TransitionWidth`. With `Join=Yes` the two become one object.
::

::tip One step back at a time
While you edit a membrane, [[Cmd]]+[[Z]] takes back one step, not all of it. The same goes after [[Enter]]: each anchor added or dragged can still be taken back in turn.
::

::tip The anchors stay
Double-click a finished membrane and its anchors and settings are all there to go on with, also after the file is saved and opened again. A command that would reshape it directly (showing control points, splitting ...) asks first: `Convert` makes it plain geometry, Enter leaves it alone.
::

## Flat panels

::grid4
generative/equal_base.png | The start: a rolling surface
generative/flat_type.png | Eight kinds of panel, a color each
generative/flat_gap.png | Colored by gap: the bluer, the wider
generative/flat_list.png | The list of kinds beside it
::

::step generative/flat_type.png
A curved roof or facade is expensive when every panel is different. `FlatPanels` covers it with only a few kinds of flat panel: all panels of a kind are the same piece, only turned and moved, and the joints take up what does not fit.

Select a surface, polysurface or SubD and run `FlatPanels`. The result shows at once; change it in the panel on the right:

- `Size` is the length of a panel's side; for a single surface you can give `UCount` and `VCount` instead;
- `Types` is how many kinds there may be, `Gap` the narrowest joint allowed;
- `ColorBy=Gap` colors the panels by their joints, red where one is too narrow;
- `Thickness` above 0 makes solids.

If the joints are too uneven, raise `Types` first, then make `Size` smaller. [[Enter]] makes the panels.

Not sure how many kinds to use? Click **Recommend types and size** in the panel. It tries about thirty combinations and offers three: the best balance, the fewest types and the narrowest strips. Choose one and the view follows.
::

::step generative/flat_list.png
`List=Yes` draws each kind at true size beside the model, with its number, how many there are and its four sides. Panels cut by a trimmed edge are pieces of their own and are not counted as kinds. Double-click any panel to change the settings again.
::

::step generative/flat_frame.png
The panel can also add what holds it together:

- `Frame`: a frame under the joints;
- `CoverStrips`: strips over the joints; `Lining` turns them down round every opening to the panel's face, so that no gap shows from the side, and `EdgeBand` closes the surface's outer edge;
- `Fixings`: pads behind the panels, and clips that go through the joints from the strips to the frame.

The joints are uneven, and the strips and frame are there to hide that, so each keeps one width everywhere, the border too. The width is worked out so that it just reaches every panel's edge: fewer types make more uneven joints, and so wider strips. The text under the panel says that every joint is covered, and the least width. Set it too narrow and the panel sides left in sight turn red in the view; **Automatic widths** puts it right again.
::

::step generative/flat_back.png
From behind: the frame is dark, the pads and clips brown. They are for studying the design and showing how it is layered; strength, fixing and weather are not worked out.
::

::tip Not the same as Panelize
`Panelize` fits every panel to its own cell, so hundreds of panels have hundreds of shapes. Use `FlatPanels` to keep the number of shapes small.
::

::tip Live commands and Enter
The first three keep working and updating the view while they run, and their options can be changed as you watch. [[Enter]] keeps the current result, [[Esc]] keeps nothing. Once kept, the results are ordinary curves, surfaces or SubD.
::

::ai Letting AI do it
An AI running these through MCP cannot watch the animation, so it gives them a point to stop: `MaxPoints` for `DiffGrowth`, a number of `Iterations` for `FoldedShell`, and then Enter to keep the result. The same `Seed` and `MaxPoints` give the same pattern, so it can be made again later.
::

::recap Recap
- `DiffGrowth`: a line that keeps adding points and pushing itself apart grows into a winding pattern; `MaxPoints` and `Seed` make it repeatable.
- `GrowthRibbon`: a planar curve lifted into a wall with two layers of waves.
- `FoldedShell`: centre lines become strips of alternating folds, pushed up into a folded shell.
- `EqualDistance`: a surface divided at even distances along itself from the points you click, as lines, strips or a relief; double-click to edit it again.
- `Membrane`: an elastic cloth stretched between anchors, with holes, cuts, bridges and joints to other surfaces; double-click to go on editing.
- `FlatPanels`: a curved surface in a few kinds of flat panel, the gaps taking up the difference; it can recommend how many kinds, and add a frame, cover strips and fixings; double-click to edit it again.
- All are watched while they work; [[Enter]] keeps the result.
::

**Try it**: draw a 200 × 120 rectangle as a boundary and a short straight line inside it. Run `DiffGrowth FixEnds=Yes MaxPoints=800`, click the line, then click the `Boundary` option on the command line and the rectangle, and let the line fill the rectangle; then lift it into a wall with `GrowthRibbon Height=10`.
