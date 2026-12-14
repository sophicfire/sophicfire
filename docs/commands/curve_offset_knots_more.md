# 曲线补充（多重偏移、带状偏移、截面线、去多重节点、非均匀重建、插直线、曲线贴到曲面）

> 内部 ID：`curve.offset_multiple`、`curve.ribbon_offset`、`curve.csec`、`curve.remove_multi_knot`、`curve.rebuild_crv_non_uniform`、`curve.insert_line_into_crv`、`curve.fit_curve_to_surface`
> 命令：`OffsetMultiple`、`RibbonOffset`、`CSec`、`RemoveMultiKnot`、`RebuildCrvNonUniform`、`InsertLineIntoCrv`、`FitCurveToSurface`
> 入口：Curve 菜单（Offset、Edit Tools、Rebuild）；Curve Tools 标签；命令行

## 流程

```text
OffsetMultiple         选曲线 → Distance、Count（默认 3）、Side=One | Both → 点一侧 → 一组等距的偏移线
RibbonOffset           选一条平面曲线 → 点一侧、Distance → 选项 Surface=Yes（直纹面）、Connect=Yes（两端连线）→ 回车
CSec                   依次选几条轨道曲线（按顺序）→ 在视图里画一条线穿过它们 → 在每条轨道和这条线所在平面的交点处，
                       连一条光顺的截面线；可以连续画多条，Enter 结束
RemoveMultiKnot        选曲线 → 去掉内部的重复节点（尽量不改形状），报告去掉了几个、形状最多变了多少
RebuildCrvNonUniform   选曲线 → MaxPointCount、Tolerance → 弯的地方节点密、直的地方疏，在公差内
InsertLineIntoCrv      选曲线 → 在曲线上点两点 → 两点之间换成一段直线，两头切线连续地接上
FitCurveToSurface      选曲面上的一条曲线（或靠近曲面的）→ 选曲面 → 拉回到曲面上，贴合在公差内、点尽量少
```

| 情况 | 行为 |
|---|---|
| OffsetMultiple 某一级偏不出来（太小的圆往里偏） | 停在能偏的那一级，报告做了几条 |
| CSec 的线没穿过某条轨道 | 那条截面线不做，提示哪条轨道没碰到 |
| RemoveMultiKnot 去掉后形状变化超过公差 | 那个节点保留，报告 |
| 撤销 | 每个命令一步 |
