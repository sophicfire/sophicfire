# What、EvaluatePt、EvaluateUVPt、Domain（查物体和点的数据）

> 内部 ID：`analyze.what`、`analyze.evaluate_pt`、`analyze.evaluate_uvpt`、`analyze.domain`

## 流程

### What（描述选中的物体）

```text
What
  选物体（可以先选），回车
  → 打开一个可以复制文字的窗口，每个物体一段：
      Polysurface (closed solid), layer "Default", name "门-01"
        Valid.
        6 faces, 12 edges, 8 vertices
        Face 1: plane, 10 × 10 mm, untrimmed
        Face 2: ...
        Bounding box: (0, 0, 0) to (10, 10, 10) mm
  → 曲线：类型（直线 / 圆弧 / 圆 / 多段线 / NURBS / 多重曲线）、阶数、控制点数、节点（均匀还是不均匀、有没有重复节点）、
    是否闭合、是否有理、长度、起点终点；多重曲线逐段写
  → 曲面：类型（平面 / 圆柱 / 球 / 旋转 / NURBS …）、U/V 阶数和控制点数、是否修剪、哪个方向闭合
  → 网格：顶点数、面数（三角形、四边形各几个）、有没有法线、是否封闭
  → 点、文字、尺寸、填充：位置和主要内容
  窗口里有 “Copy” 按钮，复制全部
```

### EvaluatePt（一个点的坐标）

```text
EvaluatePt
  点一个点（可以用物体捕捉）
  → 命令行：“World: 12.500, 3.000, 0.000   CPlane: 12.500, 3.000, 0.000”
  命令行选项 Format=Decimal（Decimal / Fraction 不做，见第 3 节）
  一次一个点，结束
```

### EvaluateUVPt（曲面上一点的 (u, v)）

```text
EvaluateUVPt
  点一张曲面（或多重曲面的面）上的一点
  → 命令行：“u = 0.3125  v = 0.5000  (normalized: 0.31, 0.50)   Point: 12.5, 3.0, 4.2”
  一次一个点，结束
```
