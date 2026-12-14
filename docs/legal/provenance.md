# Authorship and provenance

Sophicfire is open source under the MPL-2.0. Anyone may use, change and share it. What the licence does not give is the
right to take the name, the logo, or the credit. This page lists what in the project records who made it, and what the
author should do outside the code.

## In the project

| What | Where | What it says |
|---|---|---|
| Copyright line | first lines of every source file and icon, right above the `SPDX-License-Identifier: MPL-2.0` line | `Copyright (c) 2026 Wendong Wang` |
| NOTICE | repository root | name, copyright, licence, trademark note, third-party components and their licences |
| AUTHORS | repository root | the author |
| README | "许可证和商标 (License and trademark)" | the same in short |
| About window | Help > About Sophicfire (also in the app menu) | name, version, build id, copyright, licence with its full text, trademark note, third-party licences |
| Build record | built into the program (`src/core/Provenance.h`, written at build time by `tools/license/provenance.cmake`) | name, version, author, first-commit date (2026-11-06), the source tree's hash and commit (or a content hash when built without git). `strings Sophicfire \| grep SOPHICFIRE-BUILD-RECORD` shows it |
| Build id | About window; MCP `get_state` (`app.build`) | the first 12 digits of the source tree's hash, `+` when built with uncommitted changes |
| File stamp, 3dm | the file's application name and details | `Sophicfire`, and `Sophicfire <version> (build <id>). Copyright (c) 2026 Wendong Wang. Licence: MPL-2.0.` |
| File stamp, Sophicfire's own JSON | `"generator": "Sophicfire <version>"` at the end of the top-level object | node graphs (`.dnnodes`), node kinds (`.dnnode`), node tools (`.sftool`), saved assets, storyboards (`.sfboard`) |
| Icons | above the `<svg>` element; the app icon also in `<metadata>` | the copyright and licence lines; the app icon's trademark note |

None of these changes what the program does. There is no network check, no licence key and nothing that stops a copy
from working. Older files without the stamps read as before.

Maintaining it:

- `python3 tools/license/add_copyright.py` adds missing copyright lines (`--check` only checks; the ctest `copyright`
  runs it). `tools/license/check_spdx.py` checks the licence line (ctest `spdx`). New icons made by the scripts in
  `tools/icons/` get the lines already.
- `third_party/` is other people's code under their own licences and is never changed by these scripts.
- When a component is added, add it to NOTICE and THIRD_PARTY_NOTICES.md, and its licence text to the About window's
  list (`src/AboutDialog.cpp`, resources under `:/legal/`).

## What the author should do personally

1. **Trademark.** Register the word mark "Sophicfire" and the logo (the app icon) in the regions where it will be used or
   sold: China (CNIPA, classes 9 and 42 for software and software services), and as needed the US (USPTO), the EU
   (EUIPO), or several at once through the Madrid System (WIPO). Until then, use "Sophicfire™"; after registration, ®.
   The trademark is what keeps the name: anyone may fork the code, nobody else may ship it as Sophicfire.
2. **Software copyright registration.** Register the software in China with the Copyright Protection Center of China
   (计算机软件著作权登记, 中国版权保护中心), with a version, the first-commit date and the required source excerpt; in the US,
   optionally with the U.S. Copyright Office. Copyright exists without registration, but the certificate is strong
   evidence of authorship and date.
3. **Signed releases.** Sign and notarise every macOS build with an Apple Developer ID; sign release tags in git
   (`git tag -s`) and publish checksums of the release files. A signature shows which builds are the original.
4. **Keep the history.** Keep the git history whole (no rewriting of published history), with a private backup of the
   repository and of the release builds. The first commit (2026-11-06) and the dated history are the record of who wrote
   what, and when.
5. **Act on a copy.** If a copy removes the copyright lines or NOTICE, or ships under another name while claiming to be
   the original, keep evidence (pages, downloads, dates), then ask the host to take it down (e.g. a DMCA notice, or the
   platform's own complaint process); keeping the notices is a condition of the MPL-2.0 (section 3.4).
