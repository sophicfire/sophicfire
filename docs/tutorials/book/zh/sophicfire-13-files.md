---
book: Sophicfire 教程
chapter: 13
title: 文件和交换
kicker: 保存自己的模型，打开别人的，把模型送去打印机、渲染器和其他程序
---

::lead
Sophicfire 把模型存成 `.3dm` 文件，Rhino 和许多别的程序都读这种格式，所以这里存的模型在别处打开时，图层、图块、尺寸都还在。别的事情靠导入和导出：给打印机和游戏引擎的网格，来自 CAD 的图纸，给渲染器和网页的 glTF、USD。这一章过一遍文件菜单，再把一个零件导出成 STL，然后读回来。
::

::learn 本章你会学到
- `New`、`Open`、`Save`、`SaveAs`
- `Import` 和 `Insert`：把别的文件带进这个模型
- `Export`：STL、OBJ、glTF、USD
- 哪种格式留得住什么
- `Print` 和 PDF
::

::hero sf13/part.png
本章的零件：一个 L 形支架，马上要经 STL 文件走一个来回。
::

::fig {lang}/sf13/diagram_files.svg
三类文件。3dm 什么都留着；网格文件只留形，变成三角面；图片、图纸、场景出得去，回不来成模型。
::

## 文件菜单

::step {lang}/sf13/file_menu.png frame natural=0.3
文件菜单：最上面是新建和打开；然后是保存（保存、另存为、精简保存……）；再往下是把别的文件带进来（插入、导入、导入 IFC）和送出去（导出、导出选中物件、导出 glTF、导出 USD、导出 IFC）；然后是打印。
::

- `New` 新建一个空模型；`Open` 打开一个 `.3dm` 文件、一个 SketchUp 的 `.skp` 文件，或者一张 `.dxf`、`.dwg` 图纸，替换当前模型。
- `Save` 把模型写进它的文件；第一次会问存在哪。`SaveAs` 存成一个新名字，之后接着用这个新文件。（`SaveSmall` 是给用惯了它的人留的：Sophicfire 的文件本来就不存显示网格，已经很小，它和 `Save` 存得一样。）
- “打开最近文件”列出最近的文件；“还原到已保存版本”丢掉上次保存以后的改动。

发文件之前，`Purge` 去掉模型里不再用的东西（空图层、没有实例的图块定义）。

## 带文件进来

`Import` 把另一个文件的物体读进当前模型：`.3dm`、`.skp`、`.dxf`、`.dwg`、`.stl`、`.obj`。它们放在原来的位置，并且是选中的，可以马上挪动。`Insert` 把一个 `.3dm` 当作一个图块带进来，或者放一个本模型里的图块：

```
Import /tmp/part.stl
Insert Chair 20,0,0
```

只打命令名，两条命令都会打开文件窗口；名字后面跟一个路径，就读那个文件。路径里有空格时加引号。

## 送文件出去

::pair
sf13/part.png | 实体的支架：精确的面，封闭
sf13/part_stl.png | 导出成 STL 再导入：一个 20 个三角面的封闭网格
::

```
Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close
SelLast
ExtrudeCrv Solid=Yes DeleteInput=Yes 40
SelAll
-Export /tmp/part.stl
Import /tmp/part.stl
```

`Export` 把选中的物体写进一个在文件窗口里选的文件；文件类型由扩展名决定。`-Export` 后面跟路径，不开窗口直接写。曲面和实体在导出时转成网格，封闭实体转成封闭网格。命令行报告写了什么：“Exported 1 object, 20 triangles.”

什么格式做什么：

- **STL**：3D 打印。只有三角面，没有单位，没有颜色。
- **OBJ**：其他建模软件。网格，按物体分组。
- **glTF**（`.glb`）：渲染器、网页、AR。带颜色和材质的网格，一个文件。
- **USD**（`.usda`、`.usdz`）：影视动画流程、苹果的 AR。
- **IFC**（`.ifc`）：BIM。IFC4，单位跟文档走，带 Project / Site / Building / Storey，一个图块写成一个装配。`ImportIfc` 把这些构件读回成网格。
- **SketchUp**（`.skp`）：SketchUp 2017 和以后的版本。平的面是整块的面，曲面变成边已柔化的小平面；图块成为组件，图层成为标签，命名视图成为场景。
- **3dm**：凡是读 Rhino 文件的程序。什么都留着，NURBS 是精确的。

打开或导入 `.skp` 时，组件成为图块，标签成为图层，场景成为命名视图。面仍是 Sketch 物体，可以接着推拉；面很多的部分成为网格。有贴图的材质只留平均颜色，尺寸、文字和剖切面不读，命令行会报告数量。原来的 `.skp` 不会被改动：`Save` 存的是 `.3dm`，要 `.skp` 就用 `Export`。

## 打印

::fig {lang}/sf13/tab.png frame
((1)) 标准页：((2)) `New` 新建；((3)) `Open` 打开，右键是 `Import` 导入；((4)) `Save` 保存，右键是 `Export` 导出；((5)) `Print` 打印。
mark 41,41,28 1
mark 27,76,24 2
mark 68,76,24 3
mark 109,76,24 4
mark 151,76,24 5
::

`Print`（[[Cmd]]+[[P]]）打印当前视图、一张布局图纸（第 11 章）或全部图纸。视图按纸张缩放，或按 1:10 这样的比例打印；图纸页按 1:1 打印。线按物体的打印线宽和打印颜色打，“存成 PDF”不打印，而是写一个矢量 PDF。

::tip 3dm 要留着
STL 或 OBJ 只是形的一份拷贝，不是模型：没有 NURBS，没有图层，没有历史。导出用的那个 `.3dm` 一定要留着，设计改了就再导一次。读回来的网格可以量、可以查，但要改它，比改原件难得多。
::

::ai 交给 AI
AI 客户端用 `save_as` 和 `export` 保存和导出（整个场景用 glTF 或 USD），用 `run_command "Import /path/file.stl"` 读文件。文件命令要写你的硬盘，所以要在“工具 > MCP 权限”里给完全权限，而且第一次之前 Sophicfire 会先问你。
::

::recap 小结
- `.3dm` 是 Sophicfire 自己的格式：`Save`、`SaveAs`、`Open`。
- `Import` 带进 3dm、SketchUp、DXF、DWG、STL、OBJ、IFC；`ImportIfc` 读 IFC；`Insert` 把 3dm 当作图块带进来。
- `Export` 送出 STL、OBJ、SketchUp、glTF、USD、IFC；`-Export` 带路径就不开文件窗口。
- `Print` 打印一个视图或一张布局，或者存成 PDF。
::

**练一练**：做出第 6 章的盖子，存成 `lid.3dm`，再导出成 `lid.stl`。新建一个模型，导入这个 STL，选中它看看属性面板，比较一下。然后重新打开 `lid.3dm`，确认那个实体还在，而且是精确的。
