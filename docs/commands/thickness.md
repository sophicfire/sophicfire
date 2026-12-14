# ThicknessAnalysis、ThicknessAnalysisOff（壁厚彩色图）

> 内部 ID：`analyze.thickness_analysis`、`analyze.thickness_analysis_off`
> 入口：布局原有的位置（WhereIs ThicknessAnalysis 可以看到）；命令行

## 用法

```text
ThicknessAnalysis
  选封闭的多重曲面、封闭的网格，回车
  选项：Min=1  Max=5（颜色范围，文档单位）
        AutoRange（按物体上实际的厚度定范围）
  → 物体按每一点的壁厚上色：薄的红 → 黄 → 绿 → 蓝 厚的；
    命令行：“Thickness from 0.80 to 12.40 mm; 3 % of the surface thinner than 1 mm.”
ThicknessAnalysisOff
  → 全部恢复
```

| 情况 | 行为 |
|---|---|
| 一点的壁厚 | 从这一点沿表面法线往物体里面打一条线，碰到对面表面时走过的距离 |
| 颜色 | 低于 Min 红；Min 到 Max 红 → 黄 → 绿 → 蓝；高于 Max 蓝 |
| 统计 | 命令行写最薄、最厚，以及薄于 Min 的面积占百分之几 |
| 开放的物体 | 跳过并说明（没有“里面”，厚度没有意义） |
| 和 Zebra、曲率图、拔模角 | 同一个物体只显示一种，打开一个就关掉别的 |
| 改动物体 | 移动、改控制点、撤销后颜色跟着重算 |
| 记录 | 不进撤销，不存文件 |
