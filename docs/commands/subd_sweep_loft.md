# SubD 扫掠和放样（SubDSweep1、SubDSweep2、SubDLoft）

> 内部 ID：`subd.sub_dsweep1`、`subd.sub_dsweep2`、`subd.sub_dloft`
> 入口：SubD 菜单 > SubD Creation；左侧栏 SubD 页（SubDSweep2 已有图标）；SubD Tools 工具栏；命令行

## 流程

```text
SubDSweep1   选一条路径 → 选一个或几个截面 → 回车
               截面上的点（多段线的角点，或曲线按 PointCount 均分的点）沿路径排开，成为一圈圈控制点
               选项 PathSegments <8>（沿路径分几段）、PointCount <8>（光滑截面均分几点）、
                    Frame=Freeform|RoadLike（截面怎么转：自由扭转 / 像路面一样保持向上）、Closed（路径闭合时首尾相接）、
                    Cap=None|Flat（两头封口，封成一个多边形面）
SubDSweep2   选两条路径 → 选截面 → 回车；截面两头贴着两条路径，跟着拉宽缩窄；其余选项同 SubDSweep1
SubDLoft     按顺序选几条截面线 → 回车；相邻截面对应的点连起来
               选项 PointCount、Closed（首尾截面也连）、Cap、Interpolate=Yes|No（光滑面经过截面 / 截面只当控制网格）
```

| 情况 | 行为 |
|---|---|
| 截面是多段线 | 角点就是控制点，点数不变 |
| 截面是光滑曲线 | 按 PointCount 均分取点 |
| 几个截面点数不同 | 都按最多的那个均分（提示一句） |
| 方向 | 截面的起点、走向自动对齐（和 Loft 一样试正反，取扭得最少的）；预览里可以点截面翻转 |
| 预览 | 选完马上显示光滑后的结果，改选项实时更新 |
| 撤销 | 一步 |
