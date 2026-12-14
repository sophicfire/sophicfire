# 更多显示模式和着色命令（Technical、Artistic、Rendered、物体单独的显示模式、Shade 系列、显示面板）

> 内部 ID：`view.technical`、`display.technicaldisplaymode`、`display.setallviewportsto_technicaldisplaymode`、`view.artistic`、`display.artisticdisplaymode`、`display.setallviewportsto_artisticdisplaymode`、`view.rendered`、`display.renderedviewportdisplaymode`、`display.setallviewportsto_rendereddisplaymode`、`view.raytraced`、`display.raytracedviewportdisplaymode`、`display.set_object_display_mode`、`view.shade`、`view.shade_selected`、`view.shadeallviewports`、`view.flat_shade`、`view.refresh_shade`、`display.toggledisplaypanel`、`view.display_options`、`window.display_properties`
> 入口：视图标题的下拉菜单；View 菜单 → Display；Display 标签；右侧 Display 面板；命令行

## 流程

```text
Technical          轮廓线（剪影）、折边、交线、边界线，白色面（不着色），隐藏线不画
Artistic           同 Technical 的线，画成铅笔笔触（略抖、浓淡），纸张底色
Rendered           物体颜色（或材料颜色）着色、阴影（Shadows 打开时）、平滑；不是渲染器，就是一种显示模式
Raytraced          不做：命令给提示“Sophicfire 不做渲染器，用 Rendered 显示模式或 AI 出图”
SetAllViewportsTo… 四个视图一起切到这种模式
SetObjectDisplayMode  选物体 → Mode=（各显示模式之一 | UseViewport）：只这些物体用这种模式画（在所有视图里）
Shade              按住时当前视图着色，松开回原模式（命令行：切换一次）
ShadeSelected      只把选中的物体临时着色
Shadeallviewports  所有视图临时着色
FlatShade          切换：着色时不用平滑法线（看得到网格面）
RefreshShade       重新生成显示网格（显示不对时）
Toggledisplaypanel / DisplayOptions / DisplayProperties   打开 / 关闭右侧的 Display 面板（当前视图的显示设置）
```

| 情况 | 行为 |
|---|---|
| 大模型 Technical | 轮廓线随视角更新，转动时可以先显示简化的，停下再算准 |
| 截图 / ViewCapture | 和屏幕上一样 |
| 撤销 | 不是撤销步骤（SetObjectDisplayMode 是，物体属性改了） |
