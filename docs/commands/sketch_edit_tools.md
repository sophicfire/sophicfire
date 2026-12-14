# Sketch 编辑工具（橡皮擦、偏移、跟随、点对点移动、旋转、切开、开洞）

> 内部 ID：`SketchEraser`、`SketchOffset`、`SketchFollowMe`、`SketchMove`、`SketchRotate`、`SketchCut`、`SketchHole`
> 入口：顶部 Sketch 菜单；Sketch 工具栏；Sketch 模式下的单键

## 流程

```text
SketchEraser   按住拖过要删的线（扫过的变色）→ 松手删掉；按删线规则合面 / 删面
               Shift：只把线藏起来（面不合，线不画）；Ctrl：把线变“光滑”（看起来是一张面，推拉圆柱的侧面就是这种线）
SketchOffset   点一个面（或一串边）→ 移鼠标或打距离 → 面里多一圈边（窗框、台阶边）
SketchFollowMe 点截面（一个面）→ 选路径（一串边，或一个面的边界）→ 截面沿路径扫出（转角处斜接）
SketchMove     点一个基点（吸附只取选中的东西上的点）→ 点目标点（吸附所有东西）→ 一路实时预览；Esc 回原位；Ctrl 复制
               只移一条边或一个点：和它相连的面跟着变形（还是平的才行，不平就自动折开）
SketchRotate   点圆心（量角器贴在光标下的面上）→ 点起始方向 → 转到目标；15° 一格，打数字精确
SketchCut      点一个面 → 移鼠标：切的方向自动选（离哪条边远就沿哪个方向），半透明剖面实时显示 → 点一下切成两个物体
SketchHole     点一个面 → 画矩形 → 移鼠标定深度：靠近厚度时吸住“打穿”；往外移就是凸出
```

| 情况 | 行为 |
|---|---|
| 洞事后再改 | 用 SketchPushPull 推洞的侧壁或底面就能改大小、深浅（洞就是普通的面） |
| 撤销 | 每个操作一步 |
