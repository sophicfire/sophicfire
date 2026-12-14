# Convert、Convert to arcs、SimplifyCrv（曲线换成直线段和圆弧）

> 内部 ID：`curve.convert`、`curve.converttoarcs`、`curve.simplify_crv`
> 入口：Curve 菜单的 Convert；Curve Tools 弹出栏的 Convert、Convert to arcs 按钮；Simplify Lines and Arcs 菜单项和按钮（布局原有的位置）；命令行 `Convert`、`SimplifyCrv`

## 流程

### Convert

```text
Convert
  选曲线（可以先选），回车
  → 命令行显示选项，预览转换后的样子（蓝色）和段数：
      Output=Lines        （Lines：直线段 / Arcs：圆弧段，相邻圆弧相切）
      Tolerance=0.01      （转换后离原曲线最远多少）
      AngleTolerance=0    （Lines 时：相邻两段最多转多少度，0 不限）
      MinLength=0  MaxLength=0   （段长的下限、上限，0 不限）
      SimplifyInput=Yes   （原曲线里本来就是直线、圆弧的段原样保留，不再切碎）
      DeleteInput=Yes     （替换原曲线；No：原曲线留着，另外加一条）
  回车：转换
  命令行：“3 curves converted: 48 lines, 12 arcs (largest deviation 0.0087).”
```

Convert to arcs 按钮 = `Convert` 带 Output=Arcs。

### SimplifyCrv

```text
SimplifyCrv
  选曲线，回车
  → 在公差内是直线的段换成真正的直线，是圆弧的换成真正的圆弧；相邻的、在一条直线上的直线段合成一段，同一个圆上相接的圆弧合成一段
  命令行：“2 curves simplified: 6 lines, 4 arcs.”（没有能简化的：“Nothing to simplify.”）
```

| 情况 | 行为 |
|---|---|
| 尖角 | 原曲线的尖角保留在原处（先在尖角处分段，每一段各自转换），不会被切在角的两边、让角被磨掉 |
| Lines 怎么分 | 每一段从整段开始，离原曲线超过公差（或转角超过 AngleTolerance、长度超过 MaxLength）就从中间分开再看，直到都合格；比 MinLength 短的不再分 |
| Arcs 怎么分 | 每一小段用“双圆弧”（两段相切的圆弧，两头和原曲线相切）来贴，超过公差就分开再贴；所以整条结果处处相切（原曲线光顺的地方结果也光顺），只在原来的尖角处有角 |
| 直的一段用 Arcs | 给直线段，不给半径极大的圆弧 |
| 闭合曲线 | 结果仍闭合 |
| 不在一个平面里的曲线 | Lines 照样；Arcs 时每一对圆弧在它自己的平面里，结果是空间里的相切圆弧串 |
| 结果 | 一条多重曲线（直线 + 圆弧），同一图层；一步撤销 |
| SimplifyCrv 的“是直线、是圆弧” | 段上取一排点，离一条直线（或过三点的圆）都在文档公差内就算；带权重的圆、椭圆弧里真正是圆的也算 |
