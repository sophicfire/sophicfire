// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Purge, command files, Rescue3dmFile and SaveACopy (docs/commands/tools_files.md): the model-side work, without Qt.
// The window adds the dialogs, CommandHistory's window, Reset and the playing of command files line by line.

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"

namespace dn {

// ---- Purge: what goes when nothing uses it.
struct PurgeOptions {
    bool layers = true, blocks = true, materials = true, linetypes = true, dimStyles = true;
};
struct PurgeReport {
    int layers = 0, blocks = 0, materials = 0, linetypes = 0, dimStyles = 0;
    int total() const { return layers + blocks + materials + linetypes + dimStyles; }
    std::string text() const;  // "Purged 2 layers, 1 block definition." / "Nothing to purge."
};
// Deletes the unused entries of the kinds chosen: layers with no objects on them or on their sublayers, not the current
// layer (nor the layer annotations go on, nor one block members are on), keeping at least one; block definitions no
// instance (nor another kept definition) uses; linetypes no object, layer or block member is drawn with; annotation
// styles no annotation uses, not the current one nor a kept one's parent. DNURBS keeps no material table yet, so there
// are no materials to purge. The caller holds the undo step (Purge's command does: one step).
PurgeReport purgeUnused(Document& doc, const PurgeOptions& options);

// ---- Command files (ReadCommandFile): one command per line, written as it would be typed.
struct CommandLine {
    int number = 0;     // the line's number in the file, from 1
    std::string text;   // trimmed
    std::string file;   // card CMDFIX2 (15): the file it came from when another file's line read it (empty: the one played)
};
// The lines to run: blank lines and lines starting with '#' are skipped.
std::vector<CommandLine> commandFileLines(const std::string& text);
// A line's words: split at spaces, a "quoted part" kept whole (without its quotes).
std::vector<std::string> macroWords(const std::string& line);

// Plays command lines through a runner. Each line's first word starts the command (through `startCommand`, so the window
// can run its own commands too; without it the runner starts it), the other words go to it one by one as typed ("Enter"
// presses Enter). A line whose command still waits when its words run out waits for the user (a click): the player goes
// on when that command ends (the window calls commandEnded). A command that is unknown, or that ends before taking all
// its words, or that is cancelled, stops the file and says at which line. Repeat is held off while a file plays.
class CommandFilePlayer {
public:
    explicit CommandFilePlayer(CommandRunner& runner) : m_runner(runner) {}
    // The window's own commands: true when it ran the line itself (`rest`: the words after the name, as typed); false
    // when the command is not the window's (the runner runs it).
    void setStartCommand(std::function<bool(const std::string& name, const std::string& rest)> f)
    {
        m_start = std::move(f);
    }
    // Card 37D: the window's command refuses the line's words (ZoomExtents Foo): said from setStartCommand's function,
    // which then returns true; the line stops with this reason, as an unknown command does.
    void refuseLine(std::string why) { m_refused = std::move(why); }
    void onMessage(std::function<void(const std::string&)> f) { m_say = std::move(f); }
    // Starts a file's lines (named `file` in what is said); stops one playing.
    void play(std::vector<CommandLine> lines, const std::string& file);
    // ---- Card CMDFIX2 (15): ReadCommandFile as a line of what plays (an MCP client's run_command "ReadCommandFile
    // path", a macro, another file): the file's lines (`file` names them in what is said) run next, in its place, and
    // the rest after them. Refused (false, with `why`) for a file already read 8 times in this play (a file that reads
    // itself) or past 100,000 lines in all. It was skipped ("a command file cannot read another one"): nothing ran.
    bool insertLines(std::vector<CommandLine> lines, const std::string& file, std::string& why);
    // ---- Card 58F (docs/commands/batch58_plan.md): a whole line typed on the command line ("Box 0,0,0 40,30,0 20",
    // "Circle Vertical=Yes 0,0,0 5") runs as a line of a command file does (options after the name held for the prompt
    // that offers them, the other words given one by one), but quietly (no "ReadCommandFile:" before and after; a word
    // refused says only why). A command still waiting when the words run out is left to the user, as if they had typed
    // the words one by one: nothing plays on. Stops a file playing. False when the line was refused. stoppedAt(),
    // stopReason() and note() keep what the last file played ended with.
    bool playTyped(const std::string& text);
    // The runner's command ended (finished, or cancelled); the window calls this from the runner's callbacks.
    void commandEnded(bool finished);
    bool playing() const { return m_playing; }
    // Card 39Z: the line's command ended without commandEnded being called (the chair test saw "playing" stay true for
    // minutes after its MultiPipe was finished with Enter, nothing running): the file goes on (or stops, the command
    // cancelled) as commandEnded would. True when it did something. The window calls it when asked whether lines play.
    bool resumeIfEnded();
    bool waiting() const { return m_waiting; }
    void stop(const std::string& why = {});
    // How the last file ended: 0 still playing or never played, the line it stopped at (error), or -1 all ran.
    int stoppedAt() const { return m_stoppedAt; }
    // Batch 27C (docs/commands/mcp_ai_modeling.md): why the last file stopped before its end ("" when it ran to the end
    // or still plays): no such command, a word given after the command had ended, or the command cancelled (with what it
    // said as it was cancelled).
    const std::string& stopReason() const { return m_why; }
    // Batch 31C: words given after a command had finished (it did its work; they were not used), "" when none.
    const std::string& note() const { return m_note; }

private:
    void run();
    bool runLine(const CommandLine& line);  // false: stopped
    std::string cancelReason(const CommandLine& line) const;
    void say(const std::string& s)
    {
        if (m_say) m_say(s);
    }
    CommandRunner& m_runner;
    std::function<bool(const std::string&, const std::string&)> m_start;
    std::string m_refused;  // card 37D
    std::function<void(const std::string&)> m_say;
    std::vector<CommandLine> m_lines;
    std::string m_file;
    size_t m_next = 0;
    bool m_playing = false, m_waiting = false, m_feeding = false, m_endedWhileFeeding = false, m_cancelledWhileFeeding = false;
    int m_stoppedAt = 0;
    std::string m_why;  // batch 27C
    std::string m_note; // batch 31C
    std::map<std::string, int> m_read;  // card CMDFIX2 (15): files read by lines of this play, how often
    bool m_typedLine = false;           // card 58F: playTyped's line
};

// ---- Card 58F: several inputs typed at one prompt ("0,0,0 40,30,0 20" at Box's first corner): the words, to be given
// one by one, when every one is an input (a number or a point, Name=Value, one of the prompt's options, Enter or Esc);
// nothing when the text is one input (a single word, quoted text, or words of a name: "my layer", a file's path).
std::vector<std::string> typedInputWords(const std::string& text, const Prompt& prompt);

// ---- Rescue3dmFile: the objects that can be read from a damaged .3dm added to `doc` (layers merged by name, as Import
// does). `rescued`: how many were added; `lost`: how many object records the file shows that could not be read (those
// cut off at the end of a truncated file cannot be counted: the report says so). The undo step is the caller's.
bool rescue3dmFile(Document& doc, const std::string& path, std::vector<ObjectId>& ids, int& lost, std::string& report);

// ---- SaveACopy: the model written to `path` as Save would, leaving the document as it is (its file name and unsaved
// state are the window's, and stay).
bool saveACopy(const Document& doc, const std::string& path, std::string& report);

}  // namespace dn
