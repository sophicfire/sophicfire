---
book: Sophicfire Guide
chapter: 24
title: Balloons: round-ended tubes and inflating
kicker: A few clicks make a balloon; break, join, tween, array; an outline blown up into a cushion
---

::lead
Balloon animals are made of tubes with round ends, twisted and wound together. The Balloon tab lets you model the same way: click a few points on a plane or on a balloon already there and you have a round-ended tube; tubes can be broken, joined, tweened in between, arrayed round a centre, mirrored and coloured. The other kind of balloon is really inflated: a closed outline, sewn like two pieces of cloth and blown up into a cushion. Everything made is SubD, so the SubD commands carry on from there.
::

::learn In this chapter
- `BalloonTube`: click points into a tube, attached to balloons already there
- `BalloonArray`, `BalloonMirror`, `BalloonTween`: copies in sets
- `BalloonColor`, and the Balloon display
- `BalloonBreak`, `BalloonJoin`: breaking and joining
- `Inflate`: an outline blown up
::

::hero balloon/hero.png
A balloon dog: nine tubes, for the body, the neck, four legs, the tail and two ears. Tubes drawn later were clicked onto the earlier ones and attach by themselves.
::

## The Balloon tab

::step {lang}/balloon_tab.png frame
The Balloon tab's buttons:

- ((1)) the balloon lab (a mode for drawing tubes) and the balloon panel;
- ((2)) draw a tube, break, join;
- ((3)) tween, array, mirror, colour;
- ((4)) inflate;
- ((5)) the Balloon display: a light grey studio and glossy balloons.
mark 74,82,26 1
mark 234,82,26 2
mark 458,82,26 3
mark 618,82,26 4
mark 682,82,26 5
::

::tip The display in this chapter
The pictures of this chapter use the Balloon display. It is a display mode of the view, not a render: the gloss and reflections exist only on screen.
::

## Drawing a balloon tube

::step balloon/tube.png
Each click of `BalloonTube` is a point on the tube's centre line; Enter ends it:

```
BalloonTube Radius=5 0,0,0 20,0,25 45,0,30 60,0,10 Enter
```

The tube is a SubD with round ends; the centre line is kept too, and changing it changes the tube.

- `Curve=` chooses how the centre line passes through the points (`CatmullRom`, `Centripetal`, `Chordal`);
- `Plane=` chooses the plane you click on (construction plane, XY, XZ, YZ), `Offset` lifts it;
- `SnapToBalloons=Yes` (the default): a click on a balloon already there lands on its surface, so the new tube attaches to it;
- `Closed=Yes` closes it into a ring.
::

## The balloon lab: change balloons after converting

::step
`BalloonLab` (the first button of the Balloon tab) is where you make balloons with the mouse: drawing tubes, dragging points, moving, breaking and joining are all light and quick, and only Convert (Enter) makes SubD tubes and centre lines of them.

Converted balloons can go back into it at any time:

- select the balloons and press Edit E in the Balloon panel (or “Edit the selected balloon in the lab” at its top);
- in the lab already, click one with Select, Edit, Move or Break;
- to make it thicker or thinner, select it and change Radius (half the diameter) in the panel: it changes at once, and several selected change together;
- press Enter to convert again. The same objects are changed, with their layers, names and IDs kept; a balloon deleted in the lab is removed from the model then.

For left and right alike, switch on X under Symmetry in the panel (or press [[X]]): a red dashed frame shows the symmetry plane. From then on you work on one side only:

- draw a tube and its mirror image is drawn with it; dragging points, moving, Radius, colour, Break, Join and Delete change both sides;
- a point near the plane goes onto it, so a body in the middle is made once, and it stays in the middle when moved;
- when the model is not at the origin, select its body and press Through selected: the plane goes through its middle;
- Y and Z are the other two directions, and can be on together. Press again to switch it off; each side is then changed alone.

With one side drawn already: select the balloons and use `Mirror` (or Across a line in the panel, under Mirror), then click the start and the end of the mirror line; the copies are shown before the second click, and [[Shift]] keeps the line straight. The panel's X, Y and Z mirror through its centre.

A mistake is taken back with [[Cmd]]+[[Z]]. Undo goes on after leaving the lab and coming back; after Convert, [[Cmd]]+[[Z]] puts the balloons back into the lab.

If you do not want the changes, choose Discard… and the objects stay as they were. Locked balloons, and ones pushed out of shape by hand, are not taken in.
::

## Copies in sets: array, tween, mirror

::pair
balloon/array.png | BalloonArray Mode=Polar Count=6: six round the Z axis
balloon/color.png | BalloonColor: a colour for each
::

::step balloon/array.png
`BalloonArray` copies balloons in a row or round a centre. Run it with nothing selected so you can give the options first:

```
BalloonArray Mode=Polar Count=6 Axis=Z
```

then pick the tube and press Enter. `Count` includes the original; `Mode=Linear` lines them up with `Axis` and `Spacing`.
::

::step balloon/color.png
`BalloonColor` colours balloons; `Color=` is a palette number from 1 to 12, or `#rrggbb`:

```
BalloonColor Color=3
```

Pick a tube and press Enter. The next tube you draw takes that colour too.
::

::pair
balloon/tween_ends.png | Two tubes: one thin and arched, one thick and low
balloon/tween.png | BalloonTween Count=2: two in between, shape and thickness changing step by step
::

::step balloon/tween.png
`BalloonTween` makes tubes between two tubes (or two balls), changing step by step from one to the other:

```
BalloonTween Count=2
```

Pick the two tubes and press Enter. `BalloonMirror Axis=X Center=0,0,0` mirrors a copy across a plane, the easiest way to a matching pair of ears or wings.
::

## Breaking and joining

::step
- `BalloonBreak`: click on a tube and it breaks in two there, both sides of the break growing round ends (like a twist in a balloon). A closed ring broken becomes one open tube.
- `BalloonJoin`: pick two open tubes and their nearest ends are joined; `Bridge=Straight` goes straight across, `Tangent` curves round following both ends' directions. Pick only one and its ends join into a ring.
::

## Inflating

::hero balloon/inflate.png
A pentagon inflated: the edge is a seam and the middle swells like a cushion.
::

::step balloon/inflate.png
Draw a closed planar curve, select it, and inflate:

```
Polygon NumSides=5 0,0,0 70,0,0
Inflate Pressure=1.2 Iterations=300 Enter
```

`Inflate` takes the flat area inside the outline as two pieces of cloth, sews them along the edge and pushes them out with pressure, while springs hold the cloth so it does not stretch without end.

- the higher the `Pressure`, the higher it swells; `Stretch` is how far the cloth can stretch;
- `Iterations=Live` (the default) keeps working until it settles, so you can change things as you watch; a number works that many steps only;
- `Thickness=0` gives one closed surface.

The result is a SubD with the seam as a crease. Balloon letters, air cushions and pads are made this way.
::

::ai Letting AI do it
Every balloon command fits on one line: `BalloonTube` followed by the points of its centre line, the others run on selected objects. `describe_command BalloonTube` lists all the options. For a balloon animal, an AI first lays out each tube's centre line (body, legs, head), draws them from largest to smallest with each later tube starting on an earlier one so it attaches, and then checks where every tube is with `get_scene`.
::

::recap Recap
- `BalloonTube` clicks points into a tube; clicked on a balloon, it attaches.
- `BalloonLab` makes balloons with the mouse; select converted ones to put them back in and change them.
- `BalloonArray`, `BalloonMirror`, `BalloonTween` copy in sets; `BalloonColor` colours.
- `BalloonBreak` breaks, `BalloonJoin` joins or closes into a ring.
- `Inflate` blows a closed outline up into a cushion-shaped SubD.
::

**Try it**: a flower. Draw one short curved tube as a petal and copy it eight times round the centre with `BalloonArray Mode=Polar Count=8 Axis=Z`; draw a small `Circle` in the middle and `Inflate` it for the heart; finish by giving petals and heart a colour each with `BalloonColor`.
