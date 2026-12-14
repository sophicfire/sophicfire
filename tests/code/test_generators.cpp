// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CODEGEN (docs/commands/code_generators.md): code generators kept in the model (core/Generators.h). Saved with typed
// parameters, run as RunGenerator (one undo step; the script in a model of its own, what it made landed), run again with a
// value changed keeping the ids, the steps done after (Crease on picked edges, FitBase) run again on the new shape, counts
// that differ said, the RunGenerator lines replayed in a fresh document from the 3dm's kept script, the hash check, a
// model from elsewhere asked about before its script first runs, and the paused-domain refusal inside a generator.
#include <QCoreApplication>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>

#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Generators.h"
#include "core/History.h"
#include "core/MeshSubDParts.h"
#include "core/NamedItems.h"
#include "core/ObjectDesign.h"
#include "core/ObjectInfo.h"
#include "core/PausedDomains.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/ToolsFiles.h"
#include "../testing.h"

namespace {

namespace gen = dn::gen;

// The worked example of the guide: a 6-station half body from length / width / height, written as one SectionCage line
// (code computes the table, the command lands the cage).
const char* const kBody = R"JS(// A car-like half body: 6 stations along x, 7 points each from the roof's centre round to the floor's centre.
// @param length number 4500 min=3000 max=6000 step=10 overall length along x
// @param width number 2000 min=1400 max=2600 overall width (both sides)
// @param height number 1400 min=1000 max=2000 roof height
const L = params.length, W = params.width / 2, H = params.height;
const at = [0, 0.1, 0.3, 0.6, 0.8, 0.96];          // stations, shares of the length
const roof = [0.37, 0.5, 0.62, 1.0, 0.82, 0.64];  // each station's top, a share of the height
const half = [0.84, 0.95, 0.99, 1.0, 0.97, 0.86]; // each station's half width, a share of W
const sec = (r, w) => {
  const s = Math.min(0.9 * r, 0.58);
  return [[0, r], [0.62 * w, 0.98 * r], [0.92 * w, s], [w, 0.2 + (s - 0.2) * 0.5], [0.99 * w, 0.2], [0.8 * w, 0.11], [0, 0.11]];
};
const table = at.map((a, i) => (a * L).toFixed(1) + ':' +
  sec(roof[i], half[i]).map(p => (p[0] * W).toFixed(1) + ',' + (p[1] * H).toFixed(1)).join(';')).join('/');
dn.command('SectionCage Axis=X Mirror=Yes Cap=Both Crease=shoulder@p2 Table=' + table);
)JS";

// A row of n boxes (its count follows a parameter).
const char* const kRow = R"JS(// @param n integer 3 min=1 max=20
// @param gap number 30
for (let i = 0; i < params.n; i++) dn.box([i * (20 + params.gap), 0, 0], [i * (20 + params.gap) + 20, 20, 10]);
)JS";

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::ActionRecorder rec{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::setHistoryMessages([this](const std::string& m) { said += m + "\n"; });  // card CODEGEN2: a run not followed
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.setActionTap({[this](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                              rec.commandStarted(n, a, h);
                          },
                          [this](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                          [this](const std::string& n, bool f) { rec.commandEnded(n, f); }});
    }
    ~Session() { dn::setHistoryMessages({}); }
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
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    ON_BoundingBox box(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o && o->geometry ? o->geometry->BoundingBox() : ON_BoundingBox();
    }
    dn::ObjectId last() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
};

gen::Generator generatorOf(const std::string& name, const std::string& code)
{
    gen::Generator g;
    g.name = name;
    g.code = code;
    std::string why;
    g.params = gen::paramsFromComments(code, &why);
    CHECK(why.empty());
    return g;
}

// Every ask said yes or no, counted.
struct Asker {
    int asked = 0;
    bool answer = false;
    std::string why;
    void install()
    {
        gen::forgetTrust();
        gen::Trust t;
        t.known = [](const std::string&) { return false; };
        t.ask = [this](const gen::Generator&, const std::string& w) {
            ++asked;
            why = w;
            return answer;
        };
        gen::setTrust(t);
    }
};

size_t creases(const ON_SubD* s) { return s ? dn::subdNet(*s).creases.size() : 0; }

}  // namespace

// Parameters declared in comments and as JSON; values read as their type, kept in range; the line's words.
TEST(gen_params_and_values)
{
    std::string why;
    const auto ps = gen::paramsFromComments(kBody, &why);
    CHECK(why.empty() && ps.size() == 3);
    CHECK(ps.size() == 3 && ps[0].name == "length" && ps[0].type == "number" && ps[0].value.n == 4500 && ps[0].min && *ps[0].min == 3000 &&
          ps[0].max && *ps[0].max == 6000 && ps[0].step && *ps[0].step == 10 && ps[0].about == "overall length along x");
    std::string note;
    auto v = gen::valueOfWord(ps[0], "7000", &why, &note);
    CHECK(v && v->n == 6000 && note.find("above its max") != std::string::npos);
    const auto row = gen::paramsFromComments(kRow, &why);
    CHECK(row.size() == 2 && row[0].type == "integer");
    note.clear();
    v = gen::valueOfWord(row[0], "4.6", &why, &note);
    CHECK(v && v->n == 5 && note.find("rounded") != std::string::npos);
    CHECK(!gen::valueOfWord(row[0], "four", &why, &note));
    auto b = gen::paramFromJson("closed", dn::json::Value::boolean(true), &why);
    CHECK(b && b->type == "boolean" && gen::valueWord(*b, b->value) == "Yes");
    auto pt = gen::paramFromJson("base", *dn::json::parse("[1, 2, 3]"), &why);
    CHECK(pt && pt->type == "point" && gen::valueWord(*pt, pt->value) == "1,2,3");
    auto ls = gen::paramFromJson("stations", *dn::json::parse(R"({"type": "list", "value": [0, 800, 1600]})"), &why);
    CHECK(ls && ls->type == "list" && gen::valueWord(*ls, ls->value) == "0;800;1600");
    auto tx = gen::paramFromJson("label", dn::json::Value::string("two words"), &why);
    CHECK(tx && tx->type == "text" && gen::valueWord(*tx, tx->value) == "\"two words\"");
    const auto words = dn::macroWords("RunGenerator Name=X label=\"two words\" base=1,2,3");
    CHECK(words.size() == 4 && words[2] == "label=two words");
    CHECK(!gen::paramFromJson("Id", dn::json::Value::number(1), &why) && why.find("RunGenerator's own words") != std::string::npos);
    CHECK(!gen::paramFromJson("w", *dn::json::parse(R"({"type": "number", "value": 5, "min": 9, "max": 1})"), &why));
}

// Saved, run as a command: one object, one undo step, made_by names the generator and its values, the whole line written.
TEST(gen_save_and_run)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    CHECK(gen::saveGenerator(s.doc, generatorOf("Body", kBody), &why));
    const gen::Store st = gen::readStore(s.doc);
    CHECK(st.generators.size() == 1 && st.generators[0].sha256 == gen::digest(kBody) && gen::trusted(st.generators[0]));
    const size_t steps = s.doc.undoCount();
    CHECK(s.line("RunGenerator Name=Body"));
    CHECK(asker.asked == 0);  // saved here: trusted
    std::printf("    %s", s.said.c_str());
    CHECK(s.doc.objects().size() == 1);
    const dn::ObjectId id = s.last();
    const ON_SubD* c = s.subd(id);
    CHECK(c && c->FaceCount() > 40);
    const ON_BoundingBox bb = s.box(id);
    CHECK(std::abs(bb.Max().x - bb.Min().x - 0.96 * 4500) < 1 && std::abs(bb.Max().y - bb.Min().y - 2000) < 1);
    CHECK(s.doc.undoCount() == steps + 1);
    const std::string l = s.lines();
    CHECK(l.find("RunGenerator Name=Body length=4500 width=2000 height=1400") != std::string::npos);
    const dn::Object* o = s.doc.find(id);
    CHECK(o && std::find(o->tags.begin(), o->tags.end(), "gen:body") != o->tags.end());  // tags are kept in lower case
    CHECK(o && o->madeBy && o->madeBy->command == "RunGenerator");
    const std::string mb = dn::madeByInfo(s.doc, *o).json();
    CHECK(mb.find("\"generator\"") != std::string::npos && mb.find("\"length\":4500") != std::string::npos && mb.find("set_history_value") != std::string::npos);
    // The cage's own texts came with it (the shoulder's loop by name).
    bool loop = false;
    for (const auto& [k, v] : o->userStrings) loop = loop || k == "cage.loop.shoulder";
    CHECK(loop);
    // Unknown parameters and generators are said.
    CHECK(!s.line("RunGenerator Name=Body lenght=4000"));
    CHECK(s.said.find("no parameter lenght") != std::string::npos && s.said.find("length, width, height") != std::string::npos);
    CHECK(!s.line("RunGenerator Name=Nope"));
    CHECK(s.said.find("no generator Nope") != std::string::npos);
    CHECK(s.line("RunGenerator List"));
    CHECK(s.said.find("Body") != std::string::npos && s.said.find("run r1") != std::string::npos);
    CHECK(s.doc.objects().size() == 1);
}

// Run again with a value changed: the same id, the new shape; the steps done after it (Crease on picked edges, FitBase)
// kept with the run and run again on the new shape; undo takes the re-run back whole.
TEST(gen_rerun_keeps_ids_and_steps_after)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    CHECK(gen::saveGenerator(s.doc, generatorOf("Body", kBody), &why));
    CHECK(s.line("RunGenerator Name=Body"));
    const dn::ObjectId id = s.last();
    const size_t baseCreases = creases(s.subd(id));
    CHECK(baseCreases > 0);
    // A reference to fit to, then the steps on the cage: three edges creased, then fitted.
    CHECK(s.line("Sphere 2200,0,700 1100"));
    const dn::ObjectId ref = s.last();
    const dn::SubDNumbering num = dn::subdNumbering(*s.subd(id));
    std::vector<dn::SubDPart> parts;
    for (int e : {40, 41, 42}) parts.push_back({id, dn::SubDPartEdge, num.idOf(dn::PartKind::Edge, e)});
    s.doc.setSubDParts(parts);
    CHECK(s.line("Crease"));
    const size_t withCreases = creases(s.subd(id));
    CHECK(withCreases >= baseCreases + 1);
    CHECK(s.line("SelID #" + std::to_string(id) + "\nFitBase Target=" + std::to_string(ref) + " Iterations=6 KeepCreases=Yes"));
    gen::Store st = gen::readStore(s.doc);
    CHECK(st.runs.size() == 1 && st.runs[0].after.size() == 2);
    if (st.runs.size() == 1 && st.runs[0].after.size() == 2) {
        CHECK(st.runs[0].after[0].back() == "Crease");
        CHECK(st.runs[0].after[1].back().rfind("FitBase", 0) == 0);
    }
    const ON_BoundingBox fitted = s.box(id);
    // set_history_value's line: the same id, shorter, the creases and the fit made again on it.
    const size_t steps = s.doc.undoCount();
    CHECK(s.line("RunGenerator Id=" + std::to_string(id) + " length=4200"));
    std::printf("    %s", s.said.c_str());
    CHECK(s.said.find("keeping their ids") != std::string::npos && s.said.find("2 step(s)") != std::string::npos);
    CHECK(s.doc.find(id) != nullptr && s.doc.objects().size() == 2);
    CHECK(creases(s.subd(id)) == withCreases);
    CHECK(s.doc.undoCount() == steps + 1);
    const ON_BoundingBox after = s.box(id);
    CHECK(after.Max().x - after.Min().x < fitted.Max().x - fitted.Min().x - 50);
    // The fit ran again: not the plain cage of length 4200.
    {
        Session plain;
        CHECK(gen::saveGenerator(plain.doc, generatorOf("Body", kBody), &why));
        CHECK(plain.line("RunGenerator Name=Body length=4200"));
        const ON_BoundingBox p = plain.box(plain.last());
        CHECK(p.Min().DistanceTo(after.Min()) + p.Max().DistanceTo(after.Max()) > 1);
    }
    st = gen::readStore(s.doc);
    CHECK(st.runs.size() == 1 && st.runs[0].values.num("length") == 4200 && st.runs[0].after.size() == 2);
    CHECK(s.lines().find("RunGenerator Id=" + std::to_string(id) + " length=4200 width=2000 height=1400") != std::string::npos);
    // The re-run did not keep itself (nor the steps it ran again) as a step after.
    CHECK(st.runs.size() == 1 && st.runs[0].after.size() == 2);
    // Undo: the run as it was (4500, fitted).
    s.doc.undo();
    const ON_BoundingBox back = s.box(id);
    CHECK(std::abs((back.Max().x - back.Min().x) - (fitted.Max().x - fitted.Min().x)) < 1e-6);
    CHECK(gen::readStore(s.doc).runs[0].values.num("length") == 4500);
    // Undoing FitBase takes its kept step away too.
    s.doc.undo();
    CHECK(gen::readStore(s.doc).runs[0].after.size() == 1);
}

// A run that makes more or fewer objects: the old ones replaced by new ids, said; the steps after it not run again.
TEST(gen_counts_differ)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    CHECK(gen::saveGenerator(s.doc, generatorOf("Row", kRow), &why));
    CHECK(s.line("RunGenerator Name=Row"));
    CHECK(s.doc.objects().size() == 3);
    const dn::ObjectId first = s.doc.objects().front().id;
    CHECK(s.line("SelID #" + std::to_string(first) + "\nMove 0,0,0 0,0,50"));
    CHECK(gen::readStore(s.doc).runs[0].after.size() == 1);
    CHECK(s.line("RunGenerator Id=" + std::to_string(first) + " gap=40"));  // same count: in place, the move again
    CHECK(s.doc.find(first) && std::abs(s.box(first).Min().z - 50) < 1e-6);
    CHECK(s.line("RunGenerator Id=" + std::to_string(first) + " n=5"));
    std::printf("    %s", s.said.c_str());
    CHECK(s.said.find("the counts differ") != std::string::npos && s.said.find("not run again") != std::string::npos);
    CHECK(s.doc.objects().size() == 5 && !s.doc.find(first));
    CHECK(gen::readStore(s.doc).runs.size() == 1 && gen::readStore(s.doc).runs[0].after.empty());
}

// The lines of the "All actions" page replayed in a fresh document that holds the generator (read from the saved 3dm):
// the same objects at the same ids, with the same shape.
TEST(gen_replay_from_history_fresh_document)
{
    Asker asker;
    asker.install();
    Session a;
    std::string why;
    CHECK(gen::saveGenerator(a.doc, generatorOf("Body", kBody), &why));
    CHECK(a.line("RunGenerator Name=Body width=1900"));
    const dn::ObjectId id = a.last();
    const dn::SubDNumbering num = dn::subdNumbering(*a.subd(id));
    a.doc.setSubDParts({{id, dn::SubDPartEdge, num.idOf(dn::PartKind::Edge, 40)}, {id, dn::SubDPartEdge, num.idOf(dn::PartKind::Edge, 41)}});
    CHECK(a.line("Crease"));
    CHECK(a.line("RunGenerator Id=" + std::to_string(id) + " length=4200"));
    const std::string lines = a.lines();
    std::printf("    lines:\n%s", lines.c_str());
    // Saved and read back: the script and its runs come with the model.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_codegen_test.3dm").string();
    CHECK(dn::write3dm(a.doc, path, &why));
    dn::Document b;
    CHECK(dn::read3dm(b, path, &why));
    std::filesystem::remove(path);
    const gen::Store sb = gen::readStore(b);
    CHECK(sb.generators.size() == 1 && sb.generators[0].code == kBody && sb.runs.size() == 1);
    CHECK(sb.generators.size() == 1 && gen::unchanged(sb.generators[0]) && gen::trusted(sb.generators[0]));
    if (const dn::Object* o = b.find(id)) CHECK(gen::runOfObject(sb, b, id) != nullptr && o->uuid == a.doc.find(id)->uuid);
    // A fresh document holding only the generator: the lines make the same thing.
    Session c;
    gen::Store only = sb;
    only.runs.clear();
    dn::setDocumentText(c.doc, gen::kKey, gen::storeText(only));
    CHECK(c.line(lines));
    std::printf("    %s", c.said.c_str());
    CHECK(c.doc.objects().size() == a.doc.objects().size());
    const ON_SubD* x = a.subd(id);
    const ON_SubD* y = c.subd(id);
    CHECK(x && y && x->VertexCount() == y->VertexCount() && creases(x) == creases(y));
    CHECK(a.box(id).Min().DistanceTo(c.box(id).Min()) < 1e-6 && a.box(id).Max().DistanceTo(c.box(id).Max()) < 1e-6);
}

// The hash: a script changed in the file since it was saved is not run without the person's yes; a yes seals it again.
TEST(gen_hash_check)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    CHECK(gen::saveGenerator(s.doc, generatorOf("Row", kRow), &why));
    gen::Store st = gen::readStore(s.doc);
    st.generators[0].code += "\ndn.box([0, 100, 0], [10, 110, 10]);";  // changed in the file, the hash kept as it was
    dn::setDocumentText(s.doc, gen::kKey, gen::storeText(st));
    CHECK(!gen::unchanged(gen::readStore(s.doc).generators[0]) && !gen::trusted(gen::readStore(s.doc).generators[0]));
    asker.answer = false;
    CHECK(!s.line("RunGenerator Name=Row"));
    CHECK(asker.asked == 1 && asker.why.find("changed since it was saved") != std::string::npos);
    CHECK(s.said.find("did not allow") != std::string::npos && s.doc.objects().empty());
    asker.answer = true;
    CHECK(s.line("RunGenerator Name=Row"));
    CHECK(asker.asked == 2 && s.doc.objects().size() == 4);
    const gen::Generator g = gen::readStore(s.doc).generators[0];
    CHECK(gen::unchanged(g) && gen::trusted(g));  // sealed again by the yes
    CHECK(s.line("RunGenerator Id=" + std::to_string(s.last()) + " gap=50"));
    CHECK(asker.asked == 2);
}

// A model from elsewhere (its script saved by another Sophicfire: not trusted here) is asked about before its script first
// runs; a no runs nothing, a yes is kept (not asked again).
TEST(gen_foreign_model_asks_first)
{
    Asker asker;
    asker.install();
    Session other;
    std::string why;
    const std::string code = std::string(kRow) + "// from elsewhere\n";
    CHECK(gen::saveGenerator(other.doc, generatorOf("Row", code), &why));
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_codegen_foreign.3dm").string();
    CHECK(dn::write3dm(other.doc, path, &why));
    asker.install();  // "another Sophicfire": nothing trusted here
    Session s;
    CHECK(dn::read3dm(s.doc, path, &why));
    std::filesystem::remove(path);
    CHECK(!gen::trusted(gen::readStore(s.doc).generators.at(0)));
    asker.answer = false;
    CHECK(!s.line("RunGenerator Name=Row"));
    CHECK(asker.asked == 1 && asker.why.find("model from elsewhere") != std::string::npos && s.doc.objects().empty());
    asker.answer = true;
    CHECK(s.line("RunGenerator Name=Row n=2"));
    CHECK(asker.asked == 2 && s.doc.objects().size() == 2);
    CHECK(s.line("RunGenerator Name=Row n=1"));
    CHECK(asker.asked == 2 && s.doc.objects().size() == 3);
}

// Domains paused for AI clients are refused inside a generator as everywhere (the window's guard: here, always on).
TEST(gen_paused_refusal_inside)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    gen::setGuard([](const std::string& cmd) { return dn::paused::commandMessage(cmd); });
    gen::Generator g;
    g.name = "Car";
    g.code = "dn.command('Vehicle Type=sedan');";
    CHECK(gen::saveGenerator(s.doc, g, &why));
    CHECK(!s.line("RunGenerator Name=Car"));
    std::printf("    %s", s.said.c_str());
    CHECK(s.said.find("paused for AI clients") != std::string::npos && s.doc.objects().empty());
    // A generator that keeps to the rest still runs under the guard.
    CHECK(gen::saveGenerator(s.doc, generatorOf("Body", kBody), &why));
    CHECK(s.line("RunGenerator Name=Body"));
    CHECK(s.doc.objects().size() == 1);
    gen::setGuard({});
}

// ---- card CODEGEN2 ----------------------------------------------------------------------------------------------------

namespace {

// Reads a reference by id: its box (dn.get), a section across it (dn.section) and a check (dn.check), and puts a box on it.
const char* const kOnTop = R"JS(// @param ref object - the reference to stand on
// @param h number 10 min=1
const r = dn.get(params.ref);
const cut = dn.section(params.ref, {x: (r.min[0] + r.max[0]) / 2});
const c = dn.check({ids: [params.ref], checks: ['volume']});
if (!cut.length) throw new Error('no section');
if (!c.pass) throw new Error('check failed');
dn.box([r.min[0], r.min[1], r.max[2]], [r.max[0], r.max[1], r.max[2] + params.h]);
)JS";

// A half body whose station count is a parameter, its stations' sizes read off a reference (the highest and widest point
// of its section at each station), with a named line creased (shoulder) and a named line left soft (belt).
const char* const kStations = R"JS(// @param ref object - the reference the stations are read from
// @param stations integer 6 min=4 max=20
const r = dn.get(params.ref);
const n = params.stations, L = r.max[0] - r.min[0];
const rows = [];
for (let i = 0; i < n; i++) {
  const x = r.min[0] + L * (0.02 + 0.96 * i / (n - 1));
  const cut = dn.section(params.ref, {x: x});
  let top = 0, wide = 0;
  for (const loop of cut) { top = Math.max(top, loop.max[2]); wide = Math.max(wide, loop.max[1]); }
  const H = Math.max(top, 200), W = Math.max(wide, 200);
  const pts = [[0, H], [0.6 * W, 0.98 * H], [0.95 * W, 0.7 * H], [W, 0.45 * H], [0.97 * W, 0.2 * H], [0.8 * W, 0.1 * H], [0, 0.1 * H]];
  rows.push(x.toFixed(1) + ':' + pts.map(p => p[0].toFixed(1) + ',' + p[1].toFixed(1)).join(';'));
}
dn.command('SectionCage Axis=X Mirror=Yes Cap=Both Crease=shoulder@p2,belt@p4:soft Table=' + rows.join('/'));
)JS";

std::vector<int> listOf(const std::string& text)
{
    std::vector<int> out;
    std::string cur;
    for (char c : text + ",") {
        if (c == ',') {
            if (!cur.empty()) out.push_back(std::atoi(cur.c_str()));
            cur.clear();
        } else {
            cur += c;
        }
    }
    return out;
}
std::string userText(const dn::Document& doc, dn::ObjectId id, const std::string& key)
{
    if (const dn::Object* o = doc.find(id))
        for (const auto& [k, v] : o->userStrings)
            if (k == key) return v;
    return {};
}
// The creased edges of a SubD, as list_edges numbers.
std::set<int> creasedEdges(const ON_SubD& s)
{
    const dn::SubDNumbering num = dn::subdNumbering(s);
    std::set<int> out;
    for (int e = 0; e < num.count(dn::PartKind::Edge); ++e)
        if (num.net.isCrease(num.edges[size_t(e)].first, num.edges[size_t(e)].second)) out.insert(e);
    return out;
}

}  // namespace

// Object inputs: given by id or by a unique name; the script reads them (dn.get, dn.section, dn.check) and they do not
// land again; a name several objects have, a missing one, are said; changing or deleting an input is refused, as are
// dn.intent and dn.nodes.
TEST(gen2_object_inputs_read_only)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    CHECK(s.line("Box 0,0,0 100,60,0 40"));
    const dn::ObjectId ref = s.last();
    CHECK(gen::saveGenerator(s.doc, generatorOf("OnTop", kOnTop), &why));
    const gen::Store store = gen::readStore(s.doc);
    const gen::Generator* g = gen::findGenerator(store, "OnTop");
    if (g)
        for (const auto& p : g->params) std::printf("    param %s %s '%s'\n", p.name.c_str(), p.type.c_str(), p.about.c_str());
    CHECK(g && g->params.size() == 2 && g->params[0].type == "object" && g->params[0].about == "the reference to stand on");
    CHECK(s.line("RunGenerator Name=OnTop ref=" + std::to_string(ref)));
    std::printf("    %s", s.said.c_str());
    CHECK(s.doc.objects().size() == 2 && s.said.find("read input object(s) " + std::to_string(ref)) != std::string::npos);
    const dn::ObjectId top = s.last();
    CHECK(std::abs(s.box(top).Min().z - 40) < 1e-6 && std::abs(s.box(top).Max().z - 50) < 1e-6);
    CHECK(gen::readStore(s.doc).runs.at(0).inputs.size() == 1);
    CHECK(s.lines().find("RunGenerator Name=OnTop ref=" + std::to_string(ref) + " h=10") != std::string::npos);
    // By name.
    s.doc.setObjectName(ref, "Plinth");
    CHECK(s.line("RunGenerator Name=OnTop ref=Plinth h=5"));
    CHECK(s.doc.objects().size() == 3);
    // A name two objects have; none given; no such object.
    CHECK(s.line("Box 200,0,0 210,10,0 10"));
    s.doc.setObjectName(s.last(), "Plinth");
    CHECK(!s.line("RunGenerator Name=OnTop ref=Plinth"));
    CHECK(s.said.find("2 objects are named \"Plinth\"") != std::string::npos);
    CHECK(!s.line("RunGenerator Name=OnTop"));
    CHECK(s.said.find("parameter ref is an object: give its id or name") != std::string::npos);
    CHECK(!s.line("RunGenerator Name=OnTop ref=999"));
    CHECK(s.said.find("there is no object 999") != std::string::npos);
    // Changing an input: refused at the call (dn.transform, dn.remove), or after (a command that moved it): nothing lands.
    const size_t before = s.doc.objects().size();
    for (const char* code : {"dn.move(params.ref, [0, 0, 10]);", "dn.remove(params.ref);",
                             "dn.command('SelNone'); dn.command('SelID #' + params.ref); dn.command('Move 0,0,0 0,0,5'); dn.box([0,0,0],[1,1,1]);",
                             "dn.intent({op: 'hole', on: {id: params.ref, face: 0}, diameter: 6});", "dn.nodes({op: 'list'});"}) {
        gen::Generator bad;
        bad.name = "Bad";
        bad.code = std::string("// @param ref object\n") + code;
        bad.params = gen::paramsFromComments(bad.code, &why);
        CHECK(gen::saveGenerator(s.doc, bad, &why));
        CHECK(!s.line("RunGenerator Name=Bad ref=" + std::to_string(ref)));
        std::printf("    %s", s.said.substr(0, 400).c_str());
        CHECK(s.said.find("input") != std::string::npos || s.said.find("not offered inside a code generator") != std::string::npos);
        CHECK(s.doc.objects().size() == before && s.box(ref).Min().z == 0);
    }
}

// A run follows its inputs: the reference moved, the run is made again in the same step (ids kept), the move is not kept
// as a step after the run; one undo takes both back.
TEST(gen2_inputs_followed)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    CHECK(s.line("Box 0,0,0 100,60,0 40"));
    const dn::ObjectId ref = s.last();
    CHECK(gen::saveGenerator(s.doc, generatorOf("OnTop", kOnTop), &why));
    CHECK(s.line("RunGenerator Name=OnTop ref=" + std::to_string(ref)));
    const dn::ObjectId top = s.last();
    const size_t steps = s.doc.undoCount();
    CHECK(s.line("SelNone\nSelID #" + std::to_string(ref) + "\nMove 0,0,0 0,0,25"));
    std::printf("    %s", s.said.c_str());
    CHECK(s.doc.find(top) && std::abs(s.box(top).Min().z - 65) < 1e-6);
    CHECK(s.doc.undoCount() == steps + 1);
    CHECK(gen::readStore(s.doc).runs.at(0).after.empty());
    CHECK(s.doc.isSelected(ref) && !s.doc.isSelected(top));  // the selection left as the person had it
    s.doc.undo();
    CHECK(std::abs(s.box(ref).Min().z) < 1e-6 && std::abs(s.box(top).Min().z - 40) < 1e-6);
    // A generator not trusted here is not run again by itself (said, not asked).
    asker.install();
    asker.answer = false;
    CHECK(s.line("SelNone\nSelID #" + std::to_string(ref) + "\nMove 0,0,0 10,0,0"));
    std::printf("    %s", s.said.c_str());
    CHECK(std::abs(s.box(top).Min().x) < 1e-6 && asker.asked == 0 && s.said.find("not trusted here") != std::string::npos);
}

// The steps after a run kept in lasting words: a crease on a named loop, then FitBase; the station count changed (6 -> 8):
// the creases land on the same named loops of the new cage. An edge on no loop: found by place or refused, said.
TEST(gen2_named_loops_across_topology)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    CHECK(s.line("Box -100,-900,0 4100,900,0 1300"));
    const dn::ObjectId ref = s.last();
    CHECK(gen::saveGenerator(s.doc, generatorOf("Stations", kStations), &why));
    CHECK(s.line("RunGenerator Name=Stations ref=" + std::to_string(ref)));
    std::printf("    %s", s.said.substr(0, 300).c_str());
    const dn::ObjectId cage = s.last();
    CHECK(s.subd(cage) != nullptr);
    const std::vector<int> belt = listOf(userText(s.doc, cage, "cage.loop.belt")), shoulder = listOf(userText(s.doc, cage, "cage.loop.shoulder"));
    CHECK(!belt.empty() && !shoulder.empty());
    const std::set<int> got0 = creasedEdges(*s.subd(cage));
    // Crease the belt (a named loop, soft till now) with its edges picked.
    const dn::SubDNumbering num = dn::subdNumbering(*s.subd(cage));
    std::vector<dn::SubDPart> parts;
    for (int e : belt) parts.push_back({cage, dn::SubDPartEdge, num.idOf(dn::PartKind::Edge, e)});
    s.doc.setSubDParts(parts);
    CHECK(s.line("Crease"));
    CHECK(s.line("SelNone\nSelID #" + std::to_string(cage) + "\nFitBase Target=" + std::to_string(ref) + " Iterations=4 KeepCreases=Yes"));
    gen::Store st = gen::readStore(s.doc);
    CHECK(st.runs.size() == 1 && st.runs[0].after.size() == 2);
    std::string kept;
    if (!st.runs.empty())
        for (const auto& step : st.runs[0].after)
            for (const auto& l : step) kept += l + " | ";
    std::printf("    kept: %s\n", kept.c_str());
    CHECK(kept.find("/loop:belt") != std::string::npos);
    const std::set<int> got6 = creasedEdges(*s.subd(cage));
    for (int e : belt) CHECK(got6.count(e));
    for (int e : shoulder) CHECK(got6.count(e));
    CHECK(got6.size() == got0.size() + belt.size());
    // 6 -> 8 stations: the same id, both steps run again, the creases on the new cage's shoulder and belt.
    CHECK(s.line("RunGenerator Id=" + std::to_string(cage) + " stations=8"));
    std::printf("    %s", s.said.c_str());
    CHECK(s.said.find("keeping their ids") != std::string::npos && s.said.find("2 step(s)") != std::string::npos);
    const std::vector<int> belt8 = listOf(userText(s.doc, cage, "cage.loop.belt")), shoulder8 = listOf(userText(s.doc, cage, "cage.loop.shoulder"));
    CHECK(belt8.size() == belt.size() * 7 / 5 && shoulder8.size() == shoulder.size() * 7 / 5);
    const std::set<int> got8 = creasedEdges(*s.subd(cage));
    for (int e : belt8) CHECK(got8.count(e));
    for (int e : shoulder8) CHECK(got8.count(e));
    // Exactly the cage's own creases at 8 stations and the belt: none landed off the named loops.
    Session plain;
    CHECK(gen::saveGenerator(plain.doc, generatorOf("Stations", kStations), &why));
    CHECK(plain.line("Box -100,-900,0 4100,900,0 1300"));
    CHECK(plain.line("RunGenerator Name=Stations stations=8 ref=" + std::to_string(plain.last())));
    CHECK(got8.size() == creasedEdges(*plain.subd(plain.last())).size() + belt8.size());
    std::printf("    creased: %zu edges at 6 stations, %zu at 8 (belt %zu -> %zu, shoulder %zu -> %zu)\n", got6.size(), got8.size(), belt.size(), belt8.size(),
                shoulder.size(), shoulder8.size());
    // An edge on no loop creased, then the count changed again: found by where it was, or refused and said; never
    // creased somewhere else.
    const dn::SubDNumbering num8 = dn::subdNumbering(*s.subd(cage));
    int lone = -1;
    for (int e = 0; e < num8.count(dn::PartKind::Edge) && lone < 0; ++e)
        if (!got8.count(e) && num8.net.facesOf(num8.edges[size_t(e)].first, num8.edges[size_t(e)].second).size() == 2) lone = e;
    s.doc.setSubDParts({{cage, dn::SubDPartEdge, num8.idOf(dn::PartKind::Edge, lone)}});
    CHECK(s.line("Crease"));
    CHECK(s.line("RunGenerator Id=" + std::to_string(cage) + " stations=5"));
    std::printf("    %s", s.said.c_str());
    CHECK(s.said.find("keeping their ids") != std::string::npos);
    const bool refused = s.said.find("no longer exists after the change") != std::string::npos;
    CHECK(refused || s.said.find("3 step(s)") != std::string::npos);
    const std::vector<int> belt5 = listOf(userText(s.doc, cage, "cage.loop.belt"));
    const std::set<int> got5 = creasedEdges(*s.subd(cage));
    for (int e : belt5) CHECK(got5.count(e));
}

// Saving a generator from the window tells the "All actions" page once: its note, no "done by hand" line for the save.
TEST(gen2_save_noted_once)
{
    Asker asker;
    asker.install();
    Session s;
    std::string why;
    CHECK(gen::saveNoted(s.doc, &s.rec, generatorOf("Row", kRow), &why, "Save generator Row", "generator Row saved in the model"));
    CHECK(s.line("RunGenerator Name=Row"));
    const std::string l = s.lines();
    std::printf("    %s", l.c_str());
    CHECK(l.find("generator Row saved in the model") != std::string::npos && l.find("done by hand") == std::string::npos);
    CHECK(l.find("RunGenerator Name=Row") != std::string::npos);
}
