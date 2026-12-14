# 脚本、插件、界面导出、超链接、支持和教程（ScriptEditor、EditPythonScript、PlugIns、PlugInManager、PackageManager、ExportRuiFile、Hyperlink、Support、Tutorials）

> 内部 ID：`tools.script_editor`、`view.edit_python_script`、`help.plug_ins`、`view.plug_in_manager`、`tools.package_manager`、`tools.export_rui_file`、`tools.hyperlink`、`help.support`、`window.tutorials`
> 命令：`ScriptEditor`、`EditPythonScript`、`PlugIns`、`PlugInManager`、`PackageManager`、`ExportRuiFile`、`Hyperlink`、`Support`、`Tutorials`
> 入口：Tools 菜单（ScriptEditor、PackageManager、ExportRuiFile、Hyperlink）；Help 菜单（PlugIns、Support）；Window 菜单（Tutorials）；工具栏（EditPythonScript、PlugInManager）；命令行

## 流程

```text
ScriptEditor        独立窗口“Script Editor”（39Q 起；以前是右侧面板的一页）：上面一排 New、Open、Save、Save As、
                    语言（Macro / Python / JavaScript）、Examples、Run、Stop、Close；中间是大的代码区（行号、颜色、缩进），
                    下面是输出区（分隔条可拖）。Cmd+Return 运行，Cmd+S 存盘。报错的行在代码里标红，输出里那行是链接，
                    点一下跳到那一行。关掉只是藏起来，再开内容还在；窗口大小、位置、分隔条记住。再开一次就提到前面。
                    Macro：一行一个命令，和 ReadCommandFile、MacroEditor 一样（同一个播放器跑，; 和 # 开头是注释）
                    Python：用电脑上的 python3 运行（Sophicfire 不自带解释器），脚本通过控制通道操作这个窗口：
                        import dnurbs
                        dnurbs.command("Circle 0,0,0 5")       像在命令行输入一行，等它跑完
                        dnurbs.scene() / dnurbs.state() / dnurbs.history(20)
                    输出区显示脚本的 print 和出错信息；Stop 结束脚本
ScriptEditor <文件>  打开这个文件（.py 是 Python，其他是 Macro）
EditPythonScript    同一个窗口，语言切到 Python（可带文件名）
PlugIns             窗口“Plug-ins”：
PlugInManager         模块：Sophicfire 自带的各部分（曲线、曲面、SubD、网格……）各有多少命令已完成
                      程序库：Sophicfire、Qt、openNURBS、OCCT（编进来没有）的版本
                      说明：Sophicfire 现在没有第三方插件；扩展用宏和 Python 脚本
PackageManager      同一个窗口，打开“软件包”页：说明没有软件包服务器，Sophicfire 不从网上下载代码；
                    列出自己的脚本、宏放在哪儿，按钮打开脚本文件夹
ExportRuiFile       选文件名（默认 Sophicfire-interface.json）→ 写出界面的设置：隐藏的工具栏、隐藏的面板按钮、宏、
                    存下的窗口布局；OptionsImport 读这个文件时只换这几项，别的设置不动
Hyperlink           Tools 菜单 > Hyperlink 下五项，命令行上是同一个命令带不同的第一个词：
  Attach Hyperlink    选物体（或先选好）→ 输入网址 → 挂到选中的物体上（一步撤销）；选项 Description=… 是链接的说明文字
  Detach Hyperlink    去掉选中物体的链接（一步撤销）
  Open Hyperlink      打开选中物体的链接（用系统的浏览器或邮件程序）
  View Hyperlinks     一个窗口列出链接（选了物体只列选中的，没选列全部），命令行也写一份
  Select Objects by Hyperlink   输入一段文字 → 选中链接或说明里有这段文字的物体；直接回车选中所有有链接的物体
                    只接受 http、https、mailto；输入 www.example.com 这样的自动补成 https://，邮件地址补成 mailto:
Support             窗口“Support”：怎么求助（先看命令卡；报告问题时附上系统信息），
                    按钮：Command Help、System Info、Copy Report（系统信息 + 最近 50 行命令历史，复制到剪贴板）
Tutorials           窗口“Tutorials”：一串入门课，每课一句说明，双击打开对应的命令卡（CommandHelp 面板）
```

| 情况 | 行为 |
|---|---|
| Python 脚本要运行，但 Allow AI Control 关着 | 问一次：“这个脚本通过控制通道操作 Sophicfire，打开 AI 控制吗？” 是：打开，脚本结束后再关上；否：不运行 |
| 找不到 python3 | 输出区说明：装一个 Python 3（或在设置的 `scripting/python` 写上路径） |
| 脚本里的命令 | 命令历史里照控制通道的规矩标 “[AI]”；每个命令照常一步撤销 |
| 未保存的脚本 | Run 照样能跑（先写到临时文件）；关程序时不另外提醒（脚本不是模型） |
| Hyperlink 选了多个物体 | 都挂同一个链接；Open 只打开第一个有链接的 |
| Hyperlink 不带第一个词（`Hyperlink www.example.com`） | 当作 Attach |
