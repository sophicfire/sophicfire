# ExtractMeshFaces 等（从网格里取出部分面）

> 内部 ID：`mesh.extract_mesh_faces`、`mesh.extract_connected_mesh_faces`、`mesh.extract_mesh_faces_by_area`、`mesh.extract_mesh_faces_by_aspect_ratio`、`mesh.extract_mesh_faces_by_draft_angle`、`mesh.extract_duplicate_mesh_faces`
> 入口：Mesh > Mesh Edit Tools > Extract 子菜单；Mesh Tools 对应按钮（布局原有的位置）；命令行同名

## 流程

```text
ExtractMeshFaces
  点网格上的面（可连续点，或框选；回车结束）→ 选中的面成为一个新网格
ExtractConnectedMeshFaces
  点一个面  AngleTolerance=30（0 = 不看角度，整块连通都取）→ 从它出发、跨过夹角不超过角度的边连着的面
ExtractMeshFacesByArea
  选网格，回车；最小面积、最大面积 → 面积在范围内的面
ExtractMeshFacesByAspectRatio
  选网格，回车；长宽比大于 <10> → 细长的面
ExtractMeshFacesByDraftAngle
  选网格，回车；方向（默认构造平面 z）、最小角、最大角 → 法线与方向夹角（按拔模角算）在范围内的面
ExtractDuplicateMeshFaces
  选网格，回车 → 与别的面完全重合（顶点位置相同）的面里多出的那些
```

| 情况 | 行为 |
|---|---|
| 结果 | 取出的面成为新网格（选中）；原网格去掉这些面（没有面了就删掉原物体）；一步撤销 |
| 点面 | 和 Split 等命令点面一样的方式；网格面没有现成的“点面”时，用最近的三角形 |
| 什么都没取到 | 说明，不变 |
