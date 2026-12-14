---
book: Sophicfire 教程
chapter: 12
title: 分析和检查
kicker: 量尺寸，查模型是否完好，看它多顺、多陡、多厚
---

::lead
模型看着对，也可能是错的：一条看不见的缝，一面薄得打印不出来的壁，一个脱不了模的面。分析命令回答三类问题。多大：长度、面积、体积。完好吗：封闭、有效、没有散开的边。形怎样：顺还是有折、陡还是平、厚还是薄。答案以数字出现在命令行上，或者以颜色画在模型上。
::

::learn 本章你会学到
- 量：`Distance`、`Length`、`Area`、`Volume`
- 查：`Check`、`ShowEdges`，用 `Cap` 和 `JoinEdge` 补缝
- 看形：`Zebra`、`CurvatureAnalysis`、`DraftAngleAnalysis`、`ThicknessAnalysis`
::

::hero sf12/zebra.png
一张柔和曲面上的斑马纹：条纹流畅的地方，曲面就是顺的。
::

::fig {lang}/sf12/diagram_analysis.svg
问模型的三个问题：尺寸、完好、形。
::

## 量

选中东西，运行命令；答案出现在命令行上。一个 50 × 40 × 30 的盒子：

```
Box 0,0,0 50,40,0 30
SelAll
Volume
Area
Distance 0,0,0 50,40,30
```

`Volume` 回答 `Volume = 60000.000 mm³`，`Area` 回答 `Area = 9400.000 mm²`，`Distance` 给出两点之间的直线距离（70.711），以及沿 X、Y、Z 的分量。`Length` 给出曲线和边的长度。`What` 详细描述任何选中的物体：类型、各个面、包围盒。

## 完好吗？

`Check` 在选中的物体里找错误，说出它找到了什么。对那个盒子：“Closed solid, 6 faces, 12 edges.”（封闭实体，6 个面，12 条边）。哪个东西不听话，比如布尔运算不肯收，或者从别的程序来的文件，就对它运行 `Check`。

::step sf12/naked.png
一个拿掉了顶面的盒子（`DeleteFaces`，再点顶面）是开放的。`ShowEdges` 标出它的外露边，也就是只有一侧有面的边：
::

```
Box 0,0,0 40,30,0 20
DeleteFaces
SelAll
ShowEdges EdgeType=Naked Keep=Yes Enter
```

`ShowEdges` 还在命令行上数出有几条。`Cap` 用一个平面把这样的平面开口封上，又成了实体。本该接上、却隔着一点点的边，用 `JoinEdge` 接上。

## 形怎样？

::pair
sf12/zebra.png | `Zebra`：映出来的条纹。条纹断开的地方，曲面也断开
sf12/curvature.png | `CurvatureAnalysis Style=Mean`：红色弯得最厉害，蓝色最平
::

曲面就是第 5 章的网格曲面。选中它，运行 `Zebra`，再 `ZebraOff`；然后 `CurvatureAnalysis Style=Mean`，再 `CurvatureAnalysisOff`。颜色和条纹在着色视图里显示。

::pair
sf12/draft.png | `DraftAngleAnalysis`：绿色是斜得够、能朝上脱模的地方，红色是倒扣的地方
sf12/thickness.png | `ThicknessAnalysis`：一个抽壳成壁厚 2 的盒子，全部在 Min 1 和 Max 5 之间
::

```
Sphere 0,0,0 20
SelAll
DraftAngleAnalysis Direction=WorldZ Min=0 Max=10
```

`DraftAngleAnalysis` 量曲面各处相对一个拔模方向（这里是向上）有多陡：大于 `Max` 是绿色，小于 `Min` 是红色。零件能不能注塑或铸造，就看这个。`ThicknessAnalysis` 按壁厚给封闭物体上色：比 `Min` 薄的地方红色，比 `Max` 厚的地方蓝色。太薄打印不出来的壁，它都能找出来。

```
Box 0,0,0 50,40,0 30
Shell Thickness=2
SelAll
ThicknessAnalysis Min=1 Max=5
```

每种分析都用它的名字加 `Off` 关掉：`DraftAngleAnalysisOff`、`ThicknessAnalysisOff`。

::fig {lang}/sf12/tab.png frame
((1)) 曲面工具页上的分析工具：((2)) `CurvatureAnalysis` 曲率分析；((3)) `ShowEdges` 显示边缘；((4)) `ShowDir` 显示物件方向，显示曲线的方向和曲面朝哪一侧。“分析”菜单里有全部这些命令。
mark 587,36,21 1
mark 1120,62,18 2
mark 1150,62,18 3
mark 1211,62,18 4
::

::tip 发文件之前
三项检查能抓住大多数问题：对所有东西 `Check`（没有错误），对实体 `ShowEdges`（没有外露边），对看得见的曲面用 `Zebra` 看一眼。要打印的话，再加 `ThicknessAnalysis`，把你的打印机能打的最薄壁厚设成 `Min`。
::

::ai 交给 AI
AI 客户端检查自己做的东西：`check` 对场景做完好性检查，列出哪里有问题以及该运行什么命令；`get_object` 给出封闭与否、体积和面积；分析命令给模型上色，供它的 `screenshot` 看。它也能用 `Distance` 和 `Volume` 量，从命令的回答里读数字。
::

::recap 小结
- `Distance`、`Length`、`Area`、`Volume` 和 `What` 给出数字。
- `Check` 找错误；`ShowEdges` 找外露边；`Cap` 和 `JoinEdge` 把缝补上。
- `Zebra` 和 `CurvatureAnalysis` 看顺不顺；`DraftAngleAnalysis` 看对拔模方向有多陡；`ThicknessAnalysis` 看壁厚。
::

**练一练**：做出第 6 章练习里的盖子，求它的体积。再把另一个盒子抽壳成 0.6 的壁厚，对两个都运行 `ThicknessAnalysis Min=1 Max=5`：哪一个薄得打印不出来？
