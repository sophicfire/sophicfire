# 工具栏变体（一）：Fillet/Chamfer Repeat、PointCloud Add/Remove、BlendCrv Edges

> 内部 ID：`curve.fillet.repeat`、`curve.chamfer.repeat`、`curve.point_cloud.add`、`curve.point_cloud.remove`、`curve.blend_crv.edges`
> 入口：各命令按钮的左键/右键变体（布局原有的位置）；命令行在命令里用对应选项

## 流程

```text
Fillet 右键（Repeat）/ Chamfer 右键（Repeat）
  和 Fillet/Chamfer 一样选两条曲线做完一个角后，不结束，接着等下一对，直到回车或 Esc
PointCloud 左键（Add）
  选一个点云；再选点物体（或点云）回车 → 加进那个点云（原点物体删掉，DeleteInput=Yes）
PointCloud 右键（Remove）
  选一个点云；框选（或点选）它里面的点，回车 → 这些点从点云里去掉
BlendCrv 左键（Edges）
  点曲面的边（靠近要接的那一端），再点另一条边或曲线 → 和 BlendCrv 一样的过渡曲线（连续性、调整同 BlendCrv）
```

| 情况 | 行为 |
|---|---|
| Repeat | 每做一个角是一个撤销步；半径/距离用当前值，过程中可改；Esc 结束（已做的保留） |
| PointCloud Add | 被加入的点物体默认删掉（DeleteInput 选项可保留）；点云的颜色、法线属性有就一起带上 |
| PointCloud Remove | 点云要先能显示和选中其中的点：用控制点那一套（PointsOn 显示点云的点）；去掉后点云少了这些点；全去掉则删除点云物体 |
| BlendCrv Edges | 边当作曲线用（端点、切线、曲率来自边）；BlendCrv 命令行里也加 Edges 选项 |
| 命令行 | Fillet、Chamfer 加 Repeat 选项；PointCloud 加 Add、Remove 选项；按钮变体等于带这些选项启动 |
