# EndBulge（调整曲线端部、曲面边缘处的“鼓出程度”，端点和方向不变）

> 内部 ID：`edit.end_bulge`
> 入口：Curve > Curve Edit Tools 和 Surface > Surface Edit Tools 里的 Adjust End Bulge；Surface Tools 标签和左侧栏的 Adjust surface end bulge 按钮（布局原有的位置）；命令行 `EndBulge`

## 流程

```text
EndBulge
  选曲线的一端（点在靠近那一端的地方）或曲面的一条边  Preserve=Curvature
  → 显示一个把手点（第 2 个控制点，曲面取边中间那一列的），只能沿边上的切线方向移动
  拖动把手点到新位置单击（或输入比例，如 1.5）  Preserve=Curvature
  → 曲线/曲面改好；原物体原地替换，选中
    命令行：“End bulge × 1.50 (tangent kept, curvature kept).”
```

| 情况 | 行为 |
|---|---|
| 改的是什么 | 端部第 2 个控制点（曲面：靠边第二排）沿“端点 → 它”的方向按比例伸缩：比例 > 1 鼓得更远、转弯更晚；< 1 更早转弯 |
| Preserve=Curvature（默认） | 第 3 个控制点（第三排）跟着挪到让端部的弯曲程度（大小和方向）不变的位置；需要 3 次及以上、控制点至少 4 个（那一方向） |
| Preserve=Tangency | 只挪第 2 个，端部弯曲程度会变 |
| 曲面的整条边 | 这一条边上的每一列都按同一个比例改（整条边一起鼓）；边上的点一个都不动 |
| 预览 | 拖动时显示改后的曲线/曲面结构线，和把手点所在的切线（虚线） |
| 输入数字 | 比例（大于 0）；1 = 不变 |
| 次数、点数不够 | 1 次的（直线、多段线）：“A degree 1 curve has no bulge to adjust.”；要保持曲率但只有 3 个控制点或 2 次：自动只保持切线，命令行说一声 |
| 有理的（圆弧、圆的 NURBS 形式） | 一样做（权重不变，只挪点的位置）；圆弧改后就不再是圆弧了 |
| 修剪过的边 | 只认曲面自己的边（未修剪的那一侧）；点到修剪出来的边：“That edge is a trim, not the surface's own edge: EndBulge changes the surface along its own edges.” |
| 多重曲面里的面 | 只改这一个面；边不动，所以和邻面仍然连着 |
| 两端都要改 | 再运行一次（Enter 重复上一个命令） |
| 撤销 | 一步 |
