# Polygon（正多边形）

> 内部 ID：`curve.polygon`、`curve.polygon.circumscribed`、`curve.polygon.edge`、`curve.polygon.star`、`curve.polygon.square_from_center_and_corner`
> 入口：左侧栏 Polygon 按钮（右下角三角是 Polygon 子工具栏）；Curve > Polygon 子菜单；命令行 `Polygon`

## 流程

```text
Polygon
  中心（选项：NumSides=5、Circumscribed=No、Edge、Star）
  角点，或半径（光标定方向和大小；输入数字是半径，再点一下定方向）
    → 预览：多边形跟着光标转、变大小
  生成多边形，命令结束
```

| 画法 | 怎么定 |
|---|---|
| 默认：中心、角点 | 多边形的一个角落在光标处（外接圆半径） |
| Circumscribed（外切） | 光标落在一条边的中点上（内切圆半径），多边形包住那个圆 |
| Edge：按边 | 点一条边的两端；多边形在“第一点→第二点”方向的左侧（在构造平面里逆时针绕） |
| Star：星形 | 中心、外角点，再定内角点（第二个半径）；角数同 NumSides |

| 情况 | 行为 |
|---|---|
| NumSides | 边数 3 到 1000，默认 5；会记住，下次 Polygon 沿用 |
| 平面 | 当前视口的构造平面 |
| 结果 | 闭合多段线（Star 也是），放在当前图层 |
| 半径或边长为 0 | 拒绝，继续等 |
| Esc | 取消；一步撤销 |
