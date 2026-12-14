# InsertKnot、RemoveKnot、ChangeDegree（调整曲线、曲面的控制点结构）

> 内部 ID：`edit.insert_knot`、`edit.remove_knot`、`edit.change_degree`
> 入口：左侧栏 PointsOn 的子工具栏（InsertKnot、RemoveKnot）；Rebuild 的子工具栏和 Curve Tools、Surface Tools 标签（ChangeDegree）；Edit 菜单；命令行

## 流程

```text
InsertKnot
  选一条曲线或一张曲面
  曲线：在曲线上点位置（选项：Automatic）
  曲面：在曲面上点位置（选项：Direction=U、Automatic）
    → 每点一下加一个节点，控制点立即更新，形状不变
  回车：结束

RemoveKnot
  选一条曲线或一张曲面
  曲线：显示节点（小圆点），点要去掉的节点，或框选
  曲面：高亮最近的结构线，点要去掉的结构线，或框选（选项：Direction=U）
    → 每点一下去掉一个节点，这附近的形状略有变化，报告最大偏差
  回车：结束

ChangeDegree
  选曲线或曲面（可以先选，可以多个），回车
  曲线：新的次数 <当前值>
  曲面：UDegree <当前值>、VDegree <当前值>
    → 预览新的形状；报告控制点数和最大偏差
  回车：生成
```

| 情况 | 行为 |
|---|---|
| InsertKnot 的形状 | 完全不变，只是多了控制点 |
| Direction（曲面） | `U`、`V`、`Both`：点一下在这个方向的这个参数位置加一条节点线 |
| Automatic | 每一段的中点都加一个节点，一步完成 |
| 太靠近已有节点 | 点的位置离现有节点太近时，增加这个节点的重数（直到次数减 1），提示一次 |
| RemoveKnot 的形状 | 只有这个节点附近的控制点变化，形状尽量贴近原来，两端和其他部分不动 |
| 重数大于 1 的节点 | 每次去掉一重 |
| 两端的节点 | 不能去掉，提示 |
| 控制点已经最少（点数等于次数加 1） | 不能再去，提示 |
| ChangeDegree 升次 | 形状完全不变，控制点增多 |
| ChangeDegree 降次 | 控制点数不变，形状按最小二乘贴近，两端点不动；报告最大偏差 |
| 次数范围 | 1 到 11 |
| 直线、圆弧、多段线、多段曲线 | 先转成 NURBS 形式再改；多段曲线有尖角的地方保持尖角 |
| 带权重的曲线、曲面（圆、圆柱） | InsertKnot 和升次可以，形状不变；RemoveKnot 和降次提示先 Rebuild |
| 修剪过的曲面 | 可以改，修剪线留在原来的参数位置；形状变化时边界随曲面重建 |
| 多重曲面 | 提示先 Explode |
| 结果 | 替换原物体，同一个物体、同一个图层，开着的 PointsOn 继续显示；每次回车一步撤销 |
