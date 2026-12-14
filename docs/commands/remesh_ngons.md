# 四边形重拓扑、收缩包裹、网格 n 边形、SubD 面整理（QuadRemesh、ShrinkWrap、AddNgonsToMesh、DeleteMeshNgons、PackSubDFaces、3DFace）

> 内部 ID：`subd.quad_remesh`、`mesh.shrink_wrap`、`mesh.add_ngons_to_mesh`、`mesh.delete_mesh_ngons`、`subd.pack_sub_dfaces`、`subd.3_dface`
> 命令：`QuadRemesh`、`ShrinkWrap`、`AddNgonsToMesh`、`DeleteMeshNgons`、`PackSubDFaces`、`3DFace`
> 入口：Mesh 菜单、SubD 菜单；Mesh Tools、SubD Tools 标签；命令行

## 流程

```text
QuadRemesh       选网格、曲面、多重曲面、SubD → 一个小窗口：TargetQuadCount（默认 2000）、AdaptiveSize（0–100%，弯的地方小）、
                 DetectHardEdges、Symmetry（X/Y/Z）、Output=Mesh | SubD → 预览 → 确定
ShrinkWrap       选物体（网格、曲面、点云）→ TargetEdgeLength、Offset（外扩）、FillHoles、SmoothingIterations → 回车：一个封闭网格
AddNgonsToMesh   选网格 → 共面相邻的三角形 / 四边形合成 n 边形（AngleTolerance 默认 1°）
DeleteMeshNgons  选网格 → 去掉 n 边形标记（面本身不变）
PackSubDFaces    选 SubD → 重新给面排序，连成一片的面编号相邻；报告分成了几片
3DFace           依次点 3 或 4 个点 → 一个网格面；连续画，新面和已有的点焊在一起；Enter 结束成一个网格
```

| 情况 | 行为 |
|---|---|
| QuadRemesh 输入有洞 | 洞的边界保留为开放边 |
| ShrinkWrap 输入是开放的面 | 按厚度 Offset 包成闭合的 |
| 很大的输入（百万面） | 进度显示，可以取消 |
| 撤销 | 每个命令一步 |
