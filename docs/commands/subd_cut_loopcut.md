# SubD 切割和环切（SubDSplit、SubDLoopCut）

> 内部 ID：`subd.sub_dsplit`、`subd.sub_dloop_cut`

## 流程

```text
SubDSplit（C）     按选中的东西：
                    面：四边面从两条对边的中点切开（Direction=Auto 选较短的那条连线；Vertical / Horizontal 按屏幕方向）；
                        多边形从第一个点连到对面的点；三角形不切
                    边：在每条边的中点加一个点
                    两个点：在同一个面上（不相邻）时连一条边，把面分成两个
SubDLoopCut（L）   选面 → 从这个面出发，沿着方向穿过一圈四边面，在中间切一刀（遇到边界、三角形、多边形停下）；
                    选项 Direction=Auto|Vertical|Horizontal（和 SubDSplit 共用，记住）
```

| 情况 | 行为 |
|---|---|
| 不留裂缝 | 插中点时插进所有用到这条边的面；停下处的相邻面变成多边形（多一个点），网格仍是连着的 |
| 复用中点 | 边上已经有接近中点的点（在 15%–85% 之间、离边很近）时用它，不再插新的 |
| 结果 | 切出的面（或新点）选中 |
| 对称 | 对称编辑开着时，对面一起切 |
| 撤销 | 一步 |
