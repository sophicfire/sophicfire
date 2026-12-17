# three.core.es2016.mjs (generated)

A generated file, not edited by hand. It is three.js r187's `build/three.core.js` (MIT, the copyright header is kept
inside the file) rewritten to ES2016-level syntax, because Qt 6.12's JavaScript engine (QJSEngine) does not load the
original (static class blocks, class fields, object spread ...). Card THREE-JS (docs/commands/three_js_scripts.md) loads
it as the global `THREE` of run_code, script nodes and generator scripts.

How it was made:

- input: `third_party/three/build/three.core.js` of three 0.187.0 (npm package `three`, version 0.187.0), unchanged,
  sha256 `613e370f76638fdef83926642bf256dc9615684922de1ce1f63a8583e5d78578`
- tool: esbuild 0.21.5
- command: `esbuild three.core.js --target=es2016 --format=esm --outfile=three.core.es2016.mjs`
- output sha256: `ac10f00d1849f6fc9e2e244505076790730f3ab273a1101770815dcdd4f15f02`

Targets es2017 and es2020 were tried and do not load in QJSEngine; es2016 does. Regenerating needs esbuild, which is not
in this repository or its toolchain: when three.js is updated, run the same command on the new `three.core.js` and update
the two hashes here and in the card.
