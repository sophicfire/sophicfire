# esbuild (MIT)

The esbuild program, unchanged, as its authors publish it. Sophicfire runs it to rewrite a script written in newer
JavaScript to the ES2016 syntax Qt's QJSEngine takes (card THREE-JS, item 1: `docs/commands/three_js_scripts.md`,
`src/code/CodeTranspile.cpp`): the script goes in on its input, the rewritten script and a source map come out. It reads
no files and uses no network. The same version made `third_party/three/build-es2016`.

- version: 0.21.5, https://github.com/evanw/esbuild (LICENSE here is its LICENSE.md)
- `darwin-arm64/esbuild`: from `https://registry.npmjs.org/@esbuild/darwin-arm64/-/darwin-arm64-0.21.5.tgz`
  (`package/bin/esbuild`), downloaded 2026-12-23
  - the archive's sha512, as the npm registry gives it:
    `DwqXqZyuk5AiWWf3UfLiRDJ5EDd49zg6O9wclZ7kUMv2WRFr4HKjXp/5t8JZ11QbQfUS6/cRCKGwYhtNAY88kQ==`
  - the program's sha256: `b81b084018b48549fced4d72ac6a9d820aec907aff4ec546aef4a8703fee8dcc`
- `win32-x64/esbuild.exe`: from `https://registry.npmjs.org/@esbuild/win32-x64/-/win32-x64-0.21.5.tgz`
  (`package/esbuild.exe`), downloaded 2026-12-26
  - the archive's sha512, as the npm registry gives it:
    `tQd/1efJuzPC6rCFwEvLtci/xNFcTZknmXs98FYDfGE4wP9ClFV98nyKrzJKVPMhdDnjzLhdUyMX4PsQAPjwIw==`
  - the program's sha256: `b868c8d988ffe76006c03c91f856312c312e42e2f3932a6bb56d7f4a1790c8b3`
- other platforms (`darwin-x64`, `linux-x64`: the folder names `CodeTranspile.cpp` looks for) are not here
  yet; without the program only ES2016 scripts run, and a newer one's error says so.

The Mac app carries it in `Contents/Resources/esbuild/esbuild` (CMakeLists.txt); a release signs it with the app. The Windows
package carries it in `esbuild/esbuild.exe` beside the program (tools/release/package_windows.py, which checks the sha256).
