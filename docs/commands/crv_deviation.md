# CrvDeviation（两条曲线差多远）

> 内部 ID：`analyze.crv_deviation`
> 入口：布局原有的位置（WhereIs CrvDeviation 可以看到）；命令行

## 流程

```text
CrvDeviation
  选两条曲线（可以先选；也可以是曲面的边），回车
  → 命令行：
      “Maximum deviation = 0.237 mm at the blue mark  Minimum deviation = 0.000 mm at the red mark
       Overlap: the whole of the shorter curve.”
  → 视口里：最大距离的地方一条蓝色短线连着两条曲线上的两个点；最小距离的地方一条红色短线（距离为 0 时只画一个红点）
  选项：Hair=No（Yes：沿着曲线每隔一段画一根灰色短线连到另一条曲线，看差的分布）
  回车或 Esc 结束，标记消失
```

| 情况 | 行为 |
|---|---|
| 怎么量 | 沿较短的曲线均匀取点（每个节点区间至少 16 个，总数至少 200），每点找另一条上最近的点；最大、最小的那几个点附近再细找，结果精确到公差的千分之一 |
| 两条长度不一样 | 只量较短的那条落在另一条范围内的部分（端点外面不算），说 “Overlap: 62 % of the shorter curve.” |
| 两条不重叠（比如远远分开） | 照样量，最小距离就是两条最近的地方；说 “The curves do not overlap: compared over the whole of the shorter one.” |
| 交叉的曲线 | 最小距离 0，在交点 |
| 选的不是两条 | 说 “Select exactly two curves.” |
| 撤销 | 不改物体，不进撤销记录 |
