---
book: Sophicfire Guide
chapter: 27
title: Scale Tools: one set of tools, four scales
kicker: The same move on a ring, a product, a sculpture or a building, only the numbers differ
---

::lead
Setting a row of small stones round the edge of a ring and setting a row of round windows along a line on a facade are the same job; prongs for a gem and spider fittings for a glass wall are the same job too. Only the numbers change: a 2 mm stone, a 1 m window; a 0.7 mm prong, a 60 mm arm. The fourteen commands of the Scale Tools tab keep the move and the numbers apart. The move is the command; the numbers are defaults that come from the scale (`Scale=`), and you can change any of them.
::

::learn In this chapter
- What `Scale=` is, and how `Auto` picks a scale
- Placing: `PlaceAlong`, `Pack`, `Hold`, `CutFor`
- Surfaces: `Ornament`, `TextOn`, `Dome`, `Lattice`, `Relief`
- Size, balance and making: `ScaleKeep`, `ScaleTo`, `Balance`, `Hinge`, `MakeReady`
::

::hero scale/lattice_arch.png
A 3 × 2 m facade screen: `Lattice Scale=Architecture Pattern=Hex`. The same command with `Scale=Jewelry` gives a pierced gold plate 30 × 20 mm.
::

## The Scale Tools tab

::fig {lang}/scale/scale_tab.png frame
The Scale Tools tab comes after Jewelry. Tools > Scale Tools in the menu has the same fourteen items.
::

::step
Left to right:

- **Placing**: `PlaceAlong` (along curves), `Pack` (covering a surface), `Hold` (prongs, a bezel, a basket, a seat), `CutFor` (openings for what you placed)
- **Size**: `ScaleKeep` (resize while some parts keep their size), `ScaleTo` (to a weight, volume, area, footprint or length), `Balance` (the centre of mass, and whether it stands)
- **Surfaces**: `Ornament` (a motif along a curve), `Relief` (a picture as relief), `Lattice` (honeycomb or Voronoi openings), `TextOn` (letters following a surface), `Dome`
- **Assembly and making**: `Hinge`, `MakeReady` (ready to print, cast or cut)
::

## Scale: Scale=

::pair
scale/lattice_jewelry.png | `Scale=Jewelry`: 2.5 mm cells, 0.6 mm bars, 0.8 mm thick
scale/lattice_arch.png | `Scale=Architecture`: 0.5 m cells, a 60 mm frame, 50 mm thick
::

::step scale/lattice_jewelry.png
Every command takes a `Scale=` option: Auto, Jewelry, Product, Sculpture or Architecture. It decides only the **default numbers**, never the method:

```
Rectangle 0,0,0 30,20
Lattice Scale=Jewelry Pattern=Voronoi
```

`Auto` picks from the size of what you selected and the file's units: under 80 mm is jewellery, under 1.5 m a product, anything bigger in a metre file architecture, and the rest up to 12 m sculpture. The scale chosen is remembered.
::

::step scale/lattice_arch.png
The same command at another scale, on a 3000 × 2000 rectangle:

```
Rectangle 0,0,0 3000,2000
Lattice Scale=Architecture Pattern=Hex
```

The answer:

```
1 lattice (Hex, 37 openings, cell 500 mm,
frame 60 mm, 50 mm thick)
```

For other numbers just write them: `Cell=300 Frame=40`. The number options start from the scale's defaults on every run, so give the ones you want each time.
::

::tip Where the numbers come from
Each scale's defaults are in `data/scales.json`: the material, the thinnest wall, clearances, prong sizes, letter heights … The answer always says which scale it used.
::

## Placing things

::hero scale/place_jewelry.png
`PlaceAlong` set 27 stones of 2 mm round a circle of radius 10 mm.
::

::step
Select the curve and run:

```
Circle 0,0,0 10
PlaceAlong Scale=Jewelry Size=2 Gap=0.3
```

The piece can be the scale's own (a round stone for jewellery, a disc for products and buildings, a dome for sculpture) or any object or block you pick (`Piece=Pick`). `SizeTo=` grades the sizes, `At=Crossings` puts pieces where the curves cross (a grid shell's nodes), `Avoid=Pick` keeps clear of doors and windows.
::

::step scale/hold.png
`Hold` makes the fixings for what you placed. On a glass panel 1.5 m square and 12 mm thick:

```
Box 0,0,0 1500,1500,0 12
Hold Scale=Architecture Style=Prongs
```

At the architectural scale the "prongs" are four 60 mm spider fittings. `Style=Bezel` makes a surround, `Basket` prongs and a rail, `Seat` a floor with a low rim.
::

::step
Two more:

- `Pack` covers a surface, polysurface, SubD or mesh with pieces, filling the room with smaller ones (pavé on a ring, vent holes on a product shell, scales on a sculpture, discs on a facade). Select a field (`AddField`) with it and the sizes follow the field.
- `CutFor` makes openings for the pieces, with the scale's clearance. For a door at the architectural scale it is the opening through the wall with a 15 mm joint all round; `Cut=Pick` takes it out of the solids you pick at once.
::

## Surfaces

::pair
scale/ornament.png | `Ornament Scale=Jewelry`: 0.5 mm milgrain round the edge of a ring
scale/text_on.png | `TextOn Scale=Jewelry Text="MIRA" Height=5`: letters raised 0.5 mm
::

::step scale/ornament.png
`Ornament` repeats a motif along curves, a whole number of times so it fits:

```
Circle 0,0,0 9
Ornament Scale=Jewelry
```

`Motif=` changes it: `Milgrain`, `Rope`, `Beads`, `Moulding`, `EggDart`, `Dentil`, `Band`, or `Pick` for a piece of your own.
::

::step scale/text_on.png
`TextOn` lays letters on a surface, then grows them into solids:

```
Box 0,0,0 30,10,0 2
TextOn Scale=Jewelry Text="MIRA" Height=5
```

Select the solid first, then give the point the text is centred on (here typed as `15,5,2`, the middle of the top). `Mode=Engraved` cuts them in instead; `Join=No` leaves them as separate solids.
::

::step scale/dome_jewelry.png
`Dome` raises a dome on closed planar curves; every ring is the base scaled, so the surface is exact NURBS:

```
Circle 0,0,0 10
Dome Scale=Jewelry
```

`Profile` is `Round`, `Low`, `Pointed`, `Onion`, or `Pick` for a profile you drew; `Shell` is the wall, 0 for solid.
::

::tip A picture as relief
`Relief Image=Waves` lays a picture (the built-in hammered, waves, weave, scales or dots, or a picture file of yours) over a surface as relief, its depth and tile size from the scale; `Output=Curves` traces only the picture's outlines.
::

## Size, balance and making

::pair
scale/keep_before.png | A 10 mm cube with a small part on top
scale/keep_after.png | `ScaleKeep Factor=2`: the cube twice the size, the small part as it was, sitting on the new top
::

::step scale/keep_after.png
Select both, run `ScaleKeep`, pick the part that keeps its size, press Return:

```
ScaleKeep Scale=Product Factor=2
```

A ring resized with its setting unchanged (`RingSize=US:9`), a building made bigger in plan with its storey and door heights kept: the same command. Parts it recognises by name (stones, prongs, screws, doors, stairs …) are kept without being picked.
::

::step scale/balance.png
`Balance` finds the centre of mass of the selected solids. It weighs them in the scale's material (18K gold, ABS, bronze, concrete), marks the centre, the plumb line and the outline of the support, and says whether it stands and at what angle it tips:

```
Box 0,0,0 100,100,0 300
Balance Scale=Product Mode=Stand
```

The answer:

```
It stands ... it tips over past 18.4 degrees
```

`Mode=Hang` says how far a hanging piece swings (a pendant).
::

::step scale/hinge.png
`Hinge` makes a hinge between two parts: the axis goes where they come nearest, the knuckles alternate between the two parts, a pin hole is bored and a pin added. Here the lid is opened 40°:

```
Box 0,0,0 60,40,0 20
Box 0,0,20.5 60,40,20.5 8
Hinge Scale=Product Open=40
```

Select the part that stays first, then the part that turns.
::

::step
The last two:

- `ScaleTo Target=Weight Value=10` scales to a weight (or a volume, area, footprint or length).
- `MakeReady` gets things ready to be made at their scale: for jewellery a resin print bed and a wax casting tree; for a product a print bed with supports; for sculpture parts cut, hollowed and gated for casting; for architecture a 1:200 print and its flat parts nested on laser-cutting boards. The answer is a report.
::

::ai Letting AI do it
These commands work through `run_command` like any other, and the node editor has nodes of the same names (`scale.to`, `cut.for` …). When you give an AI a task, name the scale ("a product-scale …") rather than a list of numbers: the AI writes `Scale=Product` and Sophicfire supplies the numbers.
::

::recap Recap
- `Scale=` only supplies default numbers; the method stays. `Auto` picks by size and units.
- Placing: `PlaceAlong`, `Pack`; holding: `Hold`; openings: `CutFor`.
- Surfaces: `Ornament`, `TextOn`, `Dome`, `Lattice`, `Relief`.
- Size and making: `ScaleKeep`, `ScaleTo`, `Balance`, `Hinge`, `MakeReady`.
::

**Try it**: draw a 30 × 20 mm rectangle and make `Lattice Scale=Jewelry` on it; then run the same command with `Scale=Product` on a 120 × 80 mm rectangle, and compare the cell and bar sizes in the two answers.
