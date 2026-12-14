# 抛物面、平面布尔、曲面接缝、分段重建、端部切线、按 UV 展开（Paraboloid、PlanarBoolean、SrfSeam、SplitRefitSurface、SetSurfaceTangent、UnrollSrfUV）

> 内部 ID：`solid.paraboloid`、`surface.planar_boolean`、`surface.srf_seam`、`surface.split_refit_surface`、`surface.set_surface_tangent`、`surface.unroll_srf_uv`
> 入口：Solid 菜单；Surface 菜单（Surface Edit Tools）；Surface Tools 标签；命令行

## 流程

```text
Paraboloid           焦点（或顶点）→ 方向 → 结束平面上的半径；选项 Vertex=Yes（第一点是顶点）、Solid=Yes（盖上平面）
PlanarBoolean        选同一平面上的平面（或闭合平面曲线）→ Operation=Union | Intersection | Difference → 回车
SrfSeam              选闭合曲面 → 在曲面上拖动接缝线（预览）到新位置 → 回车
SplitRefitSurface    选曲面 → 点一条等参线位置（分段起）、再点一条（止）→ 那一段按 PointCount、Degree 重建，两边保持连续
SetSurfaceTangent    选曲面的一条未修剪边 → 拖动 / 输入方向 → 那条边上的切线都转向这个方向（第二排控制点移动）
UnrollSrfUV          选曲面 → 按 U、V 长度展开成平面（平均长度），附带曲线（Labels、Dots）跟着展开
```

| 情况 | 行为 |
|---|---|
| PlanarBoolean 不在同一平面 | 拒绝，说出偏离多少 |
| SrfSeam 选的不是闭合曲面 | 拒绝 |
| 撤销 | 每个命令一步 |
