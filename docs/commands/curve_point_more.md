# 轮廓线、点阵、焦点、投点、网格边、动态延伸、点云截面和等高线（Silhouette、PointGrid、MarkFoci、DrapePt、DupMeshEdge、ExtendDynamic、PointCloudSection、PointCloudContour）

> 内部 ID：`curve.silhouette`、`curve.point_grid`、`curve.mark_foci`、`curve.drape_pt`、`curve.dup_mesh_edge`、`curve.extend_dynamic`、`curve.point_cloud_section`、`curve.point_cloud_contour`
> 入口：Curve 菜单（Curve From Objects、Point Object）；Curve Tools 标签；命令行

## 流程

```text
Silhouette          选曲面、多重曲面、网格、SubD → 在当前视图的方向上取外轮廓和遮挡线（曲线，按物体分组）
PointGrid           输入行数、列数、间距（X、Y）→ 点基点：一格点
MarkFoci            选椭圆、抛物线、双曲线 → 在焦点处放点
DrapePt             选曲面、网格 → 在视图里拉矩形，Spacing → 在视图方向上把一格点投到物体上
DupMeshEdge         选网格 → 选项 Edges=Naked | Unwelded | All → 复制成曲线（连成多段线）
ExtendDynamic       选曲线一端 → 拖动或输入长度，曲线自然延伸（预览跟着鼠标）
PointCloudSection   选点云 → 画一条线（剖切面 = 线 + 视图方向）、Thickness → 剖面附近的点连成曲线
PointCloudContour   选点云 → 基点、方向、Interval、Thickness → 一组等距的剖面曲线
```

| 情况 | 行为 |
|---|---|
| Silhouette 视图是透视 | 按透视的视线取轮廓 |
| 点云剖面附近点太稀 | 那一段断开，报告断了几处 |
| 撤销 | 每个命令一步 |
