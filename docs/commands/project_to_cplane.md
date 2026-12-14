# ProjectToCPlane（把物体压平到构造平面上）

> 内部 ID：`transform.project_to_cplane`
> 入口：顶部 Transform 标签的按钮；左边工具栏 Transform 弹出栏里布局原有的位置；Transform 菜单；命令行

## 流程

```text
ProjectToCPlane
  选物体（可以先选），回车
    命令行选项：DeleteInput=Yes（No：留着原物体，压平的是新的一份）
  → 压平到当前视口的构造平面上
```

| 物体 | 压平以后 |
|---|---|
| 点 | 落到构造平面上（沿构造平面的法向） |
| 直线、多段线、圆、弧、自由曲线 | 变成构造平面里的曲线：竖着的圆压成一条线段，斜的圆压成椭圆 |
| 文字、尺寸、文字点、填充 | 落到构造平面上 |
| 网格 | 压成平的网格 |
| 曲面、多重曲面、实体 | **不压**，提示用 Make2D 取轮廓（压平的面没有厚度、会叠在一起，没有用处） |
| 一条竖直的线（压平后只剩一个点） | 不做，提示几条“压成了一个点” |

- **方向：** 沿构造平面的法向（不是沿视线）。在 Top 视口就是把 z 变成 0；在斜的构造平面上就是压到那个斜面上。
- **选中：** 压平以后的物体选中。
- **撤销：** 一步撤销。
- **命令行：** 例如 “5 objects projected to the construction plane. 1 surface skipped: use Make2D for its outline.”
