# 折板壳（FoldedShell：中心线 → 折痕带 → 找形拱起 → SubD / 网格 / 折线）

> 内部 ID：`surface.folded_shell`
> 命令：`FoldedShell`
> 入口：Surface 菜单；SubD 菜单；命令行

## 流程

```text
FoldedShell   选平面上的曲线（直线、多段线；可以连成网，交点自动认作节点）→ 实时预览 → 选项：
                Width=40（带宽）、Folds=8（每条带分几片，山谷交替）、Segments=16（沿带的段数）、
                Force=300（往上推的力）、RidgeStiffness=2、ValleyStiffness=5（越小越容易拱起）、
                Supports=Ends|Pick（默认：只连一根带的端点固定在地上；Pick：自己点固定点）、
                Iterations=Live|数值（Live：一直算，Enter 停；数值：算这么多步）、
                Output=SubD|Mesh|Surfaces|Lines
              → SubD：每条带一片四边形网格，交接处焊起来，山折、谷折是 SubD 折边
                Mesh：同样的四边形网格
                Surfaces：每片折板一张 NURBS 面（按网格拟合）
                Lines：山折、谷折、边线三种曲线（放三个子图层）
```

| 情况 | 行为 |
|---|---|
| 交接 | 相邻两条带的内边求交得斜接点，长边剪到斜接点（WIRE SIM 的做法）；两条带的节点外边延长相交 |
| 找形 | 沿线方向保持原长（山、谷各自的刚度），跨线方向只在平面内保持间距，高度自由；不往地下走（z ≥ 0） |
| 输入不在 XY 平面上 | 按工作平面算，结果放回原平面 |
| 撤销 | 一步 |
| 改参数 | 预览里马上重算；命令结束后记住选项（History 开着时，改中心线可以重算） |
