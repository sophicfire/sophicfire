# 体素建模（Voxel 物体：放、删、涂色、挖空、填实；图片生成体素；转网格、SubD）

> 内部 ID：`voxel.voxel_edit`、`voxel.voxel_from_image`、`voxel.voxel_from_objects`、`voxel.voxel_hollow`、`voxel.voxel_fill`、`voxel.voxel_to_mesh`
> 命令：`VoxelEdit`、`VoxelFromImage`、`VoxelFromObjects`、`VoxelHollow`、`VoxelFill`、`VoxelToMesh`
> 入口：新的 “Voxel” 工具栏标签；Mesh 菜单 → Voxel；命令行

## 流程

```text
VoxelEdit        新建或选一个体素物体 → 编辑模式：
                   Place（点在面上贴一块；Shift 拖连续放）、Remove（右键单击也删）、Paint（涂色）、
                   Box（拉一个框，一次放 / 删 / 涂一整块）、Move（选一片，按格拖动）
                   调色板：从图片取的颜色 + 自己加的颜色；CellSize=1（文件单位）；GridSize=24（底板）
                   Enter / Esc 退出；每一下一步撤销
VoxelFromImage   选一张图片 → Resolution=40（长边格数）、Thickness=10、Colors=12、
                   Shape=Round|Relief|Flat（Round：边缘薄中间厚的枕头形；Relief：按亮度定厚；Flat：等厚）、
                   Centered=Yes（厚度两边对称）→ 一个带颜色的体素物体
VoxelFromObjects 选网格 / SubD / 曲面 / 多重曲面 → CellSize → 实心体素化（里外按环绕数判断），颜色取物体的显示颜色
VoxelHollow      挖空：六面都被包住的格子删掉（只留外壳）
VoxelFill        填实：从外面填不到的空格子都填上当前颜色
VoxelToMesh      Style=Blocky|Smooth：
                   Smooth：等值面（Marching Cubes）+ 平滑，出圆润的网格；Output=Mesh|SubD
```

| 情况 | 行为 |
|---|---|
| 显示 | 一个物体一次画完（实例化），不是每块一个物体；10 万块也能顺畅转视图 |
| 颜色 | 每块一个颜色；转网格时按颜色分成几个物体，或放进 “Voxel::<颜色>” 图层 |
| 撤销 | 每一下（一次点击或一次拖动）一步，挖空、填实各一步 |
