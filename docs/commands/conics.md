# Parabola、Parabola3Pt、Hyperbola、Conic（圆锥曲线）

> 内部 ID：`curve.parabola`、`curve.parabola3_pt`、`curve.hyperbola`、`curve.conic`
> 入口：Curve > Conic 子菜单；Curve 工具栏对应按钮（布局原有的位置）；命令行同名

## 流程

```text
Parabola
  焦点（Vertex 选项：先给顶点）
  方向（顶点在焦点的哪一侧，即开口方向）
  终点（曲线到哪里为止）；MarkFocus=No  OneSide=No
  → 一段抛物线（对称两侧，或 OneSide 只一侧）
Parabola3Pt
  起点、经过点、终点 → 过这三点、对称轴垂直于起点到终点的连线的抛物线
Hyperbola
  中心、焦点、顶点（或 FromCoefficients：a、b）、长度 → 一支（或两支：BothSides）
Conic
  起点、起点切线方向上的一点（两条切线的交点）、终点、rho（0–1，或点一个经过点）
  → rho<0.5 椭圆弧，=0.5 抛物线，>0.5 双曲线
```

| 情况 | 行为 |
|---|---|
| 结果 | 2 次有理 NURBS 曲线（3 个或多个控制点，精确） |
| 预览 | 每一步都显示将得到的曲线和焦点、切线辅助线 |
| MarkFocus | Yes 时在焦点处放一个点 |
| 撤销 | 一步 |
