---
book: Sophicfire 教程
chapter: 28
title: 造型语言：同一个盒子，不同的说法
kicker: FormStyle 把一种造型语言拆成几步，一步一步做在你的形上
---

::lead
同样是一个盒子，在一位克制的工业设计师手里，是黄金比例、分级的圆角、一条分模线和一块凹进去的面板；在科幻片的美术手里，是一层层的面板、挤在一头的细节；在雕塑家手里，可能被一个大洞穿透。这些“说法”就是造型语言。Sophicfire 把每种语言提炼成几个标志性的动作（比例、圆角、开槽、凹板、打孔……），`FormStyle` 按顺序把这些动作做在你选的形上，最后检查做出来的东西像不像这种语言。
::

::learn 本章你会学到
- `FormStyle Style=`：把一种语言做在选中的实体上
- 一步一步看：`Steps=` 只做前几步
- 回话怎么读：每一步做了什么，`style_fit` 检查像不像
- 语言之间的区别；`Mix=` 混合两种
- 造型语言窗口：先看现成的图，再挑一种来做
::

::hero form/hero.png
同样大小的盒子，四种语言：克制的工业产品、科幻面板、挖洞贯通的团块、迪特·拉姆斯。
::

## 一种语言，几个动作

::pair
form/base.png | 一个 120 × 74 × 46 的盒子
form/ri.png | `FormStyle Style=restrained-industrial`：六步做完
::

::step form/base.png
选中一个实体（盒子、圆柱、一个团块都可以），运行：

```
Box 0,0,0 120,74,0 46
FormStyle Style=restrained-industrial
```

结果是一个新的物体，原来的形被藏起来（`Shape=Keep` 让它留着）。整件事一共是几步撤销：每个动作各一步。
::

::step form/ri.png
回话把每一步说清楚：

- 1. 比例：朝 2.618 : 1.618 : 1 调整
- 2. 圆角：平面四角 R22.9（第一级，最大）
- 3. 圆角：顶边 R6.9（第二级）
- 4. 圆角：底边 R2.1（第三级）
- 5. 开槽：一圈分模线
- 6. 凹板：顶面压进去一块面板

然后是 `style_fit … 5 of 5 pass`：五条判断都过了，比如“圆角分级、四角最大”“是厚块，不是薄板”。
::

## 一步一步看

::pair
form/ri_steps2.png | `Steps=2`：比例，加上平面四角的大圆角
form/ri_steps4.png | `Steps=4`：三级圆角都有了，还没有分模线和凹板
::

::step form/ri_steps2.png
`Steps=` 只做前几步，看一种语言是怎么一步步出来的：

```
FormStyle Style=restrained-industrial Steps=2 Shape=Keep
```

学一种语言时，一步一步做比看最终结果更清楚：哪个动作最重要（通常是前两步），哪些是收尾。
::

::step form/ri_steps4.png
`Steps=4`。再加两步就是上一节的完整结果。

`Describe=restrained-industrial` 不做任何东西，只说这种语言的步骤、每步的数字从哪里来，以及它和相近的语言差在哪里。
::

::tip 数字跟着形走
圆角半径、槽宽、孔距都按形的大小算，不是固定的毫米数：同一种语言做在 12 mm 的小件和 1.2 m 的机箱上，比例一样。
::

## 语言之间的区别

::pair
form/scifi-panelling.png | 科幻面板：切面的壳，一层层的板，所有细节挤在一头，其余留空
form/dieter-rams.png | 迪特·拉姆斯：低矮的盒子，每条边一个小圆角，一片整齐的孔和一组圆钮
::

::step form/scifi-panelling.png
每种语言只用它自己的标志性动作，彼此不相似：科幻面板的要点是“细节只挤在一头”，克制工业的要点是“分级的圆角加一块平板”。

```
Box 0,0,0 160,60,0 40
FormStyle Style=scifi-panelling
```
::

::step form/dieter-rams.png
```
Box 0,0,0 120,80,0 30
FormStyle Style=dieter-rams
```

回话：比例调成低矮的盒子，所有 12 条边一个 R3.5，顶面 7 × 4 一共 28 个孔，4 个圆钮；`style_fit` 5 of 5，其中包括“没有分模线”“没有凹板”：这两样是克制工业的，不是它的。
::

::pair
form/pierced-mass.png | 挖洞贯通的团块：一个圆润的块，被一个大洞从上到下穿透
form/serial-stack.png | 相同单元、等距重复：六个一样的单元，间隙等于单元的高
::

::step form/pierced-mass.png
雕塑类的语言也一样：

```
Box 0,0,0 80,60,0 70
FormStyle Style=pierced-mass
```

这次回话是 `3 of 4 steps done`：最后一步“圆润的洞口边”在这个形上放不下，回话说了为什么、什么半径以下才行。做不成的步骤不会悄悄跳过，会列在 `_gaps` 里。`style_fit` 仍然 4 of 4：一个贯通的洞、没有平面、接近立方、空掉一大块。
::

::step form/serial-stack.png
```
Box 0,0,0 60,60,0 30
FormStyle Style=serial-stack
```

只有一步：六个单元沿 z 堆起来，间隙 13.5，都一样。
::

::step
`FormStyle List` 列出所有语言，分硬表面、有机硬表面、雕塑、设计师几组。`Mix=` 按比例混合两种语言的步骤（例如 `restrained-industrial:0.6` 加 `scifi-panelling:0.4`）；混合的步骤多，有的形上会超时，回话会列出没做成的步骤。
::

## 造型语言窗口

::fig {lang}/form/form_window.png frame
`FormStyle` 不带选项运行（或 AI 行的“造型语言”按钮、工具菜单 > 造型语言…）打开这个窗口。左边的列表里勾选最多八种语言，右边并排显示它们现成的图（盒子、管、团块或壳底几种底形任选）；下面的表格是每种的 `style_fit` 和缺的步骤。看图不会往模型里加任何东西；“在我的物体上预览”在选中的实体上试做，左下角“把……做到选中的物体上”才真正做出来。
::

::ai 让 AI 来做
AI 客户端用 `find_styles`、`describe_style` 查语言，`compare_styles` 比较两种，再 `run_command FormStyle Style=...`。做完以后用 `check checks=["style_fit"]` 再查一遍。`get_guide topic=form_styles` 是写给 AI 的方法：先定一种语言，形先要像（比例、大的动作），细节最后上。
::

::recap 小结
- `FormStyle Style=` 把一种语言的动作按顺序做在选中的实体上，结果是新物体。
- `Steps=` 只做前几步；`Describe=` 只说不做；`Shape=Keep` 留着原形。
- 回话：每一步的数字，`style_fit` 的判断，做不成的步骤列在 `_gaps`。
- 窗口：勾选几种，看现成的图，再挑一种做。
::

**练一练**：做一个 100 × 60 × 40 的盒子，分别用 `Steps=1`、`Steps=3` 和完整的 `dieter-rams` 各做一次（`Shape=Keep`），把三个结果排在一起，说出哪一步让它最像迪特·拉姆斯。
