// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-PLAY (docs/commands/render_window.md): the render window's first-person walker (data/render_window/walk.js)
// run in Sophicfire's own JavaScript engine with three.js's Octree and Capsule: it stands on a floor, a wall stops it,
// it walks up a stair of 0.18 m risers and not up a 0.3 m kerb, it climbs a ramp, it jumps about 0.9 m and lands, and
// the same keys give the same walk. The page's interactive mode itself (keys, pointer lock, the toolbar) is checked in
// the app.
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>

#include <cmath>
#include <cstdio>

#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "../testing.h"

namespace {

struct WalkSession {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::code::CoreHost host{doc, run, player};
    WalkSession()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    dn::code::RunResult code(const QString& text)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.summary = QStringLiteral("walk test");
        o.fullReturn = true;
        o.seconds = 60;
        return dn::code::runCode(host, o);
    }
};

QString walkerSource()
{
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/data/render_window/walk.js"));
    if (!f.open(QIODevice::ReadOnly)) return {};
    QString s = QString::fromUtf8(f.readAll());
    s.replace(QStringLiteral("export function createWalker"), QStringLiteral("function createWalker"));
    return s;
}

}  // namespace

TEST(walk_collisions_steps_ramps)
{
    const QString src = walkerSource();
    CHECK(!src.isEmpty() && src.contains(QStringLiteral("function createWalker")));
    WalkSession s;
    const auto r = s.code(src + QStringLiteral(R"JS(
const { Octree } = dn.three.addon('math/Octree');
const { Capsule } = dn.three.addon('math/Capsule');
const V = (x, y, z) => new THREE.Vector3(x, y, z);
function world() {
    const w = createWalker(THREE, Octree, Capsule);
    const box = (x0, y0, z0, x1, y1, z1) => {
        const g = new THREE.BoxGeometry(x1 - x0, y1 - y0, z1 - z0);
        g.translate((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2);
        w.addMesh(g.attributes.position.array, g.index.array);
    };
    box(-20, -0.2, -20, 20, 0, 20);                 // the floor
    box(-5, 0, -10.2, 5, 3, -10);                   // a wall across, 10 m ahead
    for (let i = 0; i < 5; ++i) box(5, 0, -0.8 - 0.3 * i, 8, 0.18 * (i + 1), -0.5 - 0.3 * i);   // a stair, 0.18 m risers
    box(-3, 0, 9.8, 3, 0.3, 10);                    // a kerb of 0.3 m behind
    const ramp = new THREE.BoxGeometry(3, 0.1, 10);  // a ramp of 15 degrees
    ramp.rotateX(0.26); ramp.translate(-12, 1.3, 0);
    w.addMesh(ramp.attributes.position.array, ramp.index.array);
    w.addMesh(new THREE.BoxGeometry(0.02, 0.02, 0.02).translate(14, 0.01, 0).attributes.position.array, null, null, 0.05);
    w.build();
    return w;
}
const r = {};
let w = world();
r.triangles = w.triangles;
w.placeAt(V(0, 5, 0), 0, false);
r.standing = [w.onFloor, w.feet().y];
for (let i = 0; i < 20 * 60; ++i) w.step(1 / 60, { forward: true });
r.wall = w.feet().toArray();
w.placeAt(V(6.5, 1, 1), 0, false);
let top = 0;
for (let i = 0; i < 3 * 60; ++i) { w.step(1 / 60, { forward: true }); top = Math.max(top, w.feet().y); }
r.stairTop = top;
w.placeAt(V(0, 1, 5), 0, false);
for (let i = 0; i < 5 * 60; ++i) w.step(1 / 60, { back: true });
r.kerb = w.feet().toArray();
w.placeAt(V(-12, 1, 7), 0, false);
for (let i = 0; i < 6 * 60; ++i) w.step(1 / 60, { forward: true });
r.ramp = w.feet().toArray();
w.placeAt(V(0, 1, 0), 0, false);
let jump = 0;
for (let i = 0; i < 120; ++i) { w.step(1 / 60, { jump: i < 2 }); jump = Math.max(jump, w.feet().y); }
r.jump = [jump, w.feet().y, w.onFloor];
// the same walk twice: the same place
const again = () => { const x = world(); x.placeAt(V(1, 1, 3), 0.4, false);
    for (let i = 0; i < 300; ++i) x.step(1 / 60, { forward: true, left: i > 100, run: i > 200 }); return x.feet().toArray(); };
r.same = [again(), again()];
return r;
)JS"));
    if (!r.ok) std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData());
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    std::printf("    %d triangles; wall stop z %.3f; stair top %.3f; kerb z %.3f; ramp y %.3f; jump %.3f\n", o.value("triangles").toInt(),
                o.value("wall").toArray().at(2).toDouble(), o.value("stairTop").toDouble(), o.value("kerb").toArray().at(2).toDouble(),
                o.value("ramp").toArray().at(1).toDouble(), o.value("jump").toArray().at(0).toDouble());
    CHECK(o.value("triangles").toInt() == 9 * 12);                 // nine boxes, the tiny one left out
    CHECK(o.value("standing").toArray().at(0).toBool());
    CHECK(std::abs(o.value("standing").toArray().at(1).toDouble()) < 0.01);
    // The wall at z = -10 stops it a body's radius before; it does not go through.
    const double wz = o.value("wall").toArray().at(2).toDouble();
    CHECK(wz > -9.75 && wz < -9.6);
    CHECK(std::abs(o.value("stairTop").toDouble() - 0.9) < 0.02);   // up all five risers
    const double kz = o.value("kerb").toArray().at(2).toDouble();  // stopped at the 0.3 m kerb (z 9.8)
    CHECK(kz > 9.3 && kz < 9.8);
    CHECK(std::abs(o.value("kerb").toArray().at(1).toDouble()) < 0.01);
    CHECK(o.value("ramp").toArray().at(1).toDouble() > 2.0);         // up the ramp
    CHECK(std::abs(o.value("jump").toArray().at(0).toDouble() - 0.9) < 0.1);
    CHECK(std::abs(o.value("jump").toArray().at(1).toDouble()) < 0.01 && o.value("jump").toArray().at(2).toBool());
    const QJsonArray same = o.value("same").toArray();
    CHECK(same.at(0).toArray() == same.at(1).toArray());
}

// The page has the interactive mode's API, the walk and the Walk button's help; the guide tells AI about it.
TEST(walk_page_api)
{
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/data/render_window/runtime.js"));
    CHECK(f.open(QIODevice::ReadOnly));
    const QString rt = QString::fromUtf8(f.readAll());
    for (const char* w : {"play(o) {", "get playing()", "onKey(f)", "onPointer(f)", "onPlay(f)", "get keys()", "get walker()", "walkFor(seconds, keys, turn)",
                          "requestPointerLock", "from './walk.js'", "math/Octree.js", "math/Capsule.js", "e.code === 'Escape'"})
        if (!rt.contains(QString::fromLatin1(w))) { std::printf("    runtime.js lacks %s\n", w); CHECK(false); }
    QFile g(QStringLiteral(DNURBS_SOURCE_DIR "/data/mcp/modeling_guide.json"));
    CHECK(g.open(QIODevice::ReadOnly));
    const QString guide = QString::fromUtf8(g.readAll());
    CHECK(guide.contains(QStringLiteral("op=play")) && guide.contains(QStringLiteral("sf.onKey")));
}

// Card ENV: on an environment's terrain the walker's ground rises and falls (options.groundAt); a floor of the
// building above it wins, and it walks up a gentle hill and stands on it.
TEST(walk_on_terrain)
{
    const QString src = walkerSource();
    CHECK(!src.isEmpty());
    WalkSession s;
    const auto r = s.code(src + QStringLiteral(R"JS(
const { Octree } = dn.three.addon('math/Octree');
const { Capsule } = dn.three.addon('math/Capsule');
const V = (x, y, z) => new THREE.Vector3(x, y, z);
const hill = (x, z) => 0.1 * Math.max(0, -z);          // rising 1 in 10 northwards (-z)
const w = createWalker(THREE, Octree, Capsule, { groundAt: hill });
const g = new THREE.BoxGeometry(4, 0.2, 4); g.translate(10, 3.0, 0);     // a deck 3 m up, east
w.addMesh(g.attributes.position.array, g.index.array);
w.build();
const r = {};
w.placeAt(V(0, 5, 0), 0, false);
r.start = [w.onFloor, w.feet().y];
for (let i = 0; i < 10 * 60; ++i) w.step(1 / 60, { forward: true });
r.up = w.feet().toArray();
w.placeAt(V(10, 6, 0), 0, false);
r.deck = w.feet().y;
const bare = createWalker(THREE, Octree, Capsule, { groundAt: () => 2 });   // no triangles at all
bare.placeAt(V(0, 9, 0), 0, false);
r.bare = [bare.onFloor, bare.feet().y];
return r;
)JS"));
    if (!r.ok) std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData());
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    CHECK(o.value("start").toArray().at(0).toBool());
    CHECK(std::abs(o.value("start").toArray().at(1).toDouble()) < 0.01);
    const QJsonArray up = o.value("up").toArray();
    std::printf("    after 10 s up the hill: z %.2f, y %.2f\n", up.at(2).toDouble(), up.at(1).toDouble());
    CHECK(up.at(2).toDouble() < -10);                                           // walked north
    CHECK(std::abs(up.at(1).toDouble() - 0.1 * -up.at(2).toDouble()) < 0.05);   // on the hill's surface
    CHECK(std::abs(o.value("deck").toDouble() - 3.1) < 0.01);                    // on the deck, not the ground under it
    CHECK(o.value("bare").toArray().at(0).toBool());
    CHECK(std::abs(o.value("bare").toArray().at(1).toDouble() - 2) < 0.01);
}
