# The commands' structure, as made on the Mac

`command_schema.json` is what `dnurbs_command_schema` writes when Sophicfire is built on a Mac (docs/commands/ai_native_schema.md):
it walks every command in child processes made with `fork`, which Windows does not have. The Windows build takes this
copy. Never edited by hand: after commands change, copy `build/generated/app/command_schema.json` here before a release
(docs/commands/release.md, "Windows").
