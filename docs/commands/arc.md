# 命令卡：Arc

> 内部 ID：`curve.arc`、`curve.arc.center_start_angle`、`curve.arc.start_end_point`、`curve.arc.start_point_end`、`curve.arc.start_end_direction`、`curve.arc.start_end_radius`
> 入口：左侧栏 Arc 按钮（在 Ellipse 后面，右下角三角是 Arc 子工具栏）；Curve > Arc 子菜单

## 流程

### 2.1 默认：圆心、起点、角度

```text
Arc
  圆心（选项：3Point、StartEnd）
  起点（定下半径和起始方向）
  终点或角度
    → 预览：圆弧跟着光标转；圆心到起点、圆心到光标两条参考线；状态栏显示扫过的角度
  点一下，或输入角度：生成圆弧，命令结束
```

| 情况 | 行为 |
|---|---|
| 输入数字 | 角度（度），逆时针为正，和 Rotate 一致 |
| 光标绕圆心转 | 圆弧跟着光标连续扫过去，可以超过 180°；往回转就变短，越过起点就换方向 |
| 角度为 0 或 360 的整数倍 | 拒绝，继续等（整圆请用 Circle） |
| 圆弧所在的平面 | 当前视口的构造平面，过圆心 |
| Esc | 取消，不生成对象 |

### 2.2 3Point：起点、圆上一点、终点

```text
起点 → 圆弧经过的一点 → 终点（预览：过这三点的圆弧）
```

三点共线时拒绝最后一点。平面由三点决定，不一定是构造平面。

### 2.3 StartEnd：起点、终点，再定弯曲

```text
起点 → 终点 → 圆弧上一点（选项：Direction、Radius）
```

| 第三步 | 行为 |
|---|---|
| 点一下（默认） | 圆弧从起点经过这一点到终点 |
| `Direction` | 改为给起点处的切线方向：再点一点，从起点指向它的方向就是圆弧出发的方向 |
| `Radius` | 改为输入半径：半径至少是起点到终点距离的一半。输入后再点一下定弯向哪一侧（预览跟着光标），取较短的那段 |

菜单 Curve > Arc 里的几项直接进入对应画法：“Center, Start, Angle” 是默认；“Start, Point, End” 是 3Point；“Start, End, Point”“Start, End, Direction”“Start, End, Radius” 是 StartEnd 的三种第三步。

## 捕捉

圆弧是开曲线，所以比整圆多了 End 和 Mid：

| 捕捉 | 吸附到 |
|---|---|
| End | 圆弧两端 |
| Mid | 圆弧中点（按弧长） |
| Cen | 圆心 |
| Quad | 落在圆弧范围内的象限点；不在弧上的不出现 |
| Tan、Perp、Near | 只取落在圆弧范围内的点 |
| Int | 圆弧和直线、圆、圆弧的交点，只取在弧上的 |
