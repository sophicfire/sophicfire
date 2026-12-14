# 差异生长（DiffGrowth：曲线生长；Ribbon：生长线做成波浪带）

> 内部 ID：`curve.diff_growth`、`surface.growth_ribbon`
> 命令：`DiffGrowth`、`GrowthRibbon`
> 入口：Curve 菜单 → Generative；命令行

## 流程

```text
DiffGrowth    选一条平面曲线（开放或闭合）当种子 → 实时生长（视口里动起来）→ 选项：
                InsertDistance=5（边长于这个就从中间加一个点）、RepulsionRadius=25、Repulsion=1.8、
                Attraction=0.8（拉向相邻点）、Alignment=0.5（拉向相邻点的中点，平滑）、
                Damping=0.3、MaxVelocity=2、StepsPerFrame=5、GrowEvery=3、MaxPoints=5000、
                Boundary=曲线（只在这条闭合曲线里长）、Obstacles=曲线（绕开这些）、
                FixEnds=Yes（开放曲线两端不动）、Disturb（在视口里拖动：Push|Pull|Pinch，半径 60、强度 15）
              Space 暂停 / 继续；Enter 完成 → Output=Polyline|Curve（插值成一条光滑 NURBS 曲线）
GrowthRibbon  选一条闭合（或开放）曲线 → Height=8、WaveAmplitude=6、Wavelength=30、
                Wave2Amplitude=2.5、Wavelength2=12、BaseOffset=1
              → 底边在原位，顶边沿法线按两层正弦波偏移（弯得紧的地方幅度小、平的地方大，最多到曲率半径的 60%），
                升到 Height，两边放样成一张曲面（还留着两条边线）
```

| 情况 | 行为 |
|---|---|
| 找邻居 | 空间哈希（格子 12），每一步重建；另加线段对线段检测，长得快时也不穿线（原工具没有） |
| 停止 | 到 MaxPoints 停止生长，力还继续算到稳定；Enter 随时结束 |
| 种子不在 XY 平面上 | 按曲线所在平面算 |
| 撤销 | 整个 DiffGrowth 一步；GrowthRibbon 一步 |
| 随机 | 加点时的小抖动用固定的种子（Seed=1），同样的输入同样的结果 |
