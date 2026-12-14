# Sketch 的群组、组件、选择方式、上色

> 内部 ID：`SketchMakeGroup`、`SketchMakeComponent`、`SketchExplode`、`SketchEditGroup`、`SketchPaint`
> 入口：顶部 Sketch 菜单；Sketch 工具栏；右键菜单

## 流程

```text
选择（Sketch 物体上）：单击 → 一个面或一条边；双击 → 面加它四周的边（双击边 → 边加两侧的面）；三击 → 连着的全部
SketchMakeGroup      选中的面和边 → 成一个群组（不再和外面粘）；双击群组进去编辑，外面变淡；点外面或 Esc 出来
SketchMakeComponent  同上，成组件（用 Sophicfire 的块）：复制出来的几个是同一个，进去改一个全都变
SketchExplode        群组 / 组件打散回普通的面和边（会和周围粘上）
```

| 情况 | 行为 |
|---|---|
| 颜色存文件 | 每个面的颜色存成面颜色（Rhino 打开多重曲面能看到） |
| 显示 | Sketch 显示模式下面用自己的颜色；其他模式照常 |
| 撤销 | 每步一次 |
