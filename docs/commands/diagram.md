# Diagram（从真实模型出建筑图解）

> 内部 ID：`drafting.diagram`
> 入口：Drafting 标签上 Make2D 旁边的 Diagram 按钮；Drafting 菜单最后一项；命令行 `Diagram`

## 用法

```text
Diagram                                    打开预览窗口（有选中的物体就画选中的；没有就看分镜里有没有建好的帧，再看有没有 Diagram 图层；再没有就画全部显示的物体）
Diagram Source=Example                     用图解语法自己的“六步”示例
Diagram Source=Layers View=Section         按 Diagram 图层出一组，剖面
Diagram Source=Selection Export=/路径/图.svg   不开窗口，直接写文件（.svg / .pdf / .png）
```

| 选项 | 取值 | 说明 |
|---|---|---|
| Source | Selection / Layers / All / Example / CurvedExample / Storyboard | 画什么：选中的物体一格；Diagram 图层每个子图层一格；全部显示的物体一格；两个内置示例；分镜里建好的每一帧一格（41C，见第 9 节） |
| View | Axon（默认）/ Plan / Section / Viewport | 轴测（默认 30° 等轴，从东南看，和 skill 的投影一样）；平面；剖面（模型里有显示着的剖切平面 ClippingPlane 就用它，保留它法线背面那一侧，和视口里一样；没有就过主体中心、从南往北看）；当前视口的方向 |
| Export | 文件路径 | 按扩展名写 SVG、PDF 或两倍 PNG，命令行报告检查结果 |

**预览窗口：** 上面选“画什么”“视图”“样式”，一格时可以填标题（“EXTRUDE  挤出”）和一句说明；中间是和导出一模一样的图；下面是检查结果和三个导出按钮（SVG、PDF、PNG 2x）。

**一组图（分步图）：** 建一个顶层图层叫 `Diagram`，每一步一个子图层，子图层的名字就是标题（例如 `EXTRUDE  挤出`），按图层表的顺序排。放在 `Diagram` 图层本身的物体（周边环境、地块线）每一格都画。说明文字存在文档文本 `Diagram.Caption.<子图层名>` 里。41C 以后会改成直接从分镜来。
