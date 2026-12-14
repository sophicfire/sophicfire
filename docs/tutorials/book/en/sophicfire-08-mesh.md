---
book: Sophicfire Guide
chapter: 8
title: Meshes
kicker: Shapes made of small flat faces: making them from NURBS, making them lighter or tidier, joining them, closing their holes
---

::lead
A mesh is a shape made of small flat faces, triangles and quads, joined at their corners. It is only an approximation of a curved form, but it is simple, and nearly every other program reads it: 3D printers, game engines, renderers, scanners. In Sophicfire you get meshes by converting NURBS, by importing files, and from some generators. This chapter converts a sphere, makes the mesh lighter and tidier, joins two meshes, and closes an open one.
::

::learn In this chapter
- NURBS, meshes and SubD: what each is for
- `Mesh`: a mesh from surfaces and polysurfaces
- `ReduceMesh` and `QuadRemesh`: fewer faces, better faces
- `MeshBooleanUnion` and the other mesh Booleans
- Holes: `ShowEdges` to find them, `FillMeshHoles` to close them
::

::hero sf08/mesh_quad.png
A sphere turned into a mesh and remeshed into even four-sided faces.
::

::fig {lang}/sf08/diagram_kinds.svg
Three kinds of shape. NURBS are exact; a mesh is flat faces only; a SubD is a coarse cage drawn smooth.
::

The three kinds turn into one another: `Mesh` turns NURBS into a mesh, `ToSubD` a mesh into a SubD, `ToNURBS` a SubD into NURBS. Going towards a mesh is always possible; coming back from a mesh gives faceted NURBS, so keep the NURBS or SubD you started from.

## From NURBS to mesh

::step sf08/mesh_coarse.png
Select a sphere and run `Mesh`:
::

```
Sphere 0,0,20 20
SelAll
Mesh Quality=Coarse DeleteInput=Yes Enter
```

`Quality` sets how closely the mesh follows the surface: `Coarse`, `Medium` or `Fine`. A finer mesh is smoother and heavier. `DeleteInput=Yes` replaces the sphere; leave it out to keep the original beside the mesh.

## Lighter and tidier

::pair
sf08/mesh_reduced.png | `ReduceMesh Percent=25`: a quarter of the faces, the same shape
sf08/mesh_quad.png | `QuadRemesh TargetQuadCount=300`: a new mesh of even quads
::

```
ReduceMesh Percent=25 Enter
QuadRemesh TargetQuadCount=300 Output=Mesh DeleteInput=Yes Enter
```

`ReduceMesh` takes faces away where the shape allows it. `QuadRemesh` lays a completely new mesh over the shape, made of four-sided faces that follow its flow; with `Output=SubD` it makes a SubD instead, the usual way from a scanned or imported mesh to something you can shape.

## Mesh Booleans

::step sf08/mesh_union.png
A box and a ball, both meshed, then joined:
::

```
Box -15,-15,0 15,15,0 30
Sphere 15,15,30 14
SelAll
Mesh Quality=Coarse DeleteInput=Yes Enter
SelAll
MeshBooleanUnion
```

`MeshBooleanDifference`, `MeshBooleanIntersection` and `MeshBooleanSplit` work like their solid cousins of chapter 6. The meshes must be closed.

## Open meshes and holes

::pair
sf08/open_mesh.png | A cup revolved and meshed. `ShowEdges` marks its naked edges: the rim is open
sf08/filled.png | `FillMeshHoles FillOuter=Yes`: the opening closed with triangles
::

```
Polyline 0,0,0 25,0,0 25,0,4 Enter
InterpCrv 25,0,4 28,0,25 34,0,45 Enter
SelAll
Join
SelAll
Revolve 0,0,0 0,0,10 360 DeleteInput=Yes
SelAll
Mesh Quality=Coarse DeleteInput=Yes Enter
SelAll
ShowEdges Keep=Yes Enter
SelAll
FillMeshHoles FillOuter=Yes
```

A naked edge has a face on one side only. A mesh with naked edges is open: it has no inside, so it can't be printed and mesh Booleans refuse it. `FillMeshHoles` closes every hole it finds. A mesh with a single opening counts it as its outer boundary, so `FillOuter=Yes` is needed to close that one too.

::fig {lang}/sf08/tab.png frame
((1)) The Mesh Tools tab: ((2)) `Check`, which reports what is wrong with an object; ((3)) `FillMeshHole`, one hole at a time; ((4)) `Mesh`; ((5)) `MeshBooleanUnion`; ((6)) `QuadRemesh`; ((7)) `ReduceMesh`.
mark 892,34,17 1
mark 17,55,15 2
mark 117,55,15 3
mark 395,55,15 4
mark 546,55,15 5
mark 1151,55,15 6
mark 1176,55,15 7
::

::tip Count the faces
Select a mesh and look at the Properties panel: it gives the number of faces. A few thousand is plenty for most shapes on screen; a mesh of a million faces slows everything down. `ReduceMesh` with `FaceCount=` aims at an exact number.
::

::ai Let an AI do it
An AI client converts and repairs meshes with the same commands. `get_object` reports a mesh's faces, vertices and whether it is closed; `check` lists what is wrong (naked edges, faces that fold over) and what to run about it. `export` writes the result for a printer or another program (chapter 13).
::

::recap Recap
- Meshes are flat faces: simple, approximate, readable everywhere.
- `Mesh` makes one from NURBS; `Quality` sets how close.
- `ReduceMesh` lightens a mesh, `QuadRemesh` rebuilds it in quads (or as a SubD).
- `MeshBooleanUnion` and its cousins combine closed meshes.
- `ShowEdges` finds holes, `FillMeshHoles` closes them (`FillOuter=Yes` for a single opening).
::

**Try it**: make a torus (`Torus 0,0,0 20 6`), mesh it at `Fine` quality, and look at its face count in the Properties panel. Reduce it to 20 % and compare the two from close up. Then `QuadRemesh` it with `Output=SubD` and switch the result to box mode with [[Tab]].
