# CurveThroughPt、CurveThroughPolyline、LineThroughPt（拟合穿过点的曲线、直线）

> 内部 ID：`curve.curve_through_pt`、`curve.curve_through_polyline`、`curve.line_through_pt`
> 入口：Curve > Curve from Objects 子菜单；对应按钮（布局原有的位置）；命令行同名

## 流程

```text
CurveThroughPt
  选点物体（或点云），回车  Degree=3  Type=Interpolate|ControlPoints  Closed=No
  → 一条按点的顺序穿过（Interpolate）或以它们为控制点（ControlPoints）的曲线
CurveThroughPolyline
  选多段线，回车（同样的选项）→ 每条多段线一条曲线，原多段线不动
LineThroughPt
  选点物体（或点云），回车 → 一条最贴合这些点的直线（最小二乘），长度覆盖所有点的投影
```

| 情况 | 行为 |
|---|---|
| 点的顺序（CurveThroughPt） | 点物体按“最近邻接龙”排序：从离其它点最远的一端开始，每次接最近的未用点；点云按它自己的顺序 |
| Interpolate | 曲线穿过每个点（参数按点间距离） |
| ControlPoints | 点作为控制点（曲线一般不穿过中间的点） |
| Closed | 首尾闭合（Interpolate 时周期光滑） |
| LineThroughPt | 主方向拟合（点的协方差的最大方向），线段从最两端点的投影之间；命令行报最大偏离 |
| 点太少 | 少于 2 个（闭合少于 3 个）说明，不做 |
| 结果 | 新曲线放在当前图层并选中，一步撤销 |
