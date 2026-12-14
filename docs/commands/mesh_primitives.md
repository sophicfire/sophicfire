# 网格基本体（MeshBox、MeshPlane、MeshSphere、MeshCylinder、MeshCone、MeshTruncatedCone、MeshTorus、MeshEllipsoid）

> 内部 ID：`mesh.mesh_box`
> 入口：Mesh > Mesh Primitives 子菜单；Mesh Tools 标签的网格基本体按钮（布局原有的位置）；命令行同名

## 流程

```text
MeshSphere
  中心 / 半径 …（和 Sphere 完全一样的点法和选项）  VerticalFaces=10 AroundFaces=10
  → 一个网格球，选中
```

| 情况 | 行为 |
|---|---|
| 点法 | 每个都沿用对应 NURBS 命令的点法和它们已有的选项（Box 的对角/三点、Sphere 的中心半径/两点/三点、Cylinder 的底面圆加高度、Cone 的底面加顶点…）；不重写，复用同一套输入代码 |
| 网格的样子 | 都用四边面；球、椭球的两极、圆锥的尖用三角面；顶点在接缝和两极处共用（网格是连着的、闭合体是闭合的），法线朝外 |
| 平的（Plane） | 一张 XFaces × YFaces 的四边面网格 |
| 撤销 | 一步 |
