# 渲染菜单剩下的四个（RenderMeshProperties、ShowSafeFrame、TextProperties、RenderSettings）

> 内部 ID：`mesh.render_mesh_properties`、`render.show_safe_frame`、`render.text_properties`、`view.render_settings`
> 命令：`RenderMeshProperties`、`ShowSafeFrame`、`TextProperties`、`RenderSettings`
> 入口：Mesh 菜单（Render Mesh Properties...）；Render 菜单（Show Safe Frame；Panels → Textures）；Render Tools 工具栏（Render Settings）；命令行

## 流程

```text
ShowSafeFrame                 开 / 关安全框（不带参数就是切换），整个文件一个设置，所有视图一起
  -ShowSafeFrame On|Off|Toggle Width=1920 Height=1080 Aspect=16:9 PerspectiveOnly=Yes|No
                              Width / Height：出图像素；Aspect：按比例改高度（1:1、4:3、3:2、16:9、9:16、2:1 …）
视图里                        框内照常；框外盖一层半透明灰；框左上角写“1920 × 1080”
ViewCaptureToFile / Clipboard 安全框开着时：默认宽高就是安全框的；图正好是框里那一块（宽高比例不同时整个框放得下，多出来的在长边两侧）

RenderMeshProperties          选物件 → 选项：Mesh=UseDocument|Coarse|Smooth|Custom
                              Custom 时：MaxAngle=10 MaxDistance=0 MaxEdge=0 MinEdge=0（0：不限 / 按物件大小）
                              → Enter，选中物件的显示网格按它重做
Properties 面板               多一行“显示网格”：跟文件 / 粗糙 / 平滑 / 自定义

TextProperties、RenderSettings   不做（skip）：执行时命令行说明原因
```

| 情况 | 行为 |
|---|---|
| 安全框的设置存在哪 | 3dm 的渲染设置里本来就有安全框（开关、只在透视视图）和图像尺寸，存在那里，Rhino 打开看到一样的框 |
| 改安全框 | 进撤销（一步），文件标为已修改 |
| 视图比框的比例宽 / 窄 | 框是视图里放得下的最大的那个该比例的矩形，居中 |
| 安全框“只在透视视图” | Top / Front / Right 不画框，截图也照原来的做法 |
| 物件自己的显示网格 | 存进物件属性里的“自定义渲染网格”（openNURBS 本来就有），Rhino 读到同样的设置；改了进撤销 |
| 网格物件、SubD | 它们的显示网格本来就是自己的，不受这个设置影响（命令行说明） |
