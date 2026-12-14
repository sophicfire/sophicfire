# Changelog

Sophicfire 的每个正式版在这里各有一节，中英两份，发布说明由 `tools/release/notes.py` 从这里生成（`docs/commands/release.md`）。
版本号按语义化版本：修 bug 升第三位，加功能升第二位，文件或插件不兼容时升第一位。

Each stable release of Sophicfire has a section here, in Chinese and English; the release notes are made from it by
`tools/release/notes.py` (`docs/commands/release.md`). Semantic versioning: fixes raise the third number, new features
the second, changes that break files or plug-ins the first.

## 0.1.0 - 2026-12-14

### 中文

第一个公开版本：给 AI 用的三维建模软件，人在窗口里看着、随时接手。

- **NURBS 建模：** 一千多个命令，涵盖曲线、曲面、实体、网格和细分曲面，读写 3dm；命令行可以一次输入整行命令和选项。
- **实体编辑：** 推拉、移动、偏移面，相邻面自动接上；倒圆角和倒角（含变半径）、布尔、加厚、移除特征；在面上画形状直接切、加、分块。
- **节点式参数化建模：** 节点编辑器、子网、循环、JavaScript 和 Python 脚本节点，结果可以烘焙成普通物体；可以装原生节点包。
- **SDF 和雕刻：** 有符号距离场造型（平滑并、差、交）、体素、雕刻、重新布线；可以转成网格或曲面。
- **给 AI 用：** 内置 MCP 服务，AI 客户端可以读场景、按名字找面和边、执行命令、看截图、预演后再做；每一步在窗口里标为 [AI]、都能撤销；权限分三级，在“工具 > MCP 权限”里设。
- **建筑：** 从体块生成建筑（含曲面和非正交形体）、切楼层、实时面积和明细表、门窗构件库、建筑风格和设计手法库、结构选型建议、日照和风的快速分析与图解。
- **做得出来的曲面：** 曲面上等距分点、分格（EqualDistance）；弹性膜结构，锚点和网格随时能改（Membrane）；曲面拆成少数几种平板，带龙骨、盖缝条和封边（FlatPanels）。
- **规则几何和首饰：** 尺规作图的花窗格、拱和线脚、比例分析、形式语法；首饰的戒圈、宝石镶口和生产检查。
- **修改器和导出：** 物体的修改器堆栈、参考副本；导出 glTF 和 USD；导入 DXF（装了转换器时也能打开 DWG）。
- **界面：** 中文和英文界面，自己的图标；“帮助 > 关于”里有版本、许可证和第三方库；“帮助”菜单里可以检查新版本。

### English

The first public release: 3D modeling made for AI, with a person watching in the window and free to take over at any time.

- **NURBS modeling:** over a thousand commands for curves, surfaces, solids, meshes and subdivision surfaces, reading and
  writing 3dm; a whole command line with its options can be typed at once.
- **Solid editing:** push, move and offset faces with their neighbours following; fillets and chamfers (variable
  radius too), Booleans, thicken, remove feature; shapes drawn on a face cut, add or split directly.
- **Node-based parametric modeling:** a node editor with subnets, loops, and JavaScript and Python script nodes; results
  bake into ordinary objects; native node packs can be installed.
- **SDF and sculpting:** signed distance field modeling (smooth union, difference, intersection), voxels, sculpting and
  remeshing, convertible to meshes or surfaces.
- **For AI:** a built-in MCP server: AI clients read the scene, find faces and edges by name, run commands, look at
  screenshots and preview before they act; every step is marked [AI] in the window and can be undone; three permission
  levels, set in Tools > MCP Permissions.
- **Architecture:** buildings from masses (curved and non-orthogonal ones too), floors cut from the form, live areas and
  schedules, a library of doors, windows and components, architectural styles and design moves, structural system
  suggestions, quick sun and wind analysis with diagrams.
- **Surfaces that can be built:** points and cells at even distances along a surface (EqualDistance); an elastic membrane
  whose anchors and mesh stay editable (Membrane); a surface covered with flat panels of a few shapes, with their frame,
  cover strips and closed edges (FlatPanels).
- **Rule-based geometry and jewelry:** compass-and-ruler tracery, arches and mouldings, proportion analysis, shape
  grammars; ring sizes, gem settings and production checks for jewelry.
- **Modifiers and exchange:** a modifier stack on any object, reference copies; glTF and USD export; DXF import (and
  DWG, when a converter is installed).
- **Interface:** Chinese and English, with its own icons; Help > About shows the version, the licence and the
  third-party libraries, and the Help menu checks for new versions.
