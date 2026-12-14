# TriangulateMesh、TriangulateNonPlanarQuads、SplitDisjointMesh、CullDegenerateMeshFaces（网格整理）

> 内部 ID：`mesh.triangulate_mesh`、`mesh.triangulate_non_planar_quads`、`mesh.split_disjoint_mesh`、`mesh.cull_degenerate_mesh_faces`
> 入口：Mesh > Mesh Edit Tools / Mesh Repair Tools；Mesh Tools 标签对应按钮（布局原有的位置）；命令行同名

## 流程

```text
TriangulateMesh / TriangulateNonPlanarQuads / SplitDisjointMesh / CullDegenerateMeshFaces
  选网格，回车（先选好的直接做）
  → 原地替换（SplitDisjointMesh：换成几个网格物体），命令行说明数量
```

| 情况 | 行为 |
|---|---|
| TriangulateMesh | 每个四边面沿较短的对角线切成两个三角形 |
| TriangulateNonPlanarQuads | 只切“不平”的四边面：四个角离它们的平均平面超过文档公差的；平的保留 |
| SplitDisjointMesh | 按面之间共用的顶点（位置相同即算）把网格分成连通的几块，每块一个物体，图层颜色名字照原来；只有一块时说一声、不变 |
| CullDegenerateMeshFaces | 删掉面积为零（在公差内）的面和有两个角在同一点的四边面（后者改成三角形而不删）；删后去掉没人用的顶点 |
| 撤销 | 一步 |
