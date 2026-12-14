---
book: Sophicfire Guide
chapter: 20
title: SDF: smooth forms from parts
kicker: Balls, boxes and rings joined, cut and intersected like blocks, rounded at the seams as much as you like
---

::lead
An SDF (signed distance field) object is not stitched together from surfaces; it is worked out from a list of parts. Each part is a simple shape (a ball, a box, a cylinder, a ring …) combined in turn with what came before: joined, subtracted or intersected. Each combination can carry a `Blend`: where the two shapes meet, a smooth transition grows by itself, as large as you ask. Parts can be resized, moved and given another operation at any time, and the form is worked out again. When it is done it can be turned into a mesh, a SubD or a NURBS polysurface.
::

::learn In this chapter
- `SDFNew` and `SDFAdd`: starting an SDF object and adding parts
- Union, subtract, intersect, and `Blend` for smooth transitions
- `SDFEdit`: going back to change one part
- `SDFRegion`: an SDF's shape worked into an ordinary object in one place only
- `SDFToMesh`, `SDFToNURBS`: turning it into ordinary objects
::

::hero sdf/hero.png
Four parts: a box, a ball, a ball taken away, a ring. Between the box and the ball on top is a Blend of 10; between the ring at the foot and the box, a Blend of 3.
::

## The SDF tab

::step {lang}/sdf_tab.png frame
The SDF tab's buttons:

- ((1)) a new SDF object, add a part, edit parts, push or pull a part's face;
- ((2)) SDF region: an SDF's shape worked into other objects;
- ((3)) closed meshes, SubD or solids made into an SDF object;
- ((4)) into a mesh (or SubD, or NURBS), into a NURBS polysurface.
mark 138,82,26 1
mark 298,82,26 2
mark 362,82,26 3
mark 458,82,26 4
::

::fig {lang}/diagram_sdf_ops.svg
Two parts combined four ways (seen from the side): a union has a hard seam; a union with Blend grows a fillet at the seam; subtract takes the ball away; intersect keeps only what both share.
::

::tip The display in this chapter
SDF objects are shot in the light grey Balloon display: a blend has no edge, so Pen has nothing to draw. The NURBS copy is shown in Pen again, to show its patches.
::

## Adding parts: union, blend, subtract

::step sdf/box.png
`SDFNew` starts a new SDF object with its first part. A box of side 40, centred at (0,0,20):

```
SDFNew Shape=Box 0,0,20 40
```

Boxes, balls and cylinders are centred on the point given; capsules and cones stand on it.
::

::step sdf/union.png
With the SDF object selected, add a ball, joined with `Op=Union`; `Blend=0` means a hard seam:

```
SDFAdd Shape=Sphere Op=Union Blend=0 0,0,42 17
```
::

::step sdf/blend.png
Go back and give the ball's part a blend of 10. Parts count from 0: the box is part 0, the ball part 1:

```
SDFEdit Part=1 Blend=10 Enter
```

A fillet of about 10 grows between ball and box, and the top of the box rises gently with it. The blend belongs to the later part and says how it meets what came before.
::

::step sdf/subtract.png
Another ball, with `Op=Subtract`, takes a bite out of a corner; the edge of the bite is slightly rounded too:

```
SDFAdd Shape=Sphere Op=Subtract Blend=4 20,-20,40 15
```
::

::step sdf/torus.png
Last, a ring joined at the foot like a plinth:

```
SDFAdd Shape=Torus Op=Union Blend=3 0,0,0 26
```
::

::tip More operations and blend styles
`Op=` also takes `Intersect`, `Push` (the surface pushed aside a little, like a finger pressed into soft clay), `Emboss` (raised, like letters from a stamp) and `Deboss` (sunk). `Style=` sets how the blend looks: `Round` (the default), `Chamfer` (a 45° bevel), `Stairs` (steps). `SDFPushPull` drags a part's face right in the view: a box face moves along its normal and the opposite face stays.
::

## SDF region: in one place only

::pair
sdf/region_before.png | An ordinary box, and an SDF ball on its top
sdf/region.png | After SDFRegion: the ball grown smoothly into the box, nothing else changed
::

::step sdf/region.png
Sometimes you want an SDF's smoothness in just one spot of an ordinary object. Draw a box, then an SDF ball at the middle of its top:

```
Box -40,-30,0 40,30,0 16
SDFNew Shape=Sphere 0,0,16 12
```

Select both the box and the SDF ball (the object to change and the SDF object that gives the shape) and run:

```
SDFRegion Blend=4 MaxDepth=14 Enter
```

The box gets an `SdfRegion` modifier layer: the ball's shape grows into its top with a blend of 4; only points within `MaxDepth` move, everything else stays exactly as it was. The layer is live: move or edit the SDF ball and the box is worked out again. The ball is hidden in the picture.
::

## Into ordinary objects

::pair
sdf/hero.png | The SDF object
sdf/nurbs.png | After SDFToNURBS: a closed polysurface of about 500 patches
::

::step sdf/nurbs.png
An SDF object is shown as a mesh, but its shape is worked out from its parts. To hand it to other commands, export it, or pass it to software that only reads NURBS, turn it into an ordinary object:

```
SDFToNURBS Keep=None Quads=500 Enter
```

It lays quads on the form, fits a SubD through them, makes one NURBS patch per quad and joins them into a closed polysurface. The answer gives the largest and mean distance from the original, and both volumes. `SDFToMesh` gives a plain mesh (`Output=SubD` or `NURBS` too). The SDF object stays.
::

::tip Starting from objects you have
`SDFFromObjects` samples closed meshes, SubD or solids into an SDF object, which can then blend smoothly with other parts. `Cells=` is the number of cells along the longest side; more is finer.
::

::ai Letting AI do it
SDF suits an AI well: each part is a shape, a point, a size and an operation, plain to write as a command line, and changing it is one number in `SDFEdit Part=N`. `get_object` lists an SDF object's tree of parts; `get_guide topic=sdf` explains how to organise a form in parts. To work with ordinary NURBS objects, use `SDFRegion` or `SDFToNURBS`.
::

::recap Recap
- `SDFNew` starts, `SDFAdd` adds parts; each part has an `Op` (union, subtract, intersect …) and a `Blend`.
- `SDFEdit Part=N` changes any part later, and the form follows.
- `SDFRegion` grows an SDF's shape into an ordinary object in one place only; outside it nothing changes.
- `SDFToMesh` and `SDFToNURBS` make ordinary objects; the SDF stays.
::

**Try it**: a door knob. Stand a capsule with `SDFNew Shape=Capsule`, join a larger ball on top with `SDFAdd Shape=Sphere Op=Union Blend=6`, and cut a hole across the ball with `SDFAdd Shape=Cylinder Op=Subtract`. Then change that ball's `Blend` from 6 to 15 and watch the neck thicken.
