---
book: Sophicfire 教程
chapter: 3
title: 选取和可见性
kicker: 准确选中你要的物体，把其余的挪开
---

::lead
大多数命令作用在选中的东西上。越快准确地选中你要的，后面的一切就越快。这一章讲点选和框选，“选取”页里的选取命令，以及“可见性”页里隐藏、孤立、锁定物体的命令，让别的东西不再碍事。
::

::learn 本章你会学到
- 点选，[[Shift]] 加选，[[Cmd]] 减选
- 框选和交叉选：从左往右拖，或从右往左拖
- 选取页：`SelAll`、`SelNone`、`SelLast`、`SelLayer`、`SelCrv`、`Invert`、选取过滤器
- 可见性页：`Hide` 和 `Show`、`Isolate` 和 `Unisolate`、`Lock` 和 `Unlock`
::

::hero sf03/set.png
本章用的物体：三个盒子、两个球、三个圆。
::

八行做出来：

```
Box 0,0,0 20,20,0 20
Box 30,0,0 50,20,0 30
Box 60,0,0 80,20,0 15
Sphere 10,45,10 10
Sphere 40,45,10 10
Circle 70,45,0 10
Circle 70,45,8 7
Circle 70,45,16 4
```

## 点选和框选

::step sf03/click.png
点一个物体就选中它；它变成黄色（本书图片用的画笔显示模式里）。再点另一个，它就替换掉前一个。[[Shift]]+点击把物体加进选择，[[Cmd]]+点击从选择里拿掉，点空白处清空选择。
::

::fig {lang}/sf03/diagram_window.svg
在视图里拖一个框。拖的方向决定它选什么：从左往右（实线框）只选完全在框里的；从右往左（虚线框）碰到的也选上。
::

拖框也认 [[Shift]] 和 [[Cmd]]：[[Shift]]+拖动把框到的加进来，[[Cmd]]+拖动把框到的拿掉。光标下叠着好几个物体时，在同一处再点一下换下一个；[[Option]]+点击列出全部。

命令要你选物体时，点选和框选都是往它要收集的东西里加，按 [[Return]] 表示选完了。

## 按类型、按先后选

::fig {lang}/sf03/tab.png frame
((1)) 选取页：((2)) `SelAll` 全选；((3)) `SelNone` 全不选；((4)) `SelLast` 选上一条命令做出来的；((5)) `SelLayer` 选一个图层上的全部；((6)) `SelCrv` 选所有曲线；((7)) 选取过滤器，让点选和框选只认某几类物体。
mark 255,35,20 1
mark 19,60,17 2
mark 47,60,17 3
mark 133,60,17 4
mark 304,60,17 5
mark 789,60,17 6
mark 76,60,17 7
::

::step sf03/selcrv.png
`SelCrv` 选中三个圆，别的都不选。
::

::step sf03/invert.png
`Invert` 反选：选着的不选了，其余的都选上。`SelCrv` 之后反选，就是五个实体。
::

`SelLast` 会是你用得最多的一个。很多命令做出东西以后，你接着要移动、复制或组合它；`SelLast` 不用找就把它拿起来。大多数物体类型都有自己的 `Sel` 命令：`SelSrf`、`SelPolysrf`、`SelMesh`、`SelSubD`、`SelPt` 等等。

## 让东西别碍事

::fig {lang}/sf03/tab_visibility.png frame
((1)) 可见性页：((2)) `Hide` 隐藏；((3)) `Show` 显示；((4)) `Isolate` 孤立；((5)) `Lock` 锁定。右键点 `Hide`、`Isolate`、`Lock` 得到相反的命令：`Show`、`Unisolate`、`Unlock`。
mark 777,49,41 1
mark 39,99,35 2
mark 98,99,35 3
mark 217,99,35 4
mark 514,99,35 5
::

::step sf03/hide.png
选中三个盒子，运行 `Hide`。它们不画了，选不到，捕捉也不理它们。`Show` 把藏起来的全部显示回来，而且是选中的，方便马上再藏回去。
::

::step sf03/isolate.png
选中两个球，运行 `Isolate`：其余的全部藏起来。`Unisolate` 把 `Isolate` 藏起来的那些原样显示回来。
::

::step sf03/lock.png
选中三个圆，运行 `Lock`，再 `SelAll`。圆画成灰色，不在选择里：看得见，但选不到、改不了。`Unlock` 解开它们。
::

::tip 藏起来不等于删掉
隐藏和锁定的物体还在模型里，也会一起存进文件。觉得少了什么东西，先运行 `Show` 和 `Unlock`。图层也可以关掉或锁定（第 10 章）；物体在关掉的图层上时，`Show` 之后也还是看不见。
::

::ai 交给 AI
AI 客户端按编号选：`get_scene` 列出每个物体的编号、类型、图层和大小，`find_objects` 按类型、图层或名字找，`select` 选中一串编号。然后运行作用在选择上的命令。它也能用同样的命令隐藏、孤立、锁定，让它的 `screenshot` 里只剩正在处理的东西。
::

::recap 小结
- 点击选中，[[Shift]] 加选，[[Cmd]] 减选。从左往右拖是框选，从右往左是交叉选。
- `SelAll`、`SelNone`、`SelLast`、`SelCrv`、`SelLayer`、`Invert` 不用点就能选。
- `Hide` / `Show`、`Isolate` / `Unisolate`、`Lock` / `Unlock`。右键点可见性页的按钮得到相反的命令。
::

**练一练**：做出这八个物体。在顶视里只用框选和交叉选：只选中两个球；再用一个交叉框选中全部三个盒子。孤立中间那个盒子，从下面看看它，再把所有东西都显示回来。
