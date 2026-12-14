---
book: Sophicfire Guide
chapter: 29
title: Architecture: masses, floors, components, styles, structure
kicker: Start from a block and grow it into a building one step at a time
---

::lead
A scheme starts with its mass: how big, how tall, whether it leans or twists. Once the mass is settled you cut floors, open windows, put on a roof, choose a style and see how it might stand up. Sophicfire makes these steps into a few commands: `MassForm` for the mass, `FloorsFromMass` for floors, `BuildingFromMass` for a building with slabs, walls and windows in one go, `ArchStyle` for a style, `StructureLayout` for the structure. Every result is ordinary NURBS geometry you can go on editing by hand.
::

::learn In this chapter
- `MassForm`: lean, twist, taper … operations written in order
- `FloorsFromMass`: floors and their areas
- `BuildingFromMass`: a mass into a building in one step
- Component types with `ComponentType`: the data behind windows, doors, louvres and stairs
- `ArchStyle` and `ArchStyleSheet`: building in a style, and styles side by side
- Structure: `StructureSuggest`, `StructureLayout`, `StructureFunicular`
::

::hero arch/hero.png
On the left a box after `ArchStyle Style=modernist`: pilotis and ribbon windows. On the right a mass leaning 12° to the east, made by `BuildingFromMass` into an office block with a curtain wall; its walls are the mass's own sloped faces.
::

## Four steps

::fig {lang}/diagram_arch_steps.svg
Mass → floors → building → style. Each step works on the one before; red is what the step adds.
::

::step
The commands are in Sketch > Architecture Objects: Mass Form, Floors From Mass, Building From Mass. `ArchStyle` has no menu item: type it, or click "Architectural style" in the Architecture Tools window on the AI row.

The numbers in this chapter are millimetres (a new file's units): 30000 is 30 m.
::

## The mass: MassForm

::pair
arch/lean_mass.png | `lean=12,toward=E,from=3`: leaning 12° to the east from the third storey up
arch/twist_mass.png | `twist=60;taper=0.7`: 90 m tall, twisted 60°, narrowed to 0.7 at the top
::

::step arch/lean_mass.png
Draw the plan (a closed curve), select it and run:

```
Rectangle 0,0,0 30000,18000,0
MassForm Ops=lean=12,toward=E,from=3 Height=31500 StoreyHeight=3500 DeleteInput=Yes
```

`Ops` is a list of operations done in order, separated by semicolons. A lean's walls are true sloped planes; `from=3` starts the lean at the third storey, so the two below stand upright.
::

::step arch/twist_mass.png
```
Rectangle 0,0,0 24000,24000,0
MassForm Ops=twist=60;taper=0.7 Height=90000 DeleteInput=Yes
```

The answer:

```
twist 60° over 90 m (2.308° a storey)
```

A twist's sides are ruled surfaces passing exactly through every section.

The other operations: `taper`, `pyramid` (to a point), `bend`, `ramp` and `pull` (a sloped roof cut; 1:12 or flatter is said to be walkable), `pixel` (cells cut and removed, pushed or slid by rules), `stack` (turned boxes piled up), `path` (the plan as a band along a curve). `Form=` adds a form on top of the result (flow, shell, crumple …).
::

## Floors: FloorsFromMass

::step arch/floors.png
Select a mass (any closed solid will do):

```
Box 0,0,0 30000,20000,0 40000
FloorsFromMass Levels=New First=4500 Typical=3600
```

A 4.5 m ground storey and 3.6 m above: 11 slabs. The answer lists each level with its height, area and perimeter:

```
11 slabs on 11 levels, 6600.0 m2 counted
```

Areas are cut 1.2 m above each floor, so leaning and tapering masses are measured correctly.
::

## The building: BuildingFromMass

::hero arch/lean_building.png
The same leaning mass after `BuildingFromMass`: 10 storeys, 5400 m²; the sloping facade is one curtain wall of 1216 panels, every one flat.
::

::step
Select the mass and run:

```
BuildingFromMass Structure=None
```

The slabs follow the mass's true sections; the walls are the mass's own surface (sloped where it slopes, twisted where it twists, curved where it curves); windows are laid out along each facade's length and height. The answer gives the storeys, the area, the part with under 2.2 m clear, and how many curtain-wall panels are flat or need cold bending. The mass is hidden; `Show` it to edit, and the building is made again (`Live=Yes`).

Useful options: `Function=` (office, residential …), `Window=` (curtain, ribbon, punched …), `Walls=Upright` (each storey an upright prism), `Structure=Auto` (columns as well).
::

::tip Only floors
`FloorsFromMass` only cuts slabs and counts area. It is much quicker than `BuildingFromMass`, which makes it the one to use while you keep changing the mass early on.
::

## Components: ComponentType

::step
Windows, doors, openings, frames, louvres, grilles, screens and stairs are data in Sophicfire (component types), shared by the Sketch tools, the architecture objects (`ArchDoor`, `ArchWindow`) and `BuildingFromMass`:

```
ComponentType List=Yes
ComponentType Describe=arch-window
ComponentType Edit=arch-window FrameWidth=80
```

`Edit` changes the type in this file (the library stays as it is), and every window of that type is made again in the same undo step; the answer says how many. `Duplicate=` copies a type under a new id, `Reset=` goes back to the library's.
::

## Styles: ArchStyle

::pair
arch/modernist.png | `ArchStyle Style=modernist`: pilotis, ribbon windows, a flat roof
arch/classical.png | `ArchStyle Style=classical`: plinth, colonnade, cornice, a three-part facade
::

::step arch/modernist.png
Select one mass or several:

```
Box 0,0,0 24000,14000,0 12000
ArchStyle Style=modernist
```

The style sets storey heights, bays, windows, the roof, a three-part facade, pilotis, colonnades, the plinth and the colours. The pieces go onto the Building::* layers (slabs, glass, frames, walls, roof …); the masses are hidden.
::

::step arch/classical.png
The style library has more than two hundred styles: historical styles, regional traditions, modern movements, and styles named for architects (`tadao-ando`, `toyo-ito` …). `ArchStyle List=Yes` lists them all; `Describe=modernist` tells a style's features and representative works; `Mix=` blends two by weight (say `classical:0.6` with `modernist:0.4`).
::

::step arch/style_sheet.png
The same mass in several styles side by side:

```
ArchStyleSheet Styles=classical,modernist,chinese-courtyard,beaux-arts Export=styles.png
```

The comparison is a picture only, nothing is added to the model; choose one and make it with `ArchStyle Style=`.
::

::fig {lang}/arch/arch_window.png frame
Architecture Tools on the AI row opens this window: tools for buildings, sites, structures and facades, landscape. Each card either opens an example in the node editor (its sliders and the handles in the views change it) or starts a command or window.
::

## Structure

::hero arch/structure.png
A dome of 36 m span with `StructureLayout System=steel_gridshell`: a 2.2 m triangular grid, 515 nodes, 964 flat panels.
::

::step
The three structure commands are in the Analyze menu. All of them are concept-stage estimates, to be confirmed by a structural engineer:

- `StructureSuggest` reads the form (dome, saddle, vault, flat), finds its supports and largest span, and ranks candidate structural systems with reasons.
- `StructureLayout System=...` draws the members of one system (primary, secondary and supports on their own layers), with rule-of-thumb member depths and checks: span, rise to span, grid size, longest piece, and whether the glass panels are flat.
- `StructureFunicular` finds the compression-only form on the same supports and colours how far your form is from it: close means a thin shell can work, far means it is bending.

`CurvatureLines` draws a surface's principal curvature lines: a grid along them gives flatter panels.
::

::ai Letting AI do it
For a curved, leaning or twisted building an AI client makes the mass and the building in one call: `intent op=mass say="..." size=[w,d] height= building=true`, with the checks in its answer. `get_guide topic=architecture` and `topic=curved_buildings` are the methods written for AI; `describe_style` and `find_styles` look up styles.
::

::recap Recap
- Mass: `MassForm Ops=...`, operations in order, separated by semicolons.
- Floors: `FloorsFromMass`; the building: `BuildingFromMass`, its walls the mass's own surface.
- Components: `ComponentType Edit=`, and everything of that type follows.
- Styles: `ArchStyle Style=`; comparisons: `ArchStyleSheet Styles=`.
- Structure: `StructureSuggest` → `StructureLayout` → `StructureFunicular`, for the concept stage.
::

**Try it**: draw a 40 × 20 m rectangle and run `MassForm Ops=twist=45 Height=60000`; run `FloorsFromMass` on it and read the total area; undo, then run `BuildingFromMass` and see in the answer how many curtain-wall panels need cold bending.
