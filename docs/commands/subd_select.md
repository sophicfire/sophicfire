# SubD 子物体选择与对称（SelEdgeLoop、SelFaceLoop、选择过滤、Reflect、Radiate）

> 内部 ID：`subd.sel_edge_loop`、`subd.sel_edge_ring`、`subd.sel_face_loop`、`subd.sel_sub_dedges`、`subd.selection_filter_edges`、`subd.selection_filter_faces`、`subd.selection_filter_vertices`、`subd.reflect`、`subd.remove_symmetry`、`subd.radiate`、`subd.radiate_find`
> 入口：SubD 菜单；SubD Tools 工具栏；命令行

## 流程

```text
（点选）           Cmd+Shift 点 SubD：选中光标下的面、边或点（按离哪个近）；拖它们用 Gumball，光滑面实时跟着
SelectionFilterVertices / Edges / Faces   子物体选择只取点 / 边 / 面（状态栏 Filter 面板里也有这三项）
SelEdgeLoop        选一条边 → 沿着四边面直走，选中整条边环（双击边也是）
SelEdgeRing        选一条边 → 选中和它“平行”的一圈边
SelFaceLoop        选两个相邻的面 → 沿那个方向选一圈面
SelSubDEdges       选 SubD → 选中它的边；选项 Type=All|Boundary|Crease
Reflect            选 SubD，给一个平面（作业平面 X/Y/Z 或两点）→ 删掉一侧，另一侧镜像；之后改一侧，另一侧跟着
Radiate            选 SubD，给一个轴和份数 → 只改一份，其余旋转复制跟着（花瓣、齿轮）
RadiateFind        选 SubD → 找出它本来就有的旋转对称并打开 Radiate
RemoveSymmetry     选 SubD → 去掉对称关系，保持当前形状
```

| 情况 | 行为 |
|---|---|
| 高亮 | 鼠标停在子物体上时淡蓝高亮，选中黄色 |
| 框选 | Cmd+Shift 框选子物体 |
| 移动 | 选中的子物体可 Move、Rotate、Scale、Gumball 拖；面的法线方向挤出用 Gumball 的手柄加 Option |
| 对称 | 对称面上的点只能在面内移动；对称关系存进文件（Rhino 读到 SubD 的对称信息） |
| 撤销 | 每次移动一步 |
