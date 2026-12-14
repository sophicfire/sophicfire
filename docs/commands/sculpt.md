# 雕刻（Sculpt 模式：笔刷、遮罩、对称；网格、SubD、曲面都能用）

> 内部 ID：`sculpt.sculpt`、`sculpt.mask_clear`、`sculpt.mask_invert`、`sculpt.mask_by_cavity`、`sculpt.subdivide_patch`
> 命令：`Sculpt`、`MaskClear`、`MaskInvert`、`MaskByCavity`、`SculptSubdividePatch`
> 入口：新的 “Sculpt” 工具栏标签；SubD 菜单 → Sculpt；Mesh 菜单 → Sculpt；命令行

## 流程

```text
Sculpt   选一个或多个网格 / SubD / 曲面 / 多重曲面 → 进雕刻模式（右侧出笔刷面板，命令行显示当前笔刷）
           笔刷（数字键 1–0、字母快捷键）：
             Standard 推   沿平均法线推出 / 按住 Alt 压进
             Inflate 鼓    每个点沿自己的法线鼓
             Crease 刻     刻一道窄槽（边缘收紧）
             Flatten 平    压到一个平面
             Move 拽       抓住一块拖（离开物体轮廓也能继续拖：锁在开始时的深度）
             Smooth 抹     拉普拉斯平滑；任何笔刷按住 Shift 临时变成抹
             Pinch 夹      往笔刷中心收
             SnakeHook 钩  拉出角、触手
             Twist 旋      绕法线转
             Mask 罩       画遮罩；被遮的地方别的笔刷不动（显示成暗色）
                 对称 X/Y/Z（默认 X，按工作平面或世界）、LazyMouse（笔尖跟在光标后面，画顺滑的线）、
                 笔画间距（半径的 15%）
           Enter / Esc 退出；每一笔一步撤销
MaskClear / MaskInvert   清除 / 反转遮罩
MaskByCavity             按凹凸自动遮罩（凹进去的地方遮上），雕刻时保护细节
SculptSubdividePatch     在笔刷范围里加密（网格：边长大于目标的边切开；SubD：局部细分面），细节不够的地方用
```

| 情况 | 行为 |
|---|---|
| 网格 | 笔刷动顶点；需要更多细节就 SculptSubdividePatch 或先 Remesh（`remesh_retopo.md`） |
| SubD | 笔刷动**控制点**（结果仍是光滑的 SubD，可以接着用 SubD 命令编辑）；控制点稀的地方先 Subdivide / SculptSubdividePatch；显示和笔刷都按极限面算 |
| NURBS 曲面、多重曲面 | 笔刷动**控制点**（类似 SoftEditSrf，但用笔刷）；多重曲面先问是否炸开或保持接缝（接缝处的控制点一起动，不开缝） |
| 很密的网格（百万面） | 用 BVH 找笔刷下的点，只重算碰到的法线；一笔一帧不超过 16 ms 为目标 |
| 撤销 | 每一笔一步，只存这一笔动过的点（不存整个网格） |
