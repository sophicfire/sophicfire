---
book: Sophicfire Guide
chapter: 12
title: Analysis and checks
kicker: Measuring, checking that a model is sound, and seeing how smooth, how steep and how thick it is
---

::lead
A model can look right and still be wrong: a gap you can't see, a wall too thin to print, a face that can't leave its mould. The analysis commands answer three kinds of question. How big is it: lengths, areas, volumes. Is it sound: closed, valid, without loose edges. And how is its form: smooth or kinked, steep or flat, thick or thin. The answers come as numbers on the command line or as colours on the model.
::

::learn In this chapter
- Measuring: `Distance`, `Length`, `Area`, `Volume`
- Checking: `Check`, `ShowEdges`, and closing gaps with `Cap` and `JoinEdge`
- Looking at form: `Zebra`, `CurvatureAnalysis`, `DraftAngleAnalysis`, `ThicknessAnalysis`
::

::hero sf12/zebra.png
Zebra stripes on a soft surface: where the stripes flow, the surface is smooth.
::

::fig {lang}/sf12/diagram_analysis.svg
Three questions to ask a model: its sizes, its soundness, its form.
::

## Measuring

Select something and run the command; the answer appears on the command line. For a box 50 × 40 × 30:

```
Box 0,0,0 50,40,0 30
SelAll
Volume
Area
Distance 0,0,0 50,40,30
```

`Volume` answers `Volume = 60000.000 mm³`, `Area` answers `Area = 9400.000 mm²`, and `Distance` gives the straight distance between two points (70.711) with its parts along X, Y and Z. `Length` gives the length of curves and edges. `What` describes any selected object in detail: its kind, its faces, its bounding box.

## Is it sound?

`Check` looks for errors in the selected objects and says what it finds. For the box: "Closed solid, 6 faces, 12 edges." Run it on anything that misbehaves, an object a Boolean refuses or a file that came from another program.

::step sf12/naked.png
A box with its top taken away (`DeleteFaces`, then a click on the top) is open. `ShowEdges` marks its naked edges, those with a face on one side only:
::

```
Box 0,0,0 40,30,0 20
DeleteFaces
SelAll
ShowEdges EdgeType=Naked Keep=Yes Enter
```

`ShowEdges` also counts them on the command line. `Cap` closes flat openings like this one with a flat face and gives a solid again. Edges that should meet but stand a little apart are closed with `JoinEdge`.

## How is its form?

::pair
sf12/zebra.png | `Zebra`: reflected stripes. Breaks in the stripes show breaks in the surface
sf12/curvature.png | `CurvatureAnalysis Style=Mean`: red bends most, blue least
::

The surface is the network surface of chapter 5. Select it and run `Zebra`, then `ZebraOff`; then `CurvatureAnalysis Style=Mean`, then `CurvatureAnalysisOff`. The colours and stripes show in shaded views.

::pair
sf12/draft.png | `DraftAngleAnalysis`: green where the face leans enough to leave a mould upward, red where it overhangs
sf12/thickness.png | `ThicknessAnalysis`: a box shelled to walls of 2, all between Min 1 and Max 5
::

```
Sphere 0,0,0 20
SelAll
DraftAngleAnalysis Direction=WorldZ Min=0 Max=10
```

`DraftAngleAnalysis` measures how steeply each part of a surface stands against a pull direction (here up): above `Max` it is green, below `Min` red. That decides whether a part can be moulded or cast. `ThicknessAnalysis` colours a closed object by its wall thickness: red where it is thinner than `Min`, blue where thicker than `Max`. It catches walls too thin to print.

```
Box 0,0,0 50,40,0 30
Shell Thickness=2
SelAll
ThicknessAnalysis Min=1 Max=5
```

Each analysis is turned off by its name with `Off`: `DraftAngleAnalysisOff`, `ThicknessAnalysisOff`.

::fig {lang}/sf12/tab.png frame
((1)) The analysis tools on the Surface Tools tab: ((2)) `CurvatureAnalysis`; ((3)) `ShowEdges`; ((4)) `ShowDir`, which shows the direction of curves and the side a surface faces. The Analyze menu holds all of them.
mark 619,36,21 1
mark 1120,62,18 2
mark 1150,62,18 3
mark 1211,62,18 4
::

::tip Before you send a file
Three checks catch most problems: `Check` on everything (no errors), `ShowEdges` on the solids (no naked edges), and a look with `Zebra` at the surfaces that will be seen. For a print, add `ThicknessAnalysis` with your printer's thinnest wall as `Min`.
::

::ai Let an AI do it
An AI client checks its own work: `check` runs the soundness checks on the scene and lists what is wrong with the command to run about it; `get_object` gives closed or open, volume and area; the analysis commands colour the model for its `screenshot`. It can also measure with `Distance` and `Volume` and read the numbers from the command's answer.
::

::recap Recap
- `Distance`, `Length`, `Area`, `Volume` and `What` give numbers.
- `Check` finds errors; `ShowEdges` finds naked edges; `Cap` and `JoinEdge` close them.
- `Zebra` and `CurvatureAnalysis` show smoothness; `DraftAngleAnalysis` steepness to a pull direction; `ThicknessAnalysis` wall thickness.
::

**Try it**: make the lid of chapter 6's exercise and find its volume. Shell a second box with a wall of 0.6 and run `ThicknessAnalysis Min=1 Max=5` on both: which one would be too thin to print?
