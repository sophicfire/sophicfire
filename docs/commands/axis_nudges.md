# 沿轴挪动和压扁/拉长（Move X+/X-…、Compress/Expand along…、StepSize）

> 内部 ID：`transform.move_x`、`move_x_`、`move_y`、`move_y_`、`move_z`、`move_z_`、`transform.move_world_x`、`move_world_z_`、`transform.compressalong_x`、`_y`、`_z`、`compressalong_world_x`、`_y`、`_z`、`expandalong_x`、`expandalong_world_z`、`view.step_size`
> 入口：Transform 和 Organic 工具栏（左键是沿构造平面的轴，右键是沿世界的轴）；命令行

## 流程

```text
选物体或控制点 → 点 Move X+        沿构造平面 X 正向挪一个步长（右键：沿世界 X）
               → 点 Compress along Z  以所选的包围盒中心为基点，沿 Z 缩成 1/(1+比例步长)
               → 点 Expand along Z    沿 Z 放大 (1+比例步长) 倍
没选东西时点 → 提示先选，命令结束（不进入选择）
StepSize       → 距离步长 <1>  比例步长 <10%>
```

| 情况 | 行为 |
|---|---|
| 对象 | 物体（曲线、曲面、多重曲面、网格、点、注释）或选中的控制点 / 网格顶点；有控制点选中时只动控制点 |
| 构造平面 / 世界 | 左键用当前视口构造平面的轴，右键用世界轴（按钮上已有的分法） |
| 压扁 / 拉长基点 | 所选东西包围盒的中心（按所用轴系算）；控制点时是选中点的中心 |
| 步长 | 距离默认 1 个单位，比例默认 10%；记在这台 Mac 上 |
| 撤销 | 每点一次一步 |
| 历史 | 命令历史写一行：“Moved 3 objects 1 mm along CPlane X”这类 |
