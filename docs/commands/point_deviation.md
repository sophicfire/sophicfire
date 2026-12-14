# PointDeviation（一组点离曲线、曲面多远）

> 内部 ID：`analyze.point_deviation`
> 入口：布局原有的位置（WhereIs PointDeviation 可以看到）；命令行

## 流程

```text
PointDeviation
  选要比的曲线、曲面或多重曲面（可以几个），回车
  选点（点物体、点云），回车
  → 每个点到最近那个物体的距离：
      在 Good 以内：绿点
      Good 到 Bad 之间：黄点
      超过 Bad：红点，并画一条红线连到最近的地方
      超过 Ignore 的点：不算（灰点），比如扫描里的杂点
  → 命令行：
      “24 points: 18 good, 4 within 0.1, 2 bad. Largest 0.312 mm, average 0.041 mm.”
  选项：Good=0.01  Bad=0.1  Ignore=无（距离单位跟文档）
        Lines=Bad（Bad：只给红点画线；All：每个点都画；None）
  回车或 Esc 结束，标记消失
```

| 情况 | 行为 |
|---|---|
| 一个点离几个物体 | 用最近的那个 |
| 多重曲面 | 每个面都找，取最近的；修剪掉的部分不算（最近的地方在修剪线上时用修剪线上的点） |
| 点云（PointCloud 物体） | 每个点都算；超过 2 万个点时，命令行说算了多久 |
| 改了 Good / Bad | 颜色立刻跟着变，不用重新选 |
| 撤销 | 不改物体，不进撤销记录 |
