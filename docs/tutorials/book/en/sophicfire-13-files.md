---
book: Sophicfire Guide
chapter: 13
title: Files and exchange
kicker: Saving your work, opening others', and sending models to printers, renderers and other programs
---

::lead
Sophicfire keeps its models in `.3dm` files, the format Rhino and many other programs read, so a model saved here opens elsewhere with its layers, blocks and dimensions. For everything else there is import and export: meshes for printers and game engines, drawings and exact solids from CAD (STEP, IGES), IFC for buildings, glTF and USD for renderers and the web. This chapter goes through the File menu, then sends a part out as an STL file and reads it back.
::

::learn In this chapter
- `New`, `Open`, `Save`, `SaveAs`
- `Import` and `Insert`: bringing other files into this model
- `Export`: STEP, IGES, IFC, STL, OBJ, glTF, USD
- What survives which format
- `Print` and PDF
::

::hero sf13/part.png
The part of this chapter: an L bracket, about to make a round trip through an STL file.
::

::fig {lang}/sf13/diagram_files.svg
Three kinds of file. A 3dm keeps everything; a mesh file keeps only the shape, as triangles; pictures, drawings and scenes go out but don't come back as a model.
::

## The File menu

::step {lang}/sf13/file_menu.png frame natural=0.3
The File menu: new and open at the top; then saving (Save, Save As, Save Small …); then bringing other files in (Insert, Import) and sending them out (Export, Export Selected, Export glTF, Export USD); then Print.
::

- `New` starts an empty model; `Open` opens a `.3dm` file, a SketchUp `.skp` file, or a `.dxf` or `.dwg` drawing, in place of the current model.
- `Save` writes the model to its file; the first time it asks where. `SaveAs` writes it under a new name and goes on with that one. (`SaveSmall` is there for those used to it: Sophicfire's files never hold display meshes, so they are already small and it saves like `Save`.)
- Open Recent lists the last files; Revert to Saved throws away changes since the last save.

`Purge` removes what the model no longer uses (empty layers, block definitions with no instances) before you send it.

## Bringing files in

`Import` reads another file's objects into the current model: `.3dm`, `.step`, `.iges`, `.ifc`, `.skp`, `.dxf`, `.dwg`, `.stl`, `.obj`, `.glb`, `.usd` (`.usda`, `.usdc`, `.usdz`). They arrive where they were and are left selected, so you can move them at once. `Insert` brings a `.3dm` in as one block, or places a block of this model:

```
Import /tmp/part.stl
Insert Chair 20,0,0
```

Typed alone, both commands open a file window; with a path after the name they read that file. Put a path with spaces in quotes.

## Sending files out

::pair
sf13/part.png | The bracket as a solid: exact faces, closed
sf13/part_stl.png | Exported as STL and imported again: a closed mesh of 20 triangles
::

```
Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close
SelLast
ExtrudeCrv Solid=Yes DeleteInput=Yes 40
SelAll
-Export /tmp/part.stl
Import /tmp/part.stl
```

`Export` writes the selected objects to a file picked in a file window; the type is set by the file's extension. `-Export` with a path writes that file without a window. Surfaces and solids are meshed on the way out, closed solids as closed meshes. The command line reports what it wrote: "Exported 1 object, 20 triangles."

Which format for what:

- **STEP** (`.step`): mechanical CAD and workshops. Exact surfaces and solids with names, colours and layers; meshes are left out, and it says so.
- **IGES** (`.igs`): CAD that takes only the older format. Exact surfaces, but names in plain letters and digits only.
- **IFC** (`.ifc`): building information (BIM) programs. Sorted by storey and building element; several objects can make one assembly.
- **STL**: 3D printing. Triangles only, no units, no colours.
- **OBJ**: other modelling programs. A mesh, with groups by object, and a `.mtl` beside it with the colours and the materials' images.
- **glTF** (`.glb`): renderers, web pages, AR. Meshes with colours, materials and their images, in one file.
- **USD** (`.usda`, `.usdz`): film and animation pipelines, Apple's AR.
- **SketchUp** (`.skp`): SketchUp 2017 and later. Flat faces stay whole, curved surfaces become small flat faces with softened edges; blocks become components, layers tags, named views scenes; linear dimensions become SketchUp's own, texts and leaders its texts, and radius, angle and other dimensions edges with a text.
- **3dm**: anything that reads Rhino files. Everything is kept, NURBS exact.

When a `.skp` is opened or imported, its components become blocks, its tags layers and its scenes named views. Its faces are Sketch objects, so you can go on pushing and pulling them; parts with very many faces become meshes. Textured materials keep only their average colour, and dimensions, texts and section planes are left out: the command line says how many. The `.skp` itself is never changed: `Save` writes a `.3dm`, `Export` a new `.skp`.

STEP and IGES come in with every length converted from the file's unit to the model's; a part is a closed polysurface, ready for fillets and Booleans. glTF, OBJ and USD keep their colours, materials and images on the objects, and these go out again with an export.

From an IFC file each building element becomes one object, on a layer for its storey and class, with door and window openings already cut and its properties kept as user text. An assembly in the file comes in as a group of objects, and goes out as an assembly again, with the same id.

In an IFC file you export, building objects go out as what they are, each in its storey: walls as walls, slabs as slabs, and so with doors, windows, stairs and roofs. So do the pieces of a building made by `BuildingFromMass` or `ArchStyle`, a balcony in the storey it belongs to. A plain object has no class; to give it one, select it and type `SetUserText ifc_class IfcColumn`.

To make several objects one assembly, there are two ways:

- With a block: each block instance is written as an assembly, and each object of the block is one of its parts. However often you place the block, its shapes are in the file only once, which keeps the file small; instances that are scaled or mirrored get shapes of their own, and the command line says how many.
- Without a block: select the objects and type `SetUserText ifc_assembly "Rack 1"`. Objects with the same name become the parts of an assembly called Rack 1.

## Printing

::fig {lang}/sf13/tab.png frame
((1)) The Standard tab: ((2)) `New`; ((3)) `Open`, right-click for `Import`; ((4)) `Save`, right-click for `Export`; ((5)) `Print`.
mark 49,41,28 1
mark 27,76,24 2
mark 68,76,24 3
mark 109,76,24 4
mark 151,76,24 5
::

`Print` ([[Cmd]]+[[P]]) prints the active view, one layout sheet (chapter 11) or all of them. A view is fitted to the paper or printed at a scale such as 1:10; a sheet prints at 1:1. Lines print with the objects' print widths and colours, and "Save as PDF" writes a vector PDF instead of printing.

::tip Keep the 3dm
An STL or an OBJ is a copy of the shape, not the model: no NURBS, no layers, no history. Always keep the `.3dm` you exported from, and export again when the design changes. A mesh brought back in can be measured and checked, but changing it is much harder than changing the original.
::

::ai Let an AI do it
An AI client saves and exports with `save_as` and `export` (glTF or USD for whole scenes), and reads files with `run_command "Import /path/file.stl"`. File commands write to your disk, so they need the Full permission in Tools > MCP Permissions, and Sophicfire asks you before the first one.
::

::recap Recap
- `.3dm` is Sophicfire's own format: `Save`, `SaveAs`, `Open`.
- `Import` brings in 3dm, STEP, IGES, IFC, SketchUp, DXF, DWG, STL, OBJ, glTF and USD; `Insert` brings in a 3dm as a block.
- `Export` sends out STEP, IGES, IFC, STL, OBJ, SketchUp, glTF and USD; `-Export` with a path skips the file window.
- `Print` prints a view or a layout, or saves it as a PDF.
::

**Try it**: make the lid of chapter 6, save it as `lid.3dm`, and export it as `lid.stl`. Start a new model, import the STL, and compare: select it and look at the Properties panel. Then open `lid.3dm` again and check that the solid is still there, exact.
