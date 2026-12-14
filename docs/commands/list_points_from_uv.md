# List、PointsFromUV（What 和 EvaluateUVPt 按钮的左键）

> 内部 ID：`analyze.list`、`analyze.points_from_uv`
> 入口：List：左边工具栏 Check 弹出栏（Diagnostics）里 List 按钮的左键（右键是 What）；PointsFromUV：Surface Tools 标签 CurvatureAnalysis 弹出栏（Surface Analysis）里 PointsFromUV 按钮的左键（右键是 EvaluateUVPt）；命令行

## 流程

### List

```text
List
  选物体（可以先选），回车
  → 打开和 What 一样的文字窗口，每个物体一段：
      物体的 id、图层、名字
      openNURBS 写出的全部数据（曲线：阶数、每个控制点、每个节点；
      多重曲面：每个面、每条边、每条修剪线、每个顶点 …）
  命令行写 “2 objects listed.”
```

### PointsFromUV

```text
PointsFromUV
  点一张曲面（或多重曲面的一个面）
  命令行：U and V (0 to 1)
    命令行选项 Normalized=Yes（Yes：0 到 1；No：曲面自己的参数范围）
  输入 “0.5,0.5”（或 “0.5 0.5”）→ 在那里放一个点，选中它
  接着问下一个 (u, v)，回车结束
```

| 情况 | 行为 |
|---|---|
| List 很大的物体 | 一个物体的文字超过 2 万行时截断，最后写“（还有 N 行，太长没写）” |
| List 坏物体 | 也能列（就是用来查它的） |
| PointsFromUV 超出范围 | 说 “U must be from 0 to 1.”，再问一次 |
| PointsFromUV 修剪掉的地方 | 点照样放（参数在曲面上就行），但说 “The point is in a trimmed-away part of the face.” |
| 放的点 | 普通的点物体，放在当前图层；一次一步撤销（几个点都在同一步里） |
| 撤销 | List 不改物体；PointsFromUV 加点 |
