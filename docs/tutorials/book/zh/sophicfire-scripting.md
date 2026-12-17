---
book: Sophicfire 教程
chapter: 34
title: 脚本与宏
kicker: 把一串操作写下来，下次一键重来：宏、命令文件、JavaScript、Python 和插件
---

::lead
同样的几步做了第三遍，就该把它写下来了。Sophicfire 里写下操作的办法有好几种，从简单到复杂：宏是一行一个命令，存在面板里；命令文件是同样的几行，存成一个文本文件，可以发给别人；JavaScript 脚本在 Sophicfire 里面算，能用循环和公式；Python 脚本在电脑上单独跑，一行一行地把命令发过来；插件把一段 Python 包装成一个带按钮的新命令。这一章每种写一个真的能跑的例子，再说清楚它们和代码生成器、节点、AI 的关系。
::

::learn 本章你会学到
- 在命令行打一整行：命令名加输入和选项
- 宏：在“宏”面板里写、存、运行
- 命令文件：`ReadCommandFile` 读一个 .txt，出错时停在哪一行
- 脚本编辑器里的 JavaScript：`dn` 接口，整段一步撤销
- 脚本编辑器里的 Python：`dnurbs` 模块，经控制通道操作窗口
- 插件：装一个文件夹，多一个命令和按钮
- 七个例子：公式曲面、吸引点、递归、曲面上取点、编织和台阶
::

::hero scripting/hero.png
本章的四个例子放在一起：螺旋楼梯（Python 脚本）、直跑楼梯（命令文件）、一片高低不同的柱子（JavaScript 脚本）、一个小亭子（宏）。都是普通物体，每一个都能撤销、能再改。
::

## 从一行命令到一段程序

::fig {lang}/scripting/diagram_ways.svg
四种写法。宏和命令文件是同样的“一行一个命令”，只是存的地方不同；JavaScript 在 Sophicfire 里面算，整段算一步；Python 在 Sophicfire 外面跑，把一行行命令送进来。红色是你写的东西变成模型的那一下。
::

::step
所有写法的基本单位都是**一行命令**：命令名，后面按它问的顺序跟上输入，再加上 `名字=值` 形式的选项。这一行可以直接打在命令行上：

```
Box 0,0,0 40,30,0 20
Circle Vertical=Yes 0,0,0 5
```

第一行做一个 40 × 30 × 20 的盒子，一次打完，不用一步步回答提示。点写成 `x,y,z`，中间不加空格；只有一个数的地方是长度（半径、高度）。不清楚一个命令要什么，打 `CommandHelp 命令名` 看它的命令卡。
::

::step
有了“一行”，剩下的问题只是这些行放在哪里、由谁来写：

- 几行固定的命令，常用：存成**宏**；
- 同样的几行要带到别的电脑、发给别人：存成**命令文件**；
- 要循环、要算数（第几根柱子多高）：写 **JavaScript 脚本**；
- 要用 Python 的库，或者要和电脑上别的程序配合：写 **Python 脚本**；
- 要给别人一个装上就能用的新命令：做成**插件**。
::

## 宏

::hero scripting/pavilion.png
“宏”面板里存的一个宏跑出来的亭子：一块底板、四根柱子、一块顶板，一共六行。
::

::step {lang}/scripting/macros_panel.png frame natural=0.6
菜单“窗口 > 宏...”（命令 `Macros`；菜单栏上的“窗口”现在误显示为“窗型”）打开右边的“宏”面板。上面是存下的宏的列表，点一个，下面就显示它的内容：

- ((1)) 名称；
- ((2)) 内容：一行一个命令，和命令行上打的一样；`#` 开头的行是注释，空行跳过；
- ((3)) 运行：从第一行跑到最后一行，每一行在命令行上显示出来；
- ((4)) 保存：按这个名称存下（同名就覆盖）；旁边的“删除”去掉它。

在列表里双击一个宏，也是运行。
mark 330,50,26 1
mark 500,135,26 2
mark 70,778,26 3
mark 376,778,26 4
::

::step
这个亭子的宏是：

```
# Pavilion: a slab, four columns, a roof
Box 0,0,0 40,30,0 1.5
Cylinder 5,5,1.5 1.2 18
Cylinder 35,5,1.5 1.2 18
Cylinder 5,25,1.5 1.2 18
Cylinder 35,25,1.5 1.2 18
Box -3,-3,19.5 43,33,19.5 2
```

`Cylinder` 的三个输入是底面圆心、半径、高。每一行是一个命令，也是一步撤销：撤销一次去掉顶板，再撤销一次去掉最后一根柱子。
::

::step
要写长一点的宏，用“窗口 > 面板 > 宏编辑器”（命令 `MacroEditor`；“面板”现在误显示为“嵌板”）：它是一块更大的编辑区，等宽字体，下面两个按钮“运行”和“存进宏库”。存下的宏放在 Sophicfire 的设置里，换电脑时用“工具 > 导出 RUI 文件...”（`ExportRuiFile`）把它们和工具栏、面板的设置一起写进一个文件，在新电脑上用“导入选项”读回来。
::

::tip 宏里的点是死的
宏里的坐标是写死的：每次运行都在同一个地方做出同一个东西。想让它做在选中的物体上，就用先选后做的命令（`SelLast`、`Move`、`Copy`），或者在宏里留一步让你点；想让尺寸跟着一个数变，就该写脚本了（下面两节）。
::

## 命令文件

::hero scripting/stair.png
一个八行的命令文件：一级台阶复制七次，每次向前 8、向上 3，再加一个平台。
::

::step scripting/stair_first.png
命令文件就是一个文本文件，内容和宏一样。用随便哪个文本编辑器写下这个 `stair.txt`：

```
# stair.txt: one step, then seven copies, each 8 further and 3 higher
Box 0,0,0 24,8,0 3
SelLast
Copy 0,0,0 0,8,3 0,16,6 0,24,9 0,32,12 0,40,15 0,48,18 0,56,21
SelNone
# the landing at the top
Box -4,64,0 28,84,0 24
```

第一行（注释后面）做出最下面一级台阶，图里就是这一步的结果。`SelLast` 选中它，`Copy` 的第一个点是基准点，后面每个点放一个复制品。
::

::step scripting/stair.png
读它：菜单“工具 > 命令 > 从文件读取”（命令 `ReadCommandFile`），选这个文件；或者在命令行上带完整路径打：

```
ReadCommandFile "/Users/me/Documents/stair.txt"
```

一行里第一个词是命令，后面的词按顺序当作输入；`Enter` 这个词表示按回车，`Esc` 表示取消，带空格的路径放在引号里算一个词。如果一行的词用完了命令还在等（比如要你点一个点），它就停下来等你点，点完再接着读下一行。
::

::fig {lang}/scripting/cmdfile_error.png frame
命令文件停在出错的那一行。
::

::step
文件里有一行错了，它就停在那一行，并说明是第几行、为什么。这里第 4 行把 `Copy` 写成了 `Cpy`：

```
ReadCommandFile: stopped at line 4 of broken.txt (Cpy 0,0,0 0,8,3): there is no command "Cpy"
```

前面已经跑完的行留在模型里，各自一步撤销。改好文件，撤销掉做了一半的东西，再读一遍。
::

## JavaScript 脚本

::hero scripting/posts.png
117 根方柱排成 13 × 9 的网格，离一个点越近越高：十二行 JavaScript，一次运行，一步撤销。
::

::fig {lang}/scripting/script_js.png frame
脚本编辑器，语言 JavaScript，运行之后。
mark 381,32,20 1
mark 906,33,20 2
mark 550,742,26 3
mark 800,33,20 4
::

::step
菜单“工具 > 脚本 > 编辑...”（命令 `ScriptEditor`）打开脚本编辑器，一个单独的窗口。((1)) 语言选 JavaScript，把代码贴进去，点 ((2)) 运行（或按 [[Cmd]] + [[Return]]）。((3)) 下面的输出区列出做了什么、脚本 `print` 的东西和用了多长时间。
::

::step
这段脚本是：

```
// posts that rise toward one point
const peak = [30, 20, 0];
let n = 0;
for (const i of dn.range(13)) {
  for (const j of dn.range(9)) {
    const p = [i * 5, j * 5, 0];
    const h = 4 + 22 * Math.exp(-dn.distance(p, peak) / 14);
    dn.box([p[0] - 1, p[1] - 1, 0], [p[0] + 1, p[1] + 1, h]);
    n++;
  }
}
print(n + " posts, the tallest at " + peak);
```

所有建模函数都挂在全局的 `dn` 上，点是 `[x, y, z]` 数组：`dn.box`、`dn.cylinder`、`dn.circle`、`dn.loft`、`dn.extrude`、`dn.union`、`dn.move`、`dn.rotate`、`dn.array`……，读模型的有 `dn.objects`、`dn.bbox`、`dn.volume`；`dn.command("任何命令行")` 跑一条普通命令。完整的清单让 AI 用 `describe_script_api` 查，或者看编辑器“例子”菜单里的现成脚本。
::

::fig {lang}/scripting/script_js_error.png frame
第 8 行出错：这一行标红，整段脚本收回。
::

::step
JavaScript 在 Sophicfire 里面跑，**整段脚本是一步撤销**；脚本出错时，它已经做的东西全部收回，模型和运行前一样。出错的那一行在代码里标红（这里把 `dn.box` 写成了 `dn.boks`），输出里那一行可以点，点一下光标跳过去。

脚本不能读写文件、不能上网，最多跑 120 秒；它只能通过 `dn` 改模型。
::

::step
脚本跑完就结束了：想改柱子的间距，得改代码再跑一遍。如果一段脚本要反复调几个数，就在开头加上 `// @generator` 和 `// @param` 两种注释行，点 ((4)) “另存为生成器”：它就成了一个代码生成器，参数变成滑杆，改一个数它就原地重算。写法见第 18 章。

“保存”和“另存为...”把脚本存成文件；`ScriptEditor 文件名` 直接打开一个脚本文件。关掉编辑器只是把它藏起来，再打开时内容还在。
::

## 在脚本里用 three.js

::fig scripting/three_tower.png
24 块楼板和一个核心筒，用 three.js 的几何体写成，`dn.addThree` 落进模型：25 个实体，全是精确的 NURBS。第 35 章的四张场景图里就是这座塔。
::

::step
JavaScript 脚本里还有一个全局的 `THREE`：three.js（r187），网页三维最常用的库，AI 也写得最熟。用它的几何体、组和变换搭好形体，最后交给 `dn.addThree` 加进模型：

```
// 一座扭转的塔：24 块楼板，每块比下面一块多转 4 度
const tower = new THREE.Group();
for (let i = 0; i < 24; i++) {
  const plate = new THREE.Mesh(new THREE.BoxGeometry(30, 0.5, 18));
  plate.position.y = i * 3.6 + 0.25;
  plate.rotation.y = THREE.MathUtils.degToRad(4 * i);
  tower.add(plate);
}
const core = new THREE.Mesh(new THREE.CylinderGeometry(4, 4, 24 * 3.6, 48));
core.position.y = 12 * 3.6;
tower.add(core);
const r = dn.addThree(tower, { layer: "Tower", scale: 1000 });
print(r.ids.length + " objects: " + r.parts.map(p => p.kind).join(", "));
```

`dn.addThree(物体, 选项)` 接收一个网格、一个组或一个几何体：

- `as: 'auto'`（默认）：能精确的就落成精确的 NURBS（盒子、圆柱、球、圆锥、圆环、拉伸、车削……），别的落成网格；`'nurbs'` 一定要 NURBS，`'mesh'` 一律网格；
- `layer`、`name`、`color`：落到哪个图层、叫什么、什么颜色；`group: true`（或给一个组名）把落下来的东西编成一组；
- `scale`：一个 three.js 单位等于几个模型单位（默认 1；上面的塔按米写，模型是毫米，所以给 1000）；
- `yUp`：three.js 的 Y 朝上，默认转成模型的 Z 朝上；写的就是 Z 朝上时给 `false`。

回话里 `ids` 是新物体的编号，`parts` 列出每一件落成了什么（`kind`：solid、surface、mesh）、是否精确。整段脚本仍然是一步撤销。
::

::step
three.js 的扩展用 `dn.three.addon(名字)` 取，例如圆角盒子 `dn.three.addon('RoundedBoxGeometry')`、文字 `dn.three.addon('TextGeometry')`；文字要的字体用 `dn.three.font('Helvetica', {weight: 700})` 从电脑上的字体做出来。three.js 只在脚本第一次用到时才载入。渲染窗口的场景代码（第 35 章）也是 three.js，所以场景里的东西想加进模型，同一段代码在这里跑一遍就行。
::

## Python 脚本

::hero scripting/spiral.png
Python 脚本做的螺旋楼梯：一根中柱，二十级台阶每级转 20°、升 3，再用一条插值曲线连起台阶外端当扶手。
::

::fig {lang}/scripting/script_py.png frame
同一个编辑器，语言 Python，运行之后。
mark 381,32,20 1
mark 906,33,20 2
mark 981,33,20 3
mark 550,742,26 4
::

::step
同一个编辑器，((1)) 语言选 Python（命令 `EditPythonScript` 直接打开在 Python 上）。贴进代码，点 ((2)) 运行。脚本在跑时 ((3)) 停止可用；((4)) 输出区显示用的是哪个 python3、脚本 `print` 的东西和退出码。
::

::step
这段脚本是：

```
import math
import dnurbs

# the newel: a column in the middle
dnurbs.command("Cylinder 0,0,0 2.5 64")
for i in range(20):
    z = i * 3
    dnurbs.command("Box 2,-2.5,%g 16,2.5,%g 1" % (z, z))
    dnurbs.command("SelLast")
    dnurbs.command("Rotate 0,0,0 %g" % (i * 20))
    dnurbs.command("SelNone")

# a handrail through the outer ends of the steps
pts = []
for i in range(20):
    a = math.radians(i * 20)
    pts.append("%.2f,%.2f,%.2f" % (15 * math.cos(a), 15 * math.sin(a), i * 3 + 10))
dnurbs.command("InterpCrv " + " ".join(pts) + " Enter")
print(len(dnurbs.scene()), "objects")
```

`dnurbs` 模块是 Sophicfire 运行脚本时给的，只有几个函数：`command(一行)` 像在命令行上打一行并等它跑完；`scene()` 列出物体；`state()` 是现在的状态（在跑什么命令、选中了几个）；`history(n)` 是命令历史的最后 n 行；`escape()` 按一下 Esc。
::

::step
Python 和 JavaScript 有几处不同：

- Python 用的是你电脑上的 python3（Sophicfire 不自带）：它先找 `/opt/homebrew/bin`、`/usr/local/bin`，找不到会在输出区说明。所以 Python 自己的库都能用。
- 脚本在 Sophicfire 外面跑，通过**控制通道**操作窗口，和 AI 客户端走的是同一条路。“允许 AI 控制”关着时，运行前会问你要不要在脚本运行期间打开，脚本结束后再关上。
- 每条改模型的 `command` 是一步撤销（上面的楼梯是四十多步），命令历史里每行标着 [AI]。
- 脚本运行时你自己开始一个命令，脚本的下一条 `command` 会报错，不会打断你。
::

::tip Python 脚本是一个程序
通过 `dnurbs`，脚本能做的不超过 AI 控制允许的；但 Python 本身是你电脑上的一个普通程序，能读写文件、上网。只运行你自己写的、或者看过的脚本。
::

## 插件

::hero scripting/points.png
插件加的命令 Random Points in Box：在一个盒子里撒 80 个随机点（细线是盒子的十二条边）。
::

::step {lang}/scripting/plugins_tab.png frame
插件是一个文件夹：一个 `plugin.json` 写明名字、版本、权限级别和加哪些命令，旁边是 Python 文件和按钮图标，还可以带节点种类。装上以后多出一个“插件”工具栏页和“插件”菜单：((1)) 是插件加的命令，((2)) 打开插件管理器。

源码里的 `examples/plugins/random-points` 是一个示例插件。装上它，在命令行打：

```
RandomPointsInBox 0,0,0 30,30,30 80
```

两个角点和个数，一步做出 80 个点。
mark 42,86,26 1
mark 120,86,26 2
::

::step
“工具 > 插件管理器”（命令 `PlugInManager`）里管插件：

- “从文件夹安装…”“从 Zip 安装…”：装之前问一次，显示它的名字、作者、级别和加的命令；
- 每行一个勾，开或关；“删除”把文件夹移到废纸篓；“重新读取”读一遍改过的插件；“打开插件文件夹”；
- 级别和 AI 的权限一样分三级：只读、建模（默认）、完全；超出级别的操作被拒绝，“完全”级读写文件时每次都问你。

插件的一次运行是一步撤销，Esc 随时停；停了或出错，它做的都撤掉。和 Python 脚本一样，插件的代码以你的权限运行：只装信得过的。
::

::step
另外两个窗口只是看：“帮助 > 插件”（`PlugIns`）列出 Sophicfire 由哪些部分组成、各完成了多少命令，以及用到的程序库和找到的 python3；“工具 > 包管理器...”（`PackageManager`）说明 Sophicfire 没有软件包服务器、不从网上下载代码，并给出你自己的脚本放在哪个文件夹。
::

## 例子：几道经典算法

::hero scripting/ex_hero.png
这一节的三个例子放在一起：一片六棱柱，离两个吸引点越近越矮；一个点上长出一株递归生成的植物，另一个点上立着公式算出的海螺曲面。
::

::step
这一节是七个完整的例子，从简单到难排：公式曲面、渐变六棱柱、递归植物、按两条曲线变大小的圆、菱形网壳、编织、景观楼梯。它们改写自作者早年写的几段脚本：算法是原来的，代码按 Sophicfire 的 `dn` 接口重新写过。

每个例子都是脚本编辑器里的一段 JavaScript（菜单“工具 > 脚本 > 编辑...”，语言选 JavaScript，贴进去，点运行），整段一步撤销。尺寸都以毫米计，开头几行是可以改的数；需要先选物体的例子，前面另给一小段代码，先做出一组示范物体并选中它们。
::

### 公式曲面：极小曲面和海螺

::pair
scripting/ex_minimal.png | shape=minimal：一张极小曲面，自己穿过自己
scripting/ex_shell.png | shape=shell nv=90：外旋的海螺
::

::step
曲面上每个点都有两个参数 u、v。给一个公式，把 (u, v) 算成 (x, y, z)，在 u、v 的范围里各取几十个值，就得到一张点阵；把点阵当控制点交给 `dn.surface`，就是一张 NURBS 曲面。换一个公式，就是另一张曲面。

这里两个公式放在一个表里，用 `shape` 选：`minimal` 是一张经典的极小曲面（u、v 都从 -2 到 2），`shell` 是一只海螺（v 转三圈，半径随 v 变大，同时往上升）。代码开头的 `@param` 行让它成为一个生成器（第 18 章）。
::

::step
```
// @generator FormulaSurface
// @param shape text minimal  minimal or shell
// @param nu integer 40 min=8 max=120 step=1 points along u
// @param nv integer 60 min=8 max=160 step=1 points along v
// @param size number 80 min=10 max=400 step=1 rough size, mm
// @param lines integer 12 min=0 max=40 step=1 isocurves each way
const forms = {
  // a minimal surface, u and v from -2 to 2
  minimal: {u: [-2, 2], v: [-2, 2], k: 1 / 14,
    f: (u, v) => [u - u ** 3 / 3 + u * v * v,
                  v - v ** 3 / 3 + v * u * u,
                  u * u - v * v]},
  // a seashell: three turns, wider as it climbs
  shell: {u: [0, Math.PI], v: [0, 6 * Math.PI], k: 1 / 4,
    f: (u, v) => [v / 18 * Math.sin(u) * Math.cos(v),
                  v / 18 * Math.sin(u) * Math.sin(v),
                  v / 18 * Math.cos(u) + v / 6]},
};
const F = forms[params.shape];
if (!F) throw new Error("shape is minimal or shell");
const grid = [];
for (const u of dn.linspace(F.u[0], F.u[1], params.nu)) {
  const row = [];
  for (const v of dn.linspace(F.v[0], F.v[1], params.nv))
    row.push(dn.mul(F.f(u, v), params.size * F.k));
  grid.push(row);
}
const s = dn.surface(grid);
// a few isocurves, so the form reads in a line drawing
for (const t of dn.linspace(0, 1, params.lines + 2).slice(1, -1)) {
  dn.isocurve(s, "u", t, {normalized: true});
  dn.isocurve(s, "v", t, {normalized: true});
}
```

`dn.linspace(a, b, n)` 给出从 a 到 b 均匀的 n 个数；`dn.mul(点, 数)` 把公式算出的点放大到毫米。最后几行沿 u、v 各取几条等参线（`dn.isocurve`），线稿里才看得出曲面的形状。
::

::step
在脚本编辑器里点“另存为生成器”，它先运行一次，做出极小曲面。之后换形状、改点数，都不用改代码，在命令行上打：

```
RunGenerator Id=1 shape=shell nv=90
```
::

::step {lang}/scripting/ex_sliders.png frame natural=0.55
也可以选中曲面，打开生成器滑杆面板：拖 `nu`、`nv`、`size`、`lines`，曲面原地重算；`shape` 是一个文字框，填 `minimal` 或 `shell`。
::

::step
**怎么变**：在 `forms` 里再加一项，就多一种曲面：写上 u、v 的范围、一个缩放 `k` 和公式 `f`，再用 `shape=` 它的名字。把海螺的 `6 * Math.PI` 改成 `4 * Math.PI` 少转一圈；把 `v / 6` 改大，螺塔变得更尖。点数少时曲面更“松”，点数多时更贴近公式。
::

### 渐变六棱柱：离吸引点越近越小

::fig scripting/ex_hex.png
24 × 18 个六棱柱排成蜂窝，两个吸引点附近最小，离开 120 毫米以外是最大的尺寸。
::

::step
六棱柱排成蜂窝：一列一列往右排，列距是中心距的 0.866 倍（√3 / 2），单数列往上错半格。对每个中心，算它到最近一个吸引点的距离 d；d 越小，六边形越小，柱子也越矮（高是半径的两倍）。超过 `reach` 的地方都是最大尺寸。

吸引点就是模型里的点物体：先用 `Point` 命令点几个点再运行，柱子就围着它们变小；模型里一个点都没有时，脚本用自己的两个点。
::

::step
```
// hexagonal prisms, smaller near the attractor points
const step = 12;            // mm from a centre to the next
const cols = 24, rows = 18;
const rMin = 1.5, rMax = 6.5; // corner radius, mm
const reach = 120;          // farther than this: full size
// the Point objects in the model, or two of our own
let att = dn.objects({kind: "Point"}).map(o => o.min);
if (att.length === 0) att = [[60, 50, 0], [190, 160, 0]];
for (const i of dn.range(cols)) {
  for (const j of dn.range(rows)) {
    // odd columns half a step up: a honeycomb
    const c = [i * step * 0.866, (j + (i % 2) / 2) * step, 0];
    let d = reach;
    for (const a of att) d = Math.min(d, dn.distance(c, a));
    const r = rMin + (rMax - rMin) * d / reach;
    const hex = dn.polygon(c, r, 6);
    dn.extrude(hex, 2 * r, {deleteInput: true});
  }
}
```

`dn.polygon(中心, 半径, 6)` 画六边形（半径是到角点的距离），`dn.extrude` 把它拉成柱子，`deleteInput: true` 拉完删掉六边形本身。
::

::step
**怎么变**：把 `r` 的式子反过来（`rMax - (rMax - rMin) * d / reach`），就成了离吸引点越近越大；只改高度不改大小，把 `2 * r` 换成 `40 * d / reach + 2`，就是一片起伏的柱林。`step` 和 `rMax` 一起改：`rMax` 不超过 `step / 1.73`，六边形就不会相互重叠。
::

### 递归植物：自己调用自己的函数

::fig scripting/ex_plant.png
seed = 3，六代：每个枝头长出两三根弯枝，越往外越短、弯得越厉害。
::

::step
**递归**就是一个函数在里面又调用它自己。植物的长法正好如此：一根枝的枝头上长出几根新枝，每根新枝的枝头上又长出几根……写成代码，只要一个函数 `grow(起点, 方向, 第几代, 长度, 角度)`：它在起点长出几根枝，再对每根枝的枝头调用 `grow`，代数加一、长度乘 `lenK`、角度乘 `angK`。**停止条件**是第一行：代数超过 `gens` 就返回，不然它会一直长下去。

每根枝是一条二次曲线：起点、中间点在原方向上，终点在一个圆锥里随机取；这样枝条顺着上一根的方向长出去，再弯开。下一代的方向是这根枝在终点的切线。
::

::step
```
// a plant that grows by calling itself
const seed = 3;               // the same seed, the same plant
const gens = 6;               // generations of twigs
const fewest = 2, most = 3;   // twigs on each tip
const len0 = 60, lenK = 0.75; // first twig (mm); x each generation
const ang0 = 40, angK = 1.1;  // widest bend (degrees); x each time
let s = seed;
function rnd() {              // a repeatable random number, 0 .. 1
  s = (s * 16807) % 2147483647;
  return s / 2147483647;
}
function turn(v, axis, deg) { // v turned round an axis
  const a = deg * Math.PI / 180, k = dn.unit(axis);
  return dn.add(dn.add(dn.mul(v, Math.cos(a)),
                       dn.mul(dn.cross(k, v), Math.sin(a))),
                dn.mul(k, dn.dot(k, v) * (1 - Math.cos(a))));
}
function grow(p, dir, g, len, ang) {
  if (g > gens) return;                 // where it stops
  const n = fewest + Math.floor(rnd() * (most - fewest + 1));
  for (const i of dn.range(n)) {
    // a tip in a cone round dir: bent by up to ang, any side
    let v = dn.mul(dir, len * (0.25 + 0.75 * rnd()));
    v = turn(v, dn.cross(dir, [0.3, 0.2, 1]), rnd() * ang);
    v = turn(v, dir, rnd() * 360);
    const tip = dn.add(p, v);
    // the twig leaves p along dir: its middle control point
    // is on dir, as far as the tip is along it
    const h = dn.length(v) / 2 /
              Math.max(0.2, dn.dot(dn.unit(v), dir));
    const mid = dn.add(p, dn.mul(dir, h));
    const twig = dn.curve([p, mid, tip], {degree: 2});
    dn.pipe(twig, 2.5 * Math.pow(0.75, g));
    // the same function again, one generation on
    grow(tip, dn.unit(dn.sub(tip, mid)), g + 1, len * lenK,
         Math.min(90, ang * angK));
  }
}
grow([0, 0, 0], [0, 0, 1], 1, len0, ang0);
```

`rnd()` 是一个自己写的随机数：同一个 `seed` 每次给出同一串数，所以同一个 `seed` 每次长出同一株植物，换一个数就换一株。`turn` 把一个向量绕一根轴转一个角度。
::

::step
**怎么变**：`gens` 加一，枝数大约乘以 2.5，运行时间也一样（六代约 270 根枝，二十多秒）；`fewest = 0` 让一些枝头不再长，植物稀疏下来；`angK` 小于 1 时越往外越直，大于 1 时越往外越散；`lenK` 接近 1 时外层的枝和主干一样长，像灌木。管子的粗细由 `2.5 * Math.pow(0.75, g)` 定，只要线稿时去掉 `dn.pipe` 那一行，留下的就是曲线。
::

### 渐变圆：按到两条曲线的距离定大小

::fig scripting/ex_circles.png
24 × 16 个圆贴在曲面上，两条曲线附近的最小，越远越大，半径夹在 1.5 到 6 毫米之间。
::

::step scripting/ex_circles_input.png
这个例子用模型里已有的东西：一张曲面、两条曲线，先选中再运行。图里是下面这段代码做的示范：一张微微起伏的曲面，地面上两条曲线。
::

::step
手头没有曲面和曲线的话，先运行这段，它做出图里的三个物体并选中它们：

```
// a gently waving surface and two curves on the ground
const g = [];
for (const i of dn.range(6)) {
  const row = [];
  for (const j of dn.range(5))
    row.push([i * 60, j * 50, 12 * Math.sin(i) * Math.cos(j)]);
  g.push(row);
}
const s = dn.surface(g);
const c1 = dn.interpCurve([[0, 40, 0], [120, 90, 0], [300, 50, 0]]);
const c2 = dn.interpCurve([[0, 190, 0], [170, 130, 0],
                           [300, 200, 0]]);
dn.select([s.id, c1.id, c2.id]);
```
::

::step
在曲面的 (u, v) 上均匀取点，单数行错开半格。每个点上：`dn.surfaceAt` 给出曲面上的点和法线；`dn.closestPoint` 给出它到每条曲线的最近距离；两个距离相加乘以 `k` 就是半径，再用 `Math.min` / `Math.max` 夹在 `rMin` 和 `rMax` 之间。圆画在这一点上、垂直于法线，所以贴着曲面。
::

::step
```
// circles on a surface, sized by the distance to two curves
const nu = 24, nv = 16;        // circles across and along
const rMin = 1.5, rMax = 6;    // the radius is kept in here
const k = 1 / 30;              // mm of radius per mm of distance
const sel = dn.selected();
const srf = sel.find(o => o.kind === "Brep");
const crv = sel.filter(o => o.kind.endsWith("Curve"));
if (!srf || crv.length !== 2)
  throw new Error("select one surface and two curves first");
for (const j of dn.range(nv)) {
  for (const i of dn.range(nu)) {
    // every other row half a step over
    const u = (i + 0.25 + (j % 2) / 2) / nu, v = (j + 0.5) / nv;
    const e = dn.surfaceAt(srf.id, u, v, {normalized: true});
    const p = Array.from(e.point), nrm = Array.from(e.normal);
    const d = dn.closestPoint(crv[0].id, p).distance +
              dn.closestPoint(crv[1].id, p).distance;
    const r = Math.min(rMax, Math.max(rMin, d * k));
    dn.circle(p, r, {normal: nrm});
  }
}
```

`dn.surfaceAt` 给出的点和法线要先用 `Array.from` 变成普通的 `[x, y, z]` 列表，才能交给 `dn.closestPoint`、`dn.circle` 这些函数。
::

::step
**怎么变**：`k` 越大，圆变大得越快，夹在 `rMax` 上的也越多；把两个距离相加改成取较小的一个（`Math.min(d1, d2)`），只有离两条曲线都远的地方才变大。想要孔而不是圆：把这些圆投到曲面上（`Project`），再用它们修剪曲面。
::

### 菱形网壳：曲面上的点连成菱形

::fig scripting/ex_diamond.png
一张 400 × 240 毫米的拱面上的菱形网壳：14 × 8 格，杆件半径 2.5 毫米，一个光滑的 SubD 整体（曲面已隐藏）。
::

::step
先在曲面上取一张 (nu + 1) × (nv + 1) 的点阵。然后每隔一格取一个 2 × 2 的格子，把它四条边的中点连成一个菱形：左边中点、上边中点、右边中点、下边中点。相邻的菱形在角上相接，合起来就是斜向的网格。

最后一步不是给每条线各做一根管子，而是把所有的线一起交给 `MultiPipe`：它把整张线网包成**一个**连通的光滑 SubD，节点处自然长出圆顺的接头，不用另外补球或修接缝；做出来的仍是 SubD，可以继续推拉、加粗某个节点。要交给别的软件或做布尔运算，再用 `ToNURBS`（脚本里是 `dn.toNurbs`）转成 NURBS 多重曲面。

没有曲面时，先运行这段做一个拱并选中它：

```
// a vault, 400 x 240 mm and 110 mm high
const g = [];
for (const i of dn.range(5)) {
  const row = [];
  for (const j of dn.range(5))
    row.push([i * 100, j * 60,
              [0, 90, 120, 90, 0][j] * (1 - 0.15 * Math.abs(i - 2))]);
  g.push(row);
}
dn.select([dn.surface(g).id]);
```
::

::step
```
// a diamond lattice shell on the selected surface
const nu = 14, nv = 8;     // divisions, both even
const r = 2.5;             // bar radius, mm
const srf = dn.selected().find(o => o.kind === "Brep");
if (!srf) throw new Error("select a surface first");
const P = [];              // a grid of points on the surface
for (const i of dn.range(nu + 1)) {
  P.push([]);
  for (const j of dn.range(nv + 1)) {
    const e = dn.surfaceAt(srf.id, i / nu, j / nv,
                           {normalized: true});
    P[i].push(Array.from(e.point));
  }
}
const bars = [];
for (let i = 0; i < nu; i += 2) {
  for (let j = 0; j < nv; j += 2) {
    // one diamond: the middles of the sides of a 2 x 2 cell
    const q = [P[i][j + 1], P[i + 1][j + 2],
               P[i + 2][j + 1], P[i + 1][j]];
    for (const n of dn.range(4))
      bars.push(dn.line(q[n], q[(n + 1) % 4]).id);
  }
}
// all the lines at once: one SubD body, the nodes grown smooth
dn.select(bars);
dn.command("MultiPipe Radius=" + r + " Cap=Round", "Enter");
dn.remove(bars);
```

`dn.command` 跑一条普通命令：先选中全部线，`MultiPipe` 的选项写在命令名后面，`"Enter"` 结束选线。做完用 `dn.remove` 删掉那些线。
::

::step
**怎么变**：`nu`、`nv` 必须是双数；`nu = 20, nv = 12` 菱形更密，杆件更短。`MultiPipe` 还有 `Sides=6`（每圈 6 个点，管子更圆）和 `StrutSegments`（两个节点之间加几圈）两个选项。杆是曲面上两点之间的直线，曲面弯得厉害时会离开曲面一点；想让杆贴着曲面，可以在两点之间多取几个曲面上的点，用 `dn.interpCurve` 代替 `dn.line`。
::

### 编织：一上一下穿过曲面

::fig scripting/ex_weave.png
10 + 10 根纱线在一张起伏的曲面上一上一下地交织（曲面已隐藏）。
::

::step
经线沿 v 方向，纬线沿 u 方向。在每个交叉点上，沿曲面法线往上或往下偏 `depth`：经线 i 在纬线 j 处，`(i + j)` 是单数就在上面，双数就在下面；纬线在同一个点上正好相反。两头各加一个落在曲面上的点，穿过这些点画一条光滑曲线，再做成管子，就是一根纱线。

没有曲面时，先运行这段：

```
// a waving sheet, 300 x 300 mm
const g = [];
for (const i of dn.range(6)) {
  const row = [];
  for (const j of dn.range(6))
    row.push([i * 60, j * 60,
              25 * Math.sin(i * 1.1) + 15 * Math.cos(j)]);
  g.push(row);
}
dn.select([dn.surface(g).id]);
```
::

::step
```
// strands woven over and under across the selected surface
const warp = 10, weft = 10;   // strands each way
const depth = 4;              // how far above / below, mm
const r = 3;                  // strand radius, mm
const srf = dn.selected().find(o => o.kind === "Brep");
if (!srf) throw new Error("select a surface first");
// a point on the surface moved along its normal: side 1 above,
// -1 below, 0 on it
function off(u, v, side) {
  const e = dn.surfaceAt(srf.id, u, v, {normalized: true});
  return dn.add(Array.from(e.point),
                dn.mul(Array.from(e.normal), side * depth));
}
for (const i of dn.range(warp)) {       // the warp, along v
  const u = (i + 0.5) / warp, pts = [off(u, 0, 0)];
  for (const j of dn.range(weft))
    pts.push(off(u, (j + 0.5) / weft, (i + j) % 2 ? 1 : -1));
  pts.push(off(u, 1, 0));
  dn.pipe(dn.interpCurve(pts), r);
}
for (const j of dn.range(weft)) {       // the weft, along u
  const v = (j + 0.5) / weft, pts = [off(0, v, 0)];
  for (const i of dn.range(warp))
    pts.push(off((i + 0.5) / warp, v, (i + j) % 2 ? -1 : 1));
  pts.push(off(1, v, 0));
  dn.pipe(dn.interpCurve(pts), r);
}
```
::

::step
**怎么变**：`depth` 要比 `r` 大一些，两根纱线在交叉处才不会碰在一起。`(i + j) % 2` 换成 `Math.floor((i + j) / 2) % 2`，就是两上两下的斜纹；只要纬线不要经线，删掉第一个循环。
::

### 景观楼梯：两条斜边之间的台阶

::fig scripting/ex_stair.png
两条斜边之间的六级台阶，踢面高 150 毫米；每级的前缘是一条弯线，弯的方向和大小逐级变化。
::

::step
两条斜边各有一个下端和一个上端；它们的高差除以踢面高，就是台阶的级数 n。把两条边各分成 n 段，第 i 级台阶的前缘从边 1 上的第 i 个点连到边 2 上的第 i 个点，中间往上坡方向弯出去一些（`wave * Math.sin(i * 0.9)`，逐级变化）。第 i 级的平面在第 i 条和第 i + 1 条前缘之间，从地面拉到它的踏面高度 `(i + 1) * riser`。两条边不一样长、方向也不同，所以台阶一边宽一边窄，像扇面。
::

::step
```
// a landscape stair between two sloping edges
const edge1 = [[0, 0, 0], [3000, 0, 900]];     // bottom, top
const edge2 = [[0, 2400, 0], [2200, 3200, 900]];
const riser = 150;        // mm
const wave = 250;         // how far a nose swings out, mm
const n = Math.round((edge1[1][2] - edge1[0][2]) / riser);
const flat = p => [p[0], p[1], 0];
// uphill: the two edges' directions, added, on the ground
const up = dn.unit(flat(dn.add(dn.sub(edge1[1], edge1[0]),
                               dn.sub(edge2[1], edge2[0]))));
// the nose of step i: from edge1 to edge2, bowed
function nose(i) {
  const a = flat(dn.lerp(edge1[0], edge1[1], i / n));
  const b = flat(dn.lerp(edge2[0], edge2[1], i / n));
  const bow = i === 0 ? 0 : wave * Math.sin(i * 0.9);
  return dn.linspace(0, 1, 7).map(t => dn.add(dn.lerp(a, b, t),
                       dn.mul(up, bow * Math.sin(Math.PI * t))));
}
for (const i of dn.range(n)) {
  const f = nose(i), b = nose(i + 1);
  const outline = dn.join([
    dn.interpCurve(f), dn.line(f[6], b[6]),
    dn.interpCurve(b.reverse()), dn.line(b[6], f[0])]);
  dn.extrude(outline, (i + 1) * riser, {deleteInput: true});
}
```

每级台阶的轮廓由四段线连成：前缘、边 2 上的一段、后缘（反过来走）、边 1 上的一段。`dn.join` 把它们接成一条封闭曲线，`dn.extrude` 拉成实体。
::

::step
**怎么变**：两条边的端点就是整个楼梯的形状：把 `edge2` 的上端往外挪，台阶在那一边变深；`riser` 改成 120，级数变多、每级变浅。`wave = 0` 是直的台阶；把 `Math.sin(i * 0.9)` 换成别的数列，前缘的起伏就跟着变。想用模型里画好的两条直线当斜边，可以用 `dn.selected()` 读它们的 `start` 和 `end`（`dn.get(id)` 给出）。
::

## 该用哪一种

::step
这一章的四种写法，加上书里别处讲过的几种，按“要做什么”来选：

- **几条固定的命令**：宏；要带走或发人：命令文件。
- **按公式算出很多东西，算一次就好**：脚本编辑器里的 JavaScript。
- **算出来以后还要反复调参数**：代码生成器（第 18 章），同样的 `dn` 接口，参数变成滑杆。
- **一张能看见数据怎么流的图，改哪个滑块都重算**：节点（第 32 章；节点图里也能放 JavaScript 或 Python 脚本节点，见《Sophicfire 节点教程》第 14 章）。
- **把一张节点图包成一个命令给别人用**：节点工具（“工具 > 把节点图存为工具...”，第 32 章，节点教程第 15 章）。
- **要 Python 的库或电脑上别的程序**：Python 脚本；要做成带按钮的命令：插件。
- **让 AI 来写**：见下面的 AI 框和第 33 章。
::

::ai 让 AI 来做
AI 用的也是这几条路。`run_command` 和 `batch` 跑命令行，跟宏一样（`run_command` 也能跑 `ReadCommandFile 路径`）；`run_code` 跑一段 JavaScript，和脚本编辑器同一个 `dn` 接口，整段一步撤销，在“建模”权限下就能用，`describe_script_api` 查接口；`run_script` 跑 Python，要“完全”权限，每次都在 Sophicfire 里先问你。AI 应当先用命令和 `run_code`，Python 只用在模型自己做不到的事上。详见第 33 章。
::

::recap 小结
- 基本单位是一行命令：命令名、输入、`名字=值` 选项；命令行上可以直接打一整行。
- 宏存在“宏”面板里，命令文件存成 .txt 用 `ReadCommandFile` 读；`#` 开头是注释，出错停在那一行。
- JavaScript 在脚本编辑器里跑，用 `dn` 接口，整段一步撤销，出错整段收回；要调参数就另存为生成器。
- Python 用电脑上的 python3，`import dnurbs` 经控制通道发命令，每条命令一步撤销。
- 插件把 Python 包装成新命令，在插件管理器里装、开关、删除；只装信得过的。
- 七个例子的共同做法：先在网格或曲面上取点，再按距离、公式或递归算出每处的大小和方向，最后交给 `dn` 的建模函数。
::

**练一练**：把亭子的宏改成两层：在顶板上再放四根柱子和一块顶板（柱子底面在 z = 21.5）。再把它改写成 JavaScript：用一个 `for` 循环做出 `floors` 层，每层的柱子和顶板都用 `dn.cylinder` 和 `dn.box`，最后另存为生成器，看 `floors` 变成一根滑杆。
