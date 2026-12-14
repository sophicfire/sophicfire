# 从多段线、线、点做网格（MeshPolyline、MeshFromLines、MeshFromPoints、AppendToMesh）

> 内部 ID：`mesh.mesh_polyline`、`mesh.mesh_from_lines`、`mesh.mesh_from_points`、`mesh.appendtomesh`
> 入口：Mesh > From Closed Polyline；Mesh Tools 工具栏；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| MeshPolyline | 选闭合多段线：围成的区域三角化成一个网格（平的直接三角化；不平的按最适合的平面三角化，点留在原位） |
| MeshFromLines | 选一堆直线（或多段线的段）：找出由这些线围成的三角形和四边形，每个做成一个面，合成一个网格 |
| MeshFromPoints | 选点或点云：按构造平面投下去做三角网（Delaunay），点的高度保留，适合地形；选项 MaxEdgeLength（去掉太长的三角形，0 = 不限） |
| AppendToMesh | 选一个网格，再选要放进去的网格：合成一个网格对象，原样不焊接 |

| 情况 | 行为 |
|---|---|
| 多段线有洞 | MeshPolyline 一次选外圈和里面的闭合多段线：里面的当洞 |
| MeshFromLines 围不成面 | 说明有几条线没用上 |
| MeshFromPoints 重复点 | 在公差内相同的点只用一次 |
| 原物体 | 都保留（AppendToMesh 是替换被放进的网格，放进去的删掉） |
| 撤销 | 一步 |
