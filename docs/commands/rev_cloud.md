# RevCloud（修订云线）

> 内部 ID：`drafting.rev_cloud`
> 入口：Dimension（Drafting）菜单；Drafting 标签对应按钮（布局原有的位置）；命令行 `RevCloud`

## 流程

```text
RevCloud
  起点（ArcLength=2  Style=Normal|Calligraphy  Object 选项：把已有的闭合曲线变成云线）
  移动鼠标画出轨迹（每走过 ArcLength 加一段弧），回到起点附近自动闭合；或点 Rectangle / Polygon 选项点出矩形、多边形
  → 一条闭合曲线（一串圆弧连成），选中
```

| 情况 | 行为 |
|---|---|
| 弧 | 每段弦长 ≈ ArcLength，弧向外鼓（凸起 = 弦长的约 1/4 圆弧，向外） |
| Object | 选一条闭合曲线：沿它每隔 ArcLength 取点，换成一圈向外鼓的弧（原曲线可选删不删，默认不删） |
| Rectangle / Polygon | 点两角 / 点多边形的点，按边长分成弧 |
| Calligraphy | 弧有粗细感：用两条稍错开的弧表示（实为偏移的闭合曲线），默认 Normal |
| 方向 | 弧总是向外鼓（逆时针时向右鼓） |
| 结果 | 一条闭合的多重曲线（全是圆弧），在构造平面上 |
| 撤销 | 一步 |
