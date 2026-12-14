---
book: Sophicfire Guide
chapter: 21
title: Voxels: building block by block
kicker: Click to place a block, turn a pixel picture into a solid, fill a form with cubes
---

::lead
Voxels are pixels in three dimensions: small cubes all the same size, set in an invisible grid, each with one colour. Pixel-art characters, block models and cube reliefs are slow to make from surfaces and quick to make one block at a time. A Sophicfire voxel object can be built by hand, or made from a picture or from other objects; afterwards it can be hollowed out or filled, and turned into solids or meshes to sit with everything else.
::

::learn In this chapter
- `VoxelEdit`: click to place a block, right-click to remove, drag a box for a whole patch
- `VoxelFromObjects`: a form filled with cubes
- `VoxelFromImage`: a pixel picture made into a solid
- `VoxelHollow`, `VoxelFill`, `VoxelToMesh`: hollow, fill, into solids
::

::hero voxel/hero.png
A 16 × 16 pixel apple made into a solid 6 cells thick, its colours taken from the picture.
::

## The Voxel tab

::step {lang}/voxel_tab.png frame
The Voxel tab's buttons:

- ((1)) edit voxels: place, remove, paint, box, move;
- ((2)) from a picture;
- ((3)) from objects;
- ((4)) hollow, fill;
- ((5)) into solids or meshes.
mark 42,82,26 1
mark 106,82,26 2
mark 170,82,26 3
mark 266,82,26 4
mark 362,82,26 5
::

::tip The display in this chapter
Voxel objects are shot in the light grey Balloon display, which shows their colours clearly. A voxel object is drawn in one go, so even a hundred thousand blocks turn smoothly in the view; the thin gaps between blocks are for display only, and solids made from them have none.
::

## Building by hand

::hero voxel/edit.png
Cells of 6: an L of blocks clicked onto the base plate, with one more block stacked on each end.
::

::step voxel/edit.png
Run `VoxelEdit` with nothing selected and press Return for a new voxel object; a base plate appears in the view:

```
VoxelEdit CellSize=6 GridSize=12 Color=#d67848
```

- click on the base plate to place a block; click on a face of a block to place another against that face, so you build up layer by layer;
- right-click removes a block; [[Shift]]-drag places a row along the same layer;
- [[Enter]] ends; every click is one undo step.

`CellSize` is the side of a block, `GridSize` the number of cells on the base plate, `Color` the current colour (a palette number works too).
::

::step
`Mode=` switches to other ways of editing:

- `Remove` deletes, `Paint` gives the clicked block the current colour;
- `Box` drags from one block to another to place, remove or paint a whole patch at once, `BoxHeight` setting its thickness;
- `Move` picks some blocks and drags them cell by cell.

The Voxel panel on the right types these options for you; the command line works just the same.
::

## From objects, hollowed, into solids

::pair
voxel/from_objects.png | A ball and a slab filled with cubes of side 3
voxel/cubes.png | Hollowed, then made into one solid cube per block
::

::step voxel/from_objects.png
Select one or more closed objects (meshes, SubD, surfaces, polysurfaces) and fill them with cubes:

```
Sphere 0,0,22 22
Box -30,-30,0 30,30,0 6
VoxelFromObjects CellSize=3 DeleteInput=Yes Enter
```

Inside and outside follow the objects' shapes; the colour is the objects' display colour. Without `CellSize` it takes the longest side over 40.
::

::step voxel/cubes.png
`VoxelHollow` removes every block enclosed on all six sides, leaving a shell of far fewer blocks; `VoxelFill` does the opposite, filling every empty cell that cannot be reached from outside.

`VoxelToMesh` makes solids of the voxels:

```
VoxelToMesh Style=Cubes Enter
```

`Style=Blocky` (the default) keeps only the outer faces, merges faces of one colour in one plane into large ones, and makes one closed polysurface per colour; `Cubes` makes one cube per block, handy to check a print or to make building blocks.
::

## A picture made solid

::pair
voxel/apple_icon.png | A 16 × 16 pixel picture (shown enlarged)
voxel/from_image.png | After VoxelFromImage
::

::step voxel/from_image.png
`VoxelFromImage` reads a PNG or JPG:

```
VoxelFromImage Resolution=16 Thickness=6 Colors=5 CellSize=3 apple.png
```

Then click (or press Return) to place it: the middle of the picture's bottom edge goes there.

- `Resolution` is the number of cells along the picture's long side;
- `Thickness` how thick it is, in cells;
- `Colors` merges the picture's colours down to that many;
- `Shape=Round` makes a cushion, thin at the edges and thick in the middle, `Relief` sets the thickness by brightness, `Flat` keeps it even.

A white background does not become blocks.
::

::tip Voxels and the rest
A voxel object saved in a 3dm also stores a mesh of its blocks, so other software sees its shape. For rounded forms, give the voxels to `VoxelRemesh` (chapter 19) to rebuild them as an even mesh and sculpt on; for brick-built models, see Bricks in chapter 23.
::

::ai Letting AI do it
`VoxelFromObjects`, `VoxelHollow`, `VoxelFill` and `VoxelToMesh` all run on selected objects, so an AI uses them directly. Placing blocks by hand means clicking in the view: an AI can click one at a time with `send_input click=[x,y,z]`, but for many blocks it is better to make the form with other commands first and then `VoxelFromObjects`. `get_object` tells how many blocks a voxel object has, and how many colours.
::

::recap Recap
- `VoxelEdit` builds by hand: click to place, right-click to remove, [[Shift]]-drag for a row, `Mode=Box` for a patch.
- `VoxelFromObjects` fills a form with cubes; `VoxelFromImage` makes a picture solid.
- `VoxelHollow` hollows, `VoxelFill` fills, `VoxelToMesh` makes solids.
::

**Try it**: build a 3 × 3 × 3 cube with `VoxelEdit` (nine clicks on the plate, then two layers more), use `Mode=Paint` to give the middle block of the front another colour, and finish with `VoxelToMesh` to see how many solids you get (one per colour).
