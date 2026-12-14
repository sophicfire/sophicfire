# 软变形（SoftTransform、ToggleSoftTransform、DragStrength、Slide）

> 内部 ID：`transform.soft_transform`、`transform.toggle_soft_transform`、`transform.drag_strength`、`transform.slide`
> 入口：Transform 菜单；Transform 工具栏；状态栏；命令行

## 流程

```text
SoftTransform        选点 → 命令：Move / Rotate / Scale 选一个，按 Radius 衰减地变换
                       选项 Radius <按物体大小估>、Falloff=Smooth|Linear|Sharp、Distance=Spatial|Surface（空间距离 / 沿面走的距离）
ToggleSoftTransform  开 / 关软变形（状态栏一个 “Soft” 开关）：开着时 Move、Rotate、Scale、Gumball 拖点都变成软的
                       开着时视图里在选中点周围画一个淡色的影响范围圈；Ctrl+滚轮调半径
DragStrength         DragStrength <100%>：拖点、拖物体时实际只走这个百分比
Slide                选点（曲线或面上的控制点 / SubD 点）→ 拖：点只沿原来的形状滑动
```

| 情况 | 行为 |
|---|---|
| 衰减 | Smooth 中间平、边缘渐弱；Linear 直线变弱；Sharp 只有中心附近 |
| 对称 | SubD 对称编辑开着时，对面一起软变形 |
| 显示 | 被影响的点按权重着色（越近越深） |
| 撤销 | 每次拖一步 |
