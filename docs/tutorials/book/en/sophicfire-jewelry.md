---
book: Sophicfire Guide
chapter: 25
title: Jewelry: rings, stones and settings
kicker: Make the parts one at a time, then a whole piece in one step
---

::lead
Jewellery is measured in millimetres, its parts are small and its rules are many: a ring size comes from a standard table, a cut stone has its trade proportions, a prong or a bezel wall has a thickness below which it will not cast. The Jewelry tab writes those rules into its commands. Give it a size and it draws the inside of the ring; give it a cut and a width and it makes the stone and works out its carats; give it a stone and it grows prongs, a bezel, or the cutter that sinks the seat. Once you know the parts, `JewelryPiece` makes a whole piece in one step and can make it again at another size.
::

::learn In this chapter
- How the buttons of the Jewelry tab are grouped
- `Gem`: twelve cuts, sizes and carats
- Settings: `Prongs`, `Bezel`, and `GemCutter` for the seat
- A ring from its parts: `RingSize`, `RingShank`, `GemsOnCurve`
- `JewelryPiece` for a whole piece, `Edit` to change its size; `JewelryStyle` for a period or a craft
- A name pendant and a clasp: `NamePendant`, `Clasp`
::

::hero jewelry/hero.png
The two rings this chapter gets you to: a halo ring on the left (a 6.5 mm round diamond ringed by small stones) and a four-prong solitaire on the right. Each is one line of `JewelryPiece`.
::

## The Jewelry tab

::fig {lang}/jewelry/jewelry_tab.png frame
The Jewelry tab comes after Bricks. The menu bar has a Jewelry menu with the same commands.
::

::step
The wide button at the left, Jewelry Styles (`JewelryStyle`), opens the Jewelry window, where you choose a type and a style by picture. The other buttons, left to right, fall into four groups:

- **Rings**: `RingSize` (draws the inside circle), `RingShank`
- **Stones**: `Gem` (one stone), `GemOnSurface` (stones clicked onto a face), `GemsOnCurve` (a row along a curve), `Pave` (a face covered in small stones)
- **Settings and checks**: `Prongs`, `Bezel`, `GemCutter` (the cutter for a seat), `GemReport` (a list of the stones), `MetalWeight`
- **Whole pieces**: `JewelryPiece`, `Chain`, `Clasp`, `NamePendant`, `NameRing`
::

::tip Millimetres
The jewellery commands work in millimetres. In a file in other units the lengths are converted and the command line says so. Every example here is in a default millimetre file.
::

## Stones: twelve cuts

::hero jewelry/cuts.png
One command, twelve cuts: round, oval, pear, marquise, heart, princess, cushion, Asscher, emerald, radiant, baguette, trillion.
::

::step
`Gem` puts a stone on the construction plane, table up. Click where it goes, or type the point:

```
Gem Cut=Round Size=5 0,0,0
Gem Cut=Oval Size=4 Length=6 9,0,0
```

`Size` is the width and `Length` the length (round and square cuts only use `Size`). The command line answers with the cut, the size, the proportions and the weight, for example:

```
Round 5 x 5 mm ... Diamond: 0.498 ct
```
::

::step
Options change the proportions, each a share of the width: `Table` (the flat top), `Crown` (its height), `Girdle` (the thickness at the widest point), `Pavilion` (the depth below). `Stone=` changes the material, and the carats follow its density.

`Size`, `Length` and the proportions are remembered for next time; give `Cut` every time.
::

## Settings: prongs, bezel, seat

::pair
jewelry/prongs.png | `Prongs`: four round prongs holding a 6 mm stone
jewelry/bezel.png | `Bezel`: a collar round the stone, its rim leaning in to hold it
::

::step jewelry/prongs.png
Make a stone, select it, then run:

```
Gem Cut=Round Size=6 0,0,0
Prongs Count=4 Diameter=0.8
```

The prongs are spread evenly round the girdle and rise a little past the table. `Shape=Claw` or `V` changes their shape; `Count=6` makes six.
::

::step jewelry/bezel.png
A bezel also starts from a selected stone:

```
Bezel Thickness=0.6 Lip=0.25
```

`Thickness` is the wall; `Lip` is how far its top edge leans in over the stone.
::

::step jewelry/cutter.png
To sink a stone into metal you first cut a seat for it. `GemCutter` makes a cutter for each selected stone: a clear space above the table, the stone itself plus a small clearance, and a hole below (for light, and for cleaning). Here the cutter is lifted so you can see its shape.
::

::step jewelry/seat.png
With the cutter back in place, select the plate and the cutter and run `BooleanDifference`: the seat is cut. The stone is lifted only to show the seat; put back, it sits in it.
::

## A ring from its parts

::hero jewelry/gems_on_curve.png
A US 7 D-profile band with five 2 mm stones along its top. Three commands.
::

::step jewelry/ringsize.png
A ring is easier to draw standing up, so turn the construction plane to the Right view first, then draw the size:

```
CPlane World Right
RingSize Standard=US Size=7 0,0,0
```

What you get is the inside of the ring; the command line says `US 7: inside diameter 17.32 mm`. `Standard=` takes US, EU, UK, JP, HK or CN, or you can give the inside diameter itself.
::

::step jewelry/shank.png
Select the circle and make the band:

```
RingShank Profile=D Width=3 Thickness=2
```

`Profile` is the band's section: D, flat, round, knife edge, square, or a curve of your own (`Curve`). The band keeps a history link to its circle: run `RingSize` again on the circle for another size and the band follows.
::

::step
Draw an arc over the top of the band and line stones along it:

```
Arc 0,0,0 -5.33,9.23,0 -60
GemsOnCurve Cut=Round Size=2 Gap=0.2
```

The stones fill the whole curve, `Gap` apart, tables facing out, standing on the band below. `SizeTo=` grades their size from one end to the other.
::

::tip Measuring
- `MetalWeight Metal=18KY` weighs the selected solids in that metal; `AllMetals=Yes` lists every metal at once.
- `GemReport` lists every stone by cut and size, with counts and carats; `CSV=path` saves the table.
::

## A whole piece in one step

::pair
jewelry/solitaire.png | `JewelryPiece Type=solitaire`: US 7, a 6.5 mm centre stone, 18K yellow gold
jewelry/solitaire_edit.png | Selected, then `JewelryPiece Edit RingSize=US:9 Centre=8`: the same piece made again at US 9 with an 8 mm stone
::

::step jewelry/solitaire.png
One line makes a whole piece:

```
JewelryPiece Type=solitaire RingSize=US:7 Centre=6.5 Metal=18KY
```

The answer gives the size, the number of parts, the grams of metal and the carats, whether the piece meets the few criteria that make it read as its type (one stone only, the stone standing high, at least four prongs …), and any walls too thin to cast well.

Every part is an object of its own, named for what it is (for example `Jewel/…/prong`); the whole piece is one undo step.
::

::step jewelry/solitaire_edit.png
Select the whole piece and give `Edit` the values to change; it is made again in place:

```
JewelryPiece Edit RingSize=US:9 Centre=8
```

`Read` reads its values back. `Sizes=US:5,US:6,US:7` makes a set at several sizes side by side. `JewelryPiece List` names every type: rings, pendants, earrings, bracelets, a brooch.
::

::step jewelry/halo.png
Another type is another piece:

```
JewelryPiece Type=halo RingSize=US:7 Centre=6.5 Metal=18KW
```
::

::step jewelry/art_deco.png
`JewelryStyle` works in a period or craft style: Art Deco, Art Nouveau, Edwardian, filigree, granulation …

```
JewelryStyle Style=art-deco Piece=Pendant
```

This Art Deco pendant has a stepped plate, lines of small baguettes and an emerald-cut centre. `JewelryPiece Style=art-deco` adds the same style's moves to a whole piece.
::

::fig {lang}/jewelry/jewelry_window.png frame
`JewelryStyle` typed alone opens the Jewelry window: tick types and styles on the left (up to eight), compare their ready-made pictures side by side, read the one you pick, then build it into the model. Looking changes nothing in the model.
::

## Names and clasps

::pair
jewelry/name_pendant.png | `NamePendant Text="Mira"`: joined script letters grown into one piece, a loop at each end
jewelry/clasp.png | `Clasp Type=Toggle State=Open`: a toggle clasp, shown open
::

::step jewelry/name_pendant.png
```
NamePendant Scale=Jewelry Text="Mira" Hand=Script Backing=Joined
```

The strokes are checked: a stroke too thin, a small counter that would fill in, a gap that would close up, each is said with where and by how much. `Backing=Bar` stands the letters on a bar, `Plate` raises them on a plate. `NameRing` engraves the letters into a band, or raises them on it.
::

::step jewelry/clasp.png
```
Clasp Scale=Jewelry Type=Toggle State=Open
```

A clasp is sized by the chain it closes: select a chain made by `Chain` first and the clasp and its mate go on its two ends. `Type` is Lobster, SpringRing, Toggle or Box.
::

::ai Letting AI do it
An AI client runs the same lines with `run_command`. `get_guide topic=jewelry` is the jewellery method written for AI; `describe_command JewelryPiece` gives every option. Afterwards `check checks=["style_fit"] style=solitaire kind=jewelry` measures whether the piece reads as its type, and the check `jewelry_ready` whether it will cast.
::

::recap Recap
- Parts: `RingSize` → `RingShank` → `Gem` / `GemsOnCurve` → `Prongs` / `Bezel` → `GemCutter` for the seat.
- Whole pieces: `JewelryPiece Type=... RingSize=... Centre=... Metal=...`; `Edit` remakes it in place, `Read` reads it back.
- Styles: `JewelryStyle Style=...`; typed alone it opens the Jewelry window.
- Measuring: `MetalWeight` for grams, `GemReport` for the stones.
::

**Try it**: make a three-stone ring (`Type=three-stone`), US 6, a 6 mm centre stone, in platinum (`Metal=Pt950`). Then `Edit` it to US 8 and see in the answer how many grams of metal it gained.
