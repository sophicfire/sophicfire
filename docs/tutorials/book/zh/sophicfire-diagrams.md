---
book: Sophicfire 教程
chapter: 31
title: 图解和分析图
kicker: 白底、黑线、红色是操作：从模型直接出建筑图解
---

::lead
方案汇报里最常见的图，是一组分步的体量图：场地、挤出、切、压、挖……每一步一格，红色标出这一步做了什么，虚线是上一步的样子。还有日照、风、视线这些分析图。Sophicfire 用同一套图解语法直接从模型画出它们：白底，体量顶面白、侧面极浅的灰，黑色轮廓，背后的边是灰色虚线，红色是操作。图是矢量的，导出 SVG、PDF 或 PNG；模型一改，图跟着重画。
::

::learn 本章你会学到
- `Diagram`：选中的物体、图层、内置示例或分镜，画成一格或一组
- 图解角色 `Role=`：哪个是操作（红）、哪个是去掉的、哪个是上一步
- `Analysis`：日照、日照时数、风、视线
- `DiagramViews`：存在文件里、跟着模型更新的图解视图
- 图解窗口
::

::hero diagrams/steps_example.png
`Diagram Source=Example`：内置的六步示例：场地、挤出、切、压、挖入口、功能。
::

## 一格图：Diagram

::pair
diagrams/axon.png | `Diagram View=Axon`：两个体块的轴测
diagrams/plan.png | `Diagram View=Plan`：同样的两个体块，平面
::

::step diagrams/axon.png
选中要画的物体：

```
Box 0,0,0 30000,20000,0 24000
Box 40000,0,0 60000,30000,0 15000
Diagram Source=Selection View=Axon Export=massing.png
```

回话：

```
Diagram: 1 tiles written to massing.png; checks: all good
```

最后的检查看图有没有问题（文字重叠、线太细、东西出了框……）。不带 `Export=` 时打开图解窗口预览。
::

::step diagrams/plan.png
`View=` 有 `Axon` 轴测、`Plan` 平面、`Section` 剖面、`Viewport` 按当前视口的方向。

`Kind=` 换一种图：`Steps` 分步（默认）、`Exploded` 按层炸开的轴测、`ProgramStack` 功能叠层、`SectionPerspective` 剖透视。
::

## 分步图

::step diagrams/steps_example.png
分步图有三种来源：

- `Source=Layers`：建一个顶层图层叫 `Diagram`，每一步一个子图层，子图层的名字就是这一格的标题（比如 `EXTRUDE  挤出`），按图层的顺序排。放在 `Diagram` 图层本身上的物体（周边、地块线）每一格都画。
- `Source=Storyboard`：分镜里建好的每一帧一格，每一帧自动和上一帧比，新加的标红，去掉的画红虚线。
- `Source=Example`：两个内置示例，看效果用。
::

::step
物体在图里是什么，由它的图解角色决定。选中物体：

```
Diagram Role=operated
```

常用的角色：`operated` 这一步的操作（叠红）、`removed` 这一步去掉的（红虚线）、`previous` 上一步（黑虚线）、`context` 周边（灰细线）、`sun`、`landscape`、`water`（黄、黄绿、蓝）、`program:res`、`program:off`……（功能色，自动出图例）、`person`、`tree`、`arrow`。`Role=None` 清掉。角色存在物体上，随文件保存。
::

::tip 一种语法
所有图解都用同一套语法：白底、黑线、红是操作、黑虚线是上一步、黄是阳光、黄绿是景观、功能用灰阶加品红。它也是这本书里步骤图的画法。
::

## 分析图：Analysis

::step diagrams/analysis.png
选中建筑：

```
Analysis Export=analysis.png
```

一次出四张：日照和阴影、日照时数、风、视线，每张都用同一套图解语法画（`HeatMap=Yes` 改成热力图）。`SunlightCode=Yes` 按国标算日照，`FacadeRadiation=Yes` 算立面辐射，`AnnualWind=Yes` 用全年的风。不带 `Export=` 时打开分析窗口，在里面选地面、周边和日期。

这些分析求的是快和好看，用来比较方案，不是工程计算。
::

## 跟着模型走的图：DiagramViews

::step diagrams/view_axon.png
```
DiagramViews New=Axon Name=Massing Export=massing.png
```

`DiagramViews` 把一张图解存在文件里：某层的平面（房间按功能上色）、沿剖切线的剖面、轴测、立面、分步、分析、面积表、结构卡片、方案比较。打开的视图在模型停下来一秒后重画；几张可以排成一张图纸，上面带标题栏。不带选项运行打开“图解视图”窗口。
::

::step
按比例的平、立、剖面线图（墙涂黑、门有开启线、窗三条线）是另一组命令：`DrawingView`、`DrawingSheet`、`ExportSheets`，见第 11 章。
::

## 图解窗口

::fig {lang}/diagrams/diagram_window.png frame
`Diagram` 不带 `Export=` 时打开这个窗口：上面选画什么（选中的物体、Diagram 图层、全部、示例、分镜的帧）、视图和样式，下面选图的种类，填标题和说明；底下一行是格数和检查结果，右下角导出 SVG、PDF 或 2 倍的 PNG。AI 行的“图解”按钮、出图菜单 > 图解也打开它。
::

::ai 让 AI 来做
AI 客户端有专门的 `diagram` 工具：设角色、出图、读检查结果；`storyboard` 工具一帧帧建分步图。`get_guide topic=diagrams` 是写给 AI 的方法。AI 建模时顺手给每一步的物体设好角色，最后一条命令就能出整套分步图。
::

::recap 小结
- `Diagram Source= View= Kind= Export=`：一格或一组，SVG、PDF、PNG。
- 分步：`Diagram` 图层的子图层、分镜的帧，或示例。
- 角色：`Diagram Role=operated|removed|previous|context|...`。
- 分析：`Analysis`（日照、时数、风、视线）。
- 会更新的图：`DiagramViews New=...`。
::

**练一练**：建 `Diagram` 图层和三个子图层 `MASS`、`CUT`、`LIFT`；在第一层放一个盒子，第二层放同一个盒子减去一角（被减掉的那块设 `Role=removed`），第三层把一半抬高（抬高的部分设 `Role=operated`）；然后 `Diagram Source=Layers Export=steps.svg`。
