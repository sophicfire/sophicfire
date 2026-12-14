# 网格边和顶点的编辑（Collapse、Split、Swap、Weld/Unweld 边和顶点）

> 内部 ID：`mesh.collapse_mesh_edge`、`mesh.collapse_mesh_face`、`mesh.collapse_mesh_vertex`、`mesh.split_mesh_edge`、`mesh.swap_mesh_edge`、`mesh.weld_edge`、`mesh.unweld_edge`、`mesh.weld_vertices`、`mesh.unweld_vertex`
> 入口：Mesh Tools、Collapse Mesh、Welding 工具栏；命令行

## 各个命令

| 命令 | 选什么 | 做什么 |
|---|---|---|
| CollapseMeshEdge | 网格边（可多条） | 每条边缩成它的中点，两头的点合成一个，挨着它的两个三角形消失（四边形变三角形） |
| CollapseMeshFace | 网格面 | 面缩成它的中心一个点 |
| CollapseMeshVertex | 网格顶点 | 这个点和与它相连的点合成一个，放在它们的中心 |
| SplitMeshEdge | 网格边 + 边上一点 | 在这点把边分开，两边的面各分成两个 |
| SwapMeshEdge | 两个三角形之间的边 | 换成另一条对角线（只对两边都是三角形的边） |
| WeldEdge | 网格边 | 这条边两侧的法线合成一份（看起来光滑） |
| UnweldEdge | 网格边 | 这条边两侧各用自己的法线（看起来是锐边） |
| UnweldVertex | 网格顶点 | 这个位置的顶点按面分开成几份（法线各自的） |

| 情况 | 行为 |
|---|---|
| 点选 | 网格边：靠近光标的边高亮；顶点：靠近光标的点；面：光标下的面。可以连点多个，回车结束 |
| 只对网格 | 选到别的物体不理会 |
| 结果 | 原网格被替换；面数、顶点数的变化写进命令历史 |
| 会坏网格的情况 | 塌边会让网格不再是流形（例如两边的面会叠在一起）时不做这一条，说明原因 |
| 撤销 | 整个命令一步 |
