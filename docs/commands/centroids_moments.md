# AreaCentroid、VolumeCentroid、AreaMoments、VolumeMoments（形心和惯性矩）

> 内部 ID：`analyze.area_centroid`、`analyze.volume_centroid`、`analyze.area_moments`、`analyze.volume_moments`
> 入口：Analyze 菜单 → Mass Properties 子菜单（Area、Volume 下面）；左边工具栏的 Mass Properties 弹出栏（布局原有的位置）；命令行

## 流程

### AreaCentroid / VolumeCentroid

```text
AreaCentroid（VolumeCentroid）
  选物体（可以先选；AreaCentroid：曲面、多重曲面、网格、封闭的平面曲线；VolumeCentroid：封闭的多重曲面、封闭的网格），回车
  → 每个物体的形心放一个点（选中），命令行：
      “Area centroid = 5.000, 10.000, 0.000 (+/- 0.000001)”
    选了几个时：每个一行，再加一行“全部合在一起”的形心（不另放点）
```

### AreaMoments / VolumeMoments

```text
AreaMoments（VolumeMoments）
  选物体，回车
  → 打开文字窗口（和 What 同一个），每个物体一段：
      Area = 200.000 mm²（或 Volume = …）
      Centroid = 5.000, 10.000, 0.000
      First moments (x, y, z): …
      Second moments about the world axes: Ixx, Iyy, Izz
      Product moments: Ixy, Iyz, Izx
      Second moments about the centroid (parallel to the world axes): …
      Radii of gyration about the centroid: …
      Principal moments and their axes: I1 along (…), I2 along (…), I3 along (…)
    每个数后面附误差
  命令行写 “Moments of 1 object.”
```

| 情况 | 行为 |
|---|---|
| 二阶矩的定义 | 面积分 / 体积分的 x²、y² …（“几何”惯性矩，不乘密度）；Ixx 指绕 x 轴的：∫(y² + z²) |
| 平面曲线 | 按围住的面积算（和 Area 一样） |
| 网格 | 按三角形精确算，没有误差 |
| 不能算的物体 | 和 Area、Volume 一样跳过并说明（开放的物体没有体积形心） |
| 单位 | 面积 mm²、体积 mm³、一阶矩 mm³ / mm⁴、二阶矩 mm⁴ / mm⁵，跟文档单位 |
| 撤销 | Centroid 放的点一步撤销；Moments 不改物体 |
