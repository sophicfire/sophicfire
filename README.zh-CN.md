# Sophicfire

**AI 的三维建模基础设施。** · [English](README.md)

许可证：[MPL 2.0](LICENSE)。欢迎建议和问题反馈，不接收外部代码，见 [CONTRIBUTING.zh-CN.md](CONTRIBUTING.zh-CN.md)。用到的第三方库见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。为什么做、跟别的软件有什么不同见 [定位说明](docs/Sophicfire定位说明.md)。

## 一句话

Sophicfire 是一个先给 AI 用、再给人用的 NURBS / SubD / 网格建模软件。AI 通过 MCP 直接调用它的命令、读它的模型、检查自己的结果；人在同一个窗口里看到 AI 的每一步，随时接手或撤销。

## 为什么需要一个“给 AI 用”的建模软件

AI 已经能读懂需求、看懂参考图、写出代码，但要把这些变成一个能用的三维模型，还缺一层：**一个让 AI 可靠地动手的地方**。

今天 AI 做三维，大致有三条路，各有一道过不去的坎：

| 路子 | 做出来的东西 | 卡在哪里 |
|---|---|---|
| 生成式“文字 / 图片转 3D” | 一团网格 | 尺寸不准、拓扑乱、不能按尺寸改；做不了要加工、要出图、要复改的设计 |
| 让 AI 写脚本驱动现有建模软件 | 真实的几何 | AI 只能盲写代码，再靠截图猜结果；软件是给人点鼠标设计的，很多操作要“看着点”才做得了 |
| 给现有建模软件接 MCP | 真实的几何 | 接口只是把软件的一小部分暴露出来；命令要什么、模型里有什么、做得对不对，AI 大多还得猜 |

问题不在 AI 不够聪明，而在这些软件**原生是给人用的**：人靠眼睛看、靠鼠标点、靠经验知道下一步，软件不必把这些说清楚。AI 没有这些，它需要软件把一切说出来。

Sophicfire 从一开始就按这个要求设计。衡量每一项工作只问一件事：**做完以后，AI 是不是更少猜、更懂、做得更对。**

![AI 通过 MCP 在 Sophicfire 里建的一辆中置引擎跑车](docs/tutorials/book/img/ai/gt_model.jpg)

*AI 通过 MCP 在 Sophicfire 里建的一辆中置引擎跑车，建模窗口里带线框显示。所有零件全是 NURBS，没有一块网格。*

![同一辆车在 Sophicfire 的渲染窗口里](docs/tutorials/book/img/ai/gt_render_window.jpg)

*同一个文档在渲染窗口里：它跟着建模视图，实时显示。*

![同一辆车的 AI 效果图：停在海边公路上](docs/tutorials/book/img/ai/gt_render.jpg)

*同一个视角的 AI 效果图：车的形状和角度来自模型，环境和光影由 AI 生成。*

![AI 通过 MCP 建的一辆跑车：左边是成品，右边是同一个模型的曲面](docs/tutorials/book/img/ai/car_mcp.png)

*AI 看着参考照片，通过 MCP 在 Sophicfire 里建的一辆 1960 年代末的美式跑车。左边是成品，右边是同一个模型的曲面：九百多个零件全是 NURBS，没有一块网格，每个都能单独选中接着改。（图里隐藏了车标和字样。）*

![同一辆车的 AI 效果图：停在混凝土房子前](docs/tutorials/book/img/ai/car_render.jpg)

*同一个模型的 AI 效果图：“AI 出图”把当前视图的干净图片和一段提示词交给 AI 图像工具，车的形状和角度来自模型，环境和光影由 AI 生成。（图里去掉了车标和字样。）*

## 它跟市面上建模软件的不同

### 1. 每个命令都能被 AI 读懂

- 1314 个命令，每一个的结构都从命令本身自动导出：要哪些输入、什么顺序、每一步要点、数、曲线、面还是边，每个选项的类型、取值、默认值、会不会被记住。命令改了，说明自动跟着变，永远对得上。
- 其上再有手写的指南：对 AI 开放的 1297 个命令、1246 种节点每一个都有一份，另有 48 个建模话题，例子都真跑过。
- AI 用 `describe_command`、`find_commands`（按白话找命令）、`get_guide` 查，而不是去读给人看的帮助网页。

### 2. 模型是读得懂的设计，不只是一堆几何

- `get_scene`、`get_object` 直接给出每个物体的大小、是否封闭、体积。
- `list_faces`、`list_edges` 把实体的每个面、每条边编号列出：类型、位置、邻居、相切、圆角。每个面和边还有**名字**（`top`、`hole1.wall`、`side.north|top`），改模型以后名字还在，编号会变名字不变。
- AI 说“给 top 面和 side.north 之间的边倒 R2”，不用算坐标、不用点屏幕。

### 3. 先计划、再做、再核对

- `batch` 一次交一串操作，算一步撤销，中间失败整串退回；加 `dry_run=true` 先在副本上预演，报告每一步会做出什么，模型不变。
- `check` 用数字回答：实体有效吗、封闭吗、最薄壁厚多少在哪里、零件之间干涉还是留了间隙、能不能 3D 打印、对不对称、曲面接缝是 G0 / G1 / G2、尺寸是不是要求的值。AI 交结果前自己核对，不靠截图。
- `run_command` 的回答直接告诉 AI 新做了什么、改了什么、出了什么错。

### 4. 用意图说话，坐标由软件算

- `intent`、`push_face`、`select_parts` 这类工具让 AI 按意图下命令：“在这个面中心打一个通孔”“这座楼做成扭转的体量”，具体坐标和步骤由 Sophicfire 算。
- 意图展开成哪些普通命令，AI 看得到，学得会，也能自己改。

### 5. 代码算，命令落地

- AI 可以用 JavaScript 或 Python 算几何（`run_code`），但结果落到模型里时，变成**可重放的命令**：一步撤销、有记录、可以改参数重算、可以存成带滑条的生成器。
- 节点编辑器和代码用同一套命令，AI 和人都能接着改。

### 6. 领域知识也是数据，不是只给人看的教程

- 建筑：体量到楼层、立面、结构，各种建筑风格和设计手法整理成可调用的库（79 个设计手法文件）。
- 曲面、硬表面、有机硬表面、雕刻、SDF、体素、首饰、地形、装饰纹样：每个领域都有 AI 能查的方法和能跑的例子。
- 建模方法本身也写给 AI：先看参考图里的比例和关系，再做大形，再加细节；先做干净的基础曲面，再把细节投到它上面。

### 7. 人始终在场

- AI 的每一步都在 Sophicfire 里显示，标着 [AI]，人可以撤销。
- 权限分三级：只读、建模、完全（含代码生成器），由人在软件里设定。
- AI 不在后台偷偷改文件；模型就是人眼前的这个模型。

### 8. 能力用分数量，而不是靠感觉

- 用**没见过答案的新 AI 会话**做固定的任务库，打分、找卡点。
- 上一次完整评分给全部命令、节点、话题逐项打分（3242 项）：命令平均 4.31 / 5，节点 4.50，话题 4.13。找到的卡点直接变成接下来要做的事。

## 一张表看区别

| | 给人用的建模软件 + MCP | 生成式三维模型 | Sophicfire |
|---|---|---|---|
| 几何 | 精确 NURBS / 实体 | 网格，尺寸不准 | 精确 NURBS / SubD / 实体 / 网格 |
| AI 怎么知道命令要什么 | 读人看的帮助，或试错 | 不适用 | 每个命令自动导出的结构 + 指南 |
| AI 怎么知道模型里有什么 | 截图、少量查询 | 不适用 | 物体、面、边全部可查，面边有稳定的名字 |
| AI 怎么知道做对没有 | 看截图 | 看图 | `check` 用数字回答 |
| 改设计 | 常常删了重画 | 重新生成 | 改参数重算、按名字改面和边 |
| 人能不能接手 | 能 | 很难 | 每一步可见、可撤销、可接着改 |
| AI 能力怎么量 | 没有 | 看图主观评 | 固定任务库，新会话打分 |

## 现在还不够的地方

说清楚这些，比只说优点更重要：

- 布尔、圆角、修剪和混接：固定的 79 道难例现在都能过，但有些形状还做不出来：要停在光滑曲面中间的圆角、带折痕的曲面抽壳、用任意形状切光滑的 SubD（用平面切可以，别的形状要先转成 NURBS）。做不出来时应当说明原因，并保持模型原样。
- 和别的软件交换文件还有缺口：STEP 和 IGES 不带网格，SubD 写成 NURBS 曲面；IFC 里少数几种形状读不了；USD 不读动画、相机和灯光；还不支持 FBX。
- 一张参考图本身就信息不全，AI 照一张图做不可能完全准。有参考模型时，AI 可以边比较边改，做上几轮；只有一张图时，先求像、再求准。
- 有几个命令只试了一部分：打印只试了输出 PDF，导入 OSM 只读了本地文件，导出链接图块的写文件部分只有单元测试。
- 支持 macOS 26 或更新（Apple 芯片），以及 64 位 Windows 10、11（显卡要支持 OpenGL 4.1；环境场景要支持 Direct3D 12 的显卡）。0.6.1 起有 Linux 版（64 位，Ubuntu 24.04 或同样新的发行版），暂时没有渲染窗口。Windows 版和 Linux 版没有签名，也不会自己检查更新。

## 为什么说它是“基础设施”

建模软件过去是人的工具；AI 来了以后，它应该同时是 AI 的工具，而且是 AI 能真正掌握的工具。Sophicfire 要做的是这一层：AI 用它把想法变成准确、可改、可加工的三维模型，人用它看着、指导、接手。上面可以接任何 AI 客户端、任何领域的应用；下面是开放的源码（MPL-2.0）和开放的数据格式。

AI 怎么理解用户、怎么读参考图、怎么找资料，主要是 AI 自己的事；Sophicfire 负责的是让 AI 一旦知道要做什么，就能**准确、可靠、可检查地**把它做出来。

## 现在有什么

| | 说明 |
|---|---|
| 给 AI 用 | `Sophicfire --mcp`：70 多个 MCP 工具，看模型（物体、面、边、顶点，按编号和名字）、打命令、一串操作预演和撤销、用数字检查、意图、节点、脚本；1297 份命令指南、1246 份节点指南、48 个建模话题，例子都真跑过；三级权限（只读、建模、完全）。见 [mcp.md](docs/mcp.md) |
| 建模 | 1314 个命令（NURBS 曲线、曲面、实体，SubD，网格，SDF，直接建模，雕刻、体素，首饰，草图和建筑工具），用法见 [docs/commands](docs/commands)，程序里用 `CommandHelp` 看 |
| 节点 | 节点编辑器和播放器，1900 多种节点 |
| 教程 | 《Sophicfire 教程》36 章（PDF：[中文](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Guide-zh.pdf)、[English](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Guide-en.pdf)）、《节点教程》23 章（PDF：[中文](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Nodes-zh.pdf)、[English](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Nodes-en.pdf)）；目录和源文件在 [docs/tutorials/book](docs/tutorials/book) |
| 文件 | 读写 `.3dm`、STEP、IGES、IFC、SketchUp 的 `.skp`、STL、OBJ、glTF 和 USD；导入 DXF |

## 下载

安装包在 [Releases](https://github.com/sophicfire/sophicfire/releases) 页面，Mac（macOS 26 或更新、Apple 芯片）：打开 `.dmg`，把 Sophicfire 拖进“应用程序”。Windows（64 位 Windows 10 或 11）：运行 `.exe` 安装，或者解开 `.zip` 直接打开 `Sophicfire.exe`；Windows 版还没有签名，第一次打开会弹出提示，点“更多信息”，再点“仍要运行”。Linux（64 位，Ubuntu 24.04 或同样新的发行版）：把 `.tar.xz` 解开放到任何地方，运行里面的 `Sophicfire`；运行 `add-to-menu.sh` 可以把它放进应用菜单。接上 AI 客户端的方法见 [mcp.md](docs/mcp.md)。

## 构建和运行

需要 macOS、CMake、Ninja、Qt 6 和 OpenCASCADE（`brew install cmake ninja qt opencascade`）。

```bash
git submodule update --init --depth 1
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/opt/homebrew
cmake --build build
open build/Sophicfire.app
```

- 开发时从磁盘读取注册表，不用重新编译：`build/Sophicfire.app/Contents/MacOS/Sophicfire --registry registry`
- 保存窗口截图后退出：`... --screenshot out.png`（加 `QT_QPA_PLATFORM=offscreen` 可以不弹窗）
- 启动时自动输入命令：`... --run "Line;0,0,0;10,0,0"`，再加 `--save-as out.3dm` 可以保存结果
- 启动时把透视视口转一个角度：`... --orbit -150,-30`（等于右键拖动这么多像素）
- 模拟光标停在某视口的某个世界坐标处（看捕捉标记）：`... --hover Top,30,0,0,5,4`（最后两个数是像素偏移）
- 测试：`ctest --test-dir build`
- 默认是优化过的构建（RelWithDebInfo）；要调试时用 `cmake -B build -DCMAKE_BUILD_TYPE=Debug`。Debug 构建下曲面计算和显示会慢好几倍。
- 测量转动视角的速度：`... file.3dm --bench-orbit 30`（把透视视口转 30 次，打印每帧的时间和各部分所占的时间，然后退出）

## 目录

| 目录或文件 | 内容 |
|---|---|
| `src/` | 程序界面（C++20 + Qt 6 Widgets） |
| `src/core/` | 核心库，不依赖 Qt：文档、`.3dm` 读写、命令系统、各命令 |
| `tests/` | 自动测试 |
| `assets/icons/` | Sophicfire 自己的图标（SVG），每个已实现的命令一个 |
| `third_party/opennurbs/` | McNeel 官方 openNURBS（git 子模块，固定在发布版本） |
| `registry/` | 命令注册表：`commands.json`（命令和状态）、`actions.json`（命令 + 选项）、`layouts/default.json`（菜单、工具栏、侧栏） |
| `data/` | 指南、风格、设计手法、构件、示例等数据，编译时放进程序 |
| `tools/registry/` | `check_registry.py` 检查注册表的完整性 |
| `docs/` | 教程、命令用法、MCP 说明（源码注释里提到的有些 `docs/commands` 文档是内部工作记录，不在这里） |

## 点亮一个命令

1. 实现命令：`src/core/commands/` 里加一个类，再登记到 `src/core/CommandTable.cpp`。
2. 在 `registry/commands.json` 里把它的 `status` 从 `planned` 改成 `done`（部分完成用 `partial`）。
3. 自己画它的图标（SVG，不用也不描摹别人的图标），存为 `assets/icons/<命令 ID>.svg`；按钮的灰色占位图会自动换成新图标。用 `--icon-sheet out.png` 可以把所有图标按几种尺寸渲染出来检查。
4. 运行 `python3 tools/registry/check_registry.py`。

## 来源和合规

- 图标全部由本项目绘制，不使用也不描摹 Rhino、McNeel 或第三方图标包的图标。
- 命令名和菜单安排按使用 NURBS 建模软件的人的习惯来；界面文字、说明、图标和代码都是自己写、自己画的，不包含 McNeel 的文字、图标或程序资源。
- Rhino 是 Robert McNeel & Associates 的商标。Sophicfire 和 McNeel 没有关系；读写 `.3dm` 用的是 McNeel 公开的 openNURBS。
- SketchUp 是 Trimble Inc. 的商标。Sophicfire 和 Trimble 没有关系；读写 `.skp` 用的是开源的 OpenSKP。

## 许可证和商标（License and trademark）

- Copyright (c) 2026 Wendong Wang。Sophicfire 按 [Mozilla Public License 2.0](LICENSE)（MPL-2.0）开源，作者见 [AUTHORS](AUTHORS)。
- 「Sophicfire」这个名字和它的标志是 Wendong Wang 的商标。MPL-2.0 不授予任何商标权（第 2.3 节）：改过或另行发布的版本要换用别的名字和标志，可以如实写明「基于 Sophicfire」，并保留 [NOTICE](NOTICE) 和源文件里的版权行。
- 用到的第三方组件和它们的许可证见 [NOTICE](NOTICE) 和 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)；程序里在「帮助 > 关于 Sophicfire」可以看到。版权行、构建编号、文件里的写入标记见 [docs/legal/provenance.md](docs/legal/provenance.md)。
