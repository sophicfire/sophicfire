// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37F (docs/commands/batch37_plan.md): run_code. A JavaScript script run in Qt's QJSEngine inside DNURBS, against
// the current model, through one global object `dn` of DNURBS's own design (code/CodeApi.h lists its functions).
//
// Sandboxed by construction: the engine is given no extension (no file, network, process, timer or module loading);
// the script reaches the model only through `dn`, which refuses commands that work with files, run programs or open
// windows outside the model. A time limit interrupts the engine; a memory guard interrupts it when DNURBS's memory grows
// past a limit; a size guard stops a script that makes too many objects or control points. The whole script is one
// undo step, and a script that throws (or is stopped) is taken back whole; a dry run is always taken back.

#include <functional>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace dn {
class Document;
}

namespace dn::code {

class Host;

struct RunOptions {
    QString code;
    QJsonObject params;        // the script's `params`
    bool dryRun = false;       // run, report, take back
    double seconds = 30;       // time limit (at most 120)
    double memoryMb = 2048;    // DNURBS may grow by this much while the script runs
    int maxObjects = 5000;     // objects a script may make
    long long maxPoints = 4'000'000;  // control points and mesh vertices a script may make, in all
    QString summary;           // the undo step's name after "[AI] code: "
    QString tag;               // card 37F parametric scripts: the tag put on every object the run leaves ("code:NAME")
    std::vector<std::uint64_t> replace;  // objects taken away first (a saved script's last run), part of the undo step
    bool fullReturn = false;   // card 38A: what the script returns kept whole (a script node's outputs), not cut at 20000 characters
    // Card THREE-JS2: dn.readText / dn.readBytes allowed (Full permission over MCP, the user's own Script Editor); off by
    // default (script nodes, code generators, Modeling permission). readFilesWhy: what a refused read says.
    bool readFiles = false;
    QString readFilesWhy;
    // 2026-12-24: asked for each file before it is read: why this one may not be (empty: it may). A headless Sophicfire
    // started with --files reads only in its folders.
    std::function<QString(const QString& path)> readRefused;
};

struct RunResult {
    bool ok = false;
    QString error;             // why it failed: the script's exception, a limit, a refused call
    int line = 0;              // the script's line the error came from (1-based; 0 unknown)
    QStringList printed;       // print() and console.log(), in order
    QJsonValue returned;       // what the script returned (as JSON)
    QJsonArray made, changed, removed;  // one row per object: id, kind, name, layer, size, min, max, closed, valid ...
    int calls = 0;             // how many dn functions that change or read the model it called
    double seconds = 0;
    QString undo;              // the undo step ("[AI] code: ..."), empty when nothing was kept
    bool dryRun = false;
    QStringList notes;         // things to know that are not errors
    // dn.render: what the script asked of the render window, in order (render_window's arguments: {op, ...}). Left for
    // the window to do after a run that was kept; empty after a dry run or a failure (a note says so).
    QJsonArray render;
};

// Runs the script on `host`: begin, the script, end. Never throws.
RunResult runCode(Host& host, const RunOptions& options);

// The answer as text, as run_code gives it to the client.
QString runResultText(const RunResult& r);

// Card 40A (docs/commands/batch40_plan.md): run_code's dn kept open for many calls, for the Python script node's dn: a
// model of the session's own (a CoreHost on its own document) and one engine with dn loaded once. call runs
// dn.<path>(...) once for each list of arguments in `calls` (JSON text: a list of lists) and gives the answers (JSON
// text: one per call); each call has `seconds` to finish and is checked by the memory and size guards as a run is.
// Nothing is kept: the model goes with the session. Made, used and ended on one thread.
class CodeSession {
public:
    explicit CodeSession(double seconds, int maxObjects = 100000, long long maxPoints = 40'000'000);
    ~CodeSession();
    CodeSession(const CodeSession&) = delete;
    CodeSession& operator=(const CodeSession&) = delete;
    bool ready() const;
    QString error() const;
    bool call(const QString& path, const QString& calls, QString& answers, QString& error);
    Document& doc();
    // Card 40A: the JavaScript script node's items on one engine. prepareItems compiles `body` (a function body taking
    // params, as runCode runs a script) once and notes the globals; runItem runs it once (with this item's params, the
    // time limit and guards of a run) and then puts the globals and the drawing state back as they were, so each item
    // starts as a fresh run does. The model is the caller's to empty between items.
    bool prepareItems(const QString& body, QString& error);
    RunResult runItem(const QJsonObject& params);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace dn::code
