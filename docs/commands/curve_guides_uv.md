# 参考线、UV 曲线和贴到曲面上（AddGuide、RemoveGuide、CreateUVCrv、ApplyCrv、ApplyMesh、ApplyMeshUVN、MoveExtractedIsocurve、HandleCurve、PtOffSelected、ExtractLineTypeSegments）

> 内部 ID：`curve.add_guide`、`curve.remove_guide`、`curve.create_uvcrv`、`curve.apply_crv`、`mesh.apply_mesh`、`mesh.apply_mesh_uvn`、`curve.move_extracted_isocurve`、`curve.handle_curve`、`curve.pt_off_selected`、`curve.extract_line_type_segments`
> 入口：Curve 菜单（From Objects、Free-Form）；Mesh 菜单；Curve Tools、Mesh Tools、Drafting、Tools 工具栏；命令行

## 流程

```text
AddGuide          参考线起点 → 第二点（方向）→ 一条无限长的参考线，所有视口里都画成虚线
                  可以连着加，Enter 结束
RemoveGuide       点参考线附近 → 删掉离点得最近的那条；All 选项：全部删掉
CreateUVCrv       选曲面或多重曲面 → 每个面：参数范围的外框 + 修剪边（按环连成闭合曲线），
                  放在世界 XY 平面上，x = u、y = v
ApplyCrv          选平面上的曲线 → 点一个曲面 → 曲线的 x、y 当成曲面的 u、v，拟合成曲面上的曲线
ApplyMesh         选网格 → 点一个曲面 → 网格顶点的 x、y 当成 u、v，顶点落到曲面上（z 不管）
ApplyMeshUVN      选网格 → 点一个曲面 → 网格在 XY 上的外框对上整个曲面，z 变成沿法线的高度
                  选项 Height=Yes|No（No：全部贴在曲面上）
MoveExtractedIsocurve  选一条从曲面抽出的等参线 → 光标在那个面上移动，预览新的等参线 → 点下去
HandleCurve       锚点 → 手柄方向（Enter：尖角）→ 下一个锚点 → …… Enter 结束；Close=Yes 闭合
                  先选了一条曲线（或 Edit 选项）：改这条曲线的锚点和手柄
PtOffSelected     关掉选中物体的控制点（控制点被选中的物体也算）
ExtractLineTypeSegments  选有虚线线型的曲线 → 每一段实线变成一条曲线，点变成点物体
```

| 情况 | 行为 |
|---|---|
| 参考线的锁点 | 最近点（Near）、交点（Int，和曲线、曲面边、别的参考线）、垂直点（Perp）；没有端点、中点 |
| CreateUVCrv 多个面 | 每个面一组；第一个面在它自己的参数位置，后面的面依次往 +x 排开（隔开面宽的 10%） |
| ApplyCrv 曲线出了参数范围 | 只贴在范围里面的部分；一点都不在里面：说明原因，不做 |
| ApplyCrv 修剪掉的地方 | 照样贴（贴在未修剪的曲面上），和 CreateUVCrv 来回对得上 |
| ApplyMesh 顶点出了参数范围 | 这些顶点所在的面去掉 |
| MoveExtractedIsocurve 认不出等参线 | 说明“不是哪个曲面的等参线”，不做 |
| HandleCurve 的曲线 | 三次，每个锚点三重节点（一段一段的 Bézier），锚点处手柄成一条直线（G1）；尖角锚点没有手柄 |
| ExtractLineTypeSegments 长度 | 线型里每段的长度（模型单位）× 文档的线型比例；从曲线起点开始排 |
| 撤销 | 每个命令一步（AddGuide、RemoveGuide、PtOffSelected 不进撤销） |
