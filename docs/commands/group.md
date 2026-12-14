# Group / Ungroup（编组）

> 内部 ID：`edit.group`、`edit.ungroup`、`edit.ungroup_all`、`edit.add_to_group`、`edit.remove_from_group`、`edit.set_group_name`、`edit.sel_group`
> 入口：主侧栏 Group 按钮（左键 Group，右下角三角打开 Grouping 子工具栏）和它下面的 Ungroup 按钮（右键 UngroupAll）；Edit 菜单 Groups 子菜单；Edit > Select Objects > By Group Name；命令行

## 流程和规则

```text
Group           选择物体（可先选），回车 → 编成一组，提示组名（自动起名 Group01、Group02…）
Ungroup         选择物体（可先选），回车 → 解开它们最外一层的组
UngroupAll      选择物体（可先选），回车 → 解开它们所在的全部组（一层不留）
AddToGroup      选择要加入的物体 → 再点一个已有组里的物体 → 加入那个组
RemoveFromGroup 选择物体 → 从它们所在的组里拿出来（组里少于 2 个物体时，这个组自动解散）
SetGroupName    选择一个组 → 输入新组名
SelGroup        输入组名（或从列表里选）→ 选中这一组
```

| 情况 | 行为 |
|---|---|
| 点选 | 点到组里任意一个物体，整组都被选中；Shift 加选、Cmd 减选也是整组 |
| 框选 | 框到组里任意一个物体（窗选要整个在框里），整组都选中 |
| 只想动组里的一个物体 | 按住 Cmd + Shift 点：只选那一个，不管它的组 |
| 组中组 | 可以：把已经编组的物体再和别的物体编组，就是一个更大的组；点选时选中最外一层；Ungroup 一次只拆最外一层 |
| 复制（Copy、Array、Option 拖 Gumball） | 复制出来的物体自成新组，结构和原来的一样，和原来的组互不相干 |
| 删除 | 组里的物体删掉后，组里少于 2 个物体时这个组自动解散 |
| 隐藏、锁定 | 按物体各自的状态；隐藏或锁定的组员不会被整组选中带出来 |
| Join、Boolean 等 | 生成的新物体不在任何组里（参与的原物体照常处理） |
| 文件 | 保存成 3dm 的组（组名一起存）；打开别的 3dm 时读出它的组；Rhino 8 打开后编组一致 |
| 撤销 | 每个命令一步撤销（编组、解组、改组名都能撤销） |
