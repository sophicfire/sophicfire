# Taking part in Sophicfire

[中文](CONTRIBUTING.zh-CN.md)

Thank you for wanting to improve Sophicfire. The source code is open, and everyone may use, change and share it. Code from outside is not taken into the project: pull requests are not merged, whatever their quality.

## What helps

- **Bug reports.** Open an [issue](https://github.com/sophicfire/sophicfire/issues): what you did, what you expected, what happened, your system and the version of Sophicfire. A small file that shows the problem helps most.
- **Files that come in or go out wrong** (STEP, IGES, IFC, USD, SketchUp and others), if you may share them. An issue is public, so attach nothing confidential.
- **Ideas.** Say what you want to do and why, rather than how it should be coded.
- **Tests on your machine:** what works and what doesn't on your graphics card or your version of Windows, macOS or Linux.

If you have found the cause of a bug, describe it in words. The fix is written here.

## Why no code

- Everything in Sophicfire's own code is written for it, and where it comes from is known (see [NOTICE](NOTICE) and [docs/legal/provenance.md](docs/legal/provenance.md)). That can't be checked for code sent in.
- Reviewing, testing and maintaining a change often takes longer than writing it.

## Your own version, your own plug-ins

- Sophicfire is under the [Mozilla Public License 2.0](LICENSE) (MPL 2.0). You may change it and distribute the result; you then publish your changes to Sophicfire's own files under the MPL 2.0.
- Plug-ins and extensions in files of their own stay yours and may have another licence, closed source included.
- `third_party/` is other people's code (openNURBS and others) under its own licences; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- "Sophicfire" and its logo are trademarks and not covered by the licence: a modified version needs another name and another logo; see [NOTICE](NOTICE).

## The first lines of each source file

Sophicfire's own source files begin (after the `#!` line in scripts) with the copyright line and, right below it, the licence line. Keep both when you change a file:

```text
// Copyright (c) 2026 Wendong Wang       C++, Objective-C++, Swift
// SPDX-License-Identifier: MPL-2.0

# Copyright (c) 2026 Wendong Wang        Python, shell, CMake
# SPDX-License-Identifier: MPL-2.0
```

Icons (the SVGs in `assets/`) carry the same two lines before `<svg>`, in `<!-- ... -->`. `python3 tools/license/add_copyright.py --check` and `python3 tools/license/check_spdx.py` check them, and so do the `copyright` and `spdx` tests of `ctest`.
