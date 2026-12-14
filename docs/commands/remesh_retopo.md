# 体素重网格和重拓扑（VoxelRemesh、QuadRemesh 加引导线和密度、RetopoDraw、ProjectToTarget），以及还能用在 SubD 上的 ZBrush 式功能

> 内部 ID：`mesh.voxel_remesh`、`subd.quad_remesh`、`subd.retopo`、`subd.retopo_draw`、`subd.project_to_target`、`subd.polygroups`、`subd.groups_to_creases`
> 命令：`VoxelRemesh`、`QuadRemesh`、`Retopo`、`RetopoDraw`、`ProjectToTarget`、`Polygroups`、`GroupsToCreases`
> 入口：Mesh 菜单、SubD 菜单；Sculpt 和 SubD Tools 标签；命令行

## 流程

```text
VoxelRemesh      选网格 / SubD / 曲面 / 多重曲面（可以多个，重叠的融成一个）→
                   Resolution=128（体素格数，沿最长边）或 VoxelSize、Smooth=2（平滑次数）、
                   KeepMask=Yes、Output=Mesh|SubD（SubD：接着做一次 QuadRemesh）
                 → 均匀三角网格（体素距离场 + 等值面 + 按边长整理三角形），原物体按选项删或留
QuadRemesh（加） 新选项：GuideCurves（选画在物体上的曲线，四边形沿着它走）、
                   DensityPaint（用雕刻的遮罩笔刷涂密 / 疏的地方，红密蓝疏）、
                   Symmetry=None|X|Y|Z、KeepPolygroups=Yes（分组边界变成 SubD 的边）
RetopoDraw       选一个参考物体（网格 / SubD / 曲面）→ 在它表面上画线：
                   画一笔 = 一条线（贴在表面上）；线交叉的地方自动成点；围成四边的格子自动成面；
                   Strip 模式：沿一笔生成一条四边形带（段数、宽度可调，像 ZRetopoIt 那样一条条铺）；
                   Fill：选一圈边界，按对边段数自动铺满；
                   完成 → 一个贴在参考物体上的 SubD（或网格）
ProjectToTarget  选 SubD / 网格 → 选参考物体 → 把点投到参考物体上（最近点或沿法线），
                   Iterations=3（每次投完细分一级再投，细节越来越贴），Smooth=0.2（防止折叠）
Polygroups       按面分组：按选择、按法线角度、按连通、按遮罩；分组用颜色显示；
                   QuadRemesh、RetopoDraw 和 SubD 选择（SelSubDGroup）都认分组
```

| 情况 | 行为 |
|---|---|
| VoxelRemesh 的里外判断 | 用环绕数（winding number）判断，开口的网格也能大致判断对，不靠一条射线 |
| VoxelRemesh 很多体素 | 256³ 以上在后台算，命令行显示进度，Esc 停 |
| RetopoDraw 的线 | 存成普通的曲面上的曲线，可以接着用曲线命令改；改了以后 Rebuild 重新成面 |
| 对称 | RetopoDraw 和 QuadRemesh 都可以开 X 对称，只画一半 |
| 撤销 | 每个命令一步；RetopoDraw 里每一笔一步 |
