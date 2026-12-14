# Chamfer（曲线倒斜角）

> 内部 ID：`curve.chamfer`
> 入口：Curve Tools 工具组（侧栏 Fillet 那一组的弹出栏）Chamfer 按钮；Curve 菜单 Chamfer Curves；命令行 `Chamfer`

## 流程

```text
Chamfer
  选择要倒角的第一条曲线（选项：Distance1=1、Distance2=1、Join=No、Trim=Yes）
  选择要倒角的第二条曲线
    → 完成，命令结束
```

| 情况 | 行为 |
|---|---|
| 斜线的位置 | 从两条线的交点出发，第一条线上量 Distance1、第二条线上量 Distance2，连一条直线 |
| 点在哪一侧 | 和 Fillet 一样：每条线保留点击的那一侧 |
| 线不够长 | 自动延长到斜线的端点 |
| 两个距离都是 0 | 不加斜线，两条线修剪或延长到交点，接成尖角（和 Fillet 半径 0 一样） |
| `Join=Yes` | 结果（线、斜线、线）接成一条曲线 |
| `Trim=No` | 原来的线不动，只加一条斜线 |
| 距离太大（超出保留那一侧的线） | 拒绝，说明这条线上最大能用的距离，继续等 |
| 两线平行、不在同一平面、点到不支持的曲线 | 拒绝，说明原因，继续等 |
