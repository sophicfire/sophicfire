# Weld、Unweld、UnifyMeshNormals、RebuildMeshNormals（网格的焊接、法线）

> 内部 ID：`mesh.weld`、`mesh.unweld`、`mesh.unify_mesh_normals`、`mesh.rebuild_mesh_normals`
> 入口：Mesh > Mesh Edit Tools；Mesh Tools 标签对应按钮（布局原有的位置）；命令行同名

## 流程

```text
Weld
  选网格，回车
  角度公差 <22.5>：
  → “Welded: 1204 vertices -> 302.”
Unweld
  选网格，回车；角度 <22.5>（Modify normals 选项：Yes）
UnifyMeshNormals / RebuildMeshNormals
  选网格，回车 → 直接做
```

| 情况 | 行为 |
|---|---|
| Weld 的角度 | 位置相同（在公差内）的顶点，若它们所在面的法线夹角都小于角度，就合成一个；角度 180 = 全部合 |
| Unweld 的角度 | 相邻两面法线夹角大于角度的边，两侧的顶点分开（各用各面的法线）；角度 0 = 全部分开 |
| 结果 | 原网格原地替换；面数不变（只改顶点共用和法线）；命令行报顶点数前后 |
| UnifyMeshNormals | 从每一块连着的网格的一个面出发，让相邻面方向一致；闭合的再让整体朝外 |
| RebuildMeshNormals | 去掉已有的顶点法线和面法线，按当前顶点共用关系重算 |
| 撤销 | 一步 |
