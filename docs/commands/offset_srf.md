# OffsetSrf（曲面偏移）

> 内部 ID：`surface.offset_srf`
> 入口：Surface Tools 标签栏 OffsetSrf（左侧栏同一组也有）；Surface 菜单 Offset Surface；Solid 菜单 Offset Surface；命令行 `OffsetSrf`

## 流程

```text
OffsetSrf
  选择要偏移的曲面（可先选），回车
  偏移距离（选项：Distance、FlipAll、Solid=No、BothSides=No、DeleteInput=No）
    → 预览：每个曲面上画出法线方向的箭头（偏移往箭头那边），以及偏移后的曲面
  回车或输入数字：生成，命令结束
```

| 情况 | 行为 |
|---|---|
| `Solid=Yes` | 原曲面、偏移后的曲面，加上沿四周边界连起来的侧面，接成一个封闭的实体（加厚） |
| `BothSides=Yes` | 往两边各偏移这个距离（Solid 时厚度是两倍，原曲面在正中间） |
| `DeleteInput=No`（默认） | 原曲面保留；Yes 时删掉 |
| 修剪过的曲面（例如带洞） | 偏移后保留同样的修剪（洞还在相应的位置） |
| 平面 | 偏移结果仍是精确的平面 |
| 圆柱面、球面、圆锥面等旋转面 | 偏移结果仍是精确的（半径加减距离） |
| 自由曲面 | 偏移结果是近似的 NURBS 曲面，和真正的偏移相差在公差以内（自动加密直到满足） |
| 往内偏移超过曲率半径（例如半径 5 的圆柱往里偏 6） | 这一处会翻转、自交，提示“距离比曲面在这里的弯曲半径大”，不生成 |
| 结果 | 放在原曲面的图层；命令结束后是选中状态；一步撤销 |
