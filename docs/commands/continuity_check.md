# GCon、EdgeContinuity（检查两条曲线、两张曲面接得多顺）

> 内部 ID：`analyze.gcon`、`analyze.edge_continuity`
> 入口：Analyze 菜单；左边工具栏里布局原有的位置（Curve Analysis / Surface Analysis）；命令行

## 流程

### GCon（两条曲线在一端接得怎样）

```text
GCon
  点第一条曲线（靠近要看的那一端）
  点第二条曲线（靠近要看的那一端）
  → 命令行一行说清楚：
    “Curve end difference = 0.000 mm  Radius difference = 0.12 mm (3.1 %)  Tangent difference = 0.00°
     Curves are G1.”
  → 两个端点、两条切线、两个曲率圆在视口里画出来，回车或 Esc 消失
```

| 情况 | 行为 |
|---|---|
| 判断的等级 | G0：端点距离在公差内；G1：再加切线夹角在角度公差内；G2：再加曲率（半径）差在 5% 以内且方向一致 |
| 端点离得比公差远 | 说 “Curves are not touching (0.42 mm apart).”，仍然报切线和曲率的差，方便看是不是“快接上了” |
| 直线（曲率为 0） | 两边都是直的，半径差写 “both straight”；一边直一边弯，不算 G2 |
| 点在中间而不是一端 | 用离点到的位置近的那一端 |
| 撤销 | 不改物体，不进撤销记录 |

### EdgeContinuity（两张面沿边接得怎样）

```text
EdgeContinuity
  点第一条边（一个面的边，外露的或已经接上的都行）
  点第二条边（另一个面上和它挨着的边；如果第一条是已经接上的边，自动用另一边的面，不用再点）
  → 沿着边每隔一段取一个点，比较两边：
      Position：两边的点离多远
      Tangency：两个面的法线夹角
      Curvature：沿着横过边的方向，两边的曲率差几成
  → 每个取样点画一根“毛”，长短表示差多少，颜色：在公差内绿，超了红
    命令行：“Position: max 0.05 mm  Tangency: max 0.8°  Curvature: max 12 %  (40 samples)
             Edges are G0, not G1.”
  命令行选项：Show=Tangency（Position / Tangency / Curvature，毛表示哪一种）
            Scale=1（毛的长短放大几倍）
            Density=40（取多少个点）
  回车或 Esc 结束，毛消失
```

| 情况 | 行为 |
|---|---|
| 两条边长度不一样 | 只比两条边重叠的那一段（每个点找另一条边上最近的点），说 “Compared over 62 % of the shorter edge.” |
| 已经 Join 的边 | 两个面共用一条边，Position 一定是 0，主要看 Tangency 和 Curvature |
| 同一张面的两条边（比如圆柱接缝） | 也可以，按两边的面比 |
| 毛的方向 | Position：从一边指向另一边；Tangency、Curvature：沿着边的法向（面外） |
| 一边的面在这里退化（极点） | 跳过这个点，最后说跳过了几个 |
| 撤销 | 不改物体，不进撤销记录 |
