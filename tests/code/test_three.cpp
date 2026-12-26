// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-JS (docs/commands/three_js_scripts.md): three.js in run_code's JavaScript. THREE loads only when a script
// reads it (and once per engine); every example of describe_script_api name=three runs and makes the meshes it says
// (counts, triangles, boxes with three.js's Y-up turned to Z-up, colours, layer and group); yUp, scale, indexed and
// non-indexed geometry, a mirrored matrix, triangles with no area; one undo step; the same objects made again (a second
// run, a code generator's RunGenerator lines replayed in a fresh document, the JavaScript script node's session); an
// error inside three.js reported at the script's own line.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "code/CodeThree.h"
#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Generators.h"
#include "core/ToolsFiles.h"
#include "../testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::code::CoreHost host{doc, run, player};
    dn::ActionRecorder rec{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.setActionTap({[this](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                              rec.commandStarted(n, a, h);
                          },
                          [this](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                          [this](const std::string& n, bool f) { rec.commandEnded(n, f); }});
    }
    dn::code::RunResult code(const QString& text)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.summary = QStringLiteral("three test");
        return dn::code::runCode(host, o);
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    std::string lines() const
    {
        std::string s;
        for (const auto& l : rec.lines()) s += l.macroLine() + "\n";
        return s;
    }
    std::vector<const ON_Mesh*> meshes() const
    {
        std::vector<const ON_Mesh*> out;
        for (const dn::Object& o : doc.objects())
            if (const ON_Mesh* m = o.geometry ? ON_Mesh::Cast(o.geometry.get()) : nullptr) out.push_back(m);
        return out;
    }
};

void show(const dn::code::RunResult& r) { std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData()); }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }
bool noted(const dn::code::RunResult& r, const char* part)
{
    for (const QString& n : r.notes)
        if (n.contains(QString::fromUtf8(part))) return true;
    return false;
}
QString exampleCode(const char* name)
{
    int n = 0;
    const dn::code::ThreeExample* ex = dn::code::threeExamples(n);
    for (int i = 0; i < n; ++i)
        if (std::string(ex[i].name) == name) return QString::fromUtf8(ex[i].code);
    return {};
}
// The signed volume of a closed mesh (positive when its triangles face outwards).
double volumeOf(const ON_Mesh& m)
{
    double v = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const ON_3dPoint a = m.m_V[f.vi[0]], b = m.m_V[f.vi[1]], c = m.m_V[f.vi[2]];
        v += ON_DotProduct(ON_3dVector(a), ON_CrossProduct(ON_3dVector(b), ON_3dVector(c))) / 6.0;
        if (f.IsQuad()) {
            const ON_3dPoint d = m.m_V[f.vi[3]];
            v += ON_DotProduct(ON_3dVector(a), ON_CrossProduct(ON_3dVector(c), ON_3dVector(d))) / 6.0;
        }
    }
    return v;
}
void printBox(const char* what, const ON_BoundingBox& b)
{
    std::printf("    %s: min %.3f %.3f %.3f  max %.3f %.3f %.3f\n", what, b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z);
}

}  // namespace

// THREE is found, loads only when read, once per run; a script that does not read it pays nothing.
TEST(three_loads_when_read)
{
    CHECK(!dn::code::threeModulePath().isEmpty());
    Session s;
    auto r = s.code(QStringLiteral("dn.box([0, 0, 0], [1, 1, 1]); return 1;"));
    CHECK(r.ok && !noted(r, "three.js loaded"));
    QElapsedTimer t;
    t.start();
    r = s.code(QStringLiteral("const a = typeof THREE.TorusKnotGeometry, b = THREE.REVISION;\nreturn [a, b, THREE === THREE];"));
    const double ms = double(t.nsecsElapsed()) / 1e6;
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonArray a = r.returned.toArray();
    CHECK(a.size() == 3 && a[0].toString() == u"function" && a[1].toString() == u"187" && a[2].toBool());
    CHECK(noted(r, "three.js loaded in"));
    for (const QString& n : r.notes) std::printf("    %s (the whole run %.1f ms)\n", n.toUtf8().constData(), ms);
    // A script may name its own THREE.
    r = s.code(QStringLiteral("THREE = 5; return THREE;"));
    CHECK(r.ok && r.returned.toInt() == 5 && !noted(r, "three.js loaded"));
    r = s.code(QStringLiteral("const THREE = {a: 1}; return THREE.a;"));
    CHECK(r.ok && r.returned.toInt() == 1 && !noted(r, "three.js loaded"));
}

// Every example of the reference: what it makes, measured.
TEST(three_examples_make_what_they_say)
{
    struct Want {
        const char* name;
        int objects;
        int triangles;  // -1: not checked
    };
    int n = 0;
    const dn::code::ThreeExample* ex = dn::code::threeExamples(n);
    CHECK(n >= 4);
    for (int i = 0; i < n; ++i) {
        Session s;
        QElapsedTimer t;
        t.start();
        auto r = s.code(QString::fromUtf8(ex[i].code));
        std::printf("  %s: %.1f ms%s\n", ex[i].name, double(t.nsecsElapsed()) / 1e6, r.ok ? "" : " FAILED");
        if (!r.ok) show(r);
        CHECK(r.ok);
        CHECK(!s.doc.objects().empty());  // card THREE-JS2: some examples make NURBS (as: 'nurbs')
        CHECK(s.doc.undoCount() == 1);
        for (const ON_Mesh* m : s.meshes()) CHECK(m->IsValid() && m->HasVertexNormals());
    }
    {  // The vase: a lathe round three.js's Y, so up the model's Z, 0 .. 120; round about the Z axis.
        Session s;
        auto r = s.code(exampleCode("lathe_vase"));
        CHECK(r.ok && s.meshes().size() == 1);
        const ON_Mesh* m = s.meshes().front();
        const ON_BoundingBox b = m->BoundingBox();
        printBox("vase", b);
        CHECK(near(b.m_min.z, 0, 1e-4) && near(b.m_max.z, 120, 1e-4));
        CHECK(near(b.m_min.x, -b.m_max.x, 0.5) && near(b.m_min.y, -b.m_max.y, 0.5) && b.m_max.x > 40);
        // 21 rings of 48 segments: (22 - 1) x 48 x 2 triangles, those at the bottom's centre (a corner twice) dropped.
        const QJsonObject ret = r.returned.toObject();
        std::printf("    vase: %d triangles kept, %d dropped, %d vertices\n", m->FaceCount(), ret.value(QStringLiteral("dropped")).toInt(), m->VertexCount());
        CHECK(m->FaceCount() + ret.value(QStringLiteral("dropped")).toInt() == 21 * 48 * 2);
        CHECK(ret.value(QStringLiteral("triangles")).toInt() == m->FaceCount());
        const dn::Object& o = s.doc.objects().front();
        CHECK(o.name == "Vase" && o.color == ON_Color(196, 120, 80));
    }
    {  // The knot: a closed solid (roadmap item 10: a circle swept along the knot's curve), lifted 60 along three.js's
       // Y = the model's Z; the material's colour.
        Session s;
        auto r = s.code(exampleCode("torus_knot"));
        CHECK(r.ok && s.meshes().empty() && s.doc.objects().size() == 1);
        const dn::Object& o = s.doc.objects().front();
        const ON_Brep* k = ON_Brep::Cast(o.geometry.get());
        CHECK(k != nullptr);
        if (k) {
            const ON_BoundingBox b = k->BoundingBox();
            printBox("knot", b);
            CHECK(k->IsValid() && k->IsSolid());
            CHECK(near((b.m_min.z + b.m_max.z) / 2, 60, 0.5));
            // Its ring lies in three.js's XY plane, which stands up here (XZ); its thin depth (three.js's z) is the model's y.
            CHECK(b.m_max.y - b.m_min.y < 0.6 * (b.m_max.z - b.m_min.z) && b.m_max.y - b.m_min.y < 0.6 * (b.m_max.x - b.m_min.x));
            CHECK(near(b.m_min.y, -b.m_max.y, 1e-2));
        }
        CHECK(o.name == "Knot" && o.color == ON_Color(0x2f, 0x7f, 0xd0));
    }
    {  // The plate: 120 x 80 grown by the bevel (2), 10 deep plus the bevel's 2 each side, four holes; welded closed.
        Session s;
        auto r = s.code(exampleCode("holed_plate"));
        CHECK(r.ok && s.meshes().size() == 1);
        const ON_Mesh* m = s.meshes().front();
        const ON_BoundingBox b = m->BoundingBox();
        printBox("plate", b);
        std::printf("    plate: %d triangles, %d vertices (three.js: non-indexed), closed %d\n", m->FaceCount(), m->VertexCount(), int(m->IsClosed()));
        CHECK(near(b.m_min.x, -62, 1e-3) && near(b.m_max.x, 62, 1e-3) && near(b.m_min.y, -42, 1e-3) && near(b.m_max.y, 42, 1e-3));
        CHECK(near(b.m_min.z, -2, 1e-3) && near(b.m_max.z, 12, 1e-3));
        CHECK(m->IsClosed());
        CHECK(m->VertexCount() < 3 * m->FaceCount());  // welded
        double vol = 0;
        CHECK(m->IsClosed() && (vol = volumeOf(*m)) > 0);
        const double holes = 4 * M_PI * 49;
        const double plate = 120 * 80 - (4 - M_PI) * 64;
        std::printf("    plate volume %.1f (the plate without its bevel: %.1f)\n", vol, (plate - holes) * 10);
        CHECK(vol > (plate - holes) * 10);
    }
    {  // The tube: 80 x 16 x 2 triangles along the curve; its z (three.js) is the model's -y.
        Session s;
        auto r = s.code(exampleCode("tube_on_curve"));
        CHECK(r.ok && s.meshes().size() == 1);
        const ON_Mesh* m = s.meshes().front();
        const ON_BoundingBox b = m->BoundingBox();
        printBox("tube", b);
        CHECK(m->FaceCount() == 80 * 16 * 2);
        CHECK(b.m_max.z > 60 && b.m_max.z < 75 && b.m_min.z < -3);  // three.js's y 0 .. 60, radius 6
        CHECK(b.m_min.y < -20 && b.m_max.y > 30);                   // three.js's z 20 at the second point, -30 at the third
        CHECK(s.doc.objects().front().color == ON_Color(0xc8, 0xa0, 0x40));
    }
    {  // A Group: five spheres, on a layer, in one group, turned as one about the model's Z (NURBS spheres: the default as).
        Session s;
        auto r = s.code(exampleCode("group_row"));
        CHECK(r.ok && r.returned.toInt() == 5 && s.doc.objects().size() == 5 && s.meshes().empty());
        if (s.doc.objects().size() != 5) return;
        int layer = -1;
        std::set<int> groups;
        for (const dn::Object& o : s.doc.objects()) {
            layer = o.layer;
            CHECK(o.groups.size() == 1);
            if (!o.groups.empty()) groups.insert(o.groups.front().id);
            CHECK(o.groups.empty() || o.groups.front().name == "Row");
        }
        CHECK(groups.size() == 1);
        CHECK(layer >= 0 && s.doc.layers()[size_t(layer)].name == "Spheres");
        const ON_BoundingBox last = s.doc.objects().back().geometry->BoundingBox();
        printBox("last sphere", last);
        // At three.js (120, 10, 0) turned 30 degrees about its Y: (120 cos 30, 10, -120 sin 30) -> model (103.9, 60, 10).
        const ON_3dPoint c = last.Center();
        CHECK(near(c.x, 120 * std::cos(M_PI / 6), 0.3) && near(c.y, 120 * std::sin(M_PI / 6), 0.3) && near(c.z, 10, 0.3));
    }
}

// The axes and units, indexed and non-indexed geometry, a mirrored matrix, triangles with no area, colours.
TEST(three_axes_units_and_geometry)
{
    Session s;
    auto r = s.code(QStringLiteral(R"(
const box = new THREE.Mesh(new THREE.BoxGeometry(2, 4, 6));
box.position.set(10, 0, 0);
// as: 'mesh' throughout: this test is about the mesh path (the default 'auto' makes these boxes NURBS).
const a = dn.addThree(box, { as: 'mesh' });
const b = dn.addThree(box, { as: 'mesh', yUp: false });
const c = dn.addThree(box, { as: 'mesh', scale: 10, color: '#ff8000' });
const d = dn.addThree(new THREE.BoxGeometry(2, 4, 6).toNonIndexed(), { as: 'mesh', name: 'flat', color: new THREE.Color(0, 1, 0) });
const m = new THREE.Mesh(new THREE.BoxGeometry(2, 4, 6));
m.scale.set(-1, 1, 1);
const e = dn.addThree(m, { as: 'mesh', color: 0x0000ff });
return [a.id, b.id, c.id, d.id, e.id];
)"));
    if (!r.ok) show(r);
    CHECK(r.ok && s.meshes().size() == 5);
    if (s.meshes().size() != 5) return;
    const auto ms = s.meshes();
    const ON_BoundingBox a = ms[0]->BoundingBox(), b = ms[1]->BoundingBox(), c = ms[2]->BoundingBox();
    printBox("yUp", a);
    printBox("yUp false", b);
    printBox("scale 10", c);
    // three.js's (2 wide x, 4 tall y, 6 deep z) at x 10: Z-up has it 4 tall in z and 6 deep in y.
    CHECK(near(a.m_min.x, 9, 1e-5) && near(a.m_max.x, 11, 1e-5) && near(a.m_min.y, -3, 1e-5) && near(a.m_max.y, 3, 1e-5) &&
          near(a.m_min.z, -2, 1e-5) && near(a.m_max.z, 2, 1e-5));
    CHECK(near(b.m_min.y, -2, 1e-5) && near(b.m_max.y, 2, 1e-5) && near(b.m_min.z, -3, 1e-5) && near(b.m_max.z, 3, 1e-5));
    CHECK(near(c.m_min.x, 90, 1e-4) && near(c.m_max.x, 110, 1e-4) && near(c.m_max.z, 20, 1e-4) && near(c.m_max.y, 30, 1e-4));
    // Indexed (24 vertices) and non-indexed (36 corners welded to the same 24: one normal per face) give the same mesh.
    CHECK(ms[0]->FaceCount() == 12 && ms[0]->VertexCount() == 24);
    CHECK(ms[3]->FaceCount() == 12 && ms[3]->VertexCount() == 24);
    for (const ON_Mesh* m : ms) CHECK(m->IsClosed() && volumeOf(*m) > 0);  // outward, the mirrored one too
    CHECK(near(volumeOf(*ms[0]), 48, 1e-3) && near(volumeOf(*ms[2]), 48000, 1e-1) && near(volumeOf(*ms[4]), 48, 1e-3));
    const auto& objs = s.doc.objects();
    CHECK(objs[0].color == ON_Color::UnsetColor);  // three.js's default white material: left unset
    CHECK(objs[2].color == ON_Color(255, 128, 0) && objs[3].color == ON_Color(0, 255, 0) && objs[4].color == ON_Color(0, 0, 255));
    CHECK(objs[3].name == "flat");
    // Outward normals: the top face's normals point up (+Z) in the first box.
    bool up = false;
    for (int i = 0; i < ms[0]->VertexCount(); ++i)
        if (near(ms[0]->m_V[i].z, 2, 1e-6) && ms[0]->m_N[i].z > 0.99) up = true;
    CHECK(up);

    // Triangles with no area or a corner twice dropped and counted; nothing left is an error.
    Session t;
    r = t.code(QStringLiteral(R"(
const g = new THREE.BufferGeometry();
g.setAttribute('position', new THREE.Float32BufferAttribute([0,0,0, 10,0,0, 0,10,0, 20,0,0, 30,0,0, 40,0,0], 3));
g.setIndex([0, 1, 2, 0, 0, 1, 3, 4, 5]);
const r = dn.addThree(g, { yUp: false });
return [r.triangles, r.dropped];
)"));
    if (!r.ok) show(r);
    CHECK(r.ok && r.returned.toArray().at(0).toInt() == 1 && r.returned.toArray().at(1).toInt() == 2);
    CHECK(noted(r, "2 triangles with no area"));
    r = t.code(QStringLiteral("const g = new THREE.BufferGeometry();\ng.setAttribute('position', new THREE.Float32BufferAttribute([0,0,0, 1,0,0, 2,0,0], 3));\ndn.addThree(g);"));
    CHECK(!r.ok && r.error.contains(QStringLiteral("no mesh with a triangle that has an area")) && r.line == 3);
    // Lines, points and hidden meshes are left out and named.
    r = t.code(QStringLiteral(R"(
const s = new THREE.Scene();
s.add(new THREE.Mesh(new THREE.SphereGeometry(5, 8, 6)));
const hidden = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1)); hidden.visible = false; hidden.name = 'ghost'; s.add(hidden);
s.add(new THREE.Line(new THREE.BufferGeometry().setFromPoints([new THREE.Vector3(), new THREE.Vector3(1, 1, 1)])));
const r = dn.addThree(s, { as: 'mesh' });
return [r.ids.length, r.skipped];
)"));
    if (!r.ok) show(r);
    CHECK(r.ok && r.returned.toArray().at(0).toInt() == 1);
    const QString skipped = QString::fromUtf8(QJsonDocument(r.returned.toArray().at(1).toArray()).toJson(QJsonDocument::Compact));
    std::printf("    skipped: %s\n", skipped.toUtf8().constData());
    CHECK(skipped.contains(QStringLiteral("ghost (hidden)")) && skipped.contains(QStringLiteral("Line (not a mesh)")));
    // Not a three.js object.
    r = t.code(QStringLiteral("dn.addThree({});"));
    CHECK(!r.ok && r.error.contains(QStringLiteral("give a three.js Mesh")) && r.line == 1);
}

// One undo step for the run; the same script again makes the same objects (a second run on another model).
TEST(three_undo_and_rerun)
{
    const QString code = exampleCode("tube_on_curve") .replace(QStringLiteral("return dn.addThree"), QStringLiteral("dn.addThree(new THREE.Mesh(new THREE.TorusKnotGeometry(10, 3, 64, 8)), { as: 'mesh' });\nreturn dn.addThree"));
    Session a, b;
    auto r = a.code(code);
    if (!r.ok) show(r);
    CHECK(r.ok && a.meshes().size() == 2 && a.doc.undoCount() == 1);
    CHECK(r.undo.contains(QStringLiteral("three test")));
    r = b.code(code);
    CHECK(r.ok && b.meshes().size() == 2);
    for (size_t i = 0; i < 2 && i < a.meshes().size() && i < b.meshes().size(); ++i) {
        const ON_Mesh* x = a.meshes()[i];
        const ON_Mesh* y = b.meshes()[i];
        CHECK(x->VertexCount() == y->VertexCount() && x->FaceCount() == y->FaceCount());
        CHECK(x->BoundingBox().m_min.DistanceTo(y->BoundingBox().m_min) == 0 && x->BoundingBox().m_max.DistanceTo(y->BoundingBox().m_max) == 0);
        bool same = true;
        for (int k = 0; k < x->VertexCount() && same; ++k) same = x->m_V[k] == y->m_V[k];
        CHECK(same);
    }
    CHECK(a.doc.undo());
    CHECK(a.doc.objects().empty());
    // A script that throws after adding takes the meshes back with it.
    Session c;
    r = c.code(QStringLiteral("dn.addThree(new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1)), { as: 'mesh' });\nthrow new Error('stop');"));
    CHECK(!r.ok && r.line == 2 && c.doc.objects().empty() && !c.doc.canUndo());
}

// A code generator with three.js: RunGenerator, a value changed (the same id), its lines replayed in a fresh document.
TEST(three_generator_replays)
{
    namespace gen = dn::gen;
    gen::forgetTrust();
    gen::Trust trust;
    trust.known = [](const std::string&) { return true; };
    trust.ask = [](const gen::Generator&, const std::string&) { return true; };
    gen::setTrust(trust);
    const std::string code =
        "// @param p integer 2 min=1 max=7\n"
        "// @param q integer 3 min=1 max=9\n"
        "const k = new THREE.Mesh(new THREE.TorusKnotGeometry(30, 8, 96, 12, params.p, params.q));\n"
        "dn.addThree(k, { name: 'Knot', as: 'mesh' });\n";
    gen::Generator g;
    g.name = "Knot";
    g.code = code;
    std::string why;
    g.params = gen::paramsFromComments(code, &why);
    CHECK(why.empty() && g.params.size() == 2);
    Session a;
    CHECK(gen::saveGenerator(a.doc, g, &why));
    CHECK(a.line("RunGenerator Name=Knot"));
    if (!a.said.empty()) std::printf("    %s", a.said.c_str());
    CHECK(a.meshes().size() == 1);
    if (a.meshes().size() != 1) return;
    const dn::ObjectId id = a.doc.objects().front().id;
    const ON_BoundingBox first = a.meshes().front()->BoundingBox();
    CHECK(a.line("RunGenerator Id=" + std::to_string(id) + " q=5"));
    CHECK(a.meshes().size() == 1 && a.doc.objects().front().id == id);
    const ON_BoundingBox second = a.meshes().front()->BoundingBox();
    CHECK(first.m_max.DistanceTo(second.m_max) > 1e-3 || first.m_min.DistanceTo(second.m_min) > 1e-3);
    const std::string lines = a.lines();
    std::printf("    lines:\n%s", lines.c_str());
    // A fresh document with only the generator: the lines make the same mesh.
    Session c;
    gen::Store only = gen::readStore(a.doc);
    only.runs.clear();
    dn::setDocumentText(c.doc, gen::kKey, gen::storeText(only));
    CHECK(c.line(lines));
    CHECK(c.meshes().size() == 1);
    if (c.meshes().size() == 1) {
        const ON_Mesh* x = a.meshes().front();
        const ON_Mesh* y = c.meshes().front();
        CHECK(x->VertexCount() == y->VertexCount() && x->FaceCount() == y->FaceCount());
        CHECK(x->BoundingBox().m_min.DistanceTo(y->BoundingBox().m_min) < 1e-9 && x->BoundingBox().m_max.DistanceTo(y->BoundingBox().m_max) < 1e-9);
    }
    gen::forgetTrust();
}

// The JavaScript script node's session: THREE in every item, loaded once (the session keeps it between items).
TEST(three_in_a_script_session)
{
    dn::code::CodeSession s(30);
    QString why;
    CHECK(s.ready());
    CHECK(s.prepareItems(QStringLiteral("const r = dn.addThree(new THREE.Mesh(new THREE.BoxGeometry(params.w, 1, 1)), { as: 'mesh' });\nreturn r.triangles;"), why));
    QElapsedTimer t;
    t.start();
    auto r1 = s.runItem(QJsonObject{{"w", 2}});
    const double first = double(t.nsecsElapsed()) / 1e6;
    t.restart();
    auto r2 = s.runItem(QJsonObject{{"w", 3}});
    const double second = double(t.nsecsElapsed()) / 1e6;
    std::printf("    node items: first %.1f ms (three.js loaded), second %.1f ms\n", first, second);
    if (!r1.ok) show(r1);
    if (!r2.ok) show(r2);
    CHECK(r1.ok && r2.ok && r1.returned.toInt() == 12 && r2.returned.toInt() == 12);
    CHECK(second < first);
}

// An error inside three.js is reported at the line of the script that called it.
TEST(three_error_line_is_the_scripts)
{
    Session s;
    auto r = s.code(QStringLiteral("const pts = [new THREE.Vector2(1, 0)];\n\n// a curve made of nothing\nconst c = new THREE.CatmullRomCurve3([]);\nconst g = new THREE.TubeGeometry(c, 8, 1, 4);\nreturn 1;"));
    if (r.ok) show(r);
    std::printf("    error: line %d: %s\n", r.line, r.error.toUtf8().constData());
    CHECK(!r.ok && r.line == 5);
    r = s.code(QStringLiteral("const v = new THREE.Vector3(1, 2, 3);\nv.noSuchMethod();"));
    CHECK(!r.ok && r.line == 2 && r.error.contains(QStringLiteral("noSuchMethod")));
    r = s.code(QStringLiteral("const s = new THREE.Shape();\ns.moveTo(0, 0);\nconst g = new THREE.ExtrudeGeometry(null, { depth: 1 });\nreturn 1;"));
    std::printf("    error: line %d: %s\n", r.line, r.error.toUtf8().constData());
    CHECK(!r.ok && r.line == 3);
}
