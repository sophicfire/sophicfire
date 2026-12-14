# 剖面出图（ClippingDrawings、EditClippingDrawings、UpdateClippingDrawings、ExportClippingDrawings、ExportClippingSectionInfo、LinetypeDisplay）

> 内部 ID：`drafting.clipping_drawings`、`drafting.edit_clipping_drawings`、`drafting.update_clipping_drawings`、`drafting.export_clipping_drawings`、`drafting.export_clipping_section_info`、`drafting.linetype_display`
> 命令：`ClippingDrawings`、`EditClippingDrawings`、`UpdateClippingDrawings`、`ExportClippingDrawings`、`ExportClippingSectionInfo`、`LinetypeDisplay`
> 入口：Drafting 菜单 → Clipping Drawings；Drafting 工具栏；命令行

## 流程

```text
ClippingDrawings          选一个或多个剖切面 → 选项：
                              Projected=Yes（剖切面后面看得到的线也画，用 Make2D 的做法，被挡住的不画）
                              Depth=Unlimited|数值（往后看多远）
                              Fill=Yes（剖开处的填充，图案和颜色沿用剖切面的剖面显示设置）
                              Place=Flat|InPlace（Flat：平放到世界 XY 上，指定一个放置点；InPlace：留在剖切面所在的位置）
                          → 每个剖切面生成一组（成组）：剖面线（粗）、投影线（细）、填充；放在新图层 “ClippingDrawings::<剖切面名>”
EditClippingDrawings      选一组 → 改上面的选项，重新生成
UpdateClippingDrawings    选一组（或 All）→ 按模型现在的样子重新生成，位置和选项不变
ExportClippingDrawings    选一组或多组 → 存成 DXF / SVG / PDF（每组一个文件，或一个文件里排开）
ExportClippingSectionInfo 选剖切面 → 每个剖到的物体：名字、图层、剖面面积、周长，存成 CSV
LinetypeDisplay           切换视口里显示线型（虚线、点划线）：On|Off，当前视口或全部
```

| 情况 | 行为 |
|---|---|
| 剖面线和投影线的线宽 | 剖面线默认 0.5 mm，投影线 0.18 mm，打印时生效（可在选项里改） |
| 剖切面被删了 | Update 时提示这组的剖切面不在了，留着不动 |
| 模型很大 | 投影线算得慢时命令行显示进度，Esc 可以停（已生成的不留） |
| 撤销 | 生成、编辑、更新各一步 |
