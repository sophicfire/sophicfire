# 笼形变形（Cage、CageEdit、ReleaseFromCage、SelCaptives、ExtractOriginalCaptives）

> 内部 ID：`transform.cage`、`transform.cage_edit`、`transform.release_from_cage`、`transform.sel_captives`、`transform.extract_original_captives`
> 入口：Transform > Cage Editing；Cage 工具栏；命令行

## 流程

```text
Cage               选一个或几个物体（“被控物”），回车
                   选项 BoundingBox=World|CPlane；X/Y/Z 方向点数 <4>、阶数 <3>
                   → 一个包住它们的方框笼子（一个控制物体），笼子的控制点自动显示
CageEdit           选被控物，回车；再选一个已有的控制物体（笼子、曲线或曲面）
                   → 把物体挂到那个控制物体上（曲线做控制物体时：沿曲线弯）
（编辑）            拖笼子的控制点、对笼子用 Move/Scale/Rotate → 被控物实时跟着变
ReleaseFromCage    选被控物 → 解除关系，保持当前形状
SelCaptives        选控制物体 → 选中它控制的所有物体
ExtractOriginalCaptives  选被控物 → 复制出它变形前的样子
```

| 情况 | 行为 |
|---|---|
| 变形方式 | 被控物的每个控制点（网格的每个顶点）按它在笼子里的位置随笼子移动；曲面变形后是同样阶数的曲面 |
| 保持精度 | 选项 Preserve=Yes：曲面先加密控制点再变形，形状更准（物体会变重）；默认 No |
| 实时 | 拖动时预览，松手后提交 |
| 删除笼子 | 被控物保持当前形状，关系解除 |
| 撤销 | 每次拖动一步 |
