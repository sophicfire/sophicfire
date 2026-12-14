# ShrinkTrimmedSrf、ShrinkTrimmedSrfToEdge（把修剪过的曲面缩到用得着的那一块）

> 内部 ID：`surface.shrink_trimmed_srf`、`surface.shrink_trimmed_srf_to_edge`
> 入口：Surface Tools 标签和左侧栏 Geometry Fix 里的 Shrink trimmed surface 按钮（左键 / 右键，布局原有的位置）；Surface > Surface Edit Tools > Shrink Trimmed Surface；命令行 `ShrinkTrimmedSrf`、`ShrinkTrimmedSrfToEdge`

## 流程

```text
ShrinkTrimmedSrf
  选曲面、多重曲面（可以先选），回车
  → 每个修剪过的面：底面缩到修剪线外框（在 u、v 里）附近，节点按原来的位置截；修剪线、边、形状都不变
    命令行：“3 faces shrunk (control points 400 → 96).”；不用缩的：“Nothing to shrink.”
```

ShrinkTrimmedSrfToEdge（右键）：一样，但在修剪边正好沿着底面的一条结构线（例如沿 u 方向直着切掉一半）时，底面就截在这条线上，那条修剪边变成底面的边——能截多少截多少。

| 情况 | 行为 |
|---|---|
| 缩到哪里 | 修剪线在 (u, v) 里的外框；ShrinkTrimmedSrf 再往外放到外框外最近的节点上（不在中间切节点：控制点不变，只是去掉用不到的整排），ToEdge 则正好截在外框上（截处插满重节点） |
| 形状 | 完全不变（截取不改变曲面本身，只改变范围）：修剪边、面积、法线都一样 |
| 没有修剪的面、外框已经是整张面 | 不动 |
| 闭合方向（圆柱周向）的修剪只用了一部分 | 截开（不再闭合）；用了一整圈的不截 |
| 多重曲面 | 每个面各自缩，边的连接不变（边曲线不动，只是参数范围变） |
| 撤销 | 一步 |
