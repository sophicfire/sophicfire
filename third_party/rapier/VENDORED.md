<!-- Copyright (c) 2026 Wendong Wang -->
<!-- SPDX-License-Identifier: MPL-2.0 -->
# Rapier in Sophicfire

Card THREE-PHYS (docs/commands/render_window.md): the render window's physics (data/render_window/physics.js).

- Package: `@dimforge/rapier3d-compat` 0.21.0 (https://rapier.rs, https://github.com/dimforge/rapier), Apache-2.0
  (`LICENSE`), by Sébastien Crozet and the Dimforge contributors.
- From the npm tarball `rapier3d-compat-0.21.0.tgz`, downloaded once with the user's approval (2026-12-16):
  - sha1 `5b2636e7fcf7360db7ad6d2caf44adc8a75cbfdc`
  - sha512 `tCl1HPGwOhn5aCQbgqWbOH+Nx/5fnr3IPAnzQuR7zIhC/raqi2yxC6LhvZqjdI2El5hQgY5RDAwDrAjAi2FdPA==` (npm's integrity)
  - sha256 `e036e2e958b8d314b5731cbae256d3c4e42198cda8a56bf3b25fce983ded05b4`
- Kept, unmodified: `LICENSE`, `README.md`, `package.json` and `dist/rapier.mjs` (sha256
  `02dc6a4e2fffc013bab08fbb44fa68f501d8303615e9afe4c7d89ad4eedda0d0`), the ES module with its WebAssembly inlined as
  base64 (the "compat" build: no separate .wasm file to serve). Left out: the source maps, the CommonJS build, the
  separate .wasm and the TypeScript declarations.
- Shipped in Sophicfire.app/Contents/Resources/render/rapier; the page imports it as `rapier` (data/render_window/page.html).
- Sophicfire's code does not change it; a new version replaces these four files and the hashes here.
