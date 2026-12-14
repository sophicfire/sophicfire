# 曲面和网格上的路径（ShortPath、PolylineOnMesh）和悬链线（Catenary）

> 内部 ID：`curve.short_path`、`curve.polyline_on_mesh`、`curve.catenary`
> 入口：Curve > Polyline > On Mesh；Curve From Object、Lines、Curve 工具栏；命令行

## 流程

```text
ShortPath
  选曲面；在曲面上点起点、终点  → 曲面上两点之间最短的曲线

PolylineOnMesh
  选网格；在网格上点第一点、下一点……回车  ( Closed  Undo )
  → 贴着网格的多段线（每跨过一条网格边加一个点）

Catenary
  起点、终点；下垂点（或输入长度）  ( Length  Gravity方向=构造平面 -Z )
  → 悬链线（NURBS，误差在公差内）
```

| 情况 | 行为 |
|---|---|
| ShortPath 的做法 | 先在曲面上找一条粗的最短路线（UV 格子上的最短路），再逐步拉直（每点沿曲面调整，使两侧的方向连续），在 UV 里拟合成曲线 |
| 修剪过的曲面 | 路线要绕过被修掉的部分 |
| PolylineOnMesh 两点之间 | 走网格表面上两点之间的直线（在每个面内是直的） |
| Catenary 长度 | 长度必须大于两端距离；默认给出过下垂点的那条 |
| 撤销 | 一步 |
