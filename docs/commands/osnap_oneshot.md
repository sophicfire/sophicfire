# 一次性捕捉（在点的提示里打 End、Mid、Cen……只用这一次）

> 内部 ID：`view.endobjectsnap`、`view.nearobjectsnap`、`view.pointobjectsnap`、`view.midpointobjectsnap`、`view.centerobjectsnap`、`view.intersectionobjectsnap`、`view.perpendicular_fromobjectsnap`、`view.perpendicular_toobjectsnap`、`view.tangent_fromobjectsnap`、`view.tangent_toobjectsnap`、`view.quadrantobjectsnap`、`view.knotobjectsnap`、`view.vertexobjectsnap`、`view.on_crvobjectsnap`、`view.on_surfaceobjectsnap`、`view.on_polysurfaceobjectsnap`、`view.betweenobjectsnap`、`view.fromobjectsnap`、`view.along_lineobjectsnap`、`view.along_parallelobjectsnap`、`view.multipleobjectsnaps`、`view.no_snapobjectsnap`
> 命令：`End`、`Near`、`Point`、`Mid`、`Cen`、`Int`、`PerpFrom`、`Perp`、`TanFrom`、`Tan`、`Quad`、`Knot`、`Vertex`、`OnCrv`、`OnSrf`、`OnPolysrf`、`Between`、`From`、`AlongLine`、`AlongParallel`、`MultipleOsnaps`、`NoSnap`
> 入口：命令要点的时候在命令行输入；Osnap 面板的右键菜单；Shift 右键弹出的捕捉菜单

## 流程

```text
在任何“要一个点”的提示里输入（或从捕捉菜单点）：
End / Near / Point / Mid / Cen / Int / Quad / Knot / Vertex   只用这一种捕捉找下一个点（常驻勾选暂时不管），点完回到常驻
Perp / Tan            垂直于 / 相切于点到的曲线（相对上一点）
PerpFrom / TanFrom    先点曲线，从垂直 / 相切的位置开始（第一点用）
OnCrv / OnSrf / OnPolysrf   先选一个物体，下一点只能落在它上面
Between               点两点 → 下一点是它们的中点（可以接着 Between 套用）
From                  点一个基准点 → 下一点相对它（可输入 @dx,dy、距离、角度）
AlongLine             点两点定一条临时线 → 下一点只能在这条线（及延长线）上
AlongParallel         点两点定方向 → 再点一个起点 → 下一点在过起点、平行于这个方向的线上
MultipleOsnaps        切换：一次性捕捉用完不退出，一直用到再按一次（或 Esc）
NoSnap                下一个点不用任何捕捉
```

| 情况 | 行为 |
|---|---|
| 不在要点的提示时输入 | 提示“只在选点时用”，不做别的 |
| 找不到这种捕捉的点 | 光标照常走，不吸附，提示行写着当前用的一次性捕捉 |
| 撤销 | 不是撤销步骤 |
