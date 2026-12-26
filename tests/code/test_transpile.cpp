// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-JS, item 1 (docs/commands/three_js_scripts.md): a script in newer JavaScript is rewritten to ES2016 by
// esbuild when the engine refuses its syntax; error lines stay the script's own; a script the engine takes is untouched.
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>

#include <cstdio>
#include <string>

#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "code/CodeTranspile.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "../testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::code::CoreHost host{doc, run, player};
    Session()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    dn::code::RunResult code(const QString& text)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.summary = QStringLiteral("transpile test");
        return dn::code::runCode(host, o);
    }
};

void show(const dn::code::RunResult& r) { std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData()); }
bool noted(const dn::code::RunResult& r, const char* part)
{
    for (const QString& n : r.notes)
        if (n.contains(QString::fromUtf8(part))) return true;
    return false;
}

const char* kModern =
    "class Vase {\n"
    "  height = 30;\n"
    "  static #count = 0;\n"
    "  static make() { Vase.#count++; return new Vase(); }\n"
    "  static get count() { return Vase.#count; }\n"
    "}\n"
    "const base = {r: 10};\n"
    "const opt = {...base, seg: 32};\n"
    "const {r, ...rest} = opt;\n"
    "let w = null;\n"
    "w ??= opt?.seg ?? 0;\n"
    "try { JSON.parse('{'); } catch { w += 1; }\n"
    "const v = Vase.make();\n"
    "return [v.height, r, rest.seg, w, Vase.count];\n";

}  // namespace

TEST(transpile_esbuild_is_there)
{
    const QString p = dn::code::esbuildPath();
    std::printf("    esbuild: %s\n", p.toUtf8().constData());
    CHECK(!p.isEmpty());
}

// The pieces: the rewrite, its line table, an error's own line, the cache.
TEST(transpile_rewrites_and_maps_lines)
{
    const QString body = QStringLiteral("const a = 1;\nclass K { x = 2; }\n\nconst o = {...{b: 3}};\nreturn a + new K().x + o.b;\n");
    dn::code::Transpiled t = dn::code::transpileScript(body);
    CHECK(t.ok);
    if (!t.ok) {
        std::printf("    %s\n", t.error.toUtf8().constData());
        return;
    }
    std::printf("    rewritten in %.1f ms, %d lines\n", t.ms, int(t.lines.size()));
    CHECK(t.ms > 0);
    const QStringList lines = t.code.split(u'\n');
    int ret = 0, cls = 0;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines[i].startsWith(QStringLiteral("return a"))) ret = i + 1;
        if (lines[i].startsWith(QStringLiteral("class K"))) cls = i + 1;
    }
    CHECK(ret > 5 && cls > 0);  // helpers came first
    CHECK(dn::code::writtenLine(t, ret) == 5);
    CHECK(dn::code::writtenLine(t, cls) == 2);
    CHECK(dn::code::writtenLine(t, 1) > 0);  // a helper's line: the next line that has one
    // Again: from the cache.
    const dn::code::Transpiled again = dn::code::transpileScript(body);
    CHECK(again.ok && again.ms == 0 && again.code == t.code);
    // Wrong in any syntax: esbuild's message, at the line as written.
    const dn::code::Transpiled bad = dn::code::transpileScript(QStringLiteral("const a = 1;\nconst b = {...a;\nreturn b;\n"));
    CHECK(!bad.ok && !bad.missing && bad.errorLine == 2 && !bad.error.isEmpty());
    std::printf("    a wrong script: line %d: %s\n", bad.errorLine, bad.error.toUtf8().constData());
}

TEST(transpile_newer_syntax_runs)
{
    Session s;
    auto r = s.code(QString::fromUtf8(kModern));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonArray a = r.returned.toArray();
    CHECK(a.size() == 5 && a[0].toInt() == 30 && a[1].toInt() == 10 && a[2].toInt() == 32 && a[3].toInt() == 33 && a[4].toInt() == 1);
    CHECK(noted(r, "rewritten to ES2016"));
    // A script the engine takes as it is: no rewrite, no note.
    r = s.code(QStringLiteral("const a = [1, 2, 3].map(x => x * 2);\nreturn a?.[1] ?? 0;"));
    CHECK(r.ok && r.returned.toInt() == 4 && !noted(r, "rewritten"));
}

// Errors of a rewritten script are at the lines as written: at run time, inside a call, and in the syntax itself.
TEST(transpile_error_lines_are_the_scripts)
{
    Session s;
    auto r = s.code(QStringLiteral("class K { x = 2; }\nconst o = {...{b: 3}};\n\nnoSuchFunction(o);\nreturn 1;\n"));
    CHECK(!r.ok && r.line == 4);
    if (r.line != 4) show(r);
    CHECK(r.error.contains(QStringLiteral("noSuchFunction")));
    r = s.code(QStringLiteral("class K {\n  x = 2;\n  go() {\n    return this.nothing.at.all;\n  }\n}\nconst k = new K();\n\nreturn k.go();\n"));
    CHECK(!r.ok && r.line == 4);
    if (r.line != 4) show(r);
    r = s.code(QStringLiteral("const a = {...{b: 1}};\nconst c = (1 + ;\nreturn a;\n"));
    CHECK(!r.ok && r.line == 2);
    if (r.line != 2) show(r);
    std::printf("    a wrong script: line %d: %s\n", r.line, r.error.toUtf8().constData());
    // A script that fails makes nothing, rewritten or not.
    r = s.code(QStringLiteral("const o = {...{b: 3}};\ndn.box([0, 0, 0], [1, 1, 1]);\nthrow new Error('stop here');\n"));
    CHECK(!r.ok && r.line == 3 && s.doc.objects().empty());
}

// three.js written the way it is written for a browser.
TEST(transpile_three_modern_script_makes_objects)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "class Tower {\n"
        "  floors = 6;\n"
        "  size = {w: 8, d: 6};\n"
        "  build() {\n"
        "    const g = new THREE.Group();\n"
        "    for (let i = 0; i < this.floors; i++) {\n"
        "      const {w, d} = {...this.size, w: this.size.w - i};\n"
        "      const m = new THREE.Mesh(new THREE.BoxGeometry(w, 3, d));\n"
        "      m.position.y = i * 3 + 1.5;\n"
        "      m.name = `floor${i}`;\n"
        "      g.add(m);\n"
        "    }\n"
        "    return g;\n"
        "  }\n"
        "}\n"
        "const made = dn.addThree(new Tower().build());\n"
        "return made.parts?.map(p => p.kind).flat() ?? [];\n"));
    if (!r.ok) show(r);
    CHECK(r.ok && noted(r, "rewritten to ES2016"));
    CHECK(s.doc.objects().size() == 6);
    const QJsonArray kinds = r.returned.toArray();
    CHECK(kinds.size() == 6 && kinds[0].toString() == u"solid");
}

// The library functions scripts written for a browser use.
TEST(transpile_library_functions)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "return [[1, [2, [3]]].flat().length, [1, [2, [3]]].flat(2).length, [1, 2].flatMap(x => [x, x]).join(''), [1, 2, 3].at(-1),\n"
        "        [1, 2, 3].findLast(x => x < 3), Object.fromEntries([['a', 1], ['b', 2]]).b, Object.hasOwn({a: 1}, 'a'),\n"
        "        'a-b-c'.replaceAll('-', '+'), 'abc'.at(-1), '  x '.trimStart() + '|', typeof globalThis.dn, 'a.b'.replaceAll(/\\./g, '$$')];"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonArray a = r.returned.toArray();
    CHECK(a.size() == 12);
    if (a.size() != 12) return;
    CHECK(a[0].toInt() == 3 && a[1].toInt() == 3 && a[2].toString() == u"1122" && a[3].toInt() == 3 && a[4].toInt() == 2);
    CHECK(a[5].toInt() == 2 && a[6].toBool() && a[7].toString() == u"a+b+c" && a[8].toString() == u"c" && a[9].toString() == u"x |");
    CHECK(a[10].toString() == u"object" && a[11].toString() == u"a$b");
    // for-in over an array does not see them.
    r = s.code(QStringLiteral("const keys = []; for (const k in [7, 8]) keys.push(k); return keys.join(',');"));
    CHECK(r.ok && r.returned.toString() == u"0,1");
}

// Without esbuild the first error stands and a note says why only ES2016 runs.
TEST(transpile_without_esbuild_says_so)
{
    qputenv("DNURBS_ESBUILD", "none");
    Session s;
    auto r = s.code(QStringLiteral("const zz = {...{b: 4}};\nreturn zz.b;\n"));
    qunsetenv("DNURBS_ESBUILD");
    CHECK(!r.ok && r.line == 1 && noted(r, "esbuild is not installed"));
    r = s.code(QStringLiteral("const zz = {...{b: 4}};\nreturn zz.b;\n"));
    CHECK(r.ok && r.returned.toInt() == 4);
}
