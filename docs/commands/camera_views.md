# 相机与视图（Camera、LensLength、PlaceCameraAndTarget、Turntable、WalkAbout、两点透视、联动视口等）

> 内部 ID：`view.camera`、`view.lens_length`、`view.setlenslength`、`view.zoom_lens`、`view.place_camera_and_target`、`view.place_target`、`view.tilt_view`、`view.turntable`、`view.walk_about`、`view.dolly_zoom`、`view.orient_camera_to_srf`、`view.set2_point_perspective`、`view.perspective_angle`、`view.move_target_to_objects`、`view.synchronize_views`、`view.linked_viewports`、`view.togglelinkedviews`、`view.lock_viewport`
> 入口：View 菜单；Set View 工具栏；视口标题菜单；命令行

## 流程

```text
Camera                打开 / 关闭“相机”显示：在其它视口里画出透视视口的相机、目标点和视锥，可拖动它们改视角
LensLength / Setlenslength   输入焦距（35mm 相机等效，默认 50）→ 当前透视视口改焦距，构图中心不变
ZoomLens              拖动 → 改焦距（相机位置不变，像变焦镜头）
DollyZoom             拖动 → 焦距和相机距离一起变，目标处物体大小不变（透视感变化）
PerspectiveAngle      输入视角（度）→ 改焦距的另一种说法
PlaceCameraAndTarget  点相机位置，再点目标点 → 透视视口看过去
PlaceTarget           点目标点 → 相机不动，转向它
MoveTargetToObjects   选物体 → 目标点移到它们中心（转视角绕着它转）
TiltView              输入角度 → 绕视线方向转（画面倾斜）
Set2-PointPerspective 开 / 关：相机保持水平，竖直线在画面里保持竖直
OrientCameraToSrf     点曲面上一点 → 相机沿该点法线看过去
Turntable             当前视口绕目标点自动转一圈（演示用），Esc 停
WalkAbout             方向键 / WASD 在透视视口里走动，鼠标转头，Esc 结束
SynchronizeViews      选一个视口为准 → 其它平行视口的缩放和中心与它对齐
LinkedViewports / Togglelinkedviews   开关：平行视口联动（平移缩放一起）
LockViewport          锁定当前视口：不能转、平移、缩放（防止碰乱定好的视角），标题上显示锁
```

| 情况 | 行为 |
|---|---|
| 撤销 | 都算视图改变，用 Undo View Change |
| 存盘 | 焦距、两点透视、锁定都随视口存进文件；命名视图（NamedView）也记住焦距 |
| AI 控制 | 控制通道的 `view` 请求可读写焦距和相机（为出图） |
