<!-- Copyright (c) 2026 Wendong Wang -->
<!-- SPDX-License-Identifier: MPL-2.0 -->
# OpenSKP in Sophicfire

Reads and writes SketchUp files (`docs/commands/skp.md`; `src/core/Skp.cpp`, `src/core/SkpWrite.cpp`).

- Package: OpenSKP C++ 1.11.0 (https://github.com/iamahsanmehmood/openskp), MIT (`LICENSE`), by Ahsan Mehmood.
- From the release's source archive, downloaded once with the user's approval (2026-12-21):
  sha256 `66ba054bae0c16972ea8a34954f6dba3358c37dd469a183baba74fa00ad82b96` (as GitHub gives it).
- Kept: `LICENSE`, `include/openskp/*.hpp`, the sources reading and writing need, and `third_party/stb` (stb_image 2.28,
  stb_image_write 1.16; MIT or public domain). Left out: its other exporters (glTF, IFC, DXF, OBJ ...), tests, examples,
  the WebAssembly build. miniz, which it fetches while building, is in `third_party/miniz` (its own VENDORED.md).
- Added: `include/openskp/export.hpp` (upstream's CMake makes this file).
- Changed, all marked "Sophicfire's change" in the source:
  - `FaceOptions::edge_flags` (`create.hpp`, `create.cpp`): soft, smooth and hidden for each side of a face on its own
    (upstream: one setting for the whole face).
  - `flat_tolerance` (`create.cpp`): a face may be out of flat by half a thousandth of an inch (upstream: a millionth of
    its size), the scatter that faces in real files have.
- Sophicfire uses only the library's published interface. Nobody here has taken SketchUp or its files apart, and nothing
  of Trimble's (its SDK, its libraries) is used.
- Built as the static library `dnurbs_openskp` (CMakeLists.txt). A new version replaces these files, the changes above
  put in again, and the hashes here.
