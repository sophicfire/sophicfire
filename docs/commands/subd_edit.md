# SubD 编辑（InsertEdge、Bevel、Bridge、ExtrudeSubD、Crease 等）

> 内部 ID：`subd.insert_edge`、`subd.insert_edgeloop`、`subd.insert_edgering`、`subd.insert_point`、`subd.merge_faces`、`subd.bridge`、`subd.fill`、`subd.stitch`、`subd.extrude_sub_d`、`subd.offset_sub_d`、`subd.bevel`、`subd.subdivide`、`subd.sub_dexpand_edges`、`mesh.crease`、`subd.remove_crease`、`subd.align_vertices`、`subd.appendto_sub_d`、`subd.single_sub_dface`、`subd.repair_sub_d`
> 入口：SubD 菜单；SubD Tools 工具栏；命令行

## 流程

```text
InsertEdge        点一条边上的位置 → 沿着四边面一圈插入一条边（像切一刀）；选项 Type=Ring|Single
InsertEdgeloop / InsertEdgering   选边 → 沿着环 / 圈插入
InsertPoint       点边上的位置 → 在那条边上加一个点
ExtrudeSubD       选面或边（子物体），拖距离 → 挤出（面带着侧面一起出来）；选项 Direction=Auto|Normal|Outward|X|Y|Z|Free、Gumball 一样可拖
OffsetSubD        选 SubD，距离 → 整体偏移，选项 Solid=Yes 两层连成壳
Bevel             选边或点，距离 → 倒角（边变成一条窄面，Segments <1>）
Bridge            选两组开放边（数量可不同）→ 中间连成一圈面，选项 Segments <1>
Fill              选一圈开放边 → 补成面（四边形为主）
Stitch            选两组开放边 → 合在一起（点对点焊）
MergeFaces        选相邻的面 → 合成一个面
subdivide         选面（或整个 SubD）→ 这些面再细分一次（控制网格加密，形状不变）
SubDExpandEdges   选边 → 沿边两侧各加一圈很窄的面（收紧边，形状更“硬”）
Crease / RemoveCrease  选边 → 设成折边 / 去掉折边
AlignVertices     选点 → 对齐到一条线或一个平面（选项）
AppendtoSubD      选一个 SubD，再选网格或别的 SubD → 合进来（边重合处焊接）
SingleSubDface    画一个多边形 → 一个 SubD 面；有凹进去的角时，一个面会折到边外面，所以切成几个凸的面。`Corners=Round`（默认，记住）：光滑显示时轮廓变圆；`Corners=Sharp`：光滑显示时角和直边也不变
RepairSubD        检查并修：重复的点、无效的面；报告修了什么
```

| 情况 | 行为 |
|---|---|
| 子物体 | 都能先选再执行，也能执行时再选（Cmd+Shift 点子物体） |
| 预览 | 拖距离时实时显示光滑面 |
| 结果 | 仍是一个 SubD（ExtrudeSubD、Bevel 后不变成别的类型）；对称（Reflect）开着时两边一起改 |
| 撤销 | 每个命令一步 |
