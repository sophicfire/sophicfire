// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41A item 2 (docs/commands/batch41_plan.md): a JavaScript script saved as a real node kind file (.dnnode with
// "language": "javascript", version 2): read back as JavaScript, registered as a kind of My Nodes that runs in the
// JavaScript engine on the model's thread, and computes; Python kind files stay version 1 and run as before; a kind file
// of a language Sophicfire does not run, or a JavaScript one with a JavaScript word as a port, is refused.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>

#include <atomic>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "../testing.h"

using namespace dn::nodes;

namespace {
std::string slurp(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
}  // namespace

TEST(js41_saved_javascript_kind)
{
    QTemporaryDir dir;
    const std::string folder = dir.path().toStdString();
    ScriptSpec js;
    js.js = true;
    js.name = "Ring 41";
    js.description = "n points on a line";
    js.inputs = {{"n", Type::Integer, false}};
    js.outputs = {{"pts", Type::Point, false}};
    js.code = "pts = []; for (let i = 0; i < n; i++) pts.push([i, 2 * i, 0]);";
    std::string why;
    const std::string path = saveKindFile(folder, js, &why);
    CHECK(!path.empty());
    const std::string text = slurp(path);
    CHECK(text.find("\"language\": \"javascript\"") != std::string::npos);
    CHECK(text.find("\"version\": 2") != std::string::npos);
    ScriptSpec back;
    CHECK(readKindFile(text, back, &why) && back.js && back.code == js.code && back.inputs.size() == 1 && back.outputs.size() == 1);

    // A Python kind stays as it was: version 1, "python", read back as Python.
    ScriptSpec py;
    py.name = "Twice 41";
    py.inputs = {{"x", Type::Number, false}};
    py.outputs = {{"y", Type::Number, false}};
    py.code = "y = x * 2\n";
    const std::string pyPath = saveKindFile(folder, py, &why);
    const std::string pyText = slurp(pyPath);
    CHECK(pyText.find("\"language\": \"python\"") != std::string::npos && pyText.find("\"version\": 1") != std::string::npos);
    ScriptSpec pyBack;
    CHECK(readKindFile(pyText, pyBack, &why) && !pyBack.js);

    // Refused: a language Sophicfire does not run; a JavaScript port named with a JavaScript word; version 3.
    std::string bad = text;
    bad.replace(bad.find("\"javascript\""), 12, "\"ruby\"");
    CHECK(!readKindFile(bad, back, &why) && why.find("ruby") != std::string::npos);
    std::string word = text;
    word.replace(word.find("\"name\": \"n\""), 11, "\"name\": \"var\"");
    CHECK(!readKindFile(word, back, &why) && why.find("JavaScript word") != std::string::npos);
    std::string newer = text;
    newer.replace(newer.find("\"version\": 2"), 12, "\"version\": 3");
    CHECK(!readKindFile(newer, back, &why));

    // Loaded as a pack: the kind runs JavaScript (on the model's thread), computed here from another thread as the editor does.
    loadNodePacks(folder, {});
    const NodeKind* k = findKind(std::string("user:") + kMyNodesPack + "/Ring_41");
    CHECK(k && k->mainThread && k->inputs.size() == 1 && k->outputs.size() == 1);
    const NodeKind* pk = findKind(std::string("user:") + kMyNodesPack + "/Twice_41");
    CHECK(pk && !pk->mainThread);
    if (!k) return;
    Graph g;
    const NodeId n = g.add(k->key, 0, 0);
    g.setValue(n, "n", {Value::integer(4)});
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    std::atomic<int> mainCalls{0};
    ctx.runOnMain = [&mainCalls](const NodeKind& kind, RunArgs& a, std::string& error) {
        bool ok = false;
        ++mainCalls;
        QMetaObject::invokeMethod(QCoreApplication::instance(), [&] { ok = kind.run(a, error); }, Qt::BlockingQueuedConnection);
        return ok;
    };
    std::atomic<bool> done{false};
    std::thread t([&] {
        Evaluator ev(g);
        ev.runAll(ctx);
        done = true;
    });
    QElapsedTimer clock;
    clock.start();
    while (!done && clock.elapsed() < 60000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    t.join();
    const NodeState* s = g.state(n);
    CHECK(s && s->error.empty());
    if (s && !s->error.empty()) std::printf("    error: %s\n", s->error.c_str());
    CHECK(mainCalls > 0);
    bool right = s && !s->outputs.empty() && s->outputs[0].size() == 4;
    for (size_t i = 0; right && i < 4; ++i) {
        const auto* p = s->outputs[0][i].asPoint();
        right = p && p->x == double(i) && p->y == 2.0 * double(i);
    }
    CHECK(right);
    loadNodePacks((dir.path() + "/none").toStdString(), {});
}
