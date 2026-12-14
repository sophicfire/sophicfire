# CurvatureAnalysis、CurvatureAnalysisOff（曲率彩色图）

> 内部 ID：`analyze.curvature_analysis`、`surface.curvature_analysis_off`
> 入口：左侧栏 Dir 的子工具栏里现有的按钮；Surface Analysis 子工具栏；Analyze 菜单；命令行

## 用法

```text
CurvatureAnalysis
  选曲面、多重曲面，回车（选项：Style=Gaussian、AutoRange、Range）
    → 这些物体按曲率上色，所有视口都显示；命令行显示当前的颜色范围
CurvatureAnalysisOff
  → 全部恢复
```

| 情况 | 行为 |
|---|---|
| Style | `Gaussian`（高斯曲率，默认）、`Mean`（平均曲率）、`MinRadius`、`MaxRadius`（两个主方向中较小、较大的曲率半径） |
| 颜色 | 一条色带：蓝 → 绿 → 红。Gaussian、Mean：负的蓝，零绿，正的红；半径：半径小（弯得厉害）红，半径大（平）蓝 |
| 颜色范围 | 一个共用的范围，所有打开的物体按它上色，可以互相比较；超出范围的按两端的颜色 |
| AutoRange | 按这些物体上的值自动定范围，最极端的 2%（按面积算）不算在内（一个尖点不会把其余的都压成一种颜色）；Gaussian、Mean 的范围以 0 为中心对称，所以 0 总是绿色 |
| Range | 输入最小值、最大值 |
| 精度 | 用 Zebra 那份更细的显示网格，每个网格顶点在曲面上算曲率，顶点之间颜色渐变 |
| 修剪过的面 | 只在修剪后的范围内上色 |
| 和 Zebra 同时 | 同一个物体只显示一种：打开一个就关掉另一个 |
| 网格物体、曲线、点 | 跳过，提示 |
| 改动物体 | 移动、改控制点、撤销后颜色跟着更新 |
| 记录 | 不进撤销，不存文件 |
