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
| [three.js](https://threejs.org/) 0.187.0（three.js 作者们） | 渲染窗口（渲染 > Render Window...）里的实时渲染和动画，在系统网页视图里运行（`docs/commands/render_window.md`） | MIT，见 `third_party/three/LICENSE`；`examples/jsm/libs` 里的小库各有宽松许可（fflate、lil-gui、tween、stats、meshopt、utif、zstddec 是 MIT，potpack 是 ISC，chevrotain 是 Apache-2.0，mikktspace 见它的 README） | 原样复制 `build/three.module.js`、`build/three.core.js`、`build/three.webgpu.js`、`build/three.tsl.js`（WebGPU 场景用）和 `examples/jsm`（不带 draco、basis 两个解码器），没有改动；随 app 放在 `Contents/Resources/render/three` |
| [Rapier](https://rapier.rs/) 0.21.0（@dimforge/rapier3d-compat，Sébastien Crozet 和 Dimforge 贡献者） | 渲染窗口的物理（刚体、关节、碰撞：倒塌、破坏、受力），以 WebAssembly 在系统网页视图里运行（`docs/commands/render_window.md`，卡 THREE-PHYS） | Apache-2.0，见 `third_party/rapier/LICENSE` | 原样复制 `dist/rapier.mjs`（WebAssembly 内嵌）和它的 `LICENSE`、`README.md`、`package.json`，没有改动；随 app 放在 `Contents/Resources/render/rapier`；版本和哈希见 `third_party/rapier/VENDORED.md` |
| [Tidewater](https://github.com/dgreenheck/tidewater)（提交 4811ba4，DRG Software Solutions LLC） | 渲染窗口的环境（卡 ENV）：天空和大气、体积云、太阳、FFT 海浪、海岸破浪和泡沫、焦散、后期；它自带的 WebGPU 引擎在系统网页视图里运行 | MIT，见 `third_party/tidewater/LICENSE`；云的噪声表来自同一作者的 Sky Pro，由版权方以 MIT 发布（`third_party/tidewater/CREDITS.md`）；SMAA 的两张查找表 MIT | 复制 `src/`、`public/clouds`、`public/textures/smaa` 和它的 `LICENSE`、`CREDITS.md`、`README.md`；游戏用的模型和声音没有带；改了九处：`TIDEWATER_BASE`（文件的基础路径）、GPU 每阶段 16 个 uniform 缓冲（Safari 默认 12 个不够）、`Breakers` 可以由地形给出找海滩的范围、草的分布范围和草地起始高度可以由地形给出（以及手种的草和花）、地形改动后就地刷新 GPU 贴图（只烘焙改到的一块）、植物只在改到的一块重新撒（每格自己的种子）并释放旧的实例缓冲、废弃材质的 GPU 管线从缓存里去掉、种植可以减去（无草、无花、无树、无棕榈）、陡坡上的岩石也能擦掉；`data/render_window/env/EnvApp.js` 由它的 `App.js` 改写 |
| [esbuild](https://esbuild.github.io/) 0.21.5（Evan Wallace） | 把较新写法的 JavaScript 脚本改写成脚本引擎认得的写法（`src/code/CodeTranspile.cpp`） | MIT，见 `third_party/esbuild/LICENSE` | 没有修改的可执行文件，随 Mac 版放在 `Sophicfire.app/Contents/Resources/esbuild`，随 Windows 版放在 `esbuild` 文件夹，作为单独的进程运行，不读文件、不联网 |
| [OpenSKP](https://github.com/iamahsanmehmood/openskp) 1.11.0（Ahsan Mehmood），带 stb_image；用到 [miniz](https://github.com/richgel999/miniz) 3.1.2 | 读写 SketchUp 的 `.skp` 文件（`docs/commands/skp.md`） | 都是 MIT，见 `third_party/openskp/LICENSE`、`third_party/miniz/LICENSE` | 静态链接；小改动列在 `third_party/openskp/VENDORED.md`。不含 SketchUp 自己的任何东西 |
| [Microsoft WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2) 1.0.2903.40（Microsoft） | Windows 版渲染窗口：它的加载器 `WebView2LoaderStatic.lib` 静态链接进 Sophicfire.exe，启动 Windows 自带的 Microsoft Edge WebView2 Runtime（不随包附带） | BSD 3-Clause | 只在 Windows 版里；它的 `LICENSE.txt` 和 `NOTICE.txt` 放在 Windows 包的 `ThirdParty/WebView2` |

英文的完整清单和商标说明见 [NOTICE](NOTICE)；程序里在「帮助 > 关于 Sophicfire」能看到这些许可证。

Rhinoceros 是 Robert McNeel & Associates 的注册商标。Sophicfire 和 McNeel 没有关系。
SketchUp 是 Trimble Inc. 的商标。Sophicfire 和 Trimble 没有关系。
