# 让 AI 用 Sophicfire（MCP） / Using Sophicfire from an AI

## 中文

Sophicfire 自带 MCP 服务：AI 客户端（Claude Desktop、Claude Code、ChatGPT 等）启动 `Sophicfire --mcp`，它把客户端的调用转给你开着的 Sophicfire 窗口。全部在这台电脑上走，不开网络端口。

1. 打开 Sophicfire，在 Tools 菜单打开 Allow AI Control。
2. 选权限（Tools > MCP Permissions）：只读、建模（默认）、完全。只能由你在 Sophicfire 里改，客户端改不了。
3. Tools 菜单里的 “Connect an AI Client” 窗口会按程序实际所在的位置写好设置，照着复制即可。装在“应用程序”里时是：

```json
{
  "mcpServers": {
    "sophicfire": {
      "command": "/Applications/Sophicfire.app/Contents/MacOS/Sophicfire",
      "args": ["--mcp"]
    }
  }
}
```

AI 做的每一步都写进命令历史，前面标 [AI]，随时可以撤销。总开关关着、或者 Sophicfire 没开时，工具什么也不做，只回答原因。

AI 先用 `get_scene`、`get_object` 看模型，用 `find_commands`、`describe_command`、`get_guide` 查用法，再用 `run_command`、`batch` 做，最后用 `check` 按数字核对。每个工具的参数和例子用 `describe_tool` 查。

## English

Sophicfire has its own MCP server: an AI client (Claude Desktop, Claude Code, ChatGPT and others) starts `Sophicfire --mcp`, which passes the client's calls to the Sophicfire window you have open. It all stays on this computer; no network port is opened.

1. Open Sophicfire and turn on Tools > Allow AI Control.
2. Choose what the AI may do (Tools > MCP Permissions): read only, modeling (the default) or full. Only you can change it, in Sophicfire.
3. The "Connect an AI Client" window in the Tools menu writes the settings for the place the app is really in; copy them from there. With the app in Applications they are the JSON above.

Every step an AI takes is written to the command history, marked [AI], and can be undone. With AI control off, or Sophicfire not running, the tools do nothing and say why.

An AI looks first (`get_scene`, `get_object`), finds how things are done (`find_commands`, `describe_command`, `get_guide`), works (`run_command`, `batch`) and checks the result in numbers (`check`). `describe_tool` gives any tool's arguments and an example.
