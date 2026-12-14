# CutPlane、PlaneThroughPt（切割用的平面；过一堆点的平面）

> 内部 ID：`surface.cut_plane`、`surface.plane_through_pt`
> 入口：Surface > Plane 子菜单的 Cutting Plane、Through Points；左侧栏 Plane 子工具栏的 CutPlane、PlaneThroughPt 按钮（布局原有的位置）；命令行 `CutPlane`、`PlaneThroughPt`

## 流程

### CutPlane

```text
CutPlane
  选物体（可以先选；它们决定平面多大），回车
  在视图里点起点、终点（一条线，可以用 Ortho、捕捉）
  → 一张平面：沿这条线、垂直于这个视图的构造平面，长宽都盖过选中物体的包围盒再多 10%（四边各 5%）
```

### PlaneThroughPt

```text
PlaneThroughPt
  选点、点云、曲线（用它们的控制点）、网格（用顶点），回车
  → 一张最贴合这些点的平面：大小正好盖住这些点投到平面上的范围；方向按点的主要分布方向（矩形的长边沿点散得最开的方向）
    命令行：“Plane through 120 points: farthest 0.031 off it (average 0.008).”
```

| 情况 | 行为 |
|---|---|
| CutPlane 的线方向 | 线在当前视图的构造平面里；平面包含这条线，并沿构造平面的法线方向延伸（Top 视图里画线就是一张竖直的平面） |
| CutPlane 的长度 | 沿线方向：选中物体在这个方向上的范围（不是线本身的长度）再加 10%；所以线随便画长画短，平面都盖住物体 |
| CutPlane 没选物体 | 不接受（大小没有依据）；说一声 |
| PlaneThroughPt 怎么算 | 最小二乘平面：法线是点的分布最“薄”的方向（协方差矩阵最小特征值的方向） |
| 点太少 / 共线 | 少于 3 个点或全在一条直线上：说一声，不做 |
| 法线朝哪边 | 朝构造平面法线那一侧（Top 视图做的平面朝上） |
| 撤销 | 一步 |
