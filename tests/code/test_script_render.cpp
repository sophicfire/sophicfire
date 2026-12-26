// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// dn.render (docs/commands/three_js_scripts.md, "the render window from a script"): a script's requests for the render
// window are kept in the run's result, in order, for the window to do after a run that is kept; none after a dry run or
// a failure; refused where there is no window (script nodes, code generators) and for what scripts are not offered.
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>

#include <cstdio>
#include <string>

#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "../testing.h"

namespace {

// A host that has a render window to ask (the window's hosts say so the same way).
class WithWindow : public dn::code::CoreHost {
public:
    using CoreHost::CoreHost;
    std::string renderWhy() const override { return {}; }
};

template <class H> struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    H host{doc, run, player};
    Session()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    dn::code::RunResult code(const QString& text, bool dry = false)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.dryRun = dry;
        o.summary = QStringLiteral("render test");
        return dn::code::runCode(host, o);
    }
};

void show(const dn::code::RunResult& r) { std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData()); }
QJsonObject at(const dn::code::RunResult& r, int i) { return r.render.at(i).toObject(); }

const char* kScript =
    "const b = dn.box([0, 0, 0], [4000, 3000, 2800]);\n"
    "dn.render.open('daylight');\n"
    "dn.render.scene(\"import * as THREE from 'three';\\nexport default function setup(sf) { sf.scene.background = new THREE.Color(0xeeeeee); }\");\n"
    "dn.render.material(b, 'concrete');\n"
    "dn.render.material('selected', {texture: '/tmp/bricks.jpg', tile: [0.24, 0.12]});\n"
    "dn.render.environment('/tmp/sky.hdr', {intensity: 1.5, background: true});\n"
    "dn.render.camera({follow: false});\n"
    "dn.render.camera('Front door');\n"
    "dn.render.play('walk');\n"
    "dn.render.play(false);\n"
    "return b.id;\n";

}  // namespace

TEST(script_render_requests_kept_in_order)
{
    Session<WithWindow> s;
    const dn::code::RunResult r = s.code(QString::fromUtf8(kScript));
    show(r);
    CHECK(r.ok);
    CHECK(r.made.size() == 1);
    CHECK(r.render.size() == 9);
    if (r.render.size() != 9) return;
    const int id = int(r.returned.toDouble());
    CHECK(at(r, 0).value("op").toString() == "open" && at(r, 0).value("scene").toString() == "Daylight" && !at(r, 0).contains("code"));
    CHECK(at(r, 1).value("op").toString() == "set_scene" && at(r, 1).value("code").toString().contains("export default function setup"));
    CHECK(at(r, 2).value("op").toString() == "material" && at(r, 2).value("material").toString() == "concrete");
    CHECK(at(r, 2).value("ids").toArray().size() == 1 && at(r, 2).value("ids").toArray().at(0).toInt() == id);
    CHECK(at(r, 3).value("selection").toString() == "selected" && at(r, 3).value("texture").toString() == "/tmp/bricks.jpg");
    CHECK(at(r, 3).value("tile").toArray().size() == 2 && !at(r, 3).contains("ids"));
    CHECK(at(r, 4).value("op").toString() == "environment" && at(r, 4).value("path").toString() == "/tmp/sky.hdr");
    CHECK(at(r, 4).value("intensity").toDouble() == 1.5 && at(r, 4).value("background").toBool());
    CHECK(at(r, 5).value("op").toString() == "camera" && at(r, 5).contains("follow") && !at(r, 5).value("follow").toBool());
    CHECK(at(r, 6).value("view").toString() == "Front door");
    CHECK(at(r, 7).value("op").toString() == "play" && at(r, 7).value("mode").toString() == "walk");
    CHECK(at(r, 8).value("op").toString() == "play" && at(r, 8).contains("on") && !at(r, 8).value("on").toBool());
}

TEST(script_render_dry_run_and_failure_leave_the_window_alone)
{
    Session<WithWindow> s;
    const dn::code::RunResult dry = s.code(QString::fromUtf8(kScript), true);
    show(dry);
    CHECK(dry.ok);
    CHECK(dry.render.isEmpty());
    bool noted = false;
    for (const QString& n : dry.notes) noted = noted || n.contains(QStringLiteral("render window was not touched (9 requests"));
    CHECK(noted);
    CHECK(s.doc.objects().size() == 0);

    const dn::code::RunResult bad = s.code(QStringLiteral("dn.render.open('Night');\nthrow new Error('stop here');\n"));
    show(bad);
    CHECK(!bad.ok);
    CHECK(bad.line == 2);
    CHECK(bad.render.isEmpty());
}

TEST(script_render_refused_where_it_cannot_work)
{
    // No window (a script node, a code generator, these tests' plain host).
    Session<dn::code::CoreHost> plain;
    const dn::code::RunResult none = plain.code(QStringLiteral("dn.render.open('Studio');\n"));
    show(none);
    CHECK(!none.ok);
    CHECK(none.error.contains(QStringLiteral("Sophicfire's window only")));
    CHECK(none.line == 1);

    Session<WithWindow> s;
    // Files and pictures are the tool's, not a script's.
    for (const char* op : {"save_image", "record", "screenshot", "show", "physics", "status", ""}) {
        const dn::code::RunResult r = s.code(QStringLiteral("dn.render.call({op: '%1', path: '/tmp/x.png'});\n").arg(QLatin1String(op)));
        CHECK(!r.ok);
        CHECK(r.error.contains(QStringLiteral("not offered to scripts")));
        CHECK(r.render.isEmpty());
    }
    const dn::code::RunResult empty = s.code(QStringLiteral("dn.render.scene('');\n"));
    show(empty);
    CHECK(!empty.ok && empty.error.contains(QStringLiteral("takes the scene's code")));
    const dn::code::RunResult mat = s.code(QStringLiteral("const b = dn.box([0,0,0],[1,1,1]);\ndn.render.material(b);\n"));
    show(mat);
    CHECK(!mat.ok && mat.line == 2 && mat.error.contains(QStringLiteral("ready material")));
    CHECK(s.doc.objects().size() == 0);  // the failed run was taken back
    const dn::code::RunResult many = s.code(QStringLiteral("for (let i = 0; i < 41; i++) dn.render.close();\n"));
    CHECK(!many.ok && many.error.contains(QStringLiteral("more than 40")));
}

// A scene's code carried in a string or a template has its own import lines; the script's own import is still refused.
TEST(script_render_import_inside_strings_is_not_the_scripts)
{
    Session<WithWindow> s;
    const dn::code::RunResult t = s.code(QStringLiteral("const size = 3;\nconst code = `import * as THREE from 'three';\n// import x from 'y'\nexport default function setup(sf) { sf.far = ${size + 1}; }`;\n"
                                                        "/* import { a } from 'b' */ // import('c')\ndn.render.scene(code);\nreturn code.split('\\n').length;\n"));
    show(t);
    CHECK(t.ok);
    CHECK(t.render.size() == 1);
    CHECK(t.returned.toDouble() == 3);
    if (t.render.size() == 1) CHECK(at(t, 0).value("code").toString().contains(QStringLiteral("sf.far = 4;")));
    for (const char* bad : {"import * as THREE from 'three';\n", "const m = await import('three');\n", "const c = `${import('x')}`;\n",
                            "const s = 'a\\'b'; import('x');\n", "const t = `a${ {b: 1}.b }c`; import {x} from 'y';\n"}) {
        const dn::code::RunResult r = s.code(QString::fromUtf8(bad));
        CHECK(!r.ok);
        CHECK(r.error.contains(QStringLiteral("import is not available")));
    }
}
