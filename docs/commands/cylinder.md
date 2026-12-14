# Cylinder

> 内部 ID：`solid.cylinder`
> 入口：左侧栏 Solid 子工具栏（Box 旁边）；Solid 菜单 > Cylinder；Solid Tools 标签；命令行 `Cylinder`

## 流程

```text
Cylinder
  底面圆心（选项：2Point、3Point、Vertical）
  半径（选项：Diameter），或点一下
    → 预览：底面圆跟着光标变
  高度（选项：BothSides=No）
    → 预览：圆柱跟着光标变高；点一下或输入数字
  生成圆柱，命令结束
```

| 情况 | 行为 |
|---|---|
| 底面 | 在当前视口的构造平面里（Vertical 时立起来，和 Circle 相同） |
| 高度方向 | 垂直于底面；光标（或输入的负数）在底面下方就往下 |
| 在画底面的视图里定高度 | 光标离最后点的那个点越远，圆柱越高（和 Box 相同） |
| BothSides=Yes | 底面在中间，往两边各伸出输入的高度 |
| 半径或高度为 0 | 拒绝，继续等 |
| 放置 | 当前图层；生成后被选中 |
| Esc | 取消，不生成对象 |
| 撤销 | 一步撤销 |
