# OffsetMesh（网格偏移，可加厚成实体）

> 内部 ID：`mesh.offset_mesh`
> 入口：Mesh > Offset Mesh；Mesh Tools 对应按钮（布局原有的位置）；命令行 `OffsetMesh`

## 流程

```text
OffsetMesh
  选网格，回车
  距离 <1>  Solid=No  BothSides=No  FlipDirection
  → 偏移后的网格（Solid=Yes：原网格和偏移网格之间用侧壁连起来，成为闭合实体）
```

| 情况 | 行为 |
|---|---|
| 怎么挪 | 每个位置（共用位置的几份顶点算一个）沿该处的平均法线挪；为让壁厚均匀，挪的距离按“距离 / 该处法线与相邻面法线夹角的余弦的平均”修正，最多 3 倍 |
| 锐边 | 盒子这类锐边网格：角上按修正后挪，面仍平行于原面（壁厚均匀） |
| Solid=Yes | 开放网格：沿外边界补一圈侧壁，连成闭合网格；闭合网格：内外两层（内层翻向），合在一个网格里 |
| BothSides | 两边各挪一半距离 |
| 方向 | 默认沿网格法线；FlipDirection 反向；命令行预览显示箭头 |
| 原网格 | Solid=No 时保留原网格（新网格是复制）；Solid=Yes 时用实体替换原网格 |
| 撤销 | 一步 |
