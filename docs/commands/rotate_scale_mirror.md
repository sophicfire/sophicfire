# 命令卡：Rotate、Scale、Mirror

> 内部 ID：`transform.rotate`、`transform.rotate3_d`、`transform.scale`、`transform.scale2_d`、`transform.mirror`
> 入口：左侧栏第 14 行右列（Rotate，右键 Rotate3D）、第 15 行左列（Scale，右键 Scale2D）；Transform 标签第 5、6、7 个按钮；Transform 菜单

## 共同规则

- **选对象：** 已选中就直接用，否则先提示选择对象，回车结束。
- **取点：** 都可以点击（带捕捉）或键盘输入，和 Line、Move 一样。
- **预览：** 等最后一个输入时，被选对象按当前光标位置变换后，用虚线预览。
- **Copy 选项：** 每个命令都有 `Copy=No/Yes`。Yes 时保留原对象、生成变换后的副本，结束后选中副本；No 时直接修改原对象，对象保持选中。Rotate、Rotate3D、Scale、Scale2D 在 Copy=Yes 时会一直复制，见第 14 节。
- **撤销：** 一次命令是一步。
- **Esc：** 取消，对象不变。
