# 多重曲面的面和边（DeleteFaces、UnjoinEdge、MergeCoplanarFace、SplitFace）

> 内部 ID：`solid.delete_faces`、`solid.unjoin_edge`、`solid.merge_coplanar_face`、`solid.merge_all_coplanar_faces`、`solid.split_face`
> 入口：Solid Tools 标签和左边 BooleanUnion 的 Solid Tools 子工具栏的这几个按钮；Solid 菜单；命令行

## 各个命令

```text
DeleteFaces
  在多重曲面上点要删的面（可以点几个，再点一次取消，回车）
  → 这些面删掉，剩下的仍是一个物体（实体会变成开口的多重曲面）

UnjoinEdge
  点要拆开的边（可以点几条，回车）
  → 这些边两侧的面不再相连；如果因此分成了互不相连的几块，就成为几个物体

MergeCoplanarFace
  点两个相邻、在同一个平面上的面
  → 合成一个面，中间那条边消失

SplitFace
  点一个平面面，再点两点（在面的边上或面内；可以锁点）
  → 沿这两点的连线（延长到面的边界）把面切成两个，物体仍是一个
```

| 情况 | 行为 |
|---|---|
| DeleteFaces 删到一个面都不剩 | 拒绝，提示（要删整个物体请用 Delete） |
| UnjoinEdge 点的是本来就没连着的边（外露边） | 提示，不改 |
| MergeCoplanarFace 两个面不相邻或不共面 | 提示，不改 |
| SplitFace 的线没有穿过面 | 提示，不改 |
| 撤销 | 每个命令一步撤销 |
| 预览 | 点面时高亮选中的面；SplitFace 拖第二点时显示切线 |
