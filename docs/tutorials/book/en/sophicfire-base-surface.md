---
book: Sophicfire Guide
chapter: 17
title: Base surface first: section cages, form handles, conforming
kicker: A clean base surface first, details laid on it; change the base and the details follow
---

::lead
When you make one large continuous surface (a curved roof, a product's shell, a sculpture), the easy mistake is to build the openings, grooves and seams into that same surface from the start: it gets denser and denser, and every change to the form makes it worse. This chapter works in another order. First a cage with very few points, built from a handful of sections, as the base; then handles that change its overall form; and only when the form is right, details drawn beside it and laid onto it. The details are a modifier layer, so when the base changes again they follow by themselves.
::

::learn In this chapter
- `SectionCage`: a clean SubD cage from a table of sections
- `FormHandle`: the overall form, by station or for the whole (swell a stretch, bow, taper, twist)
- `ConformTo`: details laid onto the base, following it when it changes
- `FitBase`: the whole cage brought close to a reference shape
::

::hero base/hero.png
A pebble-like shell 2 m long: a cage from five sections, its middle swollen with a handle; the three rings and the two seam lines on it are details laid on afterwards.
::

## Four tools, and the order to use them in

::fig {lang}/diagram_base_steps.svg
A few sections first, joined into a cage; a handle moves a whole stretch at once; details come last, laid on, and follow the base. Red is what the step does, dashes how it was one step before.
::

::step {lang}/base_tab.png frame
The four tools sit together on the Live tab:

- ((1)) `ConformTo`, lay objects onto a guide;
- ((2)) `FormHandle`, the form handles;
- ((3)) `FitBase`, fit the whole to a reference;
- ((4)) `SectionCage`, the section cage.

In the order of the work they go right to left: ((4)) first, then ((2)), then ((1)), and ((3)) when there is a reference to match.
mark 514,82,26 1
mark 578,82,26 2
mark 642,82,26 3
mark 706,82,26 4
::

## The section cage

::hero base/cage.png
Five sections and one crease loop make a SubD cage. Only half is built; the other half is its mirror.
::

::step base/cage.png
`SectionCage` reads a table of sections: a few stations along `Axis=X`, each with half a section going from the top centre round to the bottom centre. The table is written like this:

- stations are separated by `/`, each starting with "position:";
- the points of a section are separated by `;`, each "across,up".

Here five stations, at 0, 300, 900, 1500 and 2000, five points each. Small sections at the ends and large ones in the middle already give the form:

```
SectionCage Axis=X Crease=shoulder@p1:soft Table=0:0,260;180,240;260,120;180,10;0,0/300:0,400;330,370;440,180;330,15;0,0/900:0,460;420,430;520,200;390,15;0,0/1500:0,430;390,400;480,190;360,15;0,0/2000:0,260;200,240;280,120;190,10;0,0
```
::

::step
`Crease=shoulder@p1:soft` makes a soft crease along the column of each section's second point (`p1`, counting from 0) and names it `shoulder`: the line between the shell's top and its side. The name stays on the object, and the handles can use it.

Why so few points: the fewer control points a large surface has, the smoother it is; five stations of five points is a 5 × 5 cage. With many points each one has to be looked after on its own, and the surface easily ripples.
::

::tip What the answer tells you
The command's answer lists the faces, the extraordinary points, the open edges and the named loops, and suggests the next step. `check base_surface` (the AI tool `check`) scores the cage: openings, where the extraordinary points are, whether the loops run smoothly, whether the halves match.
::

## Form handles

::grid4
base/cage.png | The cage as made
base/handle_section.png | The middle swollen: At=1000 Scale=1.25,1.35
base/handle_bow.png | Bowed as a whole: Bow=0,0,220
base/handle_twist.png | Tapered and twisted: Taper=0.6 Twist=30
::

::step base/handle_section.png
`FormHandle` moves a whole stretch at once, not one point after another. With the cage selected:

```
FormHandle At=1000 Falloff=700 Scale=1.25,1.35
```

`At=` is the position along the length, `Falloff=` how far either side the change fades out, `Scale=width,height` how much the section there grows. The further from `At`, the smaller the change, so the transition stays smooth.
::

::step base/handle_bow.png
The whole-cage handles act on all of it:

```
FormHandle Bow=0,0,220
```

`Bow=` keeps both ends where they are and lifts the middle (here 220 up). There are also `Taper=` (smaller from one end to the other), `Twist=` (degrees turned from one end to the other) and `Lean=` (the whole leaning).
::

::step base/handle_twist.png
Several handles can go on one line:

```
FormHandle Taper=0.6 Twist=30
```

`Save=name` stores the selected points as a set, moved later with `Name=name Move=x,y,z`; the crease names from `SectionCage` work the same way.
::

## Details laid onto the base

::pair
base/details_flat.png | Three circles and two lines, drawn flat above the shell
base/details_on.png | After ConformTo: dropped along Z onto the shell, 8 off it
::

::step base/details_on.png
Details are not cut into the base; they are drawn beside it and laid on. Select the three circles and the two lines (the guide is the cage, number 1 here):

```
ConformTo Guide=#1 Method=Direction Direction=0,0,-1 Height=Snap Offset=8
```

- `Method=Direction` projects along a direction (here straight down); `Nearest` goes to the nearest point.
- `Height=Snap` lands on the base and then stands `Offset` off it along the normal; `Keep` keeps the distance it had and only follows the base's changes.

The conforming is a `Conform` modifier layer on each detail, so its numbers can be changed with `EditModifiers`.
::

::step base/hero.png
Now go back and change the base: select the cage and swell its middle. The details are not projected afresh, anywhere; each follows the patch it was laid on:

```
FormHandle At=1000 Falloff=700 Scale=1.25,1.35
```
::

::step base/details_follow.png
Bow the whole and the details follow again:

```
FormHandle Bow=0,0,220
```

Base and details kept apart, the base stays clean, and changing the form never means redoing the details.
::

## Fitting the whole to a reference

::pair
base/fit_before.png | The cage and a reference shape (an ellipsoid) of another size and proportion
base/fit_after.png | After FitBase: the whole cage close to the reference, the reference hidden
::

::step base/fit_after.png
With a reference shape (a scanned mesh, a massing from someone else, an ellipsoid), `FitBase` brings the whole cage onto it together:

```
FitBase Target=2 KeepMirror=Yes
```

It does not snap point by point. Each round it measures how far the cage's limit surface is from the reference, smooths those distances over the cage, and moves it as a whole. A higher `Stiffness` keeps it more of a piece, `Fair` adds some smoothing, `KeepMirror=Yes` keeps the centre-line points on the mirror plane, `KeepCreases=Yes` holds the creases and the open edges. The answer gives the mean distance before and after.
::

::tip When to stop
`FitBase` brings the cage closer to the reference, but when the reference is itself rough (a low-poly model, scan noise), the cage picks up its ripples. After each fit, look at the section lines; if they got worse, undo and fit less (fewer `Iterations`, a higher `Stiffness`).
::

::ai Letting AI do it
This order was made with AI in mind: the AI reads the main proportions of a reference, writes a table of sections and runs `SectionCage`, reads the score from `check base_surface`, adjusts the form with `FormHandle` (one number at a time is far more reliable than moving dozens of points), and lays the details on last with `ConformTo`. `get_guide topic=base_surface` gives the whole method; `describe_command SectionCage` explains the table.
::

::recap Recap
- The base first: `SectionCage` makes a cage of very few points from a few sections.
- `FormHandle` moves a whole stretch: `At` and `Scale` change one stretch, `Bow`, `Taper`, `Twist`, `Lean` the whole.
- Details are drawn beside it and laid on with `ConformTo`; change the base and they follow.
- With a reference, `FitBase` fits the whole; undo if it gets worse.
::

**Try it**: make the cage from the same table, then `FormHandle Taper=0.7` to make one end smaller. Draw a curve running lengthwise above the shell and lay it on with `ConformTo` and `Offset=0`. Finally `FormHandle At=1500 Falloff=500 Scale=1.4,1.2` and watch the line swell with it.
