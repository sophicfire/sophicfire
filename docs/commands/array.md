# Array / ArrayPolar / ArrayLinear（阵列）

> 内部 ID：`transform.array`、`transform.array_polar`、`transform.array_linear`
> 入口：左侧栏 Array 按钮（右下角三角是 Array 子工具栏）；Transform 标签；Transform > Array 子菜单；命令行

## 流程

### Array（矩形阵列）

```text
Array
  选择对象（可先选），回车
  单元格或 X 方向间距：点两个点（拉出 X 间距），或点三个点拉出一个矩形（同时定 X、Y 间距），或输入数字
  Y 方向间距（还没定的话）
  Z 方向间距（Z 数量大于 1 时）
    → 预览所有副本；这时还能改数量和间距（选项），回车确认
  生成副本，命令结束
```

### ArrayPolar（环形阵列）

```text
ArrayPolar
  选择对象（可先选），回车
  阵列中心（点）
  填充角度 <360>，或点两个点量出角度
    → 预览；选项：Items（数量）、FillAngle（填充角度）、StepAngle（每份之间的角度）、Rotate（副本跟着转，默认是）
  回车确认，生成副本
```

### ArrayLinear（直线阵列）

```text
ArrayLinear
  选择对象（可先选），回车
  第一个参考点
  第二个参考点（两点的方向和距离就是每份之间的间距）
    → 预览跟着光标走
  生成副本，命令结束
  选项（数量和两个参考点的提示里都有，卡 39G3）：Twist=0  Scale=1  ScaleAlong=No
```

| 情况 | 行为 |
|---|---|
| 方向 | Array 的 X、Y、Z 和 ArrayPolar 的旋转轴用当前视口的构造平面（Top 里就是世界 X、Y、Z） |
| 数量 | 都包括原对象：数量 4 = 原来 1 个 + 新的 3 个；数量为 1 的方向不复制 |
| 结果 | 每个副本是独立的物体，图层和原对象相同；原对象不动 |
| 结束后选中 | 原对象和所有副本（方便马上 Group、Join 或再变换）|
| 可以阵列的东西 | 已有的所有物体：曲线、曲面、多重曲面、实体 |
| 数量 0 或间距、角度为 0 | 拒绝，继续等 |
| Esc | 取消，什么也不生成；一步撤销 |
