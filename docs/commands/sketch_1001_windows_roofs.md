# Sketch 建筑工具之六——门窗、格栅和屋顶（窗框、门框、分格、花格屏、百叶、格栅、椽子、檩条、四坡顶）

> 内部 ID：`SketchWindowFrame`、`SketchDoorFrame`、`SketchPanelDivide`、`SketchScreen`、`SketchLouvres`、`SketchGrille`、`SketchRafters`、`SketchRoofFrame`、`SketchHipRoof`、`SketchRoof`
> 入口：顶部 Sketch 菜单 → Windows & Doors、Roofs 两个子菜单；Sketch 工具栏的同名按钮（弹出一排）；命令行

## 流程

```text
都是：点一个面（洞口的面、墙面、屋面）→ 选项 → 回车；结果是一个新的 Sketch 物体，成群组；预览一直显示
Location=Front | Middle | Back：做在面的前面（沿法线向外）、骑在面上、后面

SketchWindowFrame  沿面的外圈做一圈框：Width（w，框宽）、Depth（d，框深）；Style=Plain | Bevel（里口一条斜边，宽 Width2、深 Depth2）| Step（里口一圈凸出 Depth2（负数凹进）、宽 Width2）
SketchDoorFrame    同上，但最低的那条边（地面）不做框：三边的门框
SketchPanelDivide  窗框加中间的分格：Rows、Columns、Divider（分格条宽 w2），其余同窗框（只做矩形面）
SketchScreen       面变成一块有孔的板：OpeningWidth、OpeningHeight、ColumnSpacing、RowSpacing（孔的中心距）、Angle（孔转的角度，45 = 菱形孔）、Thickness
SketchLouvres      一排百叶片：Direction=Horizontal | Vertical、Depth（片宽 d）、Thickness（t）、Spacing（中心距）、Angle（片的倾角）（只做矩形面）
SketchGrille       Shape=Rectangular：横竖两向的格栅条，BarWidth、BarDepth、Spacing（两向一样；SpacingY 另给竖向）
                   Shape=Circular：同心圆环加放射条，圆心是面的中心，RingSpacing、Spokes（几根放射条）
SketchRafters      点一块屋面 → Width（w）、Depth（d）、Spacing（s）：顺着坡往下的椽子，挂在屋面下面，每根长到屋面的边为止（三角形的屋面也行）
                   WholeRoof=Yes（默认）：和这块屋面连着的坡面一起做（整个屋顶）；Ridges=Yes（默认）：屋脊放脊檩、斜脊放斜脊椽、天沟放天沟椽，RidgeWidth、RidgeDepth（默认 50、200）
SketchRoofFrame    同上，再加檩条 / 挂瓦条：PurlinWidth、PurlinDepth、PurlinSpacing、Purlins=Yes；檩条横着放在椽子上，屋面是檩条的顶面
                   （75E）Tails=No（默认）：屋顶是 SketchRoof 做的时候，椽子停在墙线（出檐以内），Yes 伸到檐口；WallPlate=Yes：每条檐口墙线里侧一根檐檩（PlateWidth、PlateDepth，默认 100、75）；Ties=Yes：屋脊两边相对的椽子之间一根水平拉杆，TieHeight（默认 0.33，两根椽子升高的份额）
SketchRoof         （75E）点一个水平面（任意形状，面上的洞是天井）、一圈闭合的 Sketch 线或一条闭合曲线 → Type=Hip | Gable | Shed | HipAndGable（歇山）| HalfHip（半歇山）| FlatTop（盝顶）| Mansard（孟莎）、Pitch、LowerPitch（孟莎下段，默认 70°）、Overhang（默认 500）、Fascia（檐口厚，默认 0）、RidgeLimit（屋顶最高离檐口多少，0 = 不限）、Gables=Auto | Picked
SketchHipRoof      就是 SketchRoof Type=Hip（只有 Pitch、Overhang 两个选项），任意水平面都行（75E 以前只做矩形）
```

| 情况 | 行为 |
|---|---|
| 不是矩形的面 | 窗框、门框、花格屏、格栅、椽子都照面的形状做；分格、百叶只做矩形面（拒绝并说明） |
| 撤销 | 一步 |
