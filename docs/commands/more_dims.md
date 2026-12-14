# 更多标注（DimRotated、DimOrdinate、DimCurveLength、DimArea、Centermark、DimRecenterText）

> 内部 ID：`drafting.dim_rotated`、`drafting.dim_ordinate`、`drafting.dim_curve_length`、`drafting.dim_area`、`drafting.centermark`、`drafting.dim_recenter_text`
> 入口：Drafting > Other Annotations、Recenter Dimension Text；Dimension、Drafting 工具栏；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| DimRotated | 先给标注线的角度（点两点或输入角度），再点两点和标注线的位置：量的是两点沿这个方向的距离 |
| DimOrdinate | 点要标的点，再点标注的位置（往横拉标 X，往竖拉标 Y；选项 XDatum / YDatum 强制）；基准是构造平面原点，选项 Base 另点基准 |
| DimCurveLength | 选曲线，点位置：沿曲线的长度，标注线平行于曲线（偏一段距离） |
| DimArea | 选闭合曲线或曲面，点引线的落点和文字位置：面积（单位²） |
| Centermark | 选圆或圆弧：圆心画十字（大小按样式），可选延长线到圆外 |
| DimRecenterText | 选标注：文字回到默认的中间位置 |

| 情况 | 行为 |
|---|---|
| 存文件 | 用 openNURBS 的标注类型写进 3dm（Ordinate、Radial 等 Rhino 有对应类型的直接对应；CurveLength、Area 用带文字的引线或对齐标注加文字覆盖，Rhino 读出来是对的数值） |
| 撤销 | 一步 |
