# Check、SelBadObjects（检查物体是否有效、选出坏的）

> 内部 ID：`analyze.check`、`analyze.sel_bad_objects`
> 入口：Analyze 菜单 > Diagnostics；左边工具栏里布局原有的位置（Diagnostics 弹出栏，Check 也在 Standard、Mesh Tools 里）；命令行

## 两个命令

**Check：** 选物体，回车，命令行对每个物体写一段：

```text
Check
  选物体（可以先选），回车
  → 每个物体一行结论，有问题的再加几行说明，例如：
    Polysurface "外壳" (Layer 01): valid. Closed solid, 7 faces, 12 edges.
    Polysurface #5 (Default): NOT valid — an edge does not lie on its face (edge 3, face 1, off by 0.02 mm).
       Details: the openNURBS check's own words, the first lines.
    Surface #8: valid. Open: 4 naked edges.
```

| 写什么 | 内容 |
|---|---|
| 结论 | valid / NOT valid |
| 有效时 | 种类、面数、边数；封闭还是开口（几条外露边）；有没有非流形边；很短的边（短于 10 倍公差） |
| 无效时 | 第一条原因翻成一句话（常见的几种：边不在面上、修剪线不闭合、曲面本身坏了、闭合的边没闭合、顶点不在边端上）；再附上 openNURBS 自己的说明前几行，方便查 |
| 曲线、网格、点、文字…… | 曲线：有效、开口 / 闭合、长度；网格：有效、封闭与否、退化的面数 |
| 选了很多 | 先写一行总结（“12 objects checked: 11 valid, 1 not valid.”），再逐个写有问题的；有效的只在少于 10 个时逐个写 |

**SelBadObjects：** 直接运行，选中文档里所有无效的物体（加到选择里，和其他“按状态选”一样）；没有就说 “No bad objects found.”

| 情况 | 行为 |
|---|---|
| 隐藏、锁定的 | SelBadObjects 不选（和其他选择命令一样）；Check 只查你选的 |
| 撤销 | 都不改物体，不进撤销记录 |
