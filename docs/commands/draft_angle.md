# DraftAngleAnalysis、DraftAngleAnalysisOff（拔模角彩色图）

> 内部 ID：`analyze.draft_angle_analysis`、`analyze.draft_angle_analysis_off`
> 入口：布局原有的位置（WhereIs DraftAngleAnalysis 可以看到）；命令行

## 用法

```text
DraftAngleAnalysis
  选曲面、多重曲面、网格，回车
  选项：Direction=CPlaneZ（CPlaneZ：当前构造平面的 Z 方向；WorldZ；Pick：点两个点定一个方向）
        Min=0  Max=3（度：颜色范围）
        Flip（脱模方向反过来）
  → 物体按拔模角上色，所有视口都显示；命令行说范围和方向
DraftAngleAnalysisOff
  → 全部恢复
```

| 情况 | 行为 |
|---|---|
| 拔模角 | 面的法线和“脱模方向的垂直平面”的夹角：法线正对脱模方向（顶面）= 90°；侧壁正好竖直 = 0°；往外斜（能拔出）为正；往里收（倒扣）为负 |
| 颜色 | 低于 Min（包括负的，倒扣）：红；Min 到 Max 之间：红 → 黄 → 绿渐变；高于 Max：绿。一眼看出红的地方不行 |
| 法线方向 | 按面的朝外法线（多重曲面封闭时朝外；开放的曲面按它自己的法线）；网格按顶点法线 |
| 修剪过的面 | 只在修剪后的范围上色（同 CurvatureAnalysis） |
| 和 Zebra、CurvatureAnalysis 同时 | 同一个物体只显示一种，打开一个就关掉别的 |
| 改动物体 | 移动、改控制点、撤销后颜色跟着更新 |
| 记录 | 不进撤销，不存文件 |
