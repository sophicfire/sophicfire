// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-SHOW (docs/commands/render_window.md): a presentation stop's timing (data/render_window/show.js) run in
// Sophicfire's own JavaScript engine: a glide eases from the camera it started at to the stop's view, going round the
// target rather than through it; a cut is there at once; a fade goes black at its middle and changes the camera there;
// the caption comes in once there; the stop is done after the glide and the hold; a slow turn and a slow walk in move
// the camera while it stays. The page's part (full screen, keys, the caption drawn into the picture) is checked in the app.
#include <QCryptographicHash>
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

struct ShowSession {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::code::CoreHost host{doc, run, player};
    ShowSession()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    dn::code::RunResult code(const QString& text)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.summary = QStringLiteral("show test");
        o.fullReturn = true;
        o.seconds = 30;
        return dn::code::runCode(host, o);
    }
};

QString showSource()
{
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/data/render_window/show.js"));
    if (!f.open(QIODevice::ReadOnly)) return {};
    QString s = QString::fromUtf8(f.readAll());
    s.replace(QStringLiteral("export function "), QStringLiteral("function "));
    s.replace(QStringLiteral("export const "), QStringLiteral("const "));
    return s;
}

}  // namespace

TEST(show_stop_timing)
{
    const QString src = showSource();
    CHECK(!src.isEmpty());
    ShowSession s;
    const auto r = s.code(src + QStringLiteral(R"JS(
const A = { eye: [30, 10, 0], target: [0, 0, 0], fov: 40 };
const B = { eye: [-30, 10, 0], target: [0, 0, 0], fov: 60 };
const r = {};
// a glide of 2 s and 3 s staying
let p = createStopPlayer(A, { camera: B, transition: 'glide', glide: 2, hold: 3 });
const mid = p.step(1);
r.midEye = mid.camera.eye; r.midDist = Math.hypot(...mid.camera.eye); r.midPhase = mid.phase; r.midCaption = mid.captionAlpha;
r.midFov = mid.camera.fov;
const there = p.step(1.0);
r.thereEye = there.camera.eye; r.therePhase = there.phase;
const cap = p.step(0.6);
r.caption = cap.captionAlpha;
const done = p.step(2.5);
r.donePhase = done.phase; r.length = p.length;
// a cut: there at once
p = createStopPlayer(A, { camera: B, transition: 'cut', glide: 2, hold: 1 });
r.cut = p.step(0).camera.eye;
// a fade: black at the middle, the camera changes there
p = createStopPlayer(A, { camera: B, transition: 'fade', glide: 2, hold: 1 });
const f1 = p.step(0.5), f2 = p.step(0.5), f3 = p.step(0.01), f4 = p.step(0.99);
r.fade = [f1.fade, f2.fade, f4.fade];
r.fadeEyes = [f1.camera.eye[0], f3.camera.eye[0]];
// while it stays: a slow turn moves round the target at the same distance, a walk in goes a quarter of the way towards the target
p = createStopPlayer(A, { camera: B, transition: 'cut', hold: 4, animate: 'spin' });
const s0 = p.step(0).camera.eye, s1 = p.step(4).camera.eye;
let turn = Math.atan2(s1[2], s1[0]) - Math.atan2(s0[2], s0[0]);
while (turn > Math.PI) turn -= 2 * Math.PI;
while (turn < -Math.PI) turn += 2 * Math.PI;
r.spin = [Math.hypot(s0[0], s0[2]), Math.hypot(s1[0], s1[2]), turn];
p = createStopPlayer(A, { camera: B, transition: 'cut', hold: 4, animate: 'dolly' });
const d1 = p.step(4).camera;
r.dolly = [Math.hypot(...d1.eye.map((v, i) => v - B.eye[i])), Math.hypot(...B.eye)];
// the sun along its way: equal times, unit length between two, the ends, one alone
const way = [[1, 0, 0], [0, 1, 0], [-1, 0, 0]];
r.sun = [sunOn(way, 0)[0], sunOn(way, 0.5)[1], sunOn(way, 1)[0], Math.hypot(...sunOn(way, 0.25)), sunOn(way, 0.25)[0] - sunOn(way, 0.25)[1], sunOn([[0, 2, 0]], 0.7)[1], sunOn(way, 9)[0]];
r.ease = [ease(0), ease(0.5), ease(1), ease(0.25) < 0.25];
return r;
)JS"));
    if (!r.ok) std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData());
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    auto num = [&](const char* k, int i) { return o.value(QLatin1String(k)).toArray().at(i).toDouble(); };
    // half way: round the target (the same distance, off to the side), not through it
    std::printf("    glide middle eye (%.2f, %.2f, %.2f), distance %.2f, fov %.1f\n", num("midEye", 0), num("midEye", 1), num("midEye", 2),
                o.value("midDist").toDouble(), o.value("midFov").toDouble());
    CHECK(std::abs(o.value("midDist").toDouble() - std::hypot(30.0, 10.0)) < 1e-6);
    CHECK(std::abs(num("midEye", 2)) > 25);
    CHECK(o.value("midPhase").toString() == u"move" && o.value("midCaption").toDouble() == 0);
    CHECK(std::abs(o.value("midFov").toDouble() - 50) < 1e-6);
    CHECK(std::abs(num("thereEye", 0) + 30) < 1e-6 && std::abs(num("thereEye", 1) - 10) < 1e-6 && std::abs(num("thereEye", 2)) < 1e-6);
    CHECK(o.value("therePhase").toString() == u"hold");
    CHECK(o.value("caption").toDouble() == 1);
    CHECK(o.value("donePhase").toString() == u"done" && o.value("length").toDouble() == 5);
    CHECK(std::abs(num("cut", 0) + 30) < 1e-9);
    CHECK(num("fade", 0) > 0.4 && num("fade", 0) < 0.6 && num("fade", 1) > 0.99 && num("fade", 2) < 0.01);
    CHECK(num("fadeEyes", 0) == 30 && num("fadeEyes", 1) == -30);
    CHECK(std::abs(num("spin", 0) - num("spin", 1)) < 1e-9 && std::abs(std::abs(num("spin", 2)) - 20 * M_PI / 180) < 1e-6);
    CHECK(std::abs(num("dolly", 0) - 0.25 * num("dolly", 1)) < 1e-6);  // a quarter of the way in
    for (int i = 0; i < 7; ++i) CHECK(std::abs(num("sun", i) - std::array{1.0, 1.0, -1.0, 1.0, 0.0, 1.0, -1.0}[size_t(i)]) < 1e-9);
    CHECK(num("ease", 0) == 0 && num("ease", 1) == 0.5 && num("ease", 2) == 1 && o.value("ease").toArray().at(3).toBool());
}

// The page has the presentation's API; the guide tells AI about it.
TEST(show_page_api)
{
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/data/render_window/runtime.js"));
    CHECK(f.open(QIODevice::ReadOnly));
    const QString rt = QString::fromUtf8(f.readAll());
    for (const char* w : {"showGo(s) {", "showLayers(list)", "showMaterials(list)", "showEnd()", "showState()", "cameraNow()", "from './show.js'",
                          "function drawOverlay()", "type: 'show', event", "'ArrowRight'", "'Escape'"})
        CHECK(rt.contains(QLatin1String(w)));
    QFile g(QStringLiteral(DNURBS_SOURCE_DIR "/data/mcp/modeling_guide.json"));
    CHECK(g.open(QIODevice::ReadOnly));
    const QString guide = QString::fromUtf8(g.readAll());
    CHECK(guide.contains(QLatin1String("op=show action=add")));
}

// Card THREE-PHYS: the physics' pure parts (data/render_window/physics.js) in Sophicfire's own engine: what a thing is
// made of by its words (density, glue), a mesh's volume and centre, and whether it is closed (an open box is not: its
// signed volume changes with the origin). The page's part (Rapier, the tools) is checked in the app.
TEST(physics_materials_and_volume)
{
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/data/render_window/physics.js"));
    CHECK(f.open(QIODevice::ReadOnly));
    QString src = QString::fromUtf8(f.readAll());
    src.replace(QStringLiteral("export function "), QStringLiteral("function "));
    src.replace(QStringLiteral("export const "), QStringLiteral("const "));
    ShowSession s;
    const auto r = s.code(src + QStringLiteral(R"JS(
const box = (x0, y0, z0, x1, y1, z1, open) => {
  const p = [x0,y0,z0, x1,y0,z0, x1,y1,z0, x0,y1,z0, x0,y0,z1, x1,y0,z1, x1,y1,z1, x0,y1,z1];
  const t = [0,2,1, 0,3,2, 4,5,6, 4,6,7, 0,1,5, 0,5,4, 1,2,6, 1,6,5, 2,3,7, 2,7,6, 3,0,4, 3,4,7];
  return { pos: p, idx: open ? t.slice(0, 30) : t };
};
const b = box(1, 2, 3, 3, 3, 7), o = box(1, 2, 3, 3, 3, 7, true);
const v = closedVolume(b.pos, b.idx), w = closedVolume(o.pos, o.idx);
return { v: v.volume, c: v.centre, closed: v.closed, openClosed: w.closed,
  steel: materialFor('Layer 01 steel beam'), brick: materialFor('Bricks'), glass: densityFor('Glazing'),
  concrete: materialFor('Slab'), other: materialFor('Layer 05') };
)JS"));
    if (!r.ok) std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData());
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    CHECK(std::abs(o.value("v").toDouble() - 8) < 1e-9);
    const QJsonArray c = o.value("c").toArray();
    CHECK(std::abs(c.at(0).toDouble() - 2) < 1e-9 && std::abs(c.at(1).toDouble() - 2.5) < 1e-9 && std::abs(c.at(2).toDouble() - 5) < 1e-9);
    CHECK(o.value("closed").toBool() && !o.value("openClosed").toBool());
    CHECK(o.value("steel").toObject().value("density").toInt() == 7850 && o.value("steel").toObject().value("glue").toDouble() == 2e7);
    CHECK(o.value("brick").toObject().value("density").toInt() == 1900 && o.value("brick").toObject().value("glue").toDouble() == 3e5);
    CHECK(o.value("glass").toInt() == 2500);
    CHECK(o.value("concrete").toObject().value("density").toInt() == 2400);
    CHECK(o.value("other").toObject().value("density").toInt() == 1800);
}

// The page has the physics' API; the guide tells AI about it.
TEST(physics_page_api)
{
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/data/render_window/runtime.js"));
    CHECK(f.open(QIODevice::ReadOnly));
    const QString rt = QString::fromUtf8(f.readAll());
    for (const char* w : {"physicsStart(o)", "physicsSet(", "physicsRun(", "physicsTool(", "physicsMoved(", "physicsEnd()", "physicsState(",
                          "from './physics.js'", "import('rapier')"})
        CHECK(rt.contains(QLatin1String(w)));
    QFile p(QStringLiteral(DNURBS_SOURCE_DIR "/data/render_window/page.html"));
    CHECK(p.open(QIODevice::ReadOnly));
    CHECK(QString::fromUtf8(p.readAll()).contains(QLatin1String("\"rapier\": \"/app/rapier/dist/rapier.mjs\"")));
    QFile g(QStringLiteral(DNURBS_SOURCE_DIR "/data/mcp/modeling_guide.json"));
    CHECK(g.open(QIODevice::ReadOnly));
    const QString guide = QString::fromUtf8(g.readAll());
    CHECK(guide.contains(QLatin1String("render_window op=physics")) && guide.contains(QLatin1String("action=bake")));
}

// The vendored Rapier is the file whose hash third_party/rapier/VENDORED.md gives.
TEST(physics_rapier_is_the_vendored_file)
{
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/third_party/rapier/dist/rapier.mjs"));
    CHECK(f.open(QIODevice::ReadOnly));
    const QByteArray h = QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256).toHex();
    CHECK(h == "02dc6a4e2fffc013bab08fbb44fa68f501d8303615e9afe4c7d89ad4eedda0d0");
    QFile v(QStringLiteral(DNURBS_SOURCE_DIR "/third_party/rapier/VENDORED.md"));
    CHECK(v.open(QIODevice::ReadOnly));
    CHECK(QString::fromUtf8(v.readAll()).contains(QLatin1String(h)));
}
