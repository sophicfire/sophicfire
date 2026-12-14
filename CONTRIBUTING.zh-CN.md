# 参与 Sophicfire

[English](CONTRIBUTING.md)

谢谢你愿意改进 Sophicfire。提交改动前请先看下面几条。

## 许可证

- Sophicfire 用 [Mozilla Public License 2.0](LICENSE)（MPL 2.0）。你贡献的代码、图标、文档都按 MPL 2.0 给出。
- 简单说：改了 Sophicfire 的文件，发布时要公开这些文件的改动；写在单独文件里的插件、扩展可以用别的许可证（包括闭源）。专利方面，贡献者授予使用者使用自己贡献部分所需的专利权（见 LICENSE 第 2 节）。
- `third_party/` 里是别人的代码（openNURBS 等），按它们自己的许可证，见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 签名（DCO）

Sophicfire 用 [Developer Certificate of Origin 1.1](https://developercertificate.org/)（DCO），不用签协议。每个提交的说明末尾要有一行：

```text
Signed-off-by: 你的名字 <你的邮箱>
```

`git commit -s` 会自动加上。加这一行表示你确认 DCO 里说的事，大意是：

1. 这些改动是你自己写的，你有权按项目的许可证（MPL 2.0）提交；或者
2. 是在别人按兼容的开源许可证给出的作品上改的，你有权按同样的许可证提交；或者
3. 是别人按上面 1、2 写好后直接给你的，你没有改过；并且
4. 你知道这个项目和你的贡献是公开的，你的提交记录（包括名字、邮箱和这一行）会一直保留并且随项目一起发布。

名字用真名或你常用、能认出是你的名字。

## 每个源文件开头

自己写的源文件开头（脚本在 `#!` 那一行之后）写版权行，紧接着下一行写许可证标记：

```text
// Copyright (c) 2026 Wendong Wang       C++、Objective-C++、Swift
// SPDX-License-Identifier: MPL-2.0

# Copyright (c) 2026 Wendong Wang        Python、shell、CMake
# SPDX-License-Identifier: MPL-2.0
```

图标（`assets/` 里的 SVG）在 `<svg>` 之前写同样两行，用 `<!-- ... -->`。

`python3 tools/license/add_copyright.py --check` 检查两行都在，不加参数自动补上；`python3 tools/license/check_spdx.py` 只查许可证标记。`ctest` 里的 `copyright` 和 `spdx` 测试也会检查。版权和商标见 [NOTICE](NOTICE)、[docs/legal/provenance.md](docs/legal/provenance.md)。

## 不能放进来的东西

- 从 Rhino、SketchUp、Plasticity、Parasolid 等软件逆向、反编译、解密得到的东西；McNeel 的文档和图标；任何第三方图标。功能参考它们看得到的行为，代码、文字、图标都自己写、自己画。
- 不确定来源或许可证的代码。

## 改动的做法

- 新命令或功能要有测试；大的改动先开 issue 说清楚要做什么。
- 改了 `registry/` 以后运行 `python3 tools/registry/check_registry.py`。
- 界面文字用英文写、用 `qtr()` / `dn::tr()` 包起来，中文译文放进 `translations/dnurbs_zh_CN.ts`；命令名、选项名保持英文。
- 提交前跑一遍 `ctest --test-dir build`。
