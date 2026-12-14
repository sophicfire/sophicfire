# 接入 OCCT 做布尔和倒角（让实体的 Boolean、FilletEdge、ChamferEdge 在难的情况下也靠得住）

> 内部 ID：`solid.boolean_union`、`solid.boolean_difference`、`solid.boolean_intersection`、`solid.boolean_split`、`solid.boolean_two_objects`、`solid.fillet_edge`、`solid.chamfer_edge`、`solid.blend_edge`、`solid.shell`、`Kernel=Auto|Sophicfire|OCCT`
> 入口：原来的命令不变；Settings → Modeling → 实体内核

## 流程

```text
第二步  转换：ON_Brep → TopoDS_Shape（面、边、环、容差）和反过来；转过去再转回来几何不变
第三步  接入：Boolean 系列、FilletEdge / ChamferEdge / BlendEdge、Shell 走 OCCT；失败或结果不对（不是封闭实体、面丢了）时自动退回现在的算法，并在命令行说明
第四步  打包：OCCT 的动态库放进 Sophicfire.app/Contents/Frameworks；附 OCCT 的许可证和源码下载说明
```

| 情况 | 行为 |
|---|---|
| Kernel=Auto（默认） | 先 OCCT，失败再用现在的算法；命令行说用的是哪个 |
| Kernel=Sophicfire / OCCT | 只用那一个（对比、排查问题时用） |
| OCCT 也失败 | 和现在一样提示失败的原因，物体不动 |
| 撤销 | 和原命令一样一步 |
| 文件 | 结果还是普通的 ON_Brep，存进 3dm，Rhino 照样读 |
