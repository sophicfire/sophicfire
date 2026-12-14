# 徒手画曲线（Sketch、SketchOnSurface、SketchOnPolygonMesh）

> 内部 ID：`curve.sketch`、`curve.sketch_on_surface`、`curve.sketch_on_polygon_mesh`
> 命令：`Sketch`、`SketchOnSurface`、`SketchOnPolygonMesh`、`Sketch on surface`、`Sketch on mesh`
> 入口：Curve 菜单（Free-Form 一组）；Curve Tools 工具栏的 Sketch 按钮（左键 Sketch，右键 on surface）和 Sketch, on mesh 按钮；命令行

## 流程

```text
Sketch                在视口里按住左键拖动画线 → 松开 = 停笔；再按下接着画（从上一笔的末端连过去）
                      → Enter / 右键 = 完成；Esc = 放弃
                      选项：AutoClose=Yes（末端回到起点附近就闭合）、FitTolerance=Auto|数值、Undo（去掉最后一笔）
SketchOnSurface       先点一个曲面（多重曲面点其中一个面；预先选了一个单面曲面就直接用）
                      → 只在这个面上画，鼠标离开面的部分不算 → 结果是贴在曲面上的曲线
SketchOnPolygonMesh   先选一个网格（预先选了就直接用；否则选好按 Enter）
                      → 只在网格上画 → 折线贴回网格再拟合；Output=Curve|Polyline
```

| 情况 | 行为 |
|---|---|
| Sketch 画在哪 | 拖动所在视口的工作平面上（鼠标射线和工作平面的交点）。视线几乎和工作平面平行（夹角小于约 6°）时，改用过工作平面原点、垂直于视线的平面，免得点飞到远处 |
| 拟合 | 三次 NURBS，按弦长取参数，最小二乘；控制点从 4 个起逐步加，直到每个采样点到曲线的距离都不超过拟合公差为止 |
| 拟合公差 | Auto：2 个屏幕像素（在笔画处量），所以放大了画得细、缩小了画得粗；没有屏幕信息（命令行、测试）时用文件绝对公差的 10 倍。也可以输入数值（模型单位） |
| 闭合 | AutoClose=Yes 且松开时末端离起点不到 10 像素（没有屏幕信息时：笔画包围盒对角线的 2%；笔画总长至少是这个距离的 4 倍）：松开就直接做成周期曲线、命令结束，接缝处光滑；Enter 结束时也照这个判断 |
| 再按一次接着画 | 新的一笔从上一笔的末端连过去（中间的空档在拟合时被抹平），不会另起一条 |
| 太短 | 少于 2 个有效点或长度接近 0：不出曲线，提示 |
| 曲面上 | 射线打到这个面（先打它的显示网格，再在曲面上用牛顿法求准）；面上的采样点先在空间里拟合成光滑线，再像 Pull 那样贴到这个面上（离曲面不超过绝对公差的一半）；跨过接缝被 Pull 分成两段时接回一条。闭合曲面（圆柱）跨过接缝也连续 |
| 网格上 | 射线打到网格上最近的三角形；相邻两个采样点之间按间距补点，每个点拉回网格上最近处，然后拟合；Output=Polyline 时直接出这条贴网格的折线 |
| 撤销 | 一步（加一条曲线） |
