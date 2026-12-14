# 积木（Bricks：把物体搭成带凸点的积木模型）

> 内部 ID：`bricks.bricks`、`bricks.bricks_parts`、`bricks.bricks_steps`
> 命令：`Bricks`、`BricksParts`、`BricksSteps`
> 入口：新的 “Bricks” 工具栏标签（在 Voxel 后面）；Mesh 菜单 → Bricks；命令行；节点编辑器

## 流程

```text
Bricks       选网格 / SubD / 曲面 / 多重曲面（体素物件也是网格）→ Enter
               → 算出排法，直接在视图里显示（每种颜色一个着色网格，带凸点）；
                 弱点（只靠一处连着的地方）洋红色圆点，悬空的部分橙色圆点；
                 命令行一句：多少块、几层、几 × 几凸点、是不是一整块、几处弱点
             选项（改了就重算、重新显示）：
               Mode=Bricks|Plates     砖（9.6 mm 一层）或薄板（3.2 mm 一层）
               Units=Real|<数>        Real：标准尺寸（毫米，按文件单位换算）；数：凸点间距（文件单位），其他尺寸按比例
               Studs=Model|<数>       Model：按物体原来的大小；数：物体横向最长边缩放成这么多个凸点
               Iterations=1000        随机改进的次数（0：只用第一遍贪心排法）
               Palette=Standard|Own|All   内置 22 种常见积木颜色 / 自己加的颜色 / 两者
               AddColor=#rrggbb[:名字]    加一种自己的颜色（名字里的下划线读成空格）；ClearColors 清掉
               Output=Auto|Solid|Mesh 实体（带凸点的封闭多重曲面，每块一个）/ 轻量网格（每层每种颜色一个）；
                                       Auto：1500 块以内实体，再多用网格
               DeleteInput=No
             → Enter 生成（一步撤销）：放在 “Bricks::Layer 01”、“Bricks::Layer 02”…… 图层上，
               整个模型一个组，每块的颜色 = 积木颜色，名字如 “2x4 Red”
BricksParts  选积木（点一块就选中整个模型的组）→ 零件清单窗口：数量、尺寸、砖/板、颜色（带色块）、色值，
             最后一行合计；“Copy as CSV” 复制成 CSV（Count,Size,Kind,Color,Hex）
BricksSteps  选了积木就看那个模型，没选就看最后生成的那个：
             第 1 步只显示最下面一层；Enter 或 Next 下一步：当前层正常显示，下面的层淡显（Ghost=Yes），上面的层隐藏
             Previous、First、Last、Step=<n>、Ghost=Yes|No；最后一步再按 Enter 或 Esc 退出，全部恢复显示
节点 Bricks  Geometry、Studs=16、Plates=否、Pitch=0（0：标准毫米尺寸）、Iterations=300
             → Bricks（每块一个轻量网格）、Colors（每块的色值）、Layers（每块在第几层）、Parts（CSV）、Pieces、Weak spots
```

| 情况 | 行为 |
|---|---|
| 尺寸 | 凸点间距 8 mm，砖高 9.6 mm，板高 3.2 mm，凸点直径 4.8 mm、高 1.7 mm；每块比凸点格子小 0.2 mm（两边各 0.1 mm 的间隙）。Units 等比缩放全部尺寸 |
| 砖的种类 | 1×1、1×2、1×3、1×4、1×6、1×8、2×2、2×3、2×4、2×6、2×8（两个方向都可以放）；Plates 模式同样的尺寸，薄板 |
| 颜色 | 物体有顶点颜色（体素物件、带颜色的网格）就取最近的顶点颜色，否则取物体的显示颜色；再找调色板里看起来最接近的（CIE Lab 距离）。里面看不见的格子取最近的外表面格子的颜色（这样能用更大的砖） |
| 一块砖 | 只用一种颜色；不跨层 |
| 撤销 | Bricks 生成一步撤销（图层、组一起撤掉）；BricksParts、BricksSteps 不改模型，不进撤销 |
| 很大的模型 | 超过约 150 万格不做，提示用 Units 或 Studs 改小；预览里块很多时凸点画得简单些或不画 |
