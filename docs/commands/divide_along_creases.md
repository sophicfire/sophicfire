# DivideAlongCreases（把曲面在折痕处分成几个面）

> 内部 ID：`surface.divide_along_creases`、`surface.divide_along_creases.split_at_tangents`
> 入口：Surface Tools 标签和左侧栏的 Divide surface along creases 按钮（布局原有的位置，右键是 SplitAtTangents=Yes）；命令行 `DivideAlongCreases`

## 流程

```text
DivideAlongCreases
  选曲面或多重曲面（可以先选）  SplitAtTangents=No
  回车
  → 每张面在折痕处分开，原物体换成分好的多重曲面（连着），选中
    命令行：“Divided 1 surface into 3 faces along 2 creases.”
```

| 情况 | 行为 |
|---|---|
| 什么算折痕 | 曲面沿某一条 u 或 v 参数线，两侧的切平面不一样（夹角超过文档的角度公差）：曲面在那里“折了一下”。只看曲面自己的分段处（控制点的结构决定了折痕只会出现在这些地方），沿那条线取若干点比较两侧法线，有一处超过角度公差就算 |
| SplitAtTangents=Yes | 两侧相切、但弯曲程度突然变的接缝也分开（一段直线接一段圆弧那种）；No 时这些接缝不动 |
| 分在哪 | 整条参数线，在面的修剪范围之内的那几段；修剪掉的部分不管 |
| 结果 | 单一曲面：变成几个面连成的多重曲面；多重曲面：其中有折痕的面各自分开，仍是一个多重曲面。原物体在原地被替换（图层、颜色、名字不变），选中 |
| 没有折痕 | “No creases found.”，物体不变；SplitAtTangents=No 而有相切接缝时加一句 “N smooth seams where the bending changes were left as they are (SplitAtTangents=Yes divides there too).” |
| 闭合的面在接缝处折 | 接缝本来就是边，不算 |
| 网格、曲线、细分物体 | 不选；先选好的里面有这些，跳过不说 |
| 撤销 | 一步 |
| 右键 | 直接用 SplitAtTangents=Yes 做一次，不改左键记住的设置 |
