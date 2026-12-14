---
book: Sophicfire Guide
chapter: 18
title: Code generators and the Generator Sliders panel
kicker: Compute with code, land with commands: a script and a few parameters make a form you can keep adjusting
---

::lead
Some shapes are quicker to describe by a rule than to draw: a tower whose floors each turn and shrink a little, a row of columns rising by a formula. A few lines of JavaScript work them out; but an ordinary script is gone once it has run, and changing one number means running it all again. A code generator keeps the script and its parameters in the model: each run is one `RunGenerator` command, the objects it makes remember which run made them, and when a parameter changes they are re-made in place. The Generator Sliders panel turns the parameters into sliders, so the form changes as you drag.
::

::learn In this chapter
- Writing a generator: the `// @generator` and `// @param` lines
- Saving it as a generator, running and re-running it with `RunGenerator`
- The Generator Sliders panel: adjusting parameters by dragging
- The safety rules: whose script, and who may run it
::

::hero gen/hero.png
A tower of 24 floors: each a slab 4% smaller than the one below and turned 7.5°. The whole tower is one run of one generator, and five parameters decide how it looks.
::

## What a generator looks like

::fig {lang}/diagram_gen_flow.svg
The code says which parameters it has; one run makes objects in a draft model of its own and lands them in the model; run it again with other numbers and that run's objects are replaced.
::

::step
This script is a complete generator. The first line names it; each `@param` line declares a parameter: name, type, default, range, step and a few words about it. The code reads them as `params.name`:

```
// @generator Stack
// @param floors integer 14 min=2 max=40 step=1 how many slabs
// @param size number 30 min=10 max=80 step=1 width of the lowest slab
// @param floor number 6 min=3 max=20 step=0.5 height from slab to slab
// @param turn number 5 min=-30 max=30 step=0.5 degrees each slab turns past the one below
// @param taper number 0.97 min=0.85 max=1.1 step=0.01 each slab's width over the one below
let w = params.size;
for (const i of dn.range(params.floors)) {
  const z = i * params.floor;
  const b = dn.box({center: [0, 0, z + params.floor * 0.35], size: [w, w, params.floor * 0.7]});
  dn.rotate(b, i * params.turn, {center: [0, 0, 0], axis: [0, 0, 1]});
  w *= params.taper;
}
```

Parameter types are `number`, `integer`, `boolean`, `text`, `point`, `list`, and `object` / `objects` (to read objects already in the model). A value outside its range is brought back into it, and the command line says so.
::

::step
To save it: run `ScriptEditor` to open the Script Editor, choose JavaScript, paste the script and click Save as Generator. The name comes from the `// @generator` line. Saving runs it once.

Everything starting with `dn.` is the script interface: `dn.box`, `dn.sphere`, `dn.curve`, `dn.rotate`, `dn.move`, and `dn.command("any command line")`. `describe_script_api` (an AI tool) and the Script Editor's help list them all.
::

## Running and re-running

::grid4
gen/first.png | The defaults: 14 floors, 5° a floor
gen/turn.png | turn=12
gen/taper.png | floors=22 taper=0.94
gen/flare.png | floors=16 turn=-8 taper=1.03 size=24
::

::step gen/first.png
The first run uses the name:

```
RunGenerator Name=Stack
```

Parameters not given take their defaults. The objects made carry a `gen:stack` tag; select one and the Properties panel shows "Generator Stack (run r1)" with a box for each parameter.
::

::step gen/turn.png
To re-run, give the id of any object of the run (1 here) and only the parameters to change:

```
RunGenerator Id=1 turn=12
```

When the number of objects stays the same, they are replaced in place and keep their ids; steps done after the run (a move, a conform) are done again on the new form. When the number changes (a different `floors`), the old ones go and the new ones get new ids, and the command line says so.
::

::step gen/flare.png
Several parameters can change together. With `taper` above 1 each floor is larger than the one below and the tower opens out:

```
RunGenerator Id=1 floors=16 turn=-8 taper=1.03 size=24
```

Every run is one undo step and one line in the Actions page. The script is saved inside the 3dm file, so after reopening those lines replay as they are.
::

## Generator Sliders

::hero {lang}/gen_window.png frame
The tower selected and the Generator Sliders panel open: it sits in the panel column on the right, one slider for each parameter.
::

::step {lang}/gen_tab.png frame
Three ways to open the panel:

- right-click the Run Generator button ((1)) on the Live tab;
- the menu Tools > Live Modeling > Generator Sliders;
- click Run Generator on its own to open the Generators window, choose a run and click Sliders.

Or simply run `GeneratorSliders`.
mark 770,82,26 1
::

::step {lang}/gen_sliders.png frame
The panel names the generator and the run of the selected object, with one row per parameter:

- numbers get a slider and a box, with the range and step from the `@param` line;
- booleans get a switch; text, points and the like get a box.

The last line says how long one run takes. A fast generator (under 0.2 s a run) keeps re-running while you drag; a slow one runs when you let go. However long the drag, it is one undo step and one line in the Actions page.
::

::tip Compute with code, land with commands
Generators suit things that are worked out: a table of sections, a set of masses laid out by a formula, a list of stations. Make the script's last line run a real command with `dn.command` (a `SectionCage`, say) and you get an editable object that can then be creased, conformed and given modifiers. When a parameter changes and the generator re-runs, those later steps are redone by themselves.
::

## Safety: whose scripts run

::step
A generator is code, so a few rules apply:

- **Saving** a generator and its **first run** (`RunGenerator Name=`) need the Full permission (an AI's permission is set in Tools > MCP Permissions).
- **Re-running with changed values** (`Id=` or the sliders) is allowed under Modeling, as long as the script has not changed since it was saved: Sophicfire keeps a fingerprint of each script.
- A generator in a file from someone else, or a script changed inside the file, **asks you first** before its first run, showing the script and its fingerprint; only after you agree is it remembered.
- The script runs in a draft model of its own: it can read objects of the model (an `object` parameter) but not change them.
::

::ai Letting AI do it
An AI saves and runs a generator with `run_code generator=NAME code=...` (Full needed), then changes values with `RunGenerator Id=ID name=value` or `set_history_value`. For a generator's object, `get_object` gives `made_by.generator`: the name, the run, each parameter's value and range, and how to change them. `get_guide topic=code` explains when a generator is the right tool.
::

::recap Recap
- A generator is a script with parameters declared in `// @param` lines, kept in the model.
- `RunGenerator Name=` runs it the first time, `RunGenerator Id=` re-runs it with new values; ids stay when the count does.
- The Generator Sliders panel: drag to change values; fast generators run as you drag, one drag is one undo step.
- Saving and the first run need Full; other people's scripts ask first.
::

**Try it**: give Stack one more parameter, `// @param lean number 0 min=-3 max=3 step=0.1 how far each slab shifts in x`, and in the loop move each slab by `i * params.lean` in x (`dn.move(b, [i * params.lean, 0, 0])`). Save it as a generator, open the sliders and drag `lean` to watch the tower lean over.
