---
book: Sophicfire Guide
chapter: 10
title: Layers, properties, groups and blocks
kicker: Keeping a model in order: what goes on which layer, what an object's properties are, what belongs together, what repeats
---

::lead
A small model can be a heap of objects. A larger one needs order, or every selection becomes a hunt. Sophicfire gives you four ways to keep it: **layers** sort objects into named sheets you can show, lock and colour together; **properties** describe each object; **groups** tie a few objects together so one click picks them all; **blocks** store a part once and place it many times.
::

::learn In this chapter
- Layers: making them, putting objects on them, turning them on and off, locking, colours
- The Properties panel: an object's layer, colour and other settings
- `Group` and `SelGroup`
- Blocks: `Block` and `Insert`
::

::hero sf10/layers.png
A stool: its seat on the layer Base, its legs on the layer Posts, each layer with its own colour.
::

::fig {lang}/sf10/diagram_layers.svg
Layers sort, groups tie together, blocks repeat. Red marks what each one acts on.
::

## Layers

The stool is five boxes:

```
Box 0,0,0 60,40,0 4
Box 2,2,4 8,8,4 30
Box 52,2,4 58,8,4 30
Box 2,32,4 8,38,4 30
Box 52,32,4 58,38,4 30
```

Make two layers with their colours, then move the objects onto them: select the four legs and run `ChangeLayer Posts`, select the seat and run `ChangeLayer Base`.

```
-Layer New Posts #3b6fd4 Enter
-Layer New Base #d0603a Enter
ChangeLayer Posts
ChangeLayer Base
```

`ChangeLayer New Name` makes a layer and moves the selection onto it in one go. `CopyToLayer` puts copies on a layer and leaves the originals where they were.

::step {lang}/sf10/layers_panel.png frame natural=0.42
The Layers panel (`Layer` opens it): ((1)) a new layer; then, on each layer's row: ((2)) the tick of the current layer, where new objects go; ((3)) the bulb, on or off; ((4)) the padlock, locked or free; ((5)) the colour. Click any of them to change it. Double-click a layer's name to rename it.
mark 68,92,30 1
mark 246,256,22 2
mark 296,256,22 3
mark 348,256,22 4
mark 392,256,22 5
::

::step sf10/sellayer.png
`SelLayer Posts` selects everything on the layer Posts: the four legs.
::

A layer that is off hides all its objects, a locked layer keeps them visible but out of reach. `OneLayerOn Posts` turns every other layer off at once, handy for working on one part.

## Properties

::step {lang}/sf10/properties.png frame natural=0.42
Select a leg and open the Properties panel: ((1)) the panel; ((2)) its layer, which can be changed here; ((3)) its display colour, "ByLayer" so it takes the layer's colour.
mark 134,36,32 1
mark 360,208,36 2
mark 340,280,36 3
::

Each object has its own settings: name, layer, display colour, linetype, print width and print colour. "ByLayer" means "whatever the layer says", so changing the layer's colour changes every object on it. Give an object its own colour only when it must differ from its layer. A name typed into the Name field can be found later with `SelName`.

## Groups

::step sf10/group.png
Select the four legs and group them, then click one leg: all four are selected.

```
Group Posts
SelGroup Posts
```

`Ungroup` takes a group apart again. Objects in a group keep their own layers.
::

## Blocks

::step sf10/blocks.png
Make the whole stool into a block called `Stool`, then place it three more times: once as it is, once turned 30°, once at 60 %.

```
SelAll
Block 0,0,0 Stool
Insert Stool 80,0,0
Insert Stool Rotation=30 160,0,0
Insert Stool Scale=0.6 240,0,0
```

`Block` takes a base point and a name and replaces the selection with the first instance of the block. `Insert` places another instance at a point.
::

A block is stored once in the file, however many times it is placed, so a hundred chairs cost hardly more than one. Change the block's definition (`BlockEdit`) and every instance changes with it. `Explode` turns an instance back into ordinary objects.

::fig {lang}/sf10/tab.png frame
((1)) The Standard tab: ((2)) `Layer`, the Layers panel; ((3)) `Properties`, the Properties panel.
mark 49,41,28 1
mark 974,76,24 2
mark 1016,76,24 3
::

::tip Name layers for what is on them
Layers named after what they hold (Walls, Glass, Posts, Dims) make a model easy to read months later, for you and for anyone you send it to. Use sublayers (`Building::Floor1`) to keep many layers in order.
::

::ai Let an AI do it
An AI client sorts objects the same way: `ChangeLayer New Walls` after selecting by id, `-Layer` to colour or lock a layer, `name_object` to give an object a name it can find again. `get_scene` lists every object with its layer, and `find_objects` finds them by layer or name.
::

::recap Recap
- Layers sort objects. `ChangeLayer` moves objects onto a layer; the Layers panel turns layers on and off, locks them and colours them.
- The Properties panel shows and changes one object's settings; "ByLayer" follows the layer.
- `Group` ties objects together; `SelGroup` picks them up.
- `Block` stores a part once; `Insert` places it again, turned or scaled.
::

**Try it**: put the stool's seat on a layer Seat coloured green and its legs on a layer Legs coloured grey. Select it all and copy it into a row of six with `Array 6 1 1 80 0`, then turn the layer Legs off: only the seats are left. Turn it on again and lock it, and try to select a leg.
