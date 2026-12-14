# BlendCrv（曲线混接）

> 内部 ID：`curve.blend_crv`、`curve.blend`
> 入口：Curve Tools 弹出栏（Fillet 那一组）BlendCrv；Curve 菜单 Blend Curves；命令行 `BlendCrv`、`Blend`

## 流程

```text
BlendCrv
  选第一条曲线（点在要接的那一端附近）（选项：Continuity1=Curvature、Continuity2=Curvature、Bulge1=1、Bulge2=1、Join=No）
  选第二条曲线（同样点在要接的那一端附近）
    → 预览混接曲线；可以改选项，预览跟着变
  回车：生成
```

| 情况 | 行为 |
|---|---|
| 接哪一端 | 每条曲线取离点击位置近的那个端点 |
| 连续性（每一端分别选） | `Position`：只是接上（有折角）；`Tangency`：接上并相切；`Curvature`（默认）：相切，而且弯曲程度也一样 |
| `Bulge1`、`Bulge2` | 混接曲线在这一端“鼓出去”的程度，默认 1；大了更饱满，小了更贴近两端的连线；改了连续性不变 |
| 预览 | 选完第二条后显示混接曲线，改选项时实时更新；回车才生成 |
| `Join=Yes` | 三条接成一条曲线（原来的两条被替换） |
| 两条线在不同平面 | 可以：混接曲线是空间曲线 |
| 选到闭合曲线（整圆等） | 提示：闭合曲线没有端点 |
| 同一条曲线的两端 | 可以（例如把一条开口的弧补成闭合） |
| 右键 `Blend`（快速混接） | 两端都是 Curvature、Bulge 都是 1，选完第二条直接生成，不用回车 |
