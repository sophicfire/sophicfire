# 第三方组件

Sophicfire 自己的代码按 [MPL 2.0](LICENSE)。它用到下面这些别人的组件，各自按自己的许可证；发布 Sophicfire.app 时，它们的许可证文本随软件一起附上。

| 组件 | 用来做什么 | 许可证 | 怎么用 |
|---|---|---|---|
| [openNURBS](https://github.com/mcneel/opennurbs)（Robert McNeel & Associates） | 3dm 文件读写、NURBS 几何 | openNURBS 的许可证，见 `third_party/opennurbs/LICENSE`（含其中的 zlib 1.2.3 许可证；Linux 版另编进 FreeType 2.6.3 和 android_uuid，macOS 不编） | 源码作为子模块 `third_party/opennurbs`，静态编进程序 |
| [Qt 6](https://www.qt.io/)（The Qt Company 等） | 窗口、界面、OpenGL、SVG、网络、翻译、脚本引擎（Qt Qml 的 QJSEngine，run_code 用） | GNU LGPL 3.0（只用 LGPL 的模块） | 动态链接，用户可以换成自己编译的 Qt |
| [Open CASCADE Technology](https://dev.opencascade.org/) 7.9（Open Cascade SAS） | 实体倒圆角、倒角（可选，见 `docs/commands/occt_boolean_fillet.md`） | GNU LGPL 2.1 + Open CASCADE 例外条款 | 可选；动态链接，打包时放在 `Sophicfire.app/Contents/Frameworks`，附许可证和源码下载说明 |
| [oneTBB](https://github.com/uxlfoundation/oneTBB) 2022（UXL Foundation，原 Intel） | Open CASCADE 的基础类要用 | Apache License 2.0 | 随 Open CASCADE 一起（可选）；动态链接，原样放在 `Sophicfire.app/Contents/Frameworks`，附许可证 |
| Qt 在 macOS 上用到的其他库（ICU、PCRE2、zstd、libpng、libjpeg-turbo、libtiff、WebP、FreeType、HarfBuzz、glib、OpenSSL 等，来自 Homebrew） | Qt 的文字、图片、字体、网络 | 各自的宽松许可或 LGPL 2.1（glib、libintl）；都不按 GPL 用 | 只在发布包里：动态链接、原样，放在 `Sophicfire.app/Contents/Frameworks`，每个库的许可证和清单在 `Contents/Resources/ThirdParty`（`BUNDLED.txt`）；见 `docs/commands/release.md` 第 9 节 |
| [Noto Sans SC](https://github.com/google/fonts/tree/main/ofl/notosanssc)（Adobe / Google，可变字重） | 图解（`docs/commands/diagram.md`）的中文字体 | SIL Open Font License 1.1，见 `assets/fonts/OFL-NotoSansSC.txt` | 字体文件取自 Google Fonts 官方仓库 google/fonts，只按常用字裁小（GB2312 的 6763 字加界面和图解用到的字，约 7970 个字符，保留字重轴），改了文件名，其余没改，放在 `assets/fonts/`，打包进 `Sophicfire.app/Contents/Resources/fonts` |
| [IBM Plex Mono](https://github.com/google/fonts/tree/main/ofl/ibmplexmono)（IBM） | 图解的西文等宽字体（Regular、Medium、SemiBold） | SIL Open Font License 1.1，见 `assets/fonts/OFL-IBMPlexMono.txt` | 同上，取自 google/fonts，没有改动 |
| [Sparkle](https://sparkle-project.org/) 2.11（Sparkle Project） | 打包出来的版本检查更新（`docs/commands/release.md` 第 10 节） | MIT，连同它带的外部代码各自的宽松许可 | 动态链接，没有修改；随 app 放在 `Contents/Frameworks`，许可证在 `Contents/Resources/ThirdParty/Sparkle` |

英文的完整清单和商标说明见 [NOTICE](NOTICE)；程序里在「帮助 > 关于 Sophicfire」能看到这些许可证。

Rhinoceros 是 Robert McNeel & Associates 的注册商标。Sophicfire 和 McNeel 没有关系。
