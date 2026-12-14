# ChamferEdge、ChamferSrf（倒斜角）

> 内部 ID：`solid.chamfer_edge`、`surface.chamfer_srf`
> 入口：Solid Tools 标签栏 ChamferEdge（侧栏同一组）；Solid 菜单 Fillet Edge > Chamfer Edge；Surface Tools 标签栏 ChamferSrf（侧栏同一组）；Surface 菜单 Chamfer Surface；命令行 `ChamferEdge`、`ChamferSrf`

## 流程

```text
ChamferEdge
  点要倒角的边（可以点多条，再点取消；选项 Distance=1）
  回车 → 预览 → 回车：生成（替换原物体）

ChamferSrf
  点第一张曲面（点在要留下的那一半上）（选项：Distance=1、Extend=Yes、Trim=Yes）
  点第二张曲面
    → 生成斜面；两张曲面修剪
```

| 情况 | 行为 |
|---|---|
| 斜面的位置 | 在每个面上，离边（两张面的交线）**沿面量** Distance 的地方切开，两条切线之间连一个直纹的斜面 |
| 两个面成直角（盒子的棱） | 斜面是 45°，两侧各切掉 Distance |
| 两个面的夹角不是直角 | 两侧仍各量 Distance（按边中点处的夹角算；夹角沿边变化时，两头会有些偏差，命令行报告） |
| 其他 | 和 FilletEdge、FilletSrf 完全一样：凸边削、凹边补（两端补平盖子）、闭合的边、开口的多重曲面、两端被相邻的面切齐、距离太大时提示；拐角见 `fillet_corners.md`（三条汇合时补平三角形） |
| 结果 | ChamferEdge：替换原物体，仍是实体；ChamferSrf：斜面和修剪后的两张面三个物体 |
