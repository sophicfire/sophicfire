---
book: Sophicfire Guide
chapter: 3
title: Selecting and visibility
kicker: Picking exactly the objects you mean, and getting the others out of the way
---

::lead
Most commands work on what is selected. The quicker you can select exactly what you mean, the quicker everything else goes. This chapter covers clicking and dragging, the selection commands of the Select tab, and the commands of the Visibility tab that hide, isolate or lock objects so they stop getting in the way.
::

::learn In this chapter
- Clicking, adding with [[Shift]], removing with [[Cmd]]
- Window and crossing selection: dragging left to right or right to left
- The Select tab: `SelAll`, `SelNone`, `SelLast`, `SelLayer`, `SelCrv`, `Invert`, the selection filter
- The Visibility tab: `Hide` and `Show`, `Isolate` and `Unisolate`, `Lock` and `Unlock`
::

::hero sf03/set.png
The objects of this chapter: three boxes, two balls and three circles.
::

They are made by eight lines:

```
Box 0,0,0 20,20,0 20
Box 30,0,0 50,20,0 30
Box 60,0,0 80,20,0 15
Sphere 10,45,10 10
Sphere 40,45,10 10
Circle 70,45,0 10
Circle 70,45,8 7
Circle 70,45,16 4
```

## Clicking and dragging

::step sf03/click.png
Click an object to select it; it turns yellow (in the Pen display mode of this book's pictures). Click another and it takes the place of the first. [[Shift]]+click adds an object to the selection, [[Cmd]]+click takes one away, and a click on empty space clears the selection.
::

::fig {lang}/sf03/diagram_window.svg
Drag a box in a view. Its direction decides what it takes: left to right (solid outline) selects only what is wholly inside; right to left (dashed outline) also selects what it touches.
::

Dragging works with [[Shift]] and [[Cmd]] too: [[Shift]]+drag adds what the box takes, [[Cmd]]+drag removes it. When several objects lie under the cursor, click again on the same spot to take the next one; [[Option]]+click lists them all.

When a command asks you to select objects, clicks and boxes add to what it collects, and [[Return]] says you are done.

## Selecting by kind and by history

::fig {lang}/sf03/tab.png frame
((1)) The Select tab: ((2)) `SelAll`, everything; ((3)) `SelNone`, nothing; ((4)) `SelLast`, what the last command made; ((5)) `SelLayer`, everything on a layer; ((6)) `SelCrv`, all curves; ((7)) the selection filter, which limits clicks and boxes to some kinds of object.
mark 241,35,20 1
mark 19,60,17 2
mark 47,60,17 3
mark 133,60,17 4
mark 304,60,17 5
mark 789,60,17 6
mark 76,60,17 7
::

::step sf03/selcrv.png
`SelCrv` selects the three circles, and nothing else.
::

::step sf03/invert.png
`Invert` turns the selection over: what was selected is no longer, and everything else is. After `SelCrv`, that is the five solids.
::

`SelLast` is the one you will use most. Many commands make something you then want to move, copy or join; `SelLast` picks it up without hunting for it. There is a `Sel` command for most kinds of thing: `SelSrf`, `SelPolysrf`, `SelMesh`, `SelSubD`, `SelPt` and more.

## Getting things out of the way

::fig {lang}/sf03/tab_visibility.png frame
((1)) The Visibility tab: ((2)) `Hide`; ((3)) `Show`; ((4)) `Isolate`; ((5)) `Lock`. Right-click `Hide`, `Isolate` or `Lock` for the opposite: `Show`, `Unisolate`, `Unlock`.
mark 794,49,41 1
mark 39,99,35 2
mark 98,99,35 3
mark 217,99,35 4
mark 514,99,35 5
::

::step sf03/hide.png
Select the three boxes and run `Hide`. They are not drawn, can't be selected, and snaps ignore them. `Show` brings back everything hidden, selected so that you can hide it again at once.
::

::step sf03/isolate.png
Select the two balls and run `Isolate`: everything else is hidden. `Unisolate` shows again exactly what `Isolate` hid.
::

::step sf03/lock.png
Select the circles and run `Lock`, then `SelAll`. The circles are drawn grey and stay out of the selection: you can see them but can't select them or change them. `Unlock` frees them.
::

::tip Hidden is not deleted
Hidden and locked objects are still in the model and are saved with it. If an object seems to be missing, run `Show` and `Unlock` before anything else. Layers can also be turned off or locked (chapter 10); an object on a layer that is off stays invisible even after `Show`.
::

::ai Let an AI do it
An AI client selects by id: `get_scene` lists every object with its id, kind, layer and size, `find_objects` finds them by kind, layer or name, and `select` selects a list of ids. Then it runs the command that works on the selection. It can also hide, isolate and lock with the same commands, so that its `screenshot` shows only what it is working on.
::

::recap Recap
- Click selects, [[Shift]] adds, [[Cmd]] removes. Drag left to right for a window, right to left for a crossing.
- `SelAll`, `SelNone`, `SelLast`, `SelCrv`, `SelLayer` and `Invert` select without clicking.
- `Hide` / `Show`, `Isolate` / `Unisolate`, `Lock` / `Unlock`. Right-click a Visibility button for its opposite.
::

**Try it**: make the eight objects. Using only window and crossing boxes in the Top view, select the two balls and nothing else; then all three boxes with one crossing box. Isolate the middle box, look at it from below, then bring everything back.
