# 取消修剪（Untrim、UntrimHoles、UntrimAllHoles、UntrimBorder、UntrimAll）

> 内部 ID：`surface.untrim`、`surface.untrim.keep_trim_objects`、`surface.untrim_holes`、`solid.untrimallholes`、`surface.untrim_border`、`surface.untrim_all`
> 入口：Surface Tools 标签的 Untrim 按钮和它的子工具栏；Solid Tools 标签的 Delete hole 按钮（右键删所有洞）；Surface 菜单；命令行

## 各个命令

```text
Untrim
  点修剪边（可以连续点，回车结束）
    命令行选项：KeepTrimObjects=No（Yes：把去掉的修剪边复制成曲线留下）
  → 点到的是洞的边：这个洞补上；点到的是外边界：外边界恢复成原曲面的边（这个面上的洞保留）

UntrimHoles（Delete hole）
  点洞的边（可以连续点，回车结束）
  → 这个洞补上；点到的不是洞就提示

UntrimAllHoles（Delete hole 的右键）
  选曲面或多重曲面，回车 → 所有面上的洞都补上

UntrimBorder
  点曲面 → 只恢复外边界，洞保留

UntrimAll
  点曲面 → 外边界和洞都去掉，回到完整的原曲面
```

| 情况 | 行为 |
|---|---|
| 单个曲面 | 直接在原物体上改 |
| 多重曲面（实体）上的洞 | 洞补上，补的那一块和面合在一起；洞壁（比如圆孔的内壁）一起删掉，物体仍是一个封闭实体 |
| 多重曲面的外边界 | 外边界和别的面连着：这个面去掉修剪后会从多重曲面里分出来，成为单独的曲面；命令行说明，物体不再封闭 |
| 面本来就没有修剪 | 提示，不改 |
| 撤销 | 每个命令一步撤销 |
| 预览 | 移动光标时高亮光标下面会被去掉的那一圈边 |
