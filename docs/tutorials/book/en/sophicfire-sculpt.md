---
book: Sophicfire Guide
chapter: 19
title: Sculpting
kicker: Like working clay: build up, carve, inflate, pull, smooth, each stroke one undo step
---

::lead
Some shapes are not set by points and lines: the swell of a stone, a hollow pressed into a handle by a thumb, the brow of a character. Sculpt mode lets you work directly on an object, as with clay: the Clay brush builds up, Crease carves a groove, Inflate swells an area, Move grabs a piece and pulls it, Smooth works it all together. Meshes, SubD and surfaces can all be sculpted; afterwards a quad remesh turns the result into a clean SubD for the other commands.
::

::learn In this chapter
- Preparing a mesh that sculpts well: `VoxelRemesh`
- `Sculpt` mode and the brushes used most: Clay, Crease, Inflate, Move, Smooth
- Radius, strength, symmetry; masks to protect what should not move
- `QuadRemesh`: the sculpted mesh made into an orderly quad SubD
::

::hero sculpt/hero.png
A little creature sculpted from a ball: Clay built the brow, Crease cut the mouth, Inflate swelled one cheek, Move pulled a point from the top of the head, and Smooth softened the corner of the mouth.
::

## The Sculpt tab and Sculpt mode

::hero {lang}/sculpt_window.png frame
A mesh selected and `Sculpt` run: the Sculpt panel opens on the right and the command line shows the brush and its options. The panel can also be opened at any time from the sculpting icon in the right-hand column: select an object and click a brush to start, click Done to finish.
::

::step {lang}/sculpt_tab.png frame
The Sculpt tab's buttons:

- ((1)) start Sculpt mode;
- ((2)) masks: clear, invert, mask by cavity;
- ((3)) subdivide locally;
- ((4)) rebuild the mesh: voxel remesh, quad remesh, draw topology by hand, project to a target;
- ((5)) polygroups, and their borders made into creases.
mark 42,82,26 1
mark 170,82,26 2
mark 298,82,26 3
mark 470,82,26 4
mark 662,82,26 5
::

::step
In Sculpt mode:

- press and drag on the object for a stroke; letting go makes it one undo step;
- [[Shift]]-drag switches to Smooth for the moment; [[Option]]-drag inverts the brush (build becomes press);
- the bracket keys `[` and `]` change the radius, or set `Radius=` and `Strength=` on the command line;
- right-drag turns the view as usual;
- [[Enter]] or [[Esc]] leaves Sculpt mode.
::

## A mesh ready to sculpt

::hero sculpt/ball.png
A ball of radius 40, remeshed through voxels into an even triangle mesh. The pictures of this chapter use the light grey Balloon display: Pen draws only the outline, and sculpted relief would not show in line.
::

::step sculpt/ball.png
Sculpting needs many points spread evenly. A NURBS sphere has few control points, so make it an even mesh first:

```
Sphere 0,0,0 40
VoxelRemesh Resolution=110 Output=Mesh DeleteInput=Yes Enter
```

`Resolution` is the number of voxels along the longest side; more is finer. `VoxelRemesh` also merges several overlapping objects into one mesh: rough the form out in pieces, then sculpt them together.
::

::tip Dynamic topology
`Sculpt` has `DynamicTopology` on by default: triangles under the brush that grow too large are split, so pulling a point out does not leave long stretched triangles. `DynamicTopology=Off` keeps the mesh as it is; `SculptSubdividePatch` refines just one area.
::

## The brushes used most

::grid4
sculpt/clay.png | Clay: built up along the surface, two strokes make a brow
sculpt/crease.png | Crease: a narrow groove with tight edges
sculpt/inflate.png | Inflate: each point out along its own normal
sculpt/move.png | Move: the top of the head grabbed and pulled up
::

::step sculpt/clay.png
Select the mesh; Clay, with symmetry off:

```
Sculpt Brush=Clay Radius=9 Strength=70 Symmetry=Off
```

Two strokes across the front of the ball build a brow. Clay builds up along the average direction of the area under it and flattens the top a little, so two overlapping strokes make one even ridge, not two lumps.
::

::step sculpt/crease.png
Change to Crease and drag once across, under the brow:

```
Sculpt Brush=Crease Radius=5 Strength=70 Symmetry=Off
```

Crease presses in and draws the sides together, giving a narrow, clear groove. [[Option]]-drag does the opposite: a raised edge.
::

::step sculpt/inflate.png
Inflate moves each point out along its own normal: good for full forms such as cheeks or muscles:

```
Sculpt Brush=Inflate Radius=12 Strength=60 Symmetry=Off
```
::

::step sculpt/move.png
Move does not build up stroke by stroke; it grabs a piece and carries it. Press on the top of the head and drag up:

```
Sculpt Brush=Move Radius=22 Strength=100 Symmetry=Off
```

The radius sets how much comes along; the further from the brush's centre, the less it moves, so the point pulled out is smooth.
::

::step sculpt/hero.png
Finally Smooth softens the corner of the mouth (as does any brush with [[Shift]] held):

```
Sculpt Brush=Smooth Radius=10 Strength=80 Symmetry=Off
```

The other brushes: `Standard` pushes, `Flatten` presses flat, `Pinch` draws towards the centre, `SnakeHook` pulls out horns and tentacles, `Twist` turns about the normal. Four are for hard surfaces: `Trim` cuts down what stands above a plane, `Planar` brings both sides onto it, `Polish` makes flat faces with clear edges, and `Line` cuts a groove of a given depth and width.
::

## Symmetry and masks

::step
**Symmetry**: with `Symmetry=X` (the default) each stroke on one side is mirrored across the YZ plane onto the other; there are also `XY`, `XYZ` and `Off`. `SymmetryFrame=` picks the world, the construction plane or the object's own frame. The examples here turn symmetry off so each stroke can be seen.
::

::step
**Masks**: where the mask is, brushes do nothing; masked areas show darker.

- `Brush=Mask` paints the mask, [[Option]] wipes it;
- `MaskInvert` inverts it, `MaskClear` clears it;
- `MaskByCavity` masks by relief: hollows are masked, so a later Inflate or Smooth over the whole leaves the carved details alone;
- by rule: `MaskByNormal` masks what faces a direction, `MaskByCurvature` goes by how the form bends, `MaskByRange` by height or distance; `MaskGrow` and `MaskShrink` move the border, `MaskFeather` softens it; `MaskExtract Thickness=2` makes the masked part a new object with a thickness.
::

::tip Surfaces and SubD sculpt too
On SubD and NURBS surfaces the brushes move control points: the result is still a smooth SubD or surface, and their own commands carry on from there. Where the control points are too sparse, `SculptSubdividePatch` adds more in that area. A polysurface first asks whether to explode it; with its seams kept, the control points on both sides of a seam move together, so it does not open.
::

## Levels and sculpt layers

- `SculptLevels Add` adds a level of subdivision to a mesh. Shape the masses on a coarse level and the details on a fine one, going from one to another with `SculptLevels Level=0` and so on; when the masses change on a coarse level, the details move along.
- `SculptLayer New Name=detail` starts a sculpt layer that keeps the strokes made after it; `SculptLayer Strength=0.5` turns them down by half, `SculptLayer Off` takes them away for the moment.
- `SculptCut Plane=0,0,0;0,0,1` cuts a mesh with a plane, keeps one side and closes the cut.

Levels and layers are for meshes only. Once Remesh or dynamic topology has changed the mesh's faces, the levels made before no longer fit, and the command says so.

## After sculpting: quad remesh

::pair
sculpt/hero.png | The sculpted triangle mesh
sculpt/quads.png | After QuadRemesh: a SubD of about 600 quads
::

::step sculpt/quads.png
A sculpting mesh is dense and awkward to edit further. `QuadRemesh` lays an orderly layer of quads over it:

```
QuadRemesh TargetQuadCount=600 Output=SubD Enter
```

`TargetQuadCount` is roughly how many quads you want; `Output=SubD` gives a SubD straight away. The original mesh is kept. The quads follow the form's flow; the large forms survive, and fine strokes are smoothed away: the more detail, the more quads it needs.
::

::tip Polygroups to guide the topology
`Polygroups By=Angle` splits a mesh into groups at sharp bends; `QuadRemesh KeepPolygroups=Yes` lays quad edges along the group borders; `GroupsToCreases` turns the borders into SubD creases. To draw topology lines by hand, `RetopoDraw`. On a shape that is the same on both sides, `QuadRemesh` makes the quads the same on both sides too (`Symmetry=Auto`, the default); use `Symmetry=None` when small differences between the sides are meant to stay.
::

::ai Letting AI do it
An AI has no mouse, but it can make strokes with `SculptStroke`: points in model coordinates, a radius and a depth in model units, and each stroke reports how much it really changed. With a reference model, it brings the big form close with broad strokes first, then lays it onto the reference with `ProjectToTarget`, and finishes with `QuadRemesh` and `check mesh_health`. Shaping freely, and judging what looks good, is still better left to people. For relief worked out by rule, SDF (chapter 20) or modifiers (chapter 16) suit an AI better.
::

::recap Recap
- `VoxelRemesh` first for an even mesh, then `Sculpt`.
- Clay builds, Crease grooves, Inflate swells, Move pulls, Smooth softens; [[Shift]] smooths for the moment, [[Option]] inverts.
- `Symmetry` mirrors the strokes; masks protect what should not move.
- `QuadRemesh Output=SubD` afterwards for a clean quad SubD.
::

**Try it**: sculpt a pebble. A flat `Ellipsoid`, then `VoxelRemesh Resolution=96 Output=Mesh DeleteInput=Yes Enter`; `Flatten` the underside, wipe a few strokes of large, weak `Clay` over the top, then `MaskByCavity` to mask the hollows and smooth the whole once more.
