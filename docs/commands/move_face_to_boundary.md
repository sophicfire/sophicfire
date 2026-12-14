# MoveFace ToBoundary（把面移到一个边界面上，物体跟着变）

> 内部 ID：`solid.move_face.to_boundary`、`MoveFace`、`ToBoundary`
> 入口：顶部 Solid Tools 标签 MoveFace 按钮下面那个“Move”按钮（MoveFace ToBoundary）；左边工具栏里布局原有的位置；命令行

## 流程

```text
MoveFace ToBoundary（按钮）
  在实体上点要移动的面（可以点几个，同一个实体，再点一次取消），回车
  选边界：一个曲面、多重曲面或实体
  → 面移到边界上：边界在面外面，物体长过去；在里面，物体缩回来
    原来的面换成边界的那一部分，侧面跟着延长或缩短
```

| 情况 | 行为 |
|---|---|
| 边界在面外面 | 物体长出去，碰到边界为止 |
| 边界在物体里面 | 物体缩到边界为止 |
| 边界没有完全挡住面 | 不做，提示 |
| 撤销 | 一步撤销 |
