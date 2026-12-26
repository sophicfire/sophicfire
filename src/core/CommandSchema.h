// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 30A (docs/commands/ai_native_schema.md): every command's structure, exported from the command itself.
//
// Each command is walked without a window from its start, in a small model (a line, a circle, a plane, a box, a mesh, a
// SubD and a point), or as its guide's example does when it has one (data/mcp/command_guides.json): at every prompt
// the walk records the prompt's words, what it wants (from Prompt's fields: objects of which kinds, a curve, edges,
// faces, a point, a number ...) and its options; each option is then tried on its own (its kind and values, and
// whether a changed value is still there when the command runs again). Whether it takes the selection made before it
// starts, whether it needs OCCT, the MCP permission it needs, and what it made.
//
// The app shows the result through MCP (describe_command, find_commands). It is made when DNURBS is built
// (tools/command_schema writes build/generated/app/command_schema.json, built into the app), so it always matches the
// commands: nothing about it is written by hand. tests/test_command_schema.cpp checks that every done command exports.
//
// Each command (and each option's trial) is walked in a child process (fork), so a command that crashes or hangs is
// only reported, and options one command remembers do not leak into the next.

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dn {

class CommandRunner;

// Card 39M2d: installs the walk's stand-in viewport (Perspective active, the four model viewports, a camera, grid and
// snap, gumball, background bitmap, construction plane; view operations answered yes; driven as MCP drives it) on a
// runner, so view and construction-plane commands run without a window as in the app. Keep the result while the
// runner is used (it holds what the commands set). tests/test_command_guides.cpp runs the guides' examples with it.
std::shared_ptr<void> installStandInViewport(CommandRunner& run);

struct SchemaOption {
    std::string name;
    // "toggle" (Yes/No), "choice" (one of `values`), "number", "text", "action" (a word that does something, no value),
    // or "value" (has a value that could not be told).
    std::string kind;
    std::vector<std::string> values;  // a toggle's or choice's values
    std::string def;                  // the value it shows the first time (in a fresh program)
    // "across runs" (a changed value is there when the command runs again), "this run" (it starts from `def` each
    // time), or "" (not tried: an action, or the trial did not get back to the prompt).
    std::string remembered;
    int step = 0;  // the first step it shows at (0-based)
    // Card TOOL-IF: a number's range ("0.1 to 10") and a line on what the option does, where known (a node tool's).
    std::string range, help;
};

struct SchemaStep {
    std::string prompt;               // the prompt's words, e.g. "Start of line"
    std::vector<std::string> wants;   // "objects", "curve", "edges", "faces", "point", "number", "text", "Enter" ...
    std::vector<std::string> kinds;   // with "objects": the kinds of object it takes (curve, surface, mesh ...); empty: any
    std::vector<std::string> options; // the options offered here (details in CommandSchema::options)
    std::string given;                // what the walk gave here ("point 10,0,0", "5", "the selection, then Enter" ...)
    bool repeats = false;             // the same prompt came again after its input (more of the same, Enter ends)
};

struct CommandSchema {
    std::string name, id;
    // "window": carried out by the window itself (a view, a panel, a file dialog), not a command with prompts.
    // "command": a command with prompts (walked).
    std::string runs = "command";
    // How it takes objects: "selection first" (works on the objects selected before it starts; with none it says so
    // and ends), "selection or asks" (asks for objects; ones selected before it starts are taken without asking),
    // "asks" (asks for objects after it starts, even with a selection), "none" (takes no objects).
    std::string selection = "none";
    std::string occt;        // "needed" (does nothing without OCCT), "used" (OCCT does part of it), "" (no)
    std::string permission;  // the MCP permission run_command needs for it: "modeling" or "full" (file commands)
    std::vector<SchemaStep> steps;
    std::vector<SchemaOption> options;
    std::string walkedFrom;  // "guide example" or "default inputs"
    bool walkedToEnd = false;
    std::string stopped;     // when not walked to the end: where and why
    std::string makes;       // from the guide's example (checked by tests/test_command_guides.cpp), else "unverified"
    std::string madeInWalk;  // what the walk made or changed ("1 curve", "changed 1", "nothing")
    std::string lastSaid;    // the command's last line in the history during the walk
    std::string note;        // what could not be told (an option trial that crashed or took too long)
};

// The registry's id for a command and whether MCP treats it as a file command (Full permission and the user's yes):
// ids under file. (except file.document_properties), and names with Save, Export, Import, Open or Print (not Sel...).
bool isFileCommandName(const std::string& name, const std::string& id);
// Card N-D (docs/commands/node_editor_gh.md): a file command that only reads files into the model (Open, Import, Insert,
// ImportLayout, ImportAnnotationStyles). At the Full permission these run without asking; the others (Save, Export,
// Print ...) write files and DNURBS still asks the user each time.
bool fileCommandOnlyReads(const std::string& name);

struct SchemaWalkSettings {
    // Installs what the app installs at start (OCCT's operations); called in the child before a walk "with OCCT".
    std::function<void()> installOcct;
    int seconds = 40;  // a command's walk (with its option trials) is stopped after this long
    int jobs = 0;      // commands walked at once (0: the machine's cores)
};

// One command (name and registry id), walked as above. Runs in child processes where it can (POSIX).
CommandSchema exportCommandSchema(const std::string& name, const std::string& id, const SchemaWalkSettings& settings);
// Many at once (in parallel, `settings.jobs`); in the order given. `progress` (may be empty) after each one.
std::vector<CommandSchema> exportCommandSchemas(const std::vector<std::pair<std::string, std::string>>& namesAndIds,
                                                const SchemaWalkSettings& settings,
                                                const std::function<void(const CommandSchema&)>& progress = {});

// JSON: one command's object (the structure describe_command shows), and the whole file.
std::string commandSchemaJson(const CommandSchema& s, int indent = 0);
std::string commandSchemasJson(const std::vector<CommandSchema>& all);
// Read back (the app's resource, tests): the commands in the file's order; `why` when it is not valid.
std::vector<CommandSchema> parseCommandSchemas(const std::string& text, std::string* why = nullptr);
// The words of a schema find_commands searches: its prompts, what they want, its options and their values.
std::string commandSchemaWords(const CommandSchema& s);

}  // namespace dn
