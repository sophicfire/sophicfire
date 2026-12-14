# Helix、Spiral（螺旋线、渐开螺旋线）

> 内部 ID：`curve.helix`、`curve.helix.vertical`、`curve.spiral`、`curve.spiral.flat`
> 入口：Curve 子工具栏里的 Helix、Spiral 两个按钮（左键、右键）；Curve 菜单 Helix、Spiral；命令行

## 流程

```text
Helix
  轴的起点（选项 Vertical：轴垂直于构造平面）
  轴的终点（Vertical 时：高度，或点一点）
  半径和起点：点一点（离轴的距离是半径，方向是螺旋开始的位置），或输入半径
    选项：Turns=圈数、Pitch=螺距（两者改一个，另一个跟着算）、ReverseTwist=否（左旋）
    → 预览跟着光标；回车或点击生成

Spiral
  轴的起点（选项 Flat：平面螺旋）
  轴的终点（Flat 时没有这一步：螺旋在构造平面上）
  第一个半径（起点处）
  第二个半径（终点处）
    选项：Turns、Pitch、ReverseTwist（同上）
    → 预览；回车生成
```

| 情况 | 行为 |
|---|---|
| 螺旋怎么转 | 默认右旋：从轴的起点看向终点，逆时针往前走（和常见的螺纹、弹簧一样）；ReverseTwist=是 为左旋 |
| Turns 和 Pitch | Turns 是一共转几圈（可以是小数）；Pitch 是转一圈沿轴走多远；改了一个，另一个按轴长算出来 |
| Spiral（有轴） | 半径从第一个均匀变到第二个，同时沿轴前进：像锥形弹簧 |
| Spiral Flat | 在构造平面上，半径从第一个均匀变到第二个（等距的阿基米德螺旋，蚊香那样）；Pitch 是每圈半径增加多少 |
| Helix Vertical（右键） | 轴垂直于构造平面：点一下中心，再给高度 |
| 曲线的形式 | 一条光滑的 NURBS 曲线（3 阶），和真正的螺旋相差在公差以内；每圈用固定数量的控制点，Rebuild、Pipe、Sweep 都好用 |
| 结果 | 放在当前图层；命令结束后选中；一步撤销 |
| 半径为 0、圈数为 0、轴长为 0（Flat 以外） | 拒绝，继续等 |
