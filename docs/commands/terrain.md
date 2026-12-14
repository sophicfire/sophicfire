# 地形（像 Twinmotion 那样做地形：网格地形、笔刷雕刻、从高度图 / 等高线 / 测点生成、压平场地、刷颜色）

> 内部 ID：`terrain.terrain`、`terrain.from_heightmap`、`terrain.from_contours`、`terrain.from_points`、`terrain.sculpt`、`terrain.flatten_to_curve`、`terrain.paint`、`terrain.to_mesh`
> 命令：`Terrain`、`TerrainFromHeightmap`、`TerrainFromContours`、`TerrainFromPoints`、`TerrainSculpt`、`TerrainFlatten`、`TerrainPaint`、`TerrainToMesh`
> 入口：新的 Terrain 工具栏标签；Mesh 菜单 → Terrain；命令行

## 流程

```text
Terrain              两角点（或中心 + 尺寸）→ 一块平地：宽、长、分辨率（每格多大，默认 1 m）、起始高度
TerrainFromHeightmap 选灰度图（PNG / JPG / TIFF 16 位）→ 范围、最低 / 最高高度 → 地形
TerrainFromContours  选等高线（每条在自己的高度上）→ 地形（三角化后按格子取高度），可选范围、分辨率
TerrainFromPoints    选点或点云（测点）→ 地形，同上
TerrainSculpt        选地形 → 笔刷：Raise 抬高 | Lower 压低 | Smooth 抹平 | Flatten 整平到点下去那一点的高度 | Level 整平到给定高度 | Noise 起伏
                     选项：Size 半径、Strength 力度、Falloff 边缘软硬；按住拖动；Shift 反向（抬高变压低）；[ ] 改大小
TerrainFlatten       选地形 + 一条闭合曲线（或开放曲线 + 宽度：路）→ 曲线里压平到曲线的高度，外面按 Slope 坡度 / Blend 宽度过渡
TerrainPaint         选地形 → 刷颜色层：草地、土、路、水、自定义颜色；笔刷同上
TerrainToMesh        地形 → 普通网格（以后可再转 SubD / 曲面）
```

| 情况 | 行为 |
|---|---|
| 雕刻时 | 实时：只重算笔刷下面的格子；松开鼠标算一步撤销 |
| 很大的地形 | 默认最多约 100 万格；超过时提示改分辨率 |
| 和别的物体 | 吸附到地形表面（OnSrf 一样的捕捉）；Drape、Project 能投到地形上 |
| 撤销 | 每次拖动、每个命令各一步 |
