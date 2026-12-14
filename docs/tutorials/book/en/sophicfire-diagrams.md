---
book: Sophicfire Guide
chapter: 31
title: Diagrams and analysis sheets
kicker: White ground, black lines, red for the operation: architectural diagrams straight from the model
---

::lead
The most common drawing in a design presentation is a row of step-by-step massing diagrams: site, extrude, cut, press, carve … one tile a step, red for what the step did, dashed lines for how it was before. Then there are sun, wind and sight-line studies. Sophicfire draws them all straight from the model in one diagram grammar: a white ground, masses with white tops and very pale grey sides, black outlines, hidden edges as grey dashes, red for the operation. The drawings are vector, exported as SVG, PDF or PNG, and they are drawn again when the model changes.
::

::learn In this chapter
- `Diagram`: the selection, layers, a built-in example or the storyboard, drawn as one tile or a row
- Diagram roles with `Role=`: which object is the operation (red), which was removed, which was the step before
- `Analysis`: sun, sun hours, wind, sight lines
- `DiagramViews`: diagram views kept in the file that follow the model
- The Diagram window
::

::hero diagrams/steps_example.png
`Diagram Source=Example`: the built-in six-step example: site, extrude, carve, press, cut an entrance, programme.
::

## One tile: Diagram

::pair
diagrams/axon.png | `Diagram View=Axon`: two blocks in axonometric
diagrams/plan.png | `Diagram View=Plan`: the same two blocks in plan
::

::step diagrams/axon.png
Select what to draw:

```
Box 0,0,0 30000,20000,0 24000
Box 40000,0,0 60000,30000,0 15000
Diagram Source=Selection View=Axon Export=massing.png
```

The answer:

```
Diagram: 1 tiles written to massing.png; checks: all good
```

The checks look for problems in the drawing (overlapping text, lines too thin, things outside the frame …). Without `Export=` the Diagram window opens to preview it.
::

::step diagrams/plan.png
`View=` is `Axon`, `Plan`, `Section`, or `Viewport` (the current view's direction).

`Kind=` gives another kind of drawing: `Steps` (the default), `Exploded` (an axonometric exploded by floor), `ProgramStack` (programme stacked by floor), `SectionPerspective`.
::

## Step diagrams

::step diagrams/steps_example.png
A row of steps can come from three places:

- `Source=Layers`: make a top-level layer called `Diagram` with one sublayer a step; each sublayer's name is its tile's title (such as `EXTRUDE`), in the order of the layers. Objects on the `Diagram` layer itself (the context, the lot line) are drawn in every tile.
- `Source=Storyboard`: one tile for every frame built in the storyboard, each compared with the frame before: what was added in red, what was removed in red dashes.
- `Source=Example`: two built-in examples, to see what it looks like.
::

::step
What an object is in the drawing is set by its diagram role. Select objects and run:

```
Diagram Role=operated
```

The usual roles: `operated` (this step's operation, washed red), `removed` (taken away in this step, red dashes), `previous` (the step before, black dashes), `context` (surroundings, thin grey lines), `sun`, `landscape`, `water` (yellow, yellow-green, blue), `program:res`, `program:off` … (programme colours, with a legend), `person`, `tree`, `arrow`. `Role=None` clears it. The role is kept on the object and saved with the file.
::

::tip One grammar
Every diagram uses the same grammar: white ground, black lines, red for the operation, black dashes for the step before, yellow for sun, yellow-green for landscape, programme in greys and magenta. It is also how the step diagrams in this book are drawn.
::

## Analysis sheets: Analysis

::step diagrams/analysis.png
Select the buildings:

```
Analysis Export=analysis.png
```

Four sheets at once: sun and shadow, sun hours, wind, sight lines, each in the same diagram grammar (`HeatMap=Yes` draws heat maps instead). `SunlightCode=Yes` works out sunlight by China's national code, `FacadeRadiation=Yes` the radiation on the facades, `AnnualWind=Yes` the wind over a whole year. Without `Export=` the Analysis window opens, where you choose the ground, the context and the date.

These studies are made to be quick and good-looking, for comparing schemes; they are not engineering calculations.
::

## Drawings that follow the model: DiagramViews

::step diagrams/view_axon.png
```
DiagramViews New=Axon Name=Massing Export=massing.png
```

`DiagramViews` keeps a diagram in the file: a plan cut at a floor (rooms coloured by use), a section along a cut line, an axonometric, an elevation, the steps, analysis sheets, an area schedule, a structure card, a comparison of design options. Open views are drawn again a second after the model stops changing; several can be laid out on a sheet under a title band. Run it with no options to open the Diagram Views window.
::

::step
Scaled line drawings (plans, sections and elevations with walls filled black, door swings, windows as three lines) are a separate set of commands: `DrawingView`, `DrawingSheet`, `ExportSheets`; see chapter 11.
::

## The Diagram window

::fig {lang}/diagrams/diagram_window.png frame
`Diagram` without `Export=` opens this window. At the top choose what to draw (the selection, the Diagram layers, everything shown, an example, the storyboard's frames), the view and the style; below, the kind of drawing, a title and a caption. The bottom line gives the number of tiles and the check results; export SVG, PDF or a PNG at twice the size at the bottom right. The Diagram button on the AI row opens it too.
::

::ai Letting AI do it
AI clients have a `diagram` tool of their own for setting roles, drawing and reading the checks, and a `storyboard` tool for building step diagrams frame by frame. `get_guide topic=diagrams` is the method written for AI. If the AI sets each step's roles as it models, a single last command draws the whole row of steps.
::

::recap Recap
- `Diagram Source= View= Kind= Export=`: one tile or a row, as SVG, PDF or PNG.
- Steps: sublayers of the `Diagram` layer, storyboard frames, or an example.
- Roles: `Diagram Role=operated|removed|previous|context|...`.
- Analysis: `Analysis` (sun, sun hours, wind, sight lines).
- Drawings that update: `DiagramViews New=...`.
::

**Try it**: make a `Diagram` layer with three sublayers `MASS`, `CUT` and `LIFT`. Put a box on the first; on the second the same box with a corner taken off (give the corner piece `Role=removed`); on the third lift half of it (give the lifted part `Role=operated`). Then run `Diagram Source=Layers Export=steps.svg`.
