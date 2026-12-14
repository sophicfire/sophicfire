---
book: Sophicfire Guide
chapter: 28
title: Form languages: one box, many ways of saying it
kicker: FormStyle breaks a form language into steps and does them on your shape, one by one
---

::lead
Give the same box to a restrained industrial designer and it gets golden proportions, corner radii in tiers, one split line and a plain panel pressed into the top. Give it to a science-fiction art director and it gets layered panels with all the detail crowded into one end. A sculptor might drive one great hole right through it. Each of these ways of saying a form is a form language. Sophicfire distils every language into a few signature moves (proportion, fillets, grooves, recessed panels, perforations …). `FormStyle` performs those moves in order on the shape you select, then checks whether the result reads as that language.
::

::learn In this chapter
- `FormStyle Style=`: a language on the selected solid
- Step by step: `Steps=` does only the first few moves
- Reading the answer: what each step did, and the `style_fit` check
- How the languages differ; `Mix=` blends two
- The Form Language window: ready-made pictures first, then build the one you choose
::

::hero form/hero.png
Four boxes of the same size in four languages: restrained industrial, science-fiction panelling, pierced mass, Dieter Rams.
::

## One language, a few moves

::pair
form/base.png | A box 120 × 74 × 46
form/ri.png | `FormStyle Style=restrained-industrial`: all six steps done
::

::step form/base.png
Select a solid (a box, a cylinder, a blob will all do) and run:

```
Box 0,0,0 120,74,0 46
FormStyle Style=restrained-industrial
```

The result is a new object and the shape you started from is hidden (`Shape=Keep` leaves it shown). Each move is its own undo step.
::

::step form/ri.png
The answer spells out every step:

- 1. Proportion: toward 2.618 : 1.618 : 1
- 2. Fillet: the plan corners R22.9 (tier one, the largest)
- 3. Fillet: the top rim R6.9 (tier two)
- 4. Fillet: the foot R2.1 (tier three)
- 5. Groove: one split line all round
- 6. Recess: a panel pressed into the top

Then `style_fit … 5 of 5 pass`: five criteria met, such as "radii in visible tiers, the corners the biggest" and "a thick block, not a slab".
::

## Step by step

::pair
form/ri_steps2.png | `Steps=2`: the proportion and the big plan-corner radius
form/ri_steps4.png | `Steps=4`: all three tiers of fillets, no split line or panel yet
::

::step form/ri_steps2.png
`Steps=` does only the first few steps, so you can see how a language builds up:

```
FormStyle Style=restrained-industrial Steps=2 Shape=Keep
```

To learn a language, doing it a step at a time tells you more than the finished result: which moves matter most (usually the first two) and which only finish it.
::

::step form/ri_steps4.png
`Steps=4`. Two more steps give the full result of the previous section.

`Describe=restrained-industrial` makes nothing. It tells the language's steps, where each step's numbers come from, and how it differs from the languages nearest to it.
::

::tip The numbers follow the shape
Radii, groove widths and hole spacings are worked out from the size of the shape, not fixed in millimetres: the same language on a 12 mm part and on a 1.2 m cabinet keeps the same proportions.
::

## How the languages differ

::pair
form/scifi-panelling.png | Science-fiction panelling: a faceted hull, layered plates, all the detail crowded into one end, the rest left calm
form/dieter-rams.png | Dieter Rams: a low box, one small radius on every edge, a strict grid of holes and a small group of round buttons
::

::step form/scifi-panelling.png
Each language uses only its own signature moves, so no two look alike. Science-fiction panelling is about detail crowded into one end; restrained industrial is about tiered radii and one plain panel.

```
Box 0,0,0 160,60,0 40
FormStyle Style=scifi-panelling
```
::

::step form/dieter-rams.png
```
Box 0,0,0 120,80,0 30
FormStyle Style=dieter-rams
```

The answer: the proportion made a low box, one R3.5 on all 12 edges, 28 holes in a 7 × 4 grid on the top, 4 round buttons. `style_fit` is 5 of 5, including "no split line" and "no recessed tray": those belong to restrained industrial, not to this one.
::

::pair
form/pierced-mass.png | Pierced mass: a soft block with one large hole right through it, top to bottom
form/serial-stack.png | Identical units with equal gaps: six identical units, each gap the height of a unit
::

::step form/pierced-mass.png
Sculptural languages work the same way:

```
Box 0,0,0 80,60,0 70
FormStyle Style=pierced-mass
```

This time the answer says `3 of 4 steps done`: the last step, softening the hole's rim, does not fit this shape, and the answer says why and below what radius it would. A step that cannot be done is never skipped quietly; it is listed under `_gaps`. `style_fit` is still 4 of 4: one hole right through, no flat face, nearly cubic, a large part of it open.
::

::step form/serial-stack.png
```
Box 0,0,0 60,60,0 30
FormStyle Style=serial-stack
```

A single step: six units stacked along z with equal 13.5 gaps, all identical.
::

::step
`FormStyle List` names every language, in groups: hard surface, organic hard surface, sculpture, designers. `Mix=` blends two languages' steps by weight (say `restrained-industrial:0.6` with `scifi-panelling:0.4`); a blend has many steps, and on some shapes it runs out of time, in which case the answer lists the steps it could not do.
::

## The Form Language window

::fig {lang}/form/form_window.png frame
`FormStyle` with no options (or the Form Language button on the AI row, or Tools > Form Language…) opens this window. Tick up to eight languages in the list on the left and their ready-made pictures appear side by side (on a box, a tube, a blob or a shell base); the table below gives each one's `style_fit` and missing steps. Looking adds nothing to the model: Preview on my object tries the one chosen on the selected solid, and Build makes it.
::

::ai Letting AI do it
An AI client looks up languages with `find_styles` and `describe_style`, compares two with `compare_styles`, then runs `run_command FormStyle Style=...`, and checks afterwards with `check checks=["style_fit"]`. `get_guide topic=form_styles` is the method written for AI: settle one language, get the likeness first (proportion, the big moves), details last.
::

::recap Recap
- `FormStyle Style=` performs a language's moves in order on the selected solid; the result is a new object.
- `Steps=` does only the first few; `Describe=` tells without making; `Shape=Keep` keeps the original shown.
- The answer: each step's numbers, the `style_fit` criteria, steps not done listed under `_gaps`.
- The window: tick a few, compare the ready-made pictures, build the one you choose.
::

**Try it**: make a 100 × 60 × 40 box and run `dieter-rams` on it three times with `Shape=Keep`: `Steps=1`, `Steps=3`, and in full. Lay the three results side by side and say which step makes it read most as Dieter Rams.
