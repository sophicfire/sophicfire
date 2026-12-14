# Contributing to Sophicfire

[中文](CONTRIBUTING.zh-CN.md)

Thank you for wanting to improve Sophicfire. Please read the points below before you send a change.

## Licence

- Sophicfire is under the [Mozilla Public License 2.0](LICENSE) (MPL 2.0). The code, icons and documents you contribute are given under MPL 2.0.
- In short: if you change Sophicfire's files and distribute the result, you publish your changes to those files; plug-ins and extensions in files of their own may have another licence, closed source included. As for patents, contributors grant users the patent rights needed to use their own contributions (LICENSE, section 2).
- `third_party/` is other people's code (openNURBS and others) under its own licences; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Sign-off (DCO)

Sophicfire uses the [Developer Certificate of Origin 1.1](https://developercertificate.org/) (DCO); there is no agreement to sign. Every commit message ends with a line:

```text
Signed-off-by: Your Name <your@email>
```

`git commit -s` adds it. With this line you confirm what the DCO says, in short:

1. you wrote the change yourself and have the right to submit it under the project's licence (MPL 2.0); or
2. it is based on somebody else's work under a compatible open-source licence, and you have the right to submit it under the same licence; or
3. somebody who confirmed 1 or 2 gave it to you directly, and you have not changed it; and
4. you know that the project and your contribution are public, and that the record of it (your name, your email and this line) is kept for good and published with the project.

Use your real name, or a name you are commonly known by.

## The top of each source file

Source files of the project's own start (scripts: after the `#!` line) with the copyright line, and the licence line right below it:

```text
// Copyright (c) 2026 Wendong Wang       C++, Objective-C++, Swift
// SPDX-License-Identifier: MPL-2.0

# Copyright (c) 2026 Wendong Wang        Python, shell, CMake
# SPDX-License-Identifier: MPL-2.0
```

Icons (the SVGs in `assets/`) have the same two lines before `<svg>`, inside `<!-- ... -->`.

`python3 tools/license/add_copyright.py --check` checks that both lines are there, and adds them when run without the option; `python3 tools/license/check_spdx.py` checks the licence line only. The `copyright` and `spdx` tests in `ctest` check them too. Copyright and trademark: [NOTICE](NOTICE) and [docs/legal/provenance.md](docs/legal/provenance.md).

## What can't go in

- Anything obtained by reverse engineering, decompiling or decrypting Rhino, SketchUp, Plasticity, Parasolid or other software; McNeel's documents and icons; any third-party icons. A feature may follow behaviour anyone can see; its code, text and icons are written and drawn by ourselves.
- Code whose origin or licence is unclear.

## Making a change

- A new command or feature needs tests. For a large change, open an issue first and say what you want to do.
- After changing `registry/`, run `python3 tools/registry/check_registry.py`.
- Interface text is written in English and wrapped in `qtr()` / `dn::tr()`; its Chinese translation goes in `translations/dnurbs_zh_CN.ts`. Command and option names stay in English.
- Run `ctest --test-dir build` before you submit.
