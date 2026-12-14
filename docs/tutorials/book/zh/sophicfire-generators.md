---
book: Sophicfire 教程
chapter: 18
title: 代码生成器和生成器滑杆
kicker: 用代码算，用命令落地：一段脚本加几个参数，就是一个能反复调的形体
---

::lead
有些形状用规则描述比用手画快：一座每层转一点、缩一点的塔，一排按公式变高的柱子。写一段 JavaScript 就能算出来；但普通脚本跑完就散了，想改一个数只能重跑一遍。代码生成器把脚本和它的参数一起存进模型：每次运行是一条 `RunGenerator` 命令，做出的物体记得自己是哪次运行做的；改一个参数，它们就原地重算。生成器滑杆面板把参数变成滑杆，拖动时就能看到形体在变。
::

::learn 本章你会学到
- 写一个生成器：`// @generator` 和 `// @param` 两种注释行
- 存成生成器，用 `RunGenerator` 运行和重跑
- 生成器滑杆面板：拖着调参数
- 生成器的安全规则：谁写的脚本、谁能运行
::

::hero gen/hero.png
一座 24 层的塔：每层是一块板，比下面一层小 4%，转 7.5°。整座塔就是一个生成器的一次运行，五个参数决定它的样子。
::

## 一个生成器长什么样

::fig {lang}/diagram_gen_flow.svg
代码写明它有哪些参数；运行一次，代码在一个单独的草稿模型里做出物体，再落到模型里；换一组数字再运行，这一次运行的物体被替换掉。
::

::step
下面这段脚本是一个完整的生成器。开头一行给它起名字，接着每个 `@param` 行声明一个参数：名字、类型、默认值、范围、步长和一句说明。后面的代码用 `params.名字` 读参数：

```
// @generator Stack
// @param floors integer 14 min=2 max=40 step=1 how many slabs
// @param size number 30 min=10 max=80 step=1 width of the lowest slab
// @param floor number 6 min=3 max=20 step=0.5 height from slab to slab
// @param turn number 5 min=-30 max=30 step=0.5 degrees each slab turns past the one below
// @param taper number 0.97 min=0.85 max=1.1 step=0.01 each slab's width over the one below
let w = params.size;
for (const i of dn.range(params.floors)) {
  const z = i * params.floor;
  const b = dn.box({center: [0, 0, z + params.floor * 0.35], size: [w, w, params.floor * 0.7]});
  dn.rotate(b, i * params.turn, {center: [0, 0, 0], axis: [0, 0, 1]});
  w *= params.taper;
}
```

参数类型有 `number`、`integer`、`boolean`、`text`、`point`、`list`，还有 `object` / `objects`（读模型里已有的物体）。值超出范围时会被夹回范围里，并在命令行上说明。
::

::step
保存：运行 `ScriptEditor` 打开脚本编辑器，语言选 JavaScript，把脚本贴进去，点“另存为生成器”。名字取自 `// @generator` 那一行。保存时它会先运行一次。

`dn.` 开头的是脚本接口：`dn.box`、`dn.sphere`、`dn.curve`、`dn.rotate`、`dn.move`，还有 `dn.command("任何命令行")`。`describe_script_api`（AI 工具）和脚本编辑器的帮助列出全部。
::

## 运行和重跑

::grid4
gen/first.png | 默认值：14 层，每层转 5°
gen/turn.png | turn=12
gen/taper.png | floors=22 taper=0.94
gen/flare.png | floors=16 turn=-8 taper=1.03 size=24
::

::step gen/first.png
第一次运行用名字：

```
RunGenerator Name=Stack
```

没给的参数用默认值。做出来的物体带一个 `gen:stack` 标签；选中其中一个，属性面板显示“生成器 Stack（运行 r1）”和每个参数一个输入框。
::

::step gen/turn.png
重跑用这次运行里任何一个物体的编号（这里 1 号），只写要改的参数：

```
RunGenerator Id=1 turn=12
```

物体个数不变时，它们原地替换，编号也不变；运行之后做过的步骤（比如移动、贴合）会在新形体上重做一遍。个数变了（改了 `floors`）时，旧的删掉，新的用新编号，命令行会说明。
::

::step gen/flare.png
参数可以一起改。`taper` 大于 1 时每层比下面一层大，塔就往上张开：

```
RunGenerator Id=1 floors=16 turn=-8 taper=1.03 size=24
```

每次运行都是一步撤销，也是动作页上的一行。存盘时脚本跟着 3dm 文件走，重新打开后这些行能原样重放。
::

## 生成器滑杆

::hero {lang}/gen_window.png frame
选中塔，打开生成器滑杆面板：它停在右边的面板栏里，每个参数一根滑杆。
::

::step {lang}/gen_tab.png frame
打开面板的三个地方：

- 在 Live 页的运行生成器按钮 ((1)) 上点右键；
- 菜单“工具 > 实时建模 > 生成器滑杆”；
- 单独点运行生成器按钮打开“生成器”窗口，选一次运行，点“滑杆”。

也可以直接运行 `GeneratorSliders`。
mark 770,82,26 1
::

::step {lang}/gen_sliders.png frame
面板列出选中物体所属的生成器和运行号，每个参数一行：

- 数字参数是滑杆加输入框，范围和步长来自 `@param` 行；
- 布尔参数是开关，文字、点这类参数是输入框。

最下面一行说一次运行要多久。快的生成器（一次不到 0.2 秒）拖动时就一直在重跑；慢的松开鼠标才跑。不管拖多久，一次拖动只算一步撤销、动作页上只记一行。
::

::tip 用代码算，用命令落地
生成器最适合“算出来”的东西：一张截面表、一组按公式排的体块、一串站位。让脚本最后一行用 `dn.command` 跑一条真正的命令（比如一条 `SectionCage`），得到的就是一个可编辑的物体，后面还能折痕、贴合、加修改器。改参数重跑时，这些后续步骤会自动重做。
::

## 安全：谁的脚本能跑

::step
生成器是代码，所以有几条规矩：

- **保存**生成器和**第一次运行**（`RunGenerator Name=`）要 Full 权限（AI 的权限在“工具 > MCP 权限”里设）。
- **改参数重跑**（`Id=` 或滑杆）在 Modeling 权限下就行，前提是脚本保存以后没被改过：Sophicfire 记着每段脚本的指纹。
- 别人给的文件里的生成器，或者文件里被改过的脚本，第一次运行前会**先问你**，显示脚本和指纹；你同意以后才记住它。
- 脚本在一个单独的草稿模型里跑，只能读模型里的物体（`object` 参数），不能改它们。
::

::ai 让 AI 来做
AI 用 `run_code generator=NAME code=...` 保存并运行一个生成器（需要 Full），之后用 `RunGenerator Id=ID 参数=值` 或 `set_history_value` 改参数。`get_object` 对生成器的物体给出 `made_by.generator`：名字、运行号、每个参数的当前值和范围、怎么改。`get_guide topic=code` 讲什么时候该写生成器。
::

::recap 小结
- 生成器 = 脚本 + `// @param` 声明的参数，存在模型里。
- `RunGenerator Name=` 第一次运行，`RunGenerator Id=` 改参数重跑；个数不变时编号不变。
- 生成器滑杆面板：拖动调参数，快的生成器边拖边跑，一次拖动一步撤销。
- 保存和第一次运行要 Full；别人的脚本先问。
::

**练一练**：给 Stack 加一个参数 `// @param lean number 0 min=-3 max=3 step=0.1 how far each slab shifts in x`，在循环里把每块板沿 x 移动 `i * params.lean`（`dn.move(b, [i * params.lean, 0, 0])`）。另存为生成器，打开滑杆面板，拖 `lean`，看塔怎样斜过去。
