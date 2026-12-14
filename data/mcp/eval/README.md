# DNURBS AI eval: tasks and checker

A fixed library of modelling tasks with expected results, and a checker that reads the finished model, so each batch of
work gets a real score for how well an AI client can model with DNURBS through MCP (batch 30B,
`docs/commands/ai_native_schema.md`, pillar 5 of `docs/AI原生路线.md`).

## What is here

- `tasks/*.json`: one task per file (about 220). Ids `b27_*` are the 20 tasks of the batch 27/28 self-tests, `b29_*`
  the 20 of batch 29, `n_*` new ones (batch 30), `h_*` the harder ones of batch 31D (several steps, sizes that depend on
  each other, editing a model the AI must first read, constrained layouts, results worth checking before handing in),
  `o_*` the 40 open ones of batch 32D (design judgement, assemblies with clearances and fits, reading a dozen-part model
  and changing it; judged by conditions, not one shape), `i_*` the 30 of batch 33D phrased as intents (what the user
wants done to a part or a layout, not which commands: "four M5 counterbored holes 8 from the edges", "a 0.5 gap between
the two parts", "drop them onto the table"; their reference builds use existing commands, never the `intent` tool), `a_*` architecture: 52 of batch 33E, one of 34B and 40 harder ones of batch 34F (curved,
  hard-surface, organic and parametric design judged by surface numbers: "Batch 34" below), and 21 change tasks `a_chg_*`
  of card 35D (a plan built by the setup, then changed by one designer's sentence: "Card 35D" below), and image tasks
  `im_*` of card 35L-D (build from a picture of one of DNURBS's own models after a layered plan, some then changed:
  "Card 35L-D" below; the pictures are in `images/`). Categories: parts, architecture, product, subd, mesh, drawings,
  nodes, editing, organising, files, curves_surfaces, sdf, image.
- `tools/eval/check.py`: judges a model against a task.
- `tools/eval/reference.py`: builds a task's reference answer in a fresh test instance, only through `DNURBS --mcp`,
  and judges it (this is how every expected answer was found, not guessed); also starts an instance for a run.
- `tools/eval/well_formed.py`: ctest `eval_tasks`; every task file is well formed and the judge works.

## A task file

| key | meaning |
|---|---|
| `id`, `category`, `source` | name (= file name), category, where the task came from |
| `prompt` | the only words the AI client is given (`{OUT}` stands for a scratch folder in file tasks) |
| `setup` | steps run before the AI starts, when the task edits an existing model |
| `permission` | the MCP permission for the run (`Modeling` unless it says `Full`) |
| `forbidden_tools` | MCP tools the AI must not use (`run_script` everywhere); the history shows if one was used |
| `required_tools` | MCP tools the AI must use (`nodes` for "with nodes" tasks); judged from the history the same way |
| `expect` | what the model must hold at the end (below) |
| `judgement` | true when the task leaves room for choice; its checks are looser |
| `reference` | one correct build, as MCP calls (a string is a `run_command`) |
| `wrong` | for some tasks, a plausible wrong build the checker must fail |
| `reference_plain` | card 35D change tasks: the change made with plain commands instead of intents (`reference.py --plain`) |
| `aspect` | card 35D change tasks: space, circulation, scale, solid_void, order, composition or orientation |

`expect` may hold: `count` (objects), `kinds` (count per kind; `curve`, `dimension`, `text` are groups), `bbox` (the
whole model's box, optionally of one kind), `objects` (requirements each met by its own objects: `kind`, `count`,
`closed`, `min` / `max` / `size` with `tol`, `*_range` per axis, `volume`, `area`, `length`, `faces`, `layer`,
`hidden`, `locked`, `text`, `value` (a dimension's), `center` (of the object's box) ...), `layers` (objects on a layer,
locked, visible), `files` (written files), and `ignore_kinds` (construction curves and points that are not judged).

Batch 31D judges positions and size relations, not only boxes:

- `has_faces` in an object requirement: a list of face requirements a polysurface must meet, each with `type` (plane,
  cylinder, cone ...), `radius`, `axis` / `normal` (either sign), `fillet`, `area`, `min` / `max` / `size` / `center` of
  the face's box (null: any), `tol` (default 0.05) and `count` (default at least 1; `[0, 0]` for none). Neighbouring
  round faces of the same radius and axis count as one (a hole split at its seam is one hole). So "a hole of diameter 6.8
  at 50,35" is `{"type": "cylinder", "radius": {"value": 3.4, "tol": 0.01}, "axis": [0, 0, 1], "center": [50, 35, null]}`.
  `ring` on a face requirement: the matched faces' centres lie on a circle (`center`, `radius`, `even`, `first_angle`).
- `patterns` in `expect`: objects meeting a requirement lie on a circle, evenly (six stools round a table, whatever
  angle the first is at): `{"objects": {...}, "count": 6, "ring": {"center": [0, 0, null], "radius": 900, "even": true}}`.
- The snapshot reads each polysurface's face list (control channel `faces`, as `list_faces` gives it) for this; models
  saved before batch 31D have none, and a face requirement on them says so. A number is exact, `[lo, hi]` a range (null for
open), `{"value": v, "tol": t}` or `{"value": v, "rel": r}` a value with an allowance.

Batch 32D judges open tasks by conditions (decision 5 of `docs/commands/ai_native_features.md`): any shape that meets
them passes.

- In an object requirement: `size_sorted_range` (the box's sizes smallest first, each in its range: whichever way the
  object lies), `min_wall` (the thinnest wall, a range) and `printable` (true / false), both measured with the control
  channel's `check` (the MCP check tool's own measure) when the model is read; `pattern`, `pattern_scale`,
  `pattern_angle_degrees` of a hatch (get_object's). In a face requirement: `min_range`, `max_range`, `size_range`,
  `center_range`, `size_sorted_range`.
- `each` in `expect`: `[{"of": requirement, "must": requirement, "count": range}]`: every object meeting `of` meets
  `must` (and there are `count` of them).
- `gaps` in `expect`: `[{"a": requirement, "b": requirement, "distance": range, "state": "touch" | "clear" |
  "intersect" | a list, "count": range}]`: how many pairs (one object meeting a, another meeting b) have that
  clearance (`check`'s nearest distance and state).
- `no_overlap` in `expect`: `true` or `{"of": requirement, "volume": v}`: no two closed objects overlap by more than v
  (default 0.001; touching is fine).
- `aisles` in `expect` (batch 33): `[{"of": requirement, "axis": "x" | "y", "within": [lo, hi], "width": range}]`: a clear
  band runs along `axis` (no object meeting `of` reaches into it), `width` wide across and inside `within` on the other
  axis; every object meeting `of` lies long side across it and has a short side on a band's edge (parking bays on a
  driving aisle). Read from the objects' boxes.
- `row` in a face requirement (batch 33): the matched features' centres lie in a straight row, `spacing` apart from one
  to the next (`{"spacing": {"value": 25, "tol": 0.05}, "axis": "x"}`; `axis` optional, `tol` how far off the line a
  centre may be): a row of holes respaced 20 to 25.
- `inset` in a face requirement (batch 33): each matched feature's centre lies `x` from the nearer X side of its
  object's box and `y` from the nearer Y side (`z` likewise), each a range: corner holes "8 from the edges", whatever
  the plate's size.
- `required_tools` / `forbidden_tools` know `intent` (batch 33's intent tool: its history lines start `[AI] intent`).
- These are measured only for tasks that use them (`evallib.measure`), so old tasks are read and judged as before. The
  snapshot keeps the numbers (`wall_min`, `printable` on each object, `pairs`), so `check.py --all` judges saved models
  again without DNURBS.

## Architecture (batch 33E)

Tasks `a_*` (52, category architecture) ask for architectural design, not single elements: rooms by a brief, levels,
human scale, orientation and daylight, circulation, facades, roofs, free-form envelopes, hard-surface and organic massing,
parametric (node) design, and styles after published principles (never a copy of a particular building). Their checks live
in `tools/eval/evallib_arch.py` (hooked into `evallib.py` at four places) and are self-tested in `well_formed.py`
(`check_judge_arch`).

DNURBS has no wall, room or opening objects yet (batch 34), so the prompts say how to model them, and the checks read them so:

- **A room** is a closed solid named `Room <name>` filling its clear floor area from floor to ceiling (requirement
  `{"name_matches": "^room\\b"}`). **A wall** is any solid; **an opening** is a rectangular hole through it, found from its
  faces: a level face looking down (the head) between two upright jamb faces reaching down from its ends; a level face
  looking up under it is its sill, none means a door cut from the floor. Each opening has width, height, sill, head, the
  way through (X or Y), and, between rooms, the rooms on either side (their box faces on its two ends, within `tol`, 50).
- **Compass:** +Y is north, +X east. An opening looks to the side away from the building's middle (`openings`, `wwr`,
  `shading`) or away from the room it serves (`room_openings`, `cross_vent`).
- **Read by DNURBS (card 35C, docs/commands/arch_objects_semantics.md):** the recognition and the checks `openings`, `wwr`,
  `room_openings`, `cross_vent`, `reach`, `adjacent`, `storeys`, `steps`, `shading`, `grid` and `stacked` are DNURBS's own
  (core/ArchRecognize, core/ArchSemantics, MCP's `read_building`): when the model is read the judge asks the control
  channel's `building` request for each check (the objects picked by the check's filters) and keeps the answers in the
  snapshot (`snap["building"]`, and each polysurface's openings as `o["openings"]`, which `openings_count` reads). The
  Python readings in `evallib_arch.py` are kept only for snapshots saved before card 35C and for `well_formed.py`'s made-up
  objects. `overhang`, `trend`, `twist`, `spread` and `change` stay in Python (box sums and parametric series, not
  building semantics).

In an object requirement (any object, also inside `each`, `gaps` ...):

| key | meaning |
|---|---|
| `plan_area` | m2: a closed solid's volume over its height (else its box) |
| `plan_short`, `plan_long`, `plan_aspect`, `plan_fill` | the plan box's short and long side, long / short, plan area / box area (an ellipse 0.785) |
| `slenderness` | height over the plan's short side (a column's height in diameters) |
| `module` | `{"size": 910, "tol": 1}`: both plan sides whole multiples of the module |
| `kinks` | sharp edges that are not level (upright or sloping creases); measured from `edges` only for tasks that ask |
| `naked_edges`, `sharp_edges`, `smooth_edges` | how faces meet along each edge: open (a G0 gap), joined but not tangent (G0), tangent (G1) |
| `curvature_jumps` | tangent edges where the curvature jumps (G1 but not G2): since batch 34F read from each edge's measured `continuity` (list_edges); for edges read before batch 34A guessed as before: a flat face meeting a cylinder, cone, sphere or torus (a circular fillet), or two of those with different radii |
| `creased` | a SubD's creased edges (same) |
| `mean_thickness` | a closed thin shell's 2 x volume / area (SubD too: `check wall` does not measure SubD) |
| `openings_count` | how many openings the object's faces have (to pick the walls) |

In a face requirement: `pitch` (degrees from level), `slope` (rise over run, a ramp's 1:12 is 0.0833), `facing`
(`N`, `S`, `E`, `W`: the face's normal points that way within 30 degrees).

In `expect` (each a list of checks; `walls`, `rooms`, `of`, `a`, `b`, `over`, `under`, `shade` are object requirements):

| key | judges |
|---|---|
| `openings` | `{"walls", "where": {width, height, sill, head, area, door, facing}, "count", "columns", "rows"}`: openings meeting the filter, in how many columns (along the wall) and rows (sill heights) |
| `wwr` | `{"walls", "facing", "ratio", "doors", "depth"}`: window-to-wall ratio of one side: openings' area over the outermost facade faces' area plus the openings (convex plans) |
| `room_openings` | `{"rooms", "walls", "facing", "where", "count", "rooms_count"}`: each room has `count` openings to the outside (no room behind) on that side |
| `cross_vent` | `{"rooms", "walls", "count"}`: rooms with openings to the outside on two opposite sides |
| `reach` | `{"rooms", "walls", "door_width", "exits", "rooms_count"}`: every room walked to from outside through doors (openings from the room's floor) at least `door_width` wide; `exits` doors to the outside |
| `adjacent` | `{"a", "b", "gap", "shared", "each", "count"}`: pairs side by side at the same level, `gap` apart (a wall's thickness; default 0..400) sharing at least `shared` (default 900); `each`: every a has one |
| `storeys` | `{"of", "count", "height", "at"}`: levels of the objects' bottoms (or tops, `at: "max"`), how many, how far apart |
| `steps` | `{"of", "rise", "going", "rule", "risers", "landing", "equal", "together"}`: a stair's treads: equal rises, goings (landings deeper than `landing` left out), 2R + G; `together: true` takes all the objects meeting `of` as one stair (one solid per step, or one joined solid) |
| `overhang` | `{"over", "under", "depth", "sides"}`: how far one group's box reaches past the other's on each side (eaves, cornice, platform) |
| `shading` | `{"walls", "shade", "facing", "summer", "winter", "winter_max"}`: each window on that side has a shade over it keeping the sun at `summer` degrees off the glass down to the sill, and shading at most `winter_max` of it at `winter` degrees |
| `grid` | `{"of", "axis", "at", "lines", "spacing", "spacings", "symmetric", "middle_widest", "about"}`: objects on grid lines (columns, bays, fins, slats) |
| `trend` | `{"of", "value", "from", "corr", "count"}`: rank correlation of a value (`size_x`, `volume`, `plan_area` ...) with the distance from an attractor point |
| `twist` | `{"of", "step", "count"}`: bottom up, each object turned `step` degrees from the one below (from its upright faces) |
| `stacked` | `{"of", "count"}`: every object above the lowest has one directly under it (columns, windows over windows) |
| `spread` | `{"of", "value", "ratio", "each", "count"}`: a value over the objects (panel sizes, slab areas): largest / smallest in `ratio`, each in `each` |
| `change` | `{"a", "b", "value", "ratio", "a_value", "b_value"}`: the same measure of two groups (a model before and after a parameter changed): `count`, `height`, `twist` (degrees turned bottom to top) or the sum of a value; b / a in `ratio` |

## Batch 34

Batch 34 (`docs/commands/ai_freeform.md`) made the four hard aspects of AI modelling readable as numbers: curved (fluid)
architecture, hard surface, organic (SubD) and parametric (nodes). Card 34F added 40 harder tasks, ten in each aspect,
`a_fluid_07`..`16`, `a_hard_06`..`15`, `a_org_05`..`14`, `a_param_07`..`16` (category architecture; their `source` says
batch 34F), judged with batch 34A's measures. Their checks live in `tools/eval/evallib_quality.py` (hooked into
`evallib.py`), are self-tested in `well_formed.py` (`check_judge_quality`) and, like batch 32D's, are measured only for
the tasks that use them and kept in the saved snapshot.

Seams, from each edge's `continuity` in list_edges (batch 34A; edges read before it have none, and then
`curvature_jumps` is guessed from the face types as batch 33E did):

| key (object requirement) | meaning |
|---|---|
| `g2_seams`, `g1_seams`, `g0_seams` | joined edges whose continuity is G2, only G1 (tangent, the curvature jumps), only G0 (a crease or a gap) |
| `curvature_jumps` | now the same as `g1_seams` when the edges say their continuity |

Measured with the control channel's `check` (the MCP check tool's own numbers) for the objects meeting the requirement's
other keys:

| key | meaning |
|---|---|
| `continuity` | `{"G2", "G1", "G0", "gap", "open"}`: counts of `check continuity` (a SubD measured on its NURBS form) |
| `curvature` | `{"shape", "gaussian_sign", "radius_min", "radius_max", "sign_changes", "convex", "concave", "saddle", "single_curved", "flat"}`: the object's combined curvature (shape and sign a word or a list of words; the last five the share of samples) |
| `fairness` | `{"inflections", "variation", "most_in_one_section", "sections"}`: the curvature comb of the iso-curves (`most_in_one_section` is "no ripples") |
| `wall` | `{"min", "max", "mean"}`: `check wall`'s thinnest, thickest and mean wall (a closed SubD too) |
| `draft` | `{"min", "direction"}`: the smallest draft angle against `direction` (default +Z) |
| `face_groups` | `{"name": count}`: a SubD's named face groups (get_object) |
| `extraordinary` | how many extraordinary points a SubD has |
| `genus` | through-holes of a closed object, from its points, edges and faces (a ring: 1) |

In a face requirement: `shape`, `gaussian_sign`, `radius_min` (a free-form face's curvature from list_faces; a fillet's
or an analytic face's radius) and `radius_ends` (a variable fillet's two end radii, either order). A free-form fillet is
`type: fillet` with its `radius` (batch 34A).

In `expect`:

| key | judges |
|---|---|
| `panels` | `{"of", "count", "corners", "side", "warp", "types", "type_tol"}`: panels (each its own object): how many, corners each, every side in range, the largest warp (a quad's corners off their best plane: half the distance between its diagonals), how many types (same sides and diagonals within `type_tol`, default 1) |
| `groove` | `{"of", "axis", "width", "depth", "at", "count"}`: grooves (parting lines, reveals) round a solid across `axis`: a flat wall looking down over one looking up, `width` apart, the floor between them `depth` in from the solid's side |
| `symmetry` | `{"of", "plane", "deviation"}`: `check symmetry` of the objects meeting `of` across the plane (x, y or z) through their middle |
| `graph` | `{"node", "value", "port", "items", "model"}` or `{"nodes"}`: the node graph read when the model is read (`nodes op=state`): a node by its name (else its kind) has a slider value, an output with so many items, as many as the model's objects meeting `model` (the bake follows the graph); `nodes`: how many nodes |

Per-aspect scores: `check.py --all RESULTS --focus` judges only the four aspects' tasks, and every `--all` summary ends
with a table per aspect (fluid `a_fluid_*`, hard `a_hard_*` and `a_facade_04_panels`, organic `a_org_*`, parametric
`a_param_*`): passed, score and average calls for all of them, for the earlier ones (33E, 34B) and for batch 34F's,
and with `--compare` the old results' on the same tasks. The batch 33E baseline and how the batch 34 scoring round is
run are in the card's section 6 ("34F 做完").

## Card 35D: change tasks (build, then change by one sentence)

Tasks `a_chg_*` (category architecture, `source` says card 35D, `docs/commands/arch_objects_semantics.md`) start from a
plan the `setup` builds (architecture objects from batch 35's intents, or plain solids as in 33E), and the prompt asks for
one change as a designer would say it: "make the living room 30 m2 and keep the bedroom", "raise the storey height from
3300 to 3600", "bring the north facade's window-to-wall ratio down to 0.25". Each has an `aspect` (space, circulation,
scale, solid_void, order, composition, orientation). The judge reads what changed **and what must not**, with DNURBS's own
semantics (`tools/eval/evallib_change.py`, hooked into `evallib.py` at two places, self-tested in `well_formed.py`'s
`check_judge_change`):

- The harness reads the building right after the setup (`before`) and again when the model is judged (`after`): the
  control channel's `building` with every section (MCP's `read_building`, include all) plus each architecture object's
  `params` and `facts` (get_object's `arch`). Both are kept in the snapshot, so `check.py --all` judges again without DNURBS.
  `reference.py` reads `before` itself; for a scoring run `reference.py --prepare` writes it to a file named after the
  socket and `check.py` reads it back (or give `check.py --before FILE`).
- A **path** walks the reading: `summary.rooms`, `rooms[Living].area_m2` (rooms are named `Room <name>`; either form
  picks them), `facades[N].wwr`, `levels[Level 2].z`, `rooms[*].area_m2` (every room, by name), `objects[kind=window].params.sill`
  (`[key=value]`, a dotted key), `climate.rooms[Bed].daylight`; `#` at the end counts (`rooms#`, `objects[kind=door]#`).

| key in `expect` | judges |
|---|---|
| `semantics` | `[{"path", "range" \| "is", "label"}]`: every value the path reaches after the change is in range (or is that word / true / false) |
| `unchanged` | `[{"path", "tol", "rel", "except", "same_rows", "label"}]`: reads as after the setup, row by row (`except`: names left out; a row gone or, unless `same_rows` is false, a new row fails) |
| `changed` | `[{"path", "by", "ratio", "to", "label"}]`: moved against the setup: after − before in `by`, after / before in `ratio`, after in `to` |

`reference` makes the change with the architecture intents (`intent` op `set`, `door`, `windows` ...); `reference_plain`
(when natural) with plain commands (`run_command`: `ArchSet`, `ArchDoor`, `Move`, `Box`, `BooleanDifference` ...):
`reference.py TASK --plain` builds it. For a change task `reference.py` prints the change step's calls per tool.
Since the setup is the harness's, the scoring AI's `--calls` are the change step's; `check.py --all` ends with a table
per aspect: passed, score, the AI's average change calls, and the reference and plain builds' calls for comparison.

Not judged (decision 9 of the batch 33 card): whether a design is good looking. What can be measured stands in for "good
space": areas, proportions, adjacency, reach, orientation, ratios, widths, slopes, continuity.

## Card 35L-D: image tasks (build from a reference image, then change it)

Tasks `im_*` (category image, `docs/commands/ai_modeling_logic.md` 35L-0 and 35L-D) give the AI a picture and one known
size: "The image {IMAGES}/im_01_vase.png shows an object ... It is 180 high." The AI must first submit a layered plan
(`plan` with `steps` by level: relations, masses, details, commands) and then build. Some go on with a change step: one
sentence that changes something structural ("give the stool four legs instead of three").

- **The images are DNURBS's own models only** (no web images, no other people's work): each task's `image.from` names
  the library task whose reference build is the original; `tools/eval/image_tasks.py --render TASK` builds it in a test
  instance, hides its construction curves, sets the camera (`image.camera`: from the front right and above, framing the
  model), takes DNURBS's own screenshot of the viewport (scaled to at most 800 wide) and spreads 1200 points over the
  original's surfaces. They are in `images/` (`<id>.png`, `<id>.points.json`); the task keeps the camera and the
  original's numbers (`image.original`: box size, solids, holes through, openings). The original is the answer: the
  reference build is the original's build after its layered plan.
- `{IMAGES}` in a prompt is this `images/` folder (reference.py and check.py put it in).
- **What DNURBS keeps for the judge:** each layered plan as given (the MCP bridge tells the window; control channel
  `logic`, action `read`), with the number of objects the model had then, and each `view_proportions` and
  `reference_image op=overlay` (checks against the image). Polysurfaces now have `topology` in get_object (genus,
  openings, pieces) like SubDs (35L-B); the control channel's `check` takes `points` (deviation between the objects
  together and those points, both ways: mean, p90, max) and `sample` (points spread over the objects), not offered to
  MCP clients.
- The judge is `tools/eval/evallib_image.py` (hooked into `evallib.py` at two places, self-tested in `well_formed.py`'s
  `check_judge_image`):

| key in `expect` | judges |
|---|---|
| `plan` | `{"masses": [{"label", "methods"}], "also", "levels", "before_build"}`: a layered plan came before the model had objects; its levels (default all four; commands: a commands step or steps with calls, in any of the plans) present and in order; fillets and details after the last mass; each listed mass matched by its own masses step whose forming method is accepted, and no masses step with a method not accepted (`also` adds some). Methods (revolve, loft, sweep, extrude, primitive, subd, cut, array, network) are told from the step's commands and the words of its `what` |
| `image_model` | `{"known_tol", "proportions_tol", "masses", "holes", "openings", "symmetry", "deviation", "rotations"}`: the size along the known axis (default ±5 %), the box's proportions against the original's (±12 %), solids, holes through and openings (get_object's topology), symmetry (the model against its own mirror across x or y; mean as a fraction of the known size) and the deviation from the original (its points scaled to the model's known size, centred on its box, turned about Z in `rotations` steps, default 24, the best turn; mean and p90 as fractions of the known size) |

An item that always passes lists the checks against the image the AI made after each level (recorded, not judged).

The change step (`change`: `prompt`, `reference`, `wrong`, `expect`) is judged with card 35D's `semantics` /
`unchanged` / `changed` on a shape reading of the model before (as built) and after the change: `whole.count`,
`whole.size.x|y|z`, `whole.min.z`, `whole.volume`, `kinds.subd.volume` (`brep`, `subd`, `mesh`: count, volume, area),
`holes`, `openings`, `round_up` (upright round faces of polysurfaces: legs, posts), `objects[*].size.z` ...; and the
model stays valid.

```bash
python3 tools/eval/reference.py --prepare im_12_stool --socket "$S"          # prints the prompt (the image's path)
python3 tools/eval/check.py im_12_stool --socket "$S" --save results/ --calls 31 --tools ...   # judges the build, prints the change
python3 tools/eval/check.py im_12_stool --socket "$S" --change --save results/ --calls 4 --tools ...  # after the change
python3 tools/eval/reference.py im_12_stool        # reference build, then the reference change
python3 tools/eval/reference.py im_12_stool --wrong   # the wrong change (and wrong build, where there is one) must fail
```

`check.py --all` ends with a "35L-D image tasks" table: per task built / its calls / changed / the change step's calls,
and the reference build's and change's calls; the total row averages them.

## How a run works

1. One **fresh AI client** that has not seen this folder, the reference builds or earlier answers. It may use **only
   the DNURBS MCP tools** (no files, no shell, no scripts unless a task allows them).
2. **One task at a time, from an empty model**: a new test instance for every task, with the task's setup done:

   ```bash
   python3 tools/eval/reference.py --prepare TASK_ID --socket "$HOME/Library/Application Support/DNURBS/eval.sock"
   ```

   It prints the prompt to give the AI. Point the client's `DNURBS --mcp` at that socket (environment
   `DNURBS_CONTROL_SOCKET`). Each instance has its own scratch settings and Claude Desktop config, never the user's.
   For a `Full` task the runner answers DNURBS's "allow this file command?" question (`dnurbs_ctl.py press Yes`), as
   the user would.
3. The AI says when it is done. **The checker decides**, not what the AI says. For a task that writes files, pass
   `--out` with the {OUT} folder `--prepare` printed, or the files are judged missing (batch 30 scoring hit this):

   ```bash
   python3 tools/eval/check.py TASK_ID --socket "$HOME/Library/Application Support/DNURBS/eval.sock" --out OUT --save results/
   python3 tools/eval/reference.py --stop --socket "$HOME/Library/Application Support/DNURBS/eval.sock"
   ```

   Record the run with it (batch 33): **how many MCP tool calls the AI made, in all and per tool** (count every
   `tools/call`, reads such as `get_scene` and `describe_command` too, and the calls of tries that were undone), whether
   it passed on the first try, and where it got stuck, each sticking point marked as a guide gap, a program problem or a
   missing feature. They go into the saved file's `ai` field:

   ```bash
   python3 tools/eval/check.py TASK_ID --socket "$HOME/Library/Application Support/DNURBS/eval.sock" --save results/ \
       --calls 14 --tools get_scene=2,run_command=6,send_input=4,list_faces=1,intent=1 --first-try yes --stuck "..."
   python3 tools/eval/check.py TASK_ID --save results/ --ai-only --calls 14 --tools ...   # add them afterwards
   ```

   (`--calls` defaults to the sum of `--tools`.) Keep the notes file `results/notes/TASK_ID.txt` as before; a result
   without `ai.calls` takes its count from the note's first "calls: N" (how batch 32's notes are read).
   **Practice runs only (card 39F):** `check.py TASK_ID --socket ... --practice` adds one line, `PRACTICE FEEDBACK FOR
   THE AI: ...`, naming the items that did not pass and by how much, to give the AI when tuning the guide. It is off by
   default and never used when scoring (the AI is told nothing beyond the prompt); it changes no verdict or exit code,
   and a saved result gets `"practice": true`.
4. After the last task, the table per category (and against the last batch's results):

   ```bash
   python3 tools/eval/check.py --all results/ --markdown --compare data/mcp/eval/results/batch32/
   ```

   Its `calls` column is the scoring AI's average tool calls per task in each category (and `calls before` the old
   results' on the same tasks), then the calls per tool in all: how many steps the tools save, not only whether the
   model came out right.

The score, with the average calls, goes into that batch's card, with the sticking points as candidates for the next batch.

## Checking the library itself

```bash
python3 tools/eval/well_formed.py                 # form only (ctest eval_tasks)
python3 tools/eval/reference.py --all             # every reference build passes (a few seconds a task)
python3 tools/eval/reference.py b27_01_table --wrong   # a wrong build fails and says what differs
```

When a command changes so that a reference build no longer works, fix the build, not the expected result, unless the
change was meant to give a different model.

## Card 42C: diagram and analysis tasks

Tasks `data/mcp/eval/diagram/dg_*.json` (13, category diagram) ask for step diagrams and analysis sheets through the MCP
`diagram` tool: a set of steps from one sentence, frames retitled, sun / wind sheets exported, a wrong diagram fixed,
heat maps, plan only, a section, programme colours, a curved form, options side by side. They keep the library's
format (`prompt`, `setup`, `expect`, `reference`, `wrong`) plus `budget` (calls) and `time_limit` (the watchdog's), and
live in their own folder because their judge reads the drawings, the written files and the AI's calls, not only the
model (`well_formed.py` does not read them). Runner and judge: `tools/eval/diagram_tasks.py`:

```bash
python3 tools/eval/diagram_tasks.py --prepare dg_03_site_sun_wind_pdf --socket /tmp/sf42c.sock   # instance + watchdog, prints the prompt
python3 tools/eval/diagram_tasks.py --call diagram '{"op": "analysis", ...}' --socket /tmp/sf42c.sock  # one AI call, logged
python3 tools/eval/diagram_tasks.py --check dg_03_site_sun_wind_pdf --save results/ --taste 2 --note "..."
python3 tools/eval/diagram_tasks.py --stop --socket /tmp/sf42c.sock
python3 tools/eval/diagram_tasks.py --reference dg_01_six_steps_sentence   # or --wrong; --table results/
```

The first score is `docs/commands/batch42_score.md`.

