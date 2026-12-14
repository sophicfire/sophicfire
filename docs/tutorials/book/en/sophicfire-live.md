---
book: Sophicfire Guide
chapter: 16
title: Live: modifiers, fields, cloners
kicker: Shapes that stay open: changes stacked in layers, with numbers you can go back to
---

::lead
An ordinary command is final: twist a column and it becomes a twisted surface; to change the angle you undo and start again. The Live tools keep these operations alive. The object keeps its original shape (its base), and the twist, the taper, the bend are stacked on it in layers; each layer's numbers can be changed later, switched off, or moved up and down. Fields decide where a layer acts and how strongly; a cloner turns one object into many and adjusts them one by one, by a field or by their number.
::

::learn In this chapter
- The modifier stack: `AddModifier`, `EditModifiers`, switching layers and changing numbers
- Fields: `AddField`, and a field used as a modifier's mask
- Cloners: `Cloner`, `EditCloner`, effectors that change each clone by its number, by a field, at random
- Reference copies: several copies sharing one base, and `MakeUnique` to part them
::

::hero live/hero.png
The tower: a box with two modifier layers, a twist and a taper. Round it: a radial cloner of one small block, with an effector that grows them by their number as they go round.
::

## The Live tab

::hero {lang}/live_window.png frame
An object with modifiers selected and `EditModifiers` run: the Properties panel lists its layers, one row each, an eye to switch it, drag to reorder, and the chosen layer's settings below.
::

::step {lang}/live_tab.png frame
The Live tab's buttons:

- ((1)) modifiers: add a modifier, edit modifiers, make a reference copy unique;
- ((2)) fields: add a field, edit a field;
- ((3)) cloners: cloner, edit cloner;
- ((4)) the four base-surface tools (chapter 17);
- ((5)) run a code generator (chapter 18).

The same commands are in the Tools > Live Modeling menu.
mark 106,82,26 1
mark 278,82,26 2
mark 418,82,26 3
mark 610,82,26 4
mark 770,82,26 5
::

## The modifier stack

::fig {lang}/diagram_live_stack.svg
The object keeps its base and the modifiers stack on top; change a layer and the stack is worked out again from that layer up. Red is the layer this step changes.
::

::step live/box.png
First a box 40 × 40 × 160:

```
Box -20,-20,0 20,20,0 160
```
::

::step live/twist.png
Select it and add a twist of 90°:

```
AddModifier Type=Twist Degrees=90
```

The command line says "Twist added as m1": the layer's name is `m1`. Settings not given are taken from the object: the twist turns about its height.
::

::step live/taper.png
Add a taper; it stacks on the twist and is called `m2`:

```
AddModifier Type=Taper
```
::

::step live/edited.png
Go back to the first layer and make the twist 200°. The taper is still there and is worked out again on top:

```
EditModifiers Layer=m1 Degrees=200
```
::

::step live/off.png
Switch the taper off (not removed, only not used) and the tower is the same width all the way up again:

```
EditModifiers Layer=m2 On=No
```

`On=Yes` switches it back on, `Move=0` moves the layer to the bottom, `Remove` deletes it, `Base=Yes` goes back to editing the base itself.
::

::tip What can be stacked
`Bend`, `Twist`, `Taper`, `Cage` (a lattice), `Flow` (along a curve), `Shell` (thickness), `Mirror`, `Repeat` / `RadialRepeat` / `RepeatAlongCurve`, `Smooth`, `Fillet` / `Chamfer` on named edges. Curves, surfaces, polysurfaces, SubD and meshes all take them.

Move, Rotate and Scale leave the stack alone; other commands that change the shape itself bake the stack first. To bake it yourself, `CollapseModifiers`.
::

## Fields: where a change acts

::pair
live/field_ramp_clean.png | A linear field as the mask: the higher, the more it turns
live/field_sphere_clean.png | A sphere field as the mask: it turns only inside the ball, both ends stay
::

::step live/field_ramp.png
A field is a value at every point of space, from 0 to 1, drawn as a cloud of dots, blue for 0 and red for 1. Add a linear field from the bottom to the top of the tower:

```
AddField Type=Linear Start=0,0,0 End=0,0,160
```

Then make it the twist layer's mask. The number after `#` is the field object's id, which `AddField` gives in its answer (in a new file the box is 1 and the field 2):

```
EditModifiers Layer=m1 Mask=#2
```

Where the field is 0 the twist does nothing, where it is 1 it acts in full: the foot stays put and the higher up, the more it turns.
::

::step live/field_sphere.png
A sphere field as the mask instead: the twist happens only inside the ball, above and below it the tower is straight:

```
AddField Type=Sphere Center=0,0,60 Radius=60 Falloff=30
```

`Radius` is the ball's outer edge, 0 everywhere outside; `Falloff` is how wide the band is, inward from that edge, where it rises from 0 to 1; further in it is 1. A selected field shows handles: drag its centre or radius and the masked object changes as you drag.
::

::tip Kinds of field, and fields combined
`Sphere`, `Box`, `Linear`, `Radial` (round an axis), `Curve` (distance to a curve), `Object` (distance to an object), `Noise`, `Image` (a picture's brightness). One field object can hold several layers: `EditField Add=Sphere` adds one, multiplied with those below by default; `Blend=` changes that to add, max, min and so on. "Bigger to the right, but only near the entrance" is a linear field times a sphere field.
::

## Cloners

::hero live/clone_field_clean.png
One small block in 8 × 4, a linear field growing them from left to right.
::

::step live/clone_grid.png
Select a small block and make it a cloner:

```
Cloner Mode=Grid CountX=8 CountY=4 SpacingX=20 SpacingY=20
```

The source is hidden and the clones are block instances, so thousands stay light. Change the source and every clone follows.
::

::step live/clone_field.png
Add a linear field from left to right, select the cloner and add an effector driven by the field:

```
AddField Type=Linear Start=-70,0,0 End=70,0,0
EditCloner Add=Field Field=#3 ScaleFrom=0.4 ScaleTo=2
```

In a new file the block is 1, the cloner 2 and the field 3. Where the field is 0 the clones shrink to 0.4, where it is 1 they grow to 2.
::

::step live/clone_random.png
Effectors stack. Add a random one, each block turned a little:

```
EditCloner Add=Random Seed=3 Rotation=0,0,45
```

Another `Seed=` gives another random draw. Effectors change position, rotation, scale, which variant, whether shown, and colour; each can take a field as its mask too.
::

::tip How clones are laid out, and baking
`Mode=` takes `Linear`, `Radial`, `Grid`, `Honeycomb`, `Curve` (along a curve), `Surface` (scattered on a surface), `Object` (on an object's points or faces). With several sources selected they are variants, used in turn, at random or by a field. `BakeCloner As=Objects` turns the clones into ordinary objects and removes the cloner.
::

## Reference copies

::pair
live/refs.png | The object and two reference copies sharing its base and its twist
live/refs_follow.png | The original's twist changed: all three change
::

::step
`Copy Reference=Yes` makes reference copies:

```
Copy Reference=Yes 0,0,0 -75,0,0 75,0,0 Enter
```

The copies share the base and the existing layers with the original, and each copy can add layers of its own on top (the same window type, one with a sunshade, one taller). Change the original and every copy follows. `SelReferences` selects every object sharing the same base; `MakeUnique` parts the selected copies from it, leaving their shape as it is.
::

::ai Letting AI do it
AI clients have three tools of their own for this: `modifiers` (`op=list | add | set | toggle | move | remove | collapse`), `fields` (`op=add | set | mask | sample`, where `sample` reads the field at given points) and `cloners` (`op=add | set | clones | bake`). `get_object` lists an object's whole stack with every layer's settings. To change a number on a shape, look for a modifier first and change that layer; don't rebuild.
::

::recap Recap
- `AddModifier` stacks a change on an object and keeps its base; `EditModifiers Layer=mN` changes numbers, switches, reorders, removes.
- A field is a value from 0 to 1; `EditModifiers ... Mask=#field` makes a layer act only where the field is high.
- `Cloner` makes many of one object; `EditCloner Add=Index|Field|Random|...` adjusts the clones layer by layer.
- Reference copies share a base; `MakeUnique` parts them.
::

**Try it**: make the opening picture. A box with `Twist Degrees=135` and a `Taper`, then a small box 10 × 10 × 24, selected:

```
Cloner Mode=Radial Count=18 Radius=95
EditCloner Add=Index ScaleFrom=0.5 ScaleTo=1.8
```

Then go back and make the tower's twist 60°, and the cloner's count 30 (`EditCloner Count=30`).
