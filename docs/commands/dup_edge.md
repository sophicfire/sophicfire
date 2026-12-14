# DupEdge / DupBorder / DupFaceBorder（复制边线）+ 选取边

> 内部 ID：`curve.dup_edge`、`curve.dup_border`、`curve.dup_face_border`
> 入口：Curve From Object 子工具栏 DupEdge、DupBorder、DupFaceBorder；Curve 菜单 Curve From Objects 下 Duplicate Edge、Duplicate Border、Duplicate Face Border；命令行

## 流程和规则

```text
DupEdge        点曲面、多重曲面的边（可以点多条，每点一条它就亮起来；再点一次取消），回车
                → 每条边复制成一条曲线，命令结束
DupBorder      选择曲面、多重曲面（可先选），回车
                → 每个物体的外露边（没有和别的面相接的边）连成曲线：一圈一条
DupFaceBorder  点多重曲面上的一个面（或选整个曲面），回车
                → 这个面的边界连成曲线：外圈一条，每个洞一条
```

| 情况 | 行为 |
|---|---|
| 点边 | 光标附近（6 像素内）离得最近的那条边；着色模式下被面挡住的边点不到 |
| 边的亮显 | 点中的边画成粗的选中色，直到命令结束 |
| 相邻两个面共用的边 | 只复制一次 |
| DupBorder 的结果 | 首尾相接的外露边连成一条；封闭实体没有外露边，提示“没有外露边” |
| DupFaceBorder 点面 | 点在面的内部（着色模式下点到面上；线框模式下点面的边也行，取那条边所属的面） |
| 结果 | 曲线放在当前图层；命令结束后新曲线是选中状态；原物体不变 |
| 撤销 | 一步撤销 |
