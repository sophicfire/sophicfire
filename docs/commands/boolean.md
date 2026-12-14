# 布尔运算（BooleanUnion、BooleanDifference、BooleanIntersection）与 Intersect

> 内部 ID：`solid.boolean_union`、`solid.boolean_difference`、`solid.boolean_intersection`、`curve.intersect`
> 入口：Solid 菜单 Union / Difference / Intersection；Solid Tools 标签里的三个按钮；Curve > Curve From Objects > Intersect；命令行

## 布尔运算

```text
BooleanDifference：选择被减的实体，回车；选择用来减的实体，回车
BooleanIntersection：选择第一组，回车；选择第二组，回车
```

| 情况 | 行为 |
|---|---|
| 输入 | 只接受封闭的实体（封闭的多重曲面）；有开放的就提示，不做 |
| 结果 | 一个（或几个，如果结果分成几块）封闭实体，法线朝外 |
| 原物体 | 删除（被结果代替） |
| 不相交 | Union：不变，提示；Difference：被减的不变；Intersection：没有结果，提示 |
| 共面的平面（例如两个盒子紧贴的一面） | 正确处理（两个盒子并成一个盒子，中间没有多余的面） |
| 撤销 | 一次命令是一步撤销 |
