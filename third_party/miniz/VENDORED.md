<!-- Copyright (c) 2026 Wendong Wang -->
<!-- SPDX-License-Identifier: MPL-2.0 -->
# miniz in Sophicfire

Used by OpenSKP (`third_party/openskp`) for the compressed parts of SketchUp files.

- miniz 3.1.2 (https://github.com/richgel999/miniz), commit `77d0dce8627735138c51770d1799a1ef48f2117d`, the one OpenSKP
  1.11.0 names; MIT (`LICENSE`), RAD Game Tools, Valve Software, Rich Geldreich and Tenacious Software.
- Kept, unmodified: `LICENSE`, `miniz*.c`, `miniz*.h`. Added: `miniz_export.h` (from OpenSKP's `cmake/miniz_export.h.in`).
