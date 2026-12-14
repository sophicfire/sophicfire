# Plane（矩形平面曲面）

> 内部 ID：`surface.plane`、`surface.plane.3_point`、`surface.plane.vertical`
> 入口：左侧栏 Surface 弹出工具栏的 Plane 按钮（它的子工具栏里有 3Point、Vertical）；命令行 `Plane`

## 流程

```text
Plane
  第一个角（选项：Center、3Point、Vertical）
  对角，或长度（输入数字时再问宽度）
    → 预览：矩形跟着光标变，状态栏显示“长 × 宽”
  生成平面，命令结束
```

| 情况 | 行为 |
|---|---|
| 默认 | 平放在当前视口的构造平面里，边平行于构造平面的 x、y 轴 |
| Center | 第一个点是中心，输入的长和宽是整块的长和宽 |
| 3Point | 先定一条边（可以斜），再定宽度 |
| Vertical | 立在构造平面上（和 Rectangle、Box 底面的 Vertical 相同） |
| 长或宽为 0 | 拒绝，继续等 |
| 结果 | 一张没有修剪的平面（一个面、四条边、四个控制点）；法线朝构造平面的 z 方向；Vertical 和 3Point 时按右手定则 |
| 放置 | 当前图层；生成后被选中 |
| Esc | 取消，不生成对象 |
| 撤销 | 一步撤销 |
