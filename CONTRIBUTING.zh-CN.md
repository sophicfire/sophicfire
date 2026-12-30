# 参与 Sophicfire

[English](CONTRIBUTING.md)

谢谢你愿意改进 Sophicfire。源码是公开的，谁都可以用、改、分享。但项目不接收外部代码：不管写得多好，PR（合并请求）都不会合并。

## 这些很有帮助

- **问题反馈。** 开一个 [issue](https://github.com/sophicfire/sophicfire/issues)，写清楚做了什么、本来想要什么结果、实际怎样，还有系统和 Sophicfire 的版本。能附一个重现问题的小文件最好。
- **读进来或写出去不对的文件**（STEP、IGES、IFC、USD、SketchUp 等），前提是你可以公开它。issue 是公开的，不要附保密的内容。
- **建议。** 说说想做什么、为什么，不用说代码怎么写。
- **在你的电脑上试的结果：** 在你的显卡、你的 Windows、macOS 或 Linux 版本上，哪些正常，哪些不正常。

如果你找到了错误的原因，用文字说明就行，修复由我们来写。

## 为什么不收代码

- Sophicfire 自己的代码都是专门为它写的，来源清楚（见 [NOTICE](NOTICE)、[docs/legal/provenance.md](docs/legal/provenance.md)）。别人发来的代码没法这样核实。
- 审查、测试和以后维护一处改动，常常比自己写还费时间。

## 做你自己的版本、自己的插件

- Sophicfire 用 [Mozilla Public License 2.0](LICENSE)（MPL 2.0）。你可以改，也可以发布改过的版本；发布时，对 Sophicfire 自己文件的改动要按 MPL 2.0 公开。
- 写在单独文件里的插件、扩展归你自己，可以用别的许可证，包括闭源。
- `third_party/` 里是别人的代码（openNURBS 等），按它们自己的许可证，见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
- “Sophicfire”这个名字和标志是商标，不在许可证范围内：改过的版本要用别的名字和标志，见 [NOTICE](NOTICE)。

## 每个源文件开头

Sophicfire 自己的源文件开头（脚本在 `#!` 那一行之后）是版权行，紧接着下一行是许可证标记。改文件时两行都要保留：

```text
// Copyright (c) 2026 Wendong Wang       C++、Objective-C++、Swift
// SPDX-License-Identifier: MPL-2.0

# Copyright (c) 2026 Wendong Wang        Python、shell、CMake
# SPDX-License-Identifier: MPL-2.0
```

图标（`assets/` 里的 SVG）在 `<svg>` 之前写同样两行，用 `<!-- ... -->`。`python3 tools/license/add_copyright.py --check` 和 `python3 tools/license/check_spdx.py` 会检查，`ctest` 里的 `copyright` 和 `spdx` 测试也会检查。
