# Align / Distribute（对齐、等距分布）

> 内部 ID：`transform.align`、`transform.align.left`、`.right`、`.top`、`.bottom`、`.horizontal_centers`、`.vertical_centers`、`.centers`、`transform.distribute`
> 入口：主侧栏 Align 按钮（右下角三角打开 Align and Distribute 子工具栏）；SubD 侧栏 Align 按钮；Transform 菜单 Align；命令行 `Align`、`Distribute`

## 流程和规则

```text
Align       选择物体（可先选），回车
            对齐方式：Left / Right / Top / Bottom / HorizontalCenters / VerticalCenters / Centers
            （子工具栏的 7 个按钮直接以对应方式启动，不再问）
            对齐到：回车 = 对齐到这些物体共同的外框；或点一个点 = 对齐到那个点
            移动完成，命令结束

Distribute  选择物体（至少 3 个），回车
            方向：X / Y（选项 Mode=Centers / Gaps）
            两头的物体不动，中间的物体移动，使间距相等，命令结束
```

| 情况 | 行为 |
|---|---|
| 方向的含义 | 按当前视图的构造平面：Left / Right 是构造平面的 x 方向，Top / Bottom 是 y 方向；在 Front 视图里 Top 就是往上（世界 z） |
| 比较的是什么 | 每个物体在构造平面上的外框（不是控制点）；Left 让所有外框的左边对齐，Centers 让外框中心重合 |
| 对齐基准（回车） | 所有选中物体合在一起的外框：Left 对齐到最左的那条边，HorizontalCenters 对齐到整体中心 |
| 对齐基准（点一个点） | 对齐到这个点的坐标（可以用捕捉） |
| 组 | 一个组当作一个整体对齐（按组的外框），组员之间相对位置不变 |
| Distribute，Mode=Centers | 中心之间的距离相等（按排列方向从左到右 / 从下到上排序） |
| Distribute，Mode=Gaps | 物体之间的空隙相等（适合大小不一的物体） |
| 只移动、不旋转不缩放 | 是 |
| 撤销 | 一步撤销 |
