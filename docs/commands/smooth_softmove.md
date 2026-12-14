# Smooth（光顺）和 SoftMove（软移动）

> 内部 ID：`transform.smooth`、`transform.soft_move`
> 入口：Transform > Smooth；Transform > Soft Move；Transform、Move 工具栏；命令行

## 流程

```text
Smooth
  选物体（曲线、曲面、网格）或控制点，回车
  对话：系数 <0.5>、次数 <1>、X / Y / Z 方向（勾选）、FixBoundaries（边界不动）、坐标系 World / CPlane
  预览实时更新 → 确定

SoftMove
  选物体（或已开着控制点的点）
  点基点（拖动的那一点），半径 <10>（预览一个圈）
  点终点 → 半径内的点按衰减挪
```

| 情况 | 行为 |
|---|---|
| Smooth 的做法 | 每个点挪到 (1−系数)·自己 + 系数·邻居平均；曲线的邻居是前后两个，曲面是上下左右，网格是相连的顶点 |
| 边界 | FixBoundaries：开放曲线的两端、曲面的边、网格的边界不动 |
| SoftMove 衰减 | 光滑的钟形（中心 1，半径处 0，导数也 0），按到基点的 3D 距离 |
| SoftMove 对象 | 曲线、曲面的控制点，网格的顶点；物体不开控制点也行（命令里临时用） |
| 撤销 | 一步 |
