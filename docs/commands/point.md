# Point / Points（点对象）

> 内部 ID：`curve.point`、`curve.points`
> 入口：主侧栏第一行的 Point 按钮（左键 Point，打开 Point 子工具栏）；Point 子工具栏里的 Point、Points；Curve 菜单 Point Object；命令行 `Point`、`Points`

## 流程

```text
Point
  点的位置（可以输入坐标、用捕捉、Ortho）
  放一个点，命令结束

Points
  第一个点的位置
  下一个点，回车结束（选项：Undo 去掉上一个点）
  每点一下放一个点；回车或 Esc 结束，已经放的点都保留
```

| 情况 | 行为 |
|---|---|
| 显示 | 一个小方块，大小固定（不随缩放变），用图层颜色；选中时是选中色 |
| 选取 | 点一下或框选都能选中；点和曲线挨在一起时，优先选点 |
| 变换 | Move、Copy、Rotate、Scale、Mirror、Array、Gumball 都能用在点上 |
| 其他 | Delete、Hide / Show、Lock、图层、撤销都照常；ZoomExtents 把点算进去 |
| Join、Boolean、Trim 等 | 点不参与，选中了也跳过 |
| 文件 | 保存成 3dm 的点对象，Rhino 8 能读；读别人的 3dm 时，里面的点也能显示 |
| 撤销 | Point：一步撤销。Points：整次命令放的所有点一步撤销；命令里的 Undo 选项去掉上一个点 |
