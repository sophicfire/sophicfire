# SDF 建模（SDF 物件：部件树、平滑并差交、修改器；面板、操作轴、推拉；转网格或 SubD；SDF 节点）

> 内部 ID：`sdf.sdf_new`、`sdf.sdf_add`、`sdf.sdf_edit`、`sdf.sdf_push_pull`、`sdf.sdf_from_objects`、`sdf.sdf_to_mesh`、`sdf.sdf_to_nurbs`
> 命令：`SDFNew`、`SDFAdd`、`SDFEdit`、`SDFPushPull`、`SDFFromObjects`、`SDFToMesh`、`SDFToNURBS`
> 入口：新的 “SDF” 工具栏标签（在 Voxel 后面）；Solid 菜单 → SDF；命令行；节点编辑器的 “SDF” 类

## 流程

```text
SDFNew          新建一个 SDF 物件：Shape=Sphere|Box|Cylinder|Capsule|Cone|Torus|Plane|Extrude|Revolve、
                  Op=Union|Subtract|Intersect|Push|Emboss|Deboss、Blend=0
                  Extrude：选闭合平面曲线（里面的一圈是洞；TextObject 出的字的曲线也能用）→ 高度
                  Revolve：选闭合平面轮廓曲线 → 旋转轴的两点
SDFAdd          同上，但加进选中的那个 SDF 物件（没选 SDF 物件就新建一个）
SDFEdit         选一个 SDF 物件 → 右边出 SDF 面板，操作轴在选中的部件上：
                  部件树：点一行选部件（也可以在视口里点物件表面，选到那里最近的部件）；“整个物件”是根
                  Add ▾（球、方块、圆柱、胶囊、圆锥、圆环、平面；或 “挤出或旋转曲线…” 转去 SDFAdd）、
                  Duplicate、Delete、Group（把部件放进一个新组）、Up、Down（组里的顺序）、Hide
                  选中部件：Operation（和组里它前面的东西怎么合）、Blend（圆滑过渡半径，滑块拖动时实时更新）、
                    Rounding（方块、圆柱、挤出的圆角）、Depth（浮雕高、压印深、推的最深）、Size X/Y/Z
                  Modifiers：Add modifier ▾（Round、Shell、Twist、Bend、Taper、Repeat、Radial repeat、Mirror、Noise），
                    每个一行：滑块（实时）+ 数字，Repeat 和 Mirror 有轴，× 去掉；选根时加在整个物件上
                  Resolution（细分格数，空闲时用；拖动时用粗的）、To Mesh...（结束并开 SDFToMesh）、Done
                  操作轴：拖箭头、旋转圈、缩放块移动 / 转动 / 缩放选中的部件（拖的时候粗网格实时显示，松开一步撤销）
                  命令行选项和面板一样（面板只是替你打选项）：Part=、Add=、Op=、Blend=、Depth=、Rounding=、Size=、
                    SizeX=…、Move=x,y,z、Position=x,y,z、Rotate=z,45、Scale=、Modifier=、ModA=i,v、ModB=、ModCount=、
                    ModAxis=、RemoveMod=、Delete、Duplicate、Group、Up、Down、Hide、Name=、Resolution=、ToMesh
                  Enter / Esc 结束；每一下改动一步撤销
SDFPushPull     （WILD 的推拉）在 SDF 物件的方块部件的一个面上按下拖：这个面跟着鼠标沿法向走，对面不动；
                  松开一步撤销；之后打一个数字，把刚才那个面设成正好推出那么多
SDFFromObjects  选网格、SubD、曲面或实体 → Cells=64（最长边的格数）、DeleteInput=No →
                  每个物件变成一个“采样距离场”部件，放进一个新 SDF 物件，可以再和别的部件融合
SDFToMesh       选 SDF 物件 → Output=Mesh|SubD|NURBS、Resolution=Object|数字、Quads=2000（SubD；NURBS 600）、DeleteInput=No →
                  普通网格（不再是 SDF）、四边形重拓扑后的 SubD，或 NURBS 多重曲面（37C）
SDFToNURBS      （37C）选 SDF 物件 → Quads=600、Resolution=Object|数字、DeleteInput=No → 封闭的 NURBS 多重曲面，
                  回答里给出和距离场的偏差（最大、平均）和体积对比
```

| 情况 | 行为 |
|---|---|
| 当网格改过（点数、面数变了） | 不再当 SDF 读，只是普通网格 |
| 显示 | 着色类的显示模式里在显卡上直接光线步进距离场（37C，见文末）：逐像素准确、写深度，和 NURBS / 网格物体互相遮挡对；拾取、阴影、线框仍用等值面网格（拖动时粗格，松开后细格）。显卡程序做不出来时画网格 |
| 撤销 | SDFEdit、SDFPushPull 每一下改动一步；SDFNew / SDFAdd 一步 |
| 组里的第一个部件 | 总是“加上”（它前面没有东西可以减、交） |
