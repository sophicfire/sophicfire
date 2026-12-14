# 修边一批（RebuildEdges、ExtractBadSrf、SplitEdge、MergeEdge、MergeAllEdges、JoinEdge）

> 内部 ID：`analyze.rebuild_edges`、`analyze.extract_bad_srf`、`analyze.split_edge`、`analyze.merge_edge`、`analyze.merge_all_edges`、`analyze.join_edge`
> 入口：Analyze 菜单 > Edge Tools；左边工具栏里布局原有的位置（Edge Tools 弹出栏；Diagnostics 里 Check 的右键是 ExtractBadSrf）；命令行

## 六个命令

**修坏物体：**

| 命令 | 怎么用 | 结果 |
|---|---|---|
| **RebuildEdges** | 选多重曲面 / 曲面（可以先选），回车 | 每条边的曲线按它在面上的修剪线重新算出来，边、顶点的公差重算；命令行说 “Rebuilt 12 edges on 1 object: 1 object was not valid, now valid.” 修不好的照实说 |
| **ExtractBadSrf** | 选多重曲面（可以先选），回车 | 无效的面拆出来，各自成为一个物体并被选中；剩下的好的部分仍是一个多重曲面；“2 bad faces extracted from 1 object.”；没有就说 “No bad faces found.” |

- 这两个**可以用在坏物体上**（加进上一张卡的名单），本来就是给它们用的。
- RebuildEdges 只改边，不动曲面的形状；修好以后标记跟着变成好物体。

**改边的分段：**

| 命令 | 怎么用 | 结果 |
|---|---|---|
| **SplitEdge** | 点一条边，再在边上点一个位置（可以用捕捉） | 这条边在那里断成两段，面不变 |
| **MergeEdge** | 点一条边 | 和它首尾相接、顺滑连着、两边是同样的面的边并成一条；命令行说并了几段 |
| **MergeAllEdges** | 选多重曲面（可以先选），回车 | 物体上所有能并的都并掉；“18 edges merged into 6 on 2 objects.” |

- “能并”：两段在一个顶点相接，这个顶点只连着这两段，两段属于同样的一个（外露边）或两个面，而且在接点处方向连续（不超过角度公差）。
- 有拐角的不并（例如方形平面四条边，拐角处不并）。

**强行接缝：**

| 命令 | 怎么用 | 结果 |
|---|---|---|
| **JoinEdge** | 点一条外露边，再点另一条外露边（可以在同一个物体上，也可以在两个物体上） | 量出两条边之间最大的距离；超出公差时问 “The edges are 0.05 apart. Join anyway? (Yes / No)”，选 Yes 才接；两个物体时接成一个多重曲面；接上的边记下它的实际公差 |

- 两条边要大致首尾对得上（一条的两端在另一条的两端附近）；对不上的说 “The edges do not run end to end: SplitEdge one of them first.”
- 不动曲面，只是把两条边认成一条（所以缝还在，只是接上了）。

**都有的：**

| 情况 | 行为 |
|---|---|
| 撤销 | 改了物体的都进撤销记录，一步撤回 |
| 隐藏、锁定的 | 选不到，不改 |
| 网格 | 不收（网格的边另有命令） |
