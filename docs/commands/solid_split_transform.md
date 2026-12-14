# 实体 / 曲面菜单的拆分，变换和工作平面（第 19 批）

> 内部 ID：`solid.edges`、`solid.faces`、`solid.extrude_planar_curve`、`surface.detach_all`、`surface.detach_border`、`surface.detach_trim`、`transform.minimize`、`transform.unnamed`、`transform.gumball`、`transform.scale_by_plane`、`transform.scale_positions`、`transform.nudge_cplane`、`transform.remap_cplane`、`cplane.auto_align_cplane`、`view.mplane`
> 命令：`Gumball`、`ScaleByPlane`、`ScalePositions`、`NudgeCPlane`、`RemapCPlane`、`AutoAlignCPlane`、`MPlane`
> 入口：Solid 菜单、Surface > Surface Edit Tools、Transform 菜单、View > Set CPlane、CPlanes 和 Transform 工具栏、命令行

## 记录错误的八条（改数据，不造命令）

| 原来的条目 | 菜单上的位置 | 实际是 | 改法 |
|---|---|---|---|
| `solid.extrude_planar_curve` | Solid > Extrude Planar Curve | 子菜单：Straight（ExtrudeCrv）、Along Curve（ExtrudeCrvAlongCrv）、Tapered（ExtrudeCrvTapered）、To Point（ExtrudeCrvToPoint） | 变成子菜单，四项都指向已经做好的命令 |
| `solid.edges` | Solid > Solid Edit Tools > Edges | 子菜单：Move Edge（MoveEdge） | 变成子菜单 |
| `solid.faces` | Solid > Solid Edit Tools > Faces | 子菜单：Split Face、Move Face、Fold Face、Delete Faces、Merge Coplanar Face、Merge All Coplanar Faces | 变成子菜单 |
| `surface.detach_trim` | Surface > Surface Edit Tools > Detach Trim | Untrim，并且保留剪切线（KeepTrimObjects） | 菜单项运行 `Untrim, KeepTrimObjects` |
| `surface.detach_border` | 同上 > Detach Border | UntrimBorder，保留剪切线 | 运行 `UntrimBorder, KeepTrimObjects` |
| `surface.detach_all` | 同上 > Detach All | UntrimAll，保留剪切线 | 运行 `UntrimAll, KeepTrimObjects` |
| （顺带）Detach Holes | 同上 > Detach Holes | UntrimHoles，保留剪切线（原来指向不保留的 UntrimHoles） | 运行 `UntrimHoles, KeepTrimObjects` |
| `transform.unnamed` | Transform > Copy | 录下来的是西里尔字母的 “Сору”，程序去掉非英文字母后什么也不剩，于是造出一个空名字的命令 | 菜单项改回 Copy，运行已有的 Copy |
| `transform.minimize` | Transform > Mirror | 录下的命令名（以及公开帮助页上写的）是 “Minimize”，变换里没有这个命令，就是 Mirror | 菜单项运行 Mirror（Mirror 命令本身由另一个会话在做，这里只改菜单指向） |

## 七个命令

| 命令 | 流程 | 说明 |
|---|---|---|
| `Gumball` | 不带参数：显示 `Enabled=是/否`、`Toggle`、`Align=Object/CPlane/World` 三个选项，点一下马上生效，Enter 结束。带一个词（`Gumball Off`、`Gumball Toggle`、`Gumball CPlane`）：直接做完 | 和状态栏的 Gumball 按钮、它右键的对齐方式是同一个开关；开关和对齐记在本机。操作轴本身不动 |
| `ScaleByPlane` | 选物体 → 原点 → X 方向的倍数（打数字，或点两个参考点：第二点到原点的距离 ÷ 第一点的） → Y 方向的倍数（同样；直接 Enter 和 X 一样） | 在一个平面里两个方向各自缩放，法线方向不变。选项 `Plane=CPlane/WorldTop/WorldFront/WorldRight`、`Copy`。实时预览，一步撤销 |
| `ScalePositions` | 选物体 → 原点 → 倍数（打数字或两个参考点） | 每个物体的包围盒中心按倍数离开（或靠近）原点，物体本身大小不变。选项 `Copy`。一步撤销 |
| `NudgeCPlane` | 不带参数：选项 `Up`、`Down`、`Left`、`Right`、`Forward`、`Back`、`Step=`；每点一次挪一步，Enter 结束。带一个词（`NudgeCPlane Up`）：挪一步就结束 | 沿当前工作平面自己的轴挪；步长默认用 StepSize 的距离（和方向键微移同一个设置）。每一步都进工作平面的历史，UndoCPlaneChange 能退回 |
| `RemapCPlane` | 选物体 → 点目标视口的名字（选项里列出所有视口） | 物体在当前工作平面上的位置，原样搬到目标视口的工作平面上（跟着转）。选项 `Copy`。一步撤销 |
| `AutoAlignCPlane` | 不带参数：选项 `Enabled`、`Sticky`，Enter 时生效（Esc 不改）。按钮左键 = `Enabled` 翻转，右键 = `Sticky` 翻转 | 打开后：只选中一个平面物体（不是直线的平面曲线，或只有一个面的平面曲面）时，当前视口的工作平面贴到它上面（过它中间，法线朝原来那一侧）；不再选中时恢复原来的工作平面，除非 Sticky |
| `MPlane` | 选中一个物体运行：工作平面挂到它上面；没选中：先选，Enter。选项 `Disable`（解除）、`Update`（按现在的工作平面重新挂） | 工作平面记在物体自己的方向框（物体的 frame，移动、旋转时跟着变）里，物体移动、旋转后工作平面跟着走；物体删掉就自动解除 |
