# 更多交线（IntersectSelf、IntersectTwoSets、MeshIntersect、MeshOutline）

> 内部 ID：`curve.intersect_self`、`curve.intersect_two_sets`、`curve.mesh_intersect`、`curve.mesh_outline`
> 入口：Curve > Curve From Objects 下的 Intersect Self、Intersection of Two Sets、Intersection of Meshes、Mesh Outline；Analyze、Curve From Object、Mesh Tools 工具栏；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| IntersectSelf | 选曲线或曲面：曲线在自交处放点；曲面做出自交线 |
| IntersectTwoSets | 选第一组，回车；选第二组，回车：只求两组之间的交线和交点（曲线、曲面、多重曲面、网格都可以） |
| MeshIntersect | 选两个以上网格：它们之间的交线（多段线），按网格两两求 |
| MeshOutline | 选网格（或曲面、多重曲面，先按显示网格算）：在当前视图里看到的外轮廓，画在构造平面上（平行视图）；透视视图里画在过物体中心、垂直视线的平面上 |

| 情况 | 行为 |
|---|---|
| 交线的连接 | 首尾相接的交线段合成一条 |
| 没有交 | 说明“没有交线” |
| 结果 | 新物体放在当前图层，选中 |
| 撤销 | 一步 |
