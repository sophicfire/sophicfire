# 撤销、粘贴、重画和其他编辑补充（UndoMultiple、RedoMultiple、UndoSelected、ClearUndo、InvertAndLock、PasteChangeToCurrentLayer、SaveGeometryOnly、SetRedrawOff/On、ClearAllMeshes、DragMode、EditPtOn、Weight、RemovePerFaceColors、SelFacesToBoundary、HBar）

> 内部 ID：`edit.undo_multiple`、`edit.redo_multiple`、`view.undo_selected`、`view.clear_undo`、`view.invertand_lock`、`view.paste_change_to_current_layer`、`view.savegeometryonly`、`view.set_redraw_off`、`view.set_redraw_on`、`view.clear_all_meshes`、`edit.drag_mode`、`edit.edit_pt_on`、`edit.weight`、`edit.remove_per_face_colors`、`edit.sel_faces_to_boundary`、`edit.hbar`
> 入口：Edit 菜单；命令行

## 流程

```text
UndoMultiple / RedoMultiple  输入步数 N → 撤销 / 重做 N 步（一个列表里点选也行）
UndoSelected       选物体 → 撤销最近一次改了它的操作，只对它（别的物体不动）
ClearUndo          清空撤销记录（先确认）
InvertAndLock      选中的之外全部锁定（和 Invert 后 Lock 一样）
PasteChangeToCurrentLayer  粘贴，物体都放到当前图层
SaveGeometryOnly   另存只含几何和图层的 3dm（不含视图、页、设置）
SetRedrawOff / SetRedrawOn  暂停 / 恢复视图重画（宏里用）；Off 时状态栏提示
ClearAllMeshes     清掉所有显示网格（下次画时重新生成）
DragMode           拖动方向：CPlane | World | View | UVN | ControlPolygon（拖控制点时）
EditPtOn           显示曲线的编辑点（曲线上的点），拖它们改曲线
Weight             选控制点 → 输入权重（0.01–100），曲线 / 曲面变成有理的
RemovePerFaceColors  去掉网格、多重曲面每个面的单独颜色
SelFacesToBoundary  选一个子物体面 → 一直扩到碰到边界（折边或开放边）为止
HBar               选控制点 → 一个把手：沿曲线切线方向拖动，保持形状（混合编辑）
```

| 情况 | 行为 |
|---|---|
| UndoSelected 找不到改过它的步骤 | 说明，不做 |
| SetRedrawOff 后命令结束 | 自动恢复（防止忘了开） |
| 撤销 | Weight、PasteChange、InvertAndLock、RemovePerFaceColors 各一步 |
