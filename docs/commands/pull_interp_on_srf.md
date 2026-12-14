# Pull（拉到曲面上）和 InterpCrvOnSrf（在曲面上画曲线）

> 内部 ID：`curve.pull`、`curve.interp_crv_on_srf`
> 入口：Curve > Curve From Objects > Pullback；Curve > Free-Form > Interpolate on Surface；Curve Tools 里原有的按钮位置；命令行

## 流程

```text
Pull
  选要拉的曲线或点，回车
  选曲面、多重曲面或网格，回车   ( DeleteInput=No  Loose=No )
  → 曲面上的曲线（每个面上一段；网格上是多段线）、点

InterpCrvOnSrf
  选曲面
  在曲面上点第一点、下一点……回车结束  ( Closed  Undo )
  → 一条躺在曲面上的光滑曲线
```

| 情况 | 行为 |
|---|---|
| Pull 的做法 | 沿曲线取足够密的点，每个找曲面上最近点，在曲面的 UV 里拟合成曲线再放回曲面（误差在文件公差内）；超出曲面边的部分去掉 |
| 多重曲面 | 每个面上各得一段，相邻的连起来 |
| 网格 | 拉到网格上，结果是多段线（每过一条网格边一个点） |
| Loose=Yes | 只把曲线的控制点拉到曲面上，点数不变（快，但不保证完全在面上） |
| InterpCrvOnSrf 画的时候 | 光标只在选中的曲面上走；预览实时画曲线；可以退一步（Undo） |
| Closed | 首尾接成周期曲线 |
| 撤销 | 一步 |
