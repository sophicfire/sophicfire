# 网格挤出、补洞和对齐边（ExtrudeMesh、MeshPatch、PatchSingleFace、MatchMeshEdge、ExtractControlPolygon）

> 内部 ID：`mesh.extrude_mesh`、`mesh.mesh_patch`、`mesh.patch_single_face`、`mesh.match_mesh_edge`、`mesh.extract_control_polygon`
> 入口：Mesh 菜单；Mesh Tools 工具栏；左侧栏 SubD 页（ExtractControlPolygon 已有图标）；命令行

## 流程

```text
ExtrudeMesh            选网格（整个，或部件模式下选面）→ 拖距离；整个网格时挤成一个有厚度的实体
                         选项 Direction=Normal|Vector（沿各面法线 / 统一方向）、Solid=Yes（整个开放网格挤出时连侧面）
MeshPatch              选几条曲线或点（围成一圈）→ 做一块贴着它们的网格补片；选项 Density <中>
PatchSingleFace        选网格上的一个洞（点一条开放边）→ 补一个面（多边形，按需要三角化）
MatchMeshEdge          选两块网格挨着的开放边 → 把一边的顶点挪到另一边（或两边各走一半）对齐，之后可以 Weld
                         选项 Mode=Average|ToFirst、Distance <最大挪动距离>
ExtractControlPolygon  选 SubD → 得到它的控制网格（四边面为主），放在当前图层
```

| 情况 | 行为 |
|---|---|
| 法线 | 挤出、补洞后法线方向和周围一致 |
| 网格太粗 | 补片按 Density 细分 |
| 结果 | 补洞后检查闭合（命令行报告 “closed” / “still open”） |
| 撤销 | 一步 |
