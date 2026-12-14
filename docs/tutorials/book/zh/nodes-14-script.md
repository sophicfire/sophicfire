---
book: Sophicfire 节点教程
chapter: 14
title: 脚本节点
kicker: 节点库里没有的算法，自己写几行代码
---

::lead
节点库再大，也总有它没有的算法：按某种规则排序、一种特别的分布、一段要循环很多次的计算。这时可以写一个**脚本节点**。Sophicfire 有两种：JavaScript 节点在 Sophicfire 自己的沙箱里运行，不能读写文件、不能上网，平时就用它；Python 节点用电脑上的 python3 运行，什么都能做，所以由你自己来放代码。这一章写四个脚本，最后把其中一个存成自己的节点种类。
::

::learn 本章你会学到
- JavaScript 节点：输入是变量，同名变量就是输出
- 用 `dn` 在脚本里做几何，用 `print` 输出日志
- 一项一项运行，还是一次拿整个列表
- Python 节点
- 存成节点种类，在“我的节点”里反复用
::

::fig {lang}/nodes-14/diagram.svg
脚本节点的四步：输入成为变量，代码运行，同名的变量成为输出；存起来，它就是一种自己的节点。
::

## 第一个脚本：星形

::hero nodes-14/ring_view.png
六角星的 12 个角点：尖角在半径 24 上，凹角在半径 12 上，连成一颗星。
::

::fig {lang}/nodes-14/ring.png
mark 456,95,14 1
mark 744,95,14 2
mark 1010,59,25 3
::
::step
放一个“JavaScript 脚本”节点，给它两个输入：((1)) `n`（整数）和 `r`（数），一个输出：((2)) `pts`（点）。双击节点，在弹出的窗口里写代码：

```
pts = [];
for (let i = 0; i < 2 * n; i++) {
  const a = Math.PI * i / n;
  const d = i % 2 ? r / 2 : r;
  const c = Math.cos(a), s = Math.sin(a);
  pts.push([d * c, d * s, 0]);
}
```

绕一圈放 2n 个点，偶数号的放在半径 r 上，奇数号的放在 r 的一半上，一外一内就是星形的尖角和凹角。

规矩只有两条：每个输入是一个同名变量；代码跑完时，和输出同名的变量是什么，输出就是什么。数组给出多项，`[x, y, z]` 是一个点。

((3)) 输出接一个闭合的多重直线。拖 n 滑块，五角星、六角星、八角星随之变化。
::

## 用 dn 做几何

::hero nodes-14/tower_view.png
九个圆一层层叠起，半径按正弦起伏，再放样成一座鼓起又收腰的塔。
::

::fig {lang}/nodes-14/tower.png
mark 600,125,12 1
mark 980,165,12 2
mark 980,205,12 3
::
::step
脚本里的 `dn` 能读和做几何。这段代码 ((1)) 按 n 做出 n 个圆，每层高 6，半径在 8 到 16 之间起伏，然后把它们放样：

```
rings = [];
for (let i = 0; i < n; i++) {
  const r = 12 + 4 * Math.sin(i * 0.8);
  rings.push(dn.circle([0, 0, i * 6], r));
}
skin = dn.loft(rings);
print('rings: ' + rings.length);
```

((2)) 两个输出 `rings` 和 `skin` 都是几何。((3)) `print` 的内容从多出来的“Log”输出出来，接一个面板就能看到。代码出错时，节点变红，写出出错的那一行。

在代码窗口里打 `dn.`，会弹出全部函数和说明：做圆、放样、曲面求值、最近点……几何输入进来以后，直接交给这些函数。
::

## 一项一项，还是整列

::hero nodes-14/order_view.png
下面：六个点按原来的顺序连，线是交叉的。上面：脚本按绕中心的角度重排，连成一圈。
::

::fig {lang}/nodes-14/listinput.png
mark 340,218,14 1
mark 447,44,25 2
mark 1058,44,25 3
::
::step
脚本节点默认**一项一项**运行：输入 100 个数，代码就跑 100 次，每次变量是其中一项。

有的算法要一次看到全部，比如排序。把输入的类型写成 `pts:Point:list`，((1)) 这个输入就一次拿到整个列表，变量 `pts` 是一个数组。

这段代码先算出六个点的中心，再按每个点相对中心的角度排序：

```
let cx = 0, cy = 0;
for (const p of pts) {
  cx += p[0] / pts.length;
  cy += p[1] / pts.length;
}
const ang = (p) => Math.atan2(p[1] - cy, p[0] - cx);
loop = pts.slice().sort((a, b) => ang(a) - ang(b));
```

((2)) 原来的顺序连出的是一个打结的六边形；((3)) 排序后的点抬高 20 再连，是一个干净的六边形。
::

## Python 节点

::hero nodes-14/sunflower.png
220 个点按黄金角一圈圈排开，像向日葵的花心。
::

::fig {lang}/nodes-14/python.png
mark 447,44,25 1
mark 555,71,14 2
::
::step
((1)) “Python 脚本”节点的规矩一样：输入是变量，输出读同名变量。这段代码按黄金角放点，每个点到中心的距离和序号的平方根成正比：

```
import math
pts = []
golden = math.pi * (3 - math.sqrt(5))
for i in range(n):
    r = 2.2 * math.sqrt(i)
    x = r * math.cos(i * golden)
    y = r * math.sin(i * golden)
    pts.append((x, y, 0))
```

((2)) 220 个点，每个点上放一个半径 0.8 的小圆。

Python 节点用的是电脑上的 python3，能做的事情没有限制，所以 Sophicfire 对它更谨慎：AI 客户端不能直接把代码塞进 Python 节点，要你自己放或者确认。图里本来就有 Python 节点，或者要用 Python 的库时，再选它；其他时候用 JavaScript。
::

::tip dn 在 Python 里换了写法
Python 里的 `dn` 函数用下划线：`dn.surface_at(s, u, v)`、`dn.circle((0, 0, 0), 5)`。JavaScript 里是 `dn.surfaceAt`、`dn.circle([0, 0, 0], 5)`。
::

## 存成自己的节点种类

::hero nodes-14/mynode_view.png
“星形”存成节点种类以后，接四个半径：四颗套在一起的五角星。
::

::fig {lang}/nodes-14/mynode.png
mark 600,59,25 1
mark 456,125,14 2
::
::step
脚本写好了要反复用，就存成节点种类：选中脚本节点，在右边的设置里点“存为节点种类…”，给它一个名字和一句说明。

((1)) 它出现在节点库的“我的节点”里，用起来和别的节点一样。这里叫“Star Points”，((2)) 半径接一个四项的数列并嫁接，就得到四颗星。

存下的种类放在用户节点文件夹里，“节点包…”窗口能打开这个文件夹。同名再存一次，图里所有这种节点都跟着更新。
::

::ai 让 AI 来做
AI 客户端一次调用就能写好一个 JavaScript 节点并存成种类：`nodes op=savekind name="Star Points"` `description="..." language=javascript` `inputs="n:Integer;r:Number"` `outputs="pts:Point" code="..."`。回答里的 `kind`（如 `user:My Nodes/Star_Points`）可以直接用在 `build` 里，`nodes_kinds` 也能找到它。`language=python` 存成 Python 种类，需要完全权限，并会先问你一次，因为以后每次用它都会运行这段 Python。
::

::recap 小结
- 脚本节点：输入是同名变量，跑完后同名变量就是输出。
- `dn` 在脚本里做几何；`print` 的内容从 Log 输出出来。
- 默认一项一项跑；类型后加 `:list`，就一次拿整个列表。
- JavaScript 在沙箱里跑；Python 用本机 python3，代码由你来放。
- “存为节点种类…”把脚本变成“我的节点”里的一种节点。
::

**练一练**：改写星形的代码，加一个输入 `k`（数），让凹角的半径是 `r * k` 而不是 `r / 2`；k 接近 1 时，星形变成什么？

下一章：子网、节点工具和示例。
