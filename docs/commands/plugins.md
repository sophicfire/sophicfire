# 用户自己装的插件（PlugInManager、Plugins 工具栏页和菜单、dnurbs_plugin.py）

> 内部 ID：`view.plug_in_manager`、`PlugInManager`
> 入口：Tools 菜单最后 “Plugin Manager”；插件加的命令在 **Plugins** 工具栏页和 **Plugins** 菜单里（有插件加了才出现）；命令行 `PlugInManager`、`-PlugInManager …`

## 流程

```text
PlugInManager（Tools > Plugin Manager）  一个窗口：
  每个装了的插件一行：勾（开 / 关）、名字、版本、级别（Read / Modeling / Full）、加了什么（几个命令、几种节点）
  展开：说明、作者、级别的意思、每个命令（图标、在 Plugins 页 / 菜单）、每种节点、要求的 Sophicfire 版本、文件夹；问题红字
  按钮：Install from Folder…  Install from Zip…  Remove（移到废纸篓）  Reload  Open Plugins Folder
        Node Packs…（打开 NodePluginList）  Close
  安装前问一次：名字、版本、作者、级别和它能做什么、加哪些命令；提醒“它的 Python 代码以你的权限运行，只装信得过的”
-PlugInManager List | Install <文件夹或 .zip> | Remove <id> | On <id> | Off <id> | Reload | Folder
                    宏和脚本用：不开窗口、不问（打这一行就是回答）
插件的命令（例：RandomPointsInBox）
  点 Plugins 页的按钮、Plugins 菜单的项，或在命令行打名字
  命令行：“Random Points in Box is running (Escape stops it)”；脚本问点、数、物体、文字时显示它的提示
  跑完是一步撤销（Undo RandomPointsInBox）；Escape 随时停，停了或脚本出错，它做的都不留
NodePluginList 里多一个按钮 “Plugin Manager…”；插件带的节点包叫 “Plugin: <插件名>”，跟着插件开关
```
