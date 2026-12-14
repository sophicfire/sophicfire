# 曲线编辑小工具（Connect、CloseCrv、SubCrv、ExtractSubCrv、DeleteSubCrv）

> 内部 ID：`curve.connect`、`curve.close_crv`、`curve.sub_crv`、`curve.extract_sub_crv`、`curve.delete_sub_crv`
> 入口：Curve Tools 标签的这几个按钮；Curve 菜单；命令行

## 各个命令

```text
Connect
  选第一条曲线（点在要接的那一端附近），再选第二条
  → 两条曲线都延长（或剪短）到它们的交点，交点处正好相接
    命令行选项：Join=No（默认）/Yes（接上后合成一条）
                ExtensionType=Line（默认，直线延长）/Natural（顺着曲线延长）/Arc（圆弧延长）

CloseCrv
  选一条或几条开口曲线，回车
  → 首尾之间加一段直线把它封口
    选项：Tolerance（首尾距离小于它的直接把端点合到一起，不加线；默认是模型公差的 10 倍）

SubCrv（保留一段）
  选曲线，点起点，点终点 → 曲线只剩这两点之间的一段

ExtractSubCrv（复制出一段）
  选曲线，点起点，点终点 → 这一段复制成一条新曲线，原曲线不变

DeleteSubCrv（删去一段）
  选曲线，点起点，点终点 → 去掉这两点之间的一段（开口曲线会变成两段；闭合曲线变成一条开口曲线）
```

| 情况 | 行为 |
|---|---|
| Connect 两线平行或延长后不相交 | 提示，不改 |
| Connect 选的是闭合曲线 | 提示：闭合曲线不能接 |
| SubCrv 系列在闭合曲线上 | 按从起点到终点、沿曲线方向的那一段算；选项 Direction 可以换成另一段 |
| 点的位置 | 点到曲线上（自动吸到曲线上最近的点），可以用锁点 |
| 撤销 | 一步撤销 |
| 多段线、复合曲线 | 都能用；结果保持多段线 / 复合曲线（不转成 NURBS） |
