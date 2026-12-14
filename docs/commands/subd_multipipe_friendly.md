# MultiPipe 和 SubD 友好曲线（MultiPipe、MakeSubDFriendly、SubDUnfriend、SelSubDFriendlyCrv）

> 内部 ID：`subd.multi_pipe`、`curve.make_sub_dfriendly`、`curve.sub_dunfriend`、`edit.sel_sub_dfriendly_crv`
> 入口：SubD 菜单；左侧栏 SubD 页（MultiPipe 已有图标）；Curve Tools；命令行

## 流程

```text
MultiPipe            选线（直线、多段线、曲线都行，可以互相相交或端点相接）→ 回车
                       每段线变成一节方截面的 SubD 管，相交处并成一个节点
                       选项 Radius <1>（可在预览中点某个节点单独改半径）、Segments <4>（每圈几个点：4 方 / 6 / 8）、
                            Cap=None|Flat|Round（开放的线头怎么收）、FitToCurves=Yes|No（管的中心尽量贴着线）
MakeSubDFriendly     选曲线 → 改成均匀的三阶曲线，控制点数可选（PointCount，默认按长度和原形状估一个）；保持端点
SubDUnfriend         选 SubD 友好曲线 → 去掉“友好”的标记（形状不变），之后可以随意编辑控制点
SelSubDFriendlyCrv   选中所有 SubD 友好曲线
```

| 情况 | 行为 |
|---|---|
| 交叉处 | 两根线相交在中间：交点处断开做成 4 向节点；端点接在另一根中间：T 形节点 |
| 预览 | 选完显示管子，点节点改它的半径，回车完成 |
| 友好曲线 | 用 SubDSweep / SubDLoft 时，截面若是友好曲线，直接取它的控制点，不再均分 |
| 撤销 | 一步 |
