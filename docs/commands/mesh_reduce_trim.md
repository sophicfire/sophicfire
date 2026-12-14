# 网格整理（ReduceMesh、QuadrangulateMesh、MeshToNURB、MeshSplit、MeshTrim 等）

> 内部 ID：`mesh.reduce_mesh`、`mesh.quadrangulate_mesh`、`mesh.rebuild_mesh`、`mesh.mesh_to_nurb`、`mesh.extract_mesh_part`、`mesh.mesh_split`、`mesh.mesh_trim`、`mesh.extract_mesh_edges`、`mesh.polygon_count`、`mesh.collapse_mesh_faces_by_area`、`mesh.collapse_mesh_faces_by_edge_length`、`mesh.collapse_mesh_faces_by_aspect_ratio`
> 入口：Mesh 菜单；Mesh Tools 工具栏；命令行

## 流程

```text
ReduceMesh              选网格；对话框：目标面数（或百分比）、保留边界、保留锐边；视口实时预览 → 面数减少，形状尽量不变
RebuildMesh             选网格 → 目标面数（FaceCount）、Type=Adjust|Quad|Triangle|Clean、KeepEdges → 预览 → Enter 原地重建（默认 Adjust：按原布线加密或变疏；见文末两条修正）
MeshToNURB              选网格 → 每个面一块平面，拼成一个多重曲面（面多时先提醒）
ExtractMeshPart         选网格的面（子物体选择）→ 拆成新网格
MeshSplit               选要切的网格，回车；选切割物（网格、曲面或多重曲面），回车 → 切成几块
MeshTrim                选切割物，回车；点要剪掉的那一侧网格 → 剪掉
ExtractMeshEdges        选网格；选项 Type=All|Naked|NonManifold|Creases（角度）→ 成为曲线
PolygonCount            选物体 → 报告三角形、四边形、点数（NURBS 报它显示网格的数）
CollapseMeshFacesByArea / ByEdgeLength / ByAspectRatio
                        选网格；给阈值（面积 / 边长 / 长宽比）→ 小于阈值的面塌成点并清掉，报告去掉几个
```

| 情况 | 行为 |
|---|---|
| 减面算法 | 二次误差的边折叠（常用的方法），保留锐边和边界 |
| 预览 | ReduceMesh 拖滑块时实时看 |
| 切割物是曲面 | 先用当前网格设置把它变成网格再切 |
| 结果 | 都是一步撤销；原来的锐边保持锐边 |
| 大网格 | 50 万面 ReduceMesh 到 5 万在 3 秒内 |
