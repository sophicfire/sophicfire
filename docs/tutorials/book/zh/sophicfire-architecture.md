---
book: Sophicfire 教程
chapter: 29
title: 建筑：体量、楼层、构件、风格、结构
kicker: 从一个体块开始，一步一步长成房子
---

::lead
做建筑方案，最先定的是体量：多大、多高、斜不斜、扭不扭。体量定了，再切楼层、开窗、上屋顶，选一种风格，看看结构怎么撑。Sophicfire 把这几步做成了几条命令：`MassForm` 做体量，`FloorsFromMass` 切楼层，`BuildingFromMass` 一次长成带楼板、墙、窗的房子，`ArchStyle` 按风格做，`StructureLayout` 画出结构。每一步的结果都是普通的 NURBS 物体，随时可以接着手改。
::

::learn 本章你会学到
- `MassForm`：斜、扭、收分……按顺序写的体量操作
- `FloorsFromMass` 切楼层，数面积
- `BuildingFromMass`：一个体量一次变成房子
- 构件类型 `ComponentType`：窗、门、百叶、楼梯的数据
- `ArchStyle`、`ArchStyleSheet`：按建筑风格做，多种风格并排比较
- 结构：`StructureSuggest`、`StructureLayout`、`StructureFunicular`
::

::hero arch/hero.png
左边一个盒子 `ArchStyle Style=modernist`：底层架空、带形窗；右边一个向东倾斜 12° 的体量，`BuildingFromMass` 把它做成玻璃幕墙的办公楼，墙就是体量本身的斜面。
::

## 四步

::fig {lang}/diagram_arch_steps.svg
体量 → 楼层 → 房子 → 风格。每一步都在上一步的结果上做，红色是这一步加的东西。
::

::step
这几条命令在草图菜单 > 建筑对象里：体块形（MassForm）、形体切楼层（FloorsFromMass）、由体块建楼（BuildingFromMass）。`ArchStyle` 没有菜单项，直接输入，或者在 AI 行的“建筑程序化”窗口里点“建筑风格”卡片。

本章的数字都是毫米（新文件的默认单位）：30000 就是 30 m。
::

## 体量：MassForm

::pair
arch/lean_mass.png | `lean=12,toward=E,from=3`：从第 3 层起向东倾斜 12°
arch/twist_mass.png | `twist=60;taper=0.7`：90 m 高，扭 60°，顶上收到 0.7
::

::step arch/lean_mass.png
先画平面（一条闭合曲线），选中，运行：

```
Rectangle 0,0,0 30000,18000,0
MassForm Ops=lean=12,toward=E,from=3 Height=31500 StoreyHeight=3500 DeleteInput=Yes
```

`Ops` 是按顺序写的操作，分号隔开。斜的墙是真正的斜平面；`from=3` 说从第 3 层开始斜，下面两层直立。
::

::step arch/twist_mass.png
```
Rectangle 0,0,0 24000,24000,0
MassForm Ops=twist=60;taper=0.7 Height=90000 DeleteInput=Yes
```

回话：

```
twist 60° over 90 m (2.308° a storey)
```

扭转的侧面是直纹曲面，准确地穿过每一个截面。

其他操作：`taper` 收分、`pyramid` 收成尖、`bend` 弯、`ramp` 和 `pull` 切出坡屋面（1:12 以下会说可以走上去）、`pixel` 把体量切成格子再按规则挖、推、错开、`stack` 一层层转着堆、`path` 让平面沿一条曲线走。`Form=` 还能在操作的结果上再做一种形（flow、shell、crumple……）。
::

## 楼层：FloorsFromMass

::step arch/floors.png
选中一个体量（任何封闭的实体都行）：

```
Box 0,0,0 30000,20000,0 40000
FloorsFromMass Levels=New First=4500 Typical=3600
```

首层 4.5 m，往上每层 3.6 m，一共 11 块楼板。回话按层列出标高、面积和周长：

```
11 slabs on 11 levels, 6600.0 m2 counted
```

面积在每层楼面以上 1.2 m 处切出来算，所以斜墙、收分的体量也算得对。
::

## 房子：BuildingFromMass

::hero arch/lean_building.png
同一个倾斜的体量，`BuildingFromMass` 之后：10 层、5400 m²，斜的立面是一整片玻璃幕墙，1216 块玻璃全是平板。
::

::step
选中体量，运行：

```
BuildingFromMass Structure=None
```

楼板跟着体量的真实截面，墙就是体量自己的表面（斜处斜，扭处扭，弯处弯），窗按每个立面的长和高排。回话会说层数、面积、净高不到 2.2 m 的部分、幕墙的板有多少平、多少要冷弯。原来的体量被藏起来；`Show` 再改它，房子跟着重做（`Live=Yes`）。

常用选项：`Function=` 用途（office、residential……），`Window=` 窗型（curtain、ribbon、punched……），`Walls=Upright` 每层做成直立的棱柱，`Structure=Auto` 一起放柱子。
::

::tip 只要楼层
`FloorsFromMass` 只切楼板、数面积，比 `BuildingFromMass` 快得多，适合早期反复调体量。
::

## 构件：ComponentType

::step
窗、门、洞口、窗框、百叶、格栅、遮阳屏和楼梯，在 Sophicfire 里都是数据（构件类型），草图工具、建筑物体（`ArchDoor`、`ArchWindow`）和 `BuildingFromMass` 共用：

```
ComponentType List=Yes
ComponentType Describe=arch-window
ComponentType Edit=arch-window FrameWidth=80
```

`Edit` 改的是这个文件里的类型（库不变），用这个类型的窗都在同一步里重做，回话说重做了几个。`Duplicate=` 复制一份另起名字，`Reset=` 恢复库里的样子。
::

## 风格：ArchStyle

::pair
arch/modernist.png | `ArchStyle Style=modernist`：底层架空、带形窗、平屋顶
arch/classical.png | `ArchStyle Style=classical`：基座、柱廊、檐口，三段式立面
::

::step arch/modernist.png
选中一个或几个体量：

```
Box 0,0,0 24000,14000,0 12000
ArchStyle Style=modernist
```

风格决定层高、开间、窗、屋顶、三段式立面、架空、柱廊、基座和颜色。做出来的东西分在 Building::* 一组图层上（楼板、玻璃、窗框、墙、屋顶……），体量被藏起来。
::

::step arch/classical.png
风格库有两百多种：历史风格、地方传统、现代流派，也有以建筑师命名的（`tadao-ando`、`toyo-ito`……）。`ArchStyle List=Yes` 列出全部，`Describe=modernist` 说一种风格的特征和代表作品；`Mix=` 两种按比例混合（如 `classical:0.6` 加 `modernist:0.4`）。
::

::step arch/style_sheet.png
同一个体量，几种风格并排看：

```
ArchStyleSheet Styles=classical,modernist,chinese-courtyard,beaux-arts Export=styles.png
```

比较图只是一张图，不加到模型里；挑中一种，再用 `ArchStyle Style=` 做出来。
::

::fig {lang}/arch/arch_window.png frame
AI 行的“建筑程序化”（工具菜单 > 建筑程序化…）打开这个窗口：建筑、场地、结构和立面、景观几组工具，每张卡片要么在节点编辑器里打开一个例子（滑块和视图里的手柄改它），要么启动一个命令或窗口。
::

## 结构

::hero arch/structure.png
一个 36 m 跨的穹顶，`StructureLayout System=steel_gridshell`：2.2 m 的三角网格，515 个节点，964 块平板。
::

::step
三个结构命令都在分析菜单里（结构选型、结构布置、找形偏差），都是概念阶段的估算，要由结构工程师确认：

- `StructureSuggest`：读形状（穹顶、马鞍、筒拱、平），找支承和最大跨度，按理由排出几种候选的结构体系。
- `StructureLayout System=...`：按一种体系画出杆件（主、次、支座分图层），给出杆件深度的经验范围和检查：跨度、矢跨比、网格大小、最长的杆、玻璃板平不平。
- `StructureFunicular`：找同样支座上“只受压”的形，用颜色画出你的形离它有多远：差得少可以做薄壳，差得多说明它在受弯。

`CurvatureLines` 画出曲面的主曲率线：沿着它们分格，板更容易做平。
::

::ai 让 AI 来做
曲的、斜的、扭的房子，AI 用一个调用就能做完体量和房子：`intent op=mass say="..." size=[w,d] height= building=true`，回话附带检查结果。`get_guide topic=architecture` 和 `topic=curved_buildings` 是写给 AI 的方法；`describe_style` 和 `find_styles` 查风格。
::

::recap 小结
- 体量：`MassForm Ops=...`，操作按顺序写，分号隔开。
- 楼层：`FloorsFromMass`；房子：`BuildingFromMass`，墙就是体量的表面。
- 构件：`ComponentType Edit=`，用这个类型的都跟着变。
- 风格：`ArchStyle Style=`；比较：`ArchStyleSheet Styles=`。
- 结构：`StructureSuggest` → `StructureLayout` → `StructureFunicular`，概念阶段用。
::

**练一练**：画一个 40 × 20 m 的矩形，`MassForm Ops=twist=45 Height=60000`；对它运行 `FloorsFromMass` 看总面积；撤销，再运行 `BuildingFromMass`，看回话里幕墙有多少块要冷弯。
