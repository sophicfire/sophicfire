---
book: Sophicfire Guide
chapter: 26
title: Terrain and OSM: the site first, then the building
kicker: Contours, survey points and map files all become ground you can keep shaping
---

::lead
A building always stands on ground. A Sophicfire terrain is a regular grid of heights, one at every grid point. It can be made from contours, from survey points or from a greyscale picture, and afterwards raised, lowered, smoothed and levelled like clay, then planted with trees and people. The buildings and roads around a site can come in from an OpenStreetMap file, each building grown to its number of storeys. In this chapter you make a hillside, cut a level pad into it for a house, and bring in a few streets.
::

::learn In this chapter
- The nine buttons of the Terrain tab
- `TerrainFromContours` and `TerrainFromPoints`: ground from contours and survey points
- `TerrainFlatten`: a level pad for a house, meeting the ground again at a slope
- Brushes to sculpt, paint and scatter: `TerrainSculpt`, `TerrainPaint`, `ScatterBrush`
- `ImportOSM`: buildings, roads, water and green areas from a map file
::

::hero terrain/house.png
A hillside made from five contours, a level pad cut into it, and the mass of a house on the pad.
::

## The Terrain tab

::fig {lang}/terrain/terrain_tab.png frame
The Terrain tab comes after Mesh Tools. Mesh > Terrain in the menu has the same commands.
::

::step
Left to right:

- **Making**: `Terrain` (flat ground between two corners), `TerrainFromHeightmap` (a greyscale picture), `TerrainFromContours`, `TerrainFromPoints`
- **Changing**: `TerrainSculpt` (brushes to raise, lower, smooth …), `TerrainFlatten` (level inside a curve), `TerrainPaint` (grass, road and water colours)
- **Handing on**: `TerrainToMesh` (a plain mesh), `ScatterBrush` (a brush that scatters trees and people)
::

::tip Work in metres
Terrain is usually worked in metres. A new file is in millimetres, so run `Units Meters` first: the command line says how many objects it scaled (none in an empty file). Every number in this chapter is in metres.
::

## Ground from contours

::pair
terrain/contours.png | Five contours, each at its own height: 0, 7, 14, 21, 28 m
terrain/from_contours.png | `TerrainFromContours`: a terrain 140 × 100 m, a 1 m grid
::

::step terrain/contours.png
Contours are just curves lying at their heights. Here ellipses stand in for them, each given a z:

```
Ellipse 0,0,0 70,0,0 0,50,0
Ellipse 4,3,7 58,3,7 4,41,7
Ellipse 8,6,14 48,6,14 8,32,14
```

(Two more go at 21 and 28 m.) Contours imported from a survey drawing work the same, as long as each lies at its height.
::

::step terrain/from_contours.png
Select all the contours and run:

```
TerrainFromContours Resolution=1
```

The answer:

```
Terrain made from 5 contours: 140.00 m x 100.00 m, 141 x 101 points
```

`Resolution` is the grid spacing in metres: smaller is finer, and heavier. Heights between the contours are interpolated, so the slope runs on without steps.
::

## A level pad for a house

::hero terrain/flatten.png
`TerrainFlatten` levels the ground inside the curve to 6 m and meets the old ground again at 30° all round.
::

::step
Draw the pad's outline as a closed curve; its height is the pad's height:

```
Rectangle -46,-26,6 -16,2,6
```

Select the terrain, run the command below and pick the rectangle:

```
TerrainFlatten Transition=Slope Slope=30
```

The answer says the platform meets the ground at 30 degrees.

`Transition` decides how the pad meets the ground: `Slope` at the given angle, `Blend` over a given width. The curve may also be open, with a width: that presses a road into the slope.
::

::step terrain/house.png
With the pad made, the house's mass sits straight on it at 6 m:

```
Box -42,-22,6 -20,-2,6 7
```

To turn the mass into a building with floors, walls and windows, see `BuildingFromMass` in chapter 29.
::

## Ground from survey points

::pair
terrain/points.png | Eleven survey points, 2 to 24 m high
terrain/from_points.png | `TerrainFromPoints`: 60 × 50 m, the heights between the points interpolated
::

::step terrain/from_points.png
Survey points can be typed one at a time with `Point x,y,z`, or imported from a survey file. Select them all:

```
TerrainFromPoints Resolution=1
```

The answer:

```
Terrain made from 11 points: 60.00 m x 50.00 m
```

The terrain covers the extent of the points.
::

::step
Two more ways:

- `Terrain`: pick two corners for flat ground (`Height=` sets its height), then sculpt it.
- `TerrainFromHeightmap`: from a greyscale picture (PNG, JPG, 16-bit TIFF), black low and white high. Choose the picture, pick the lower-left corner; the extent and the lowest and highest heights are options.
::

## Brushes: sculpt, paint, scatter

::step
These three are brushes you drag in the view:

- `TerrainSculpt`: select the terrain, press Return, drag over it. The brushes are `Raise`, `Lower`, `Smooth`, `Flatten` (to the height where you pressed), `Level` (to a given height) and `Noise`. Hold Shift to do the opposite (raise becomes lower); `[` and `]` change the brush size.
- `TerrainPaint`: paints grass, soil, road, water or a colour of your own (`Color=` Grass, Soil, Road, Water or Custom). The colours are saved with the file but are left behind when the terrain becomes a plain mesh.
- `ScatterBrush`: paints on a mesh or terrain where trees and people should be thick or thin, then scatters them by that density. The answer counts them, for example 17 trees and 36 people. `Seed=` gives another random spread.
::

::step
To hand the ground to another program (or print it), `TerrainToMesh` turns the terrain into a plain mesh.
::

::tip Contours back out
To get contour lines from a finished terrain: `Contour` does not work on the terrain grid at present (it says Nothing to contour). Run `TerrainToMesh` first and then `Contour`, or keep the contours you made the terrain from.
::

## A neighbourhood: ImportOSM

::hero terrain/osm.png
A small map file imported: five buildings grown to their storeys, two roads, water and a green area, each kind on its own layer.
::

::step
OpenStreetMap `.osm` files can be exported from its website. File > Import OSM, or type:

```
ImportOSM Clip=None StoreyHeight=3 DefaultLevels=3 "site.osm"
```

The answer:

```
Imported 5 buildings, 2 roads, 1 water and 1 green areas (10 objects)
```

A building with a storey count is grown to that many times `StoreyHeight`; one without gets `DefaultLevels`. They go onto five layers: Buildings, Roads, Road Areas, Water and Green.
::

::step
- `Clip=Radius Radius=250` keeps only what lies within 250 m of the model's origin; `Clip=Box Width= Depth=` keeps a rectangle.
- The first import records the map's latitude and longitude as the model's origin; a later import of the same area lines up with it.
- The command reads only the file you give it and never fetches maps from the internet. Because it writes a whole batch of data it needs the Full permission: an AI client working at the Modeling tier cannot call it (see chapter 33).
::

::ai Letting AI do it
An AI client runs these commands with `run_command` like any other. The brushes need dragging, so an AI uses `TerrainFlatten` and the options of `Terrain` instead. Have it look at the terrain's extent and heights with `get_scene` before it places masses, so nothing floats above the ground or sinks into it.
::

::recap Recap
- Making: `TerrainFromContours`, `TerrainFromPoints`, `TerrainFromHeightmap`, `Terrain` (flat).
- A pad: a closed curve at the pad's height, then `TerrainFlatten Transition=Slope Slope=30`.
- Brushes: `TerrainSculpt`, `TerrainPaint`, `ScatterBrush`; Shift reverses, `[ ]` resize.
- A neighbourhood: `ImportOSM`, grown by storeys, on five layers; it reads local files only.
::

**Try it**: draw three contours (0, 5 and 10 m) and make a terrain; cut a pad 20 × 15 m at 5 m into the middle of the slope with `Slope=20`; then put a 12 m high box on the pad.
