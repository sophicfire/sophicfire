// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61D: the form language comparison sheet (FormSheet.h).
#include "core/FormSheet.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>

#include <opennurbs.h>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FormBase.h"
#include "core/FormStyle.h"
#include "core/ToolsFiles.h"

namespace dn::form {

namespace {

namespace st = dn::style;

std::string upper(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string beforeMark(const std::string& s)
{
    size_t p = std::string::npos;
    for (const char* b : {" (", "(", "（", ":", "：", ","}) p = std::min(p, s.find(b));
    std::string out = p == std::string::npos ? s : s.substr(0, p);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Cells a text takes (a Chinese character two).
size_t cells(const std::string& s)
{
    size_t n = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if ((c & 0xC0) == 0x80) continue;
        n += c >= 0xE0 ? 2 : 1;
    }
    return n;
}

// Cut to at most `n` cells, at a character's start, with "…" when cut.
std::string cutCells(const std::string& s, size_t n)
{
    if (cells(s) <= n) return s;
    std::string out;
    size_t used = 0;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        const size_t w = c >= 0xE0 ? 2 : 1;
        if (used + w + 1 > n) break;
        out += s.substr(i, len);
        used += w;
        i += len;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + "…";
}

std::string lighter(const std::string& hex, double towardWhite)
{
    if (!st::isColour(hex)) return "#f2f2f0";
    const int r = std::stoi(hex.substr(1, 2), nullptr, 16), g = std::stoi(hex.substr(3, 2), nullptr, 16), b = std::stoi(hex.substr(5, 2), nullptr, 16);
    auto mixc = [&](int c) { return int(std::lround(c + (255 - c) * towardWhite)); };
    char out[16];
    std::snprintf(out, sizeof out, "#%02x%02x%02x", mixc(r), mixc(g), mixc(b));
    return out;
}

std::mutex g_shapeMutex;
std::map<std::string, std::vector<BaseLoop>>& testLoops()
{
    static std::map<std::string, std::vector<BaseLoop>> m;
    return m;
}
std::map<std::string, std::string>& testSpecs()
{
    static std::map<std::string, std::string> m;
    return m;
}

}  // namespace

const std::vector<std::string>& testShapeNames()
{
    static const std::vector<std::string> n = {"box", "cylinder", "blob", "tube"};
    return n;
}

const std::vector<std::string>& testBaseNames()
{
    static const std::vector<std::string> n = {"shell", "vessel"};
    return n;
}

std::vector<BaseLoop> testShapeLoops(const std::string& which)
{
    if (!testShape(which)) return {};
    std::lock_guard<std::mutex> lk(g_shapeMutex);
    auto it = testLoops().find(which);
    return it == testLoops().end() ? std::vector<BaseLoop>{} : it->second;
}

std::string testShapeSpec(const std::string& which)
{
    if (!testShape(which)) return {};
    std::lock_guard<std::mutex> lk(g_shapeMutex);
    auto it = testSpecs().find(which);
    return it == testSpecs().end() ? std::string() : it->second;
}

std::shared_ptr<const ON_Geometry> testShape(const std::string& which, double scale)
{
    // Made once each with the commands card 61A's tests use (the same shapes as its comparison pictures).
    static std::map<std::string, std::shared_ptr<const ON_Geometry>> made;
    std::shared_ptr<const ON_Geometry> g;
    {
        std::lock_guard<std::mutex> lk(g_shapeMutex);
        if (auto it = made.find(which); it != made.end()) g = it->second;
    }
    if (!g) {
        std::string lines;
        if (which == "box") lines = "Box 0,0,0 120,40,0 24";
        else if (which == "cylinder") lines = "Cylinder 0,0,0 32 12";
        else if (which == "blob") lines = "Ellipsoid 0,0,0 40,0,0 0,28,0 22";
        else if (which == "tube") lines = "InterpCrv 0,0,0 35,22,0 75,-12,0 110,10,0 Enter\nSelAll\nPipe Flat 9 9 Enter";
        else if (which == "shell" || which == "vessel") lines = testBaseLine(which);  // card FORMUSE: SectionCage bases (SubD)
        else return nullptr;
        Document doc;
        CommandRunner run(doc);
        CommandFilePlayer player(run);
        run.onFinished([&](const std::string&) { player.commandEnded(true); });
        run.onCancelled([&](const std::string&) { player.commandEnded(false); });
        player.play(commandFileLines(lines), "test shape");
        std::vector<BaseLoop> loops;
        std::string spec;
        for (const Object& o : doc.objects())
            if (ON_Brep::Cast(o.geometry.get()) || ON_Extrusion::Cast(o.geometry.get())) g = o.geometry;
            else if (const ON_SubD* sd = ON_SubD::Cast(o.geometry.get())) {
                g = o.geometry, loops = baseLoopsOf(*sd, o.userStrings);
                for (const auto& [k, v] : o.userStrings)
                    if (k == "SectionCage") spec = v;
            }
        if (!g) return nullptr;
        std::lock_guard<std::mutex> lk(g_shapeMutex);
        made[which] = g;
        testLoops()[which] = std::move(loops);
        testSpecs()[which] = spec;
    }
    if (std::fabs(scale - 1) < 1e-12) return g;
    std::unique_ptr<ON_Geometry> c(g->Duplicate());
    if (!c || !c->Transform(ON_Xform::DiagonalTransformation(scale))) return nullptr;
    return std::shared_ptr<const ON_Geometry>(c.release());
}

bool languageOfToken(const std::string& token, Json& out, std::string& why)
{
    const st::Library& lib = st::forms();
    const std::string t = token;
    if (!t.empty() && t.front() == '{') return lib.resolve(t, out, why);
    std::vector<std::string> parts;
    std::string cur;
    for (char c : t) {
        if (c == '+') parts.push_back(cur), cur.clear();
        else cur += c;
    }
    parts.push_back(cur);
    if (!lib.resolve(parts.front(), out, why)) return false;
    if (parts.size() == 1) return true;
    std::string mixText;
    for (size_t i = 1; i < parts.size(); ++i) mixText += (i > 1 ? "," : "") + parts[i];
    st::Mix m;
    Json mixed;
    if (!lib.readMix(mixText, m, why) || !lib.mix(out, m, mixed, why)) return false;
    out = mixed;
    return true;
}

LanguageRun runLanguage(const ON_Geometry& shape, const std::string& token, double tol, double stepSeconds, double totalSeconds,
                        const std::atomic<bool>* cancel, std::function<void(int, int, const std::string&)> progress,
                        const std::vector<BaseLoop>* loops, int base, const std::string& cageSpec, bool mergeBase)
{
    LanguageRun r;
    r.token = token;
    const auto t0 = std::chrono::steady_clock::now();
    Json style;
    if (!languageOfToken(token, style, r.why)) return r;
    r.id = style.str("id", token);
    r.name = st::text(style, "about", "name", r.id);
    r.nameZh = st::text(style, "about", "name_zh");
    r.colour = st::text(style, "surface", "colour");
    Json ops;
    if (!opsOf(style, Json::object(), ops, r.why)) return r;
    RunOptions o;
    o.tol = tol;
    o.stepSeconds = stepSeconds;
    o.totalSeconds = totalSeconds;
    o.cancel = cancel;
    o.progress = std::move(progress);
    if (loops) o.loops = *loops;
    o.base = base;
    o.cageSpec = cageSpec;
    o.mergeBase = mergeBase;
    auto moves = std::make_shared<MovesRun>(runMoves(shape, ops, style, o));
    const MovesRun& run = *moves;
    if (run.cancelled) return r.cancelled = true, r.why = "cancelled", r;
    if (!run.error.empty()) return r.why = run.error, r;
    r.moves = moves;
    r.ok = true;
    r.result = run.result;
    r.done = run.done();
    r.steps = int(run.steps.size());
    r.report = run.report(false);
    for (const Json& g : run.gaps.items)
        r.gaps.push_back("step " + std::to_string(int(g.num("step"))) + " " + g.str("op") + ": " + g.str("missing"));
    if (run.result) r.fit = styleFit(*run.result, style, tol);
    // Card FORMUSE: on a base, what it kept: its likeness (each view's silhouette against the base) and its loops.
    r.onBase = run.onBase;
    if (run.onBase && run.result) {
        r.baseNotes = run.notes;
        r.likeness = likenessToBase(shape, *run.result);
        if (r.likeness.lowest >= 0 && r.likeness.lowest < 1 - kLikenessDropAllowed)
            r.baseNotes.push_back("likeness to the base dropped to " + std::to_string(int(std::lround(100 * r.likeness.lowest))) + " % in the " + r.likeness.view +
                                  " view (more than the " + std::to_string(int(std::lround(100 * kLikenessDropAllowed))) +
                                  " % allowed): the language moved the big form; turn its deforming steps down (params) or pick a language that keeps it");
        if (loops) {
            const ON_BoundingBox bb = shape.BoundingBox();
            const double within = 0.01 * std::max(bb.Diagonal().Length(), 1e-6);
            for (const BaseLoop& l : *loops) {
                ++r.loopsTotal;
                r.loopsKept += loopKept(*run.result, l, within) >= 0.8;
            }
        }
    }
    r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return r;
}

std::string baseText(const LanguageRun& r)
{
    if (!r.onBase) return {};
    std::string s;
    for (const std::string& n : r.baseNotes) s += "base: " + n + "\n";
    if (r.likeness.lowest >= 0) {
        s += "likeness to the base:";
        for (const auto& [v, iou] : r.likeness.views) s += " " + v + " " + std::to_string(int(std::lround(100 * iou))) + " %";
        s += "\n";
    } else if (!r.likeness.why.empty()) {
        s += "likeness to the base not measured: " + r.likeness.why + "\n";
    }
    if (r.loopsTotal) s += "named loops kept on the surface: " + std::to_string(r.loopsKept) + " of " + std::to_string(r.loopsTotal) + "\n";
    return s;
}

DiagramStep tileOf(const LanguageRun& run)
{
    DiagramStep step;
    // The title fits a tile (about 33 cells): the English name up to its first mark, then the Chinese when it fits; a
    // mix's long "70% A + 30% B" name kept short.
    // Cells measured as the drawing measures text (a CJK character about one em, others 0.6 em), against the tile's width.
    const DiagramStyle& ds = formSheetStyle();
    auto fits = [&](const DiagramText& t) {
        const double avail = ds.tileWidth - t.x - ds.marginSide;
        return size_t(std::max(8.0, std::floor(avail / (0.6 * t.size + t.letterSpacing))));
    };
    const size_t titleCells = fits(ds.title), captionCells = fits(ds.caption);
    std::string en = beforeMark(run.name.empty() ? run.id : run.name), zh = beforeMark(run.nameZh);
    if (zh == en) zh.clear();
    // A mix's name "70% A + 30% B": its parts' ids are shorter than their names.
    if (en.find(" + ") != std::string::npos && cells(en) > titleCells) en = run.token;
    if (cells(en) + 2 + 2 * cells(zh) / 2 > titleCells) zh.clear();
    step.title = cutCells(upper(en), titleCells) + (zh.empty() ? std::string() : "  " + zh);
    // The caption (at most about 44 cells): what style_fit says and the gaps.
    std::string cap;
    if (!run.ok) cap = "not made: " + run.why;
    else {
        cap = run.fit.error.empty() && run.fit.total() > 0 ? "fit " + std::to_string(run.fit.passed) + "/" + std::to_string(run.fit.total()) : "no criteria";
        cap += " · " + std::to_string(run.done) + "/" + std::to_string(run.steps) + " steps";
        if (!run.gaps.empty()) cap += " · " + std::to_string(run.gaps.size()) + (run.gaps.size() == 1 ? " gap" : " gaps");
    }
    step.caption = cutCells(cap, captionCells);
    step.legend = false;
    if (run.result) {
        DiagramObject d;
        d.geometry = run.result;
        // Card 61E: a form shown whole, standing on the ground as an object on a table: a language that grew the shape
        // about its middle (brutalist's heavier block) took it below the ground, where the diagram cuts it off.
        {
            double z0 = 1e300;
            if (const auto* b = ON_Brep::Cast(run.result.get()))
                for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                    const ON_Interval dom = b->m_E[ei].Domain();
                    for (int k = 0; k <= 8; ++k) z0 = std::min(z0, b->m_E[ei].PointAt(dom.ParameterAt(k / 8.0)).z);
                }
            if (z0 > 1e299) {
                ON_BoundingBox bb;
                run.result->GetBoundingBox(bb, false);
                if (bb.IsValid()) z0 = bb.m_min.z;
            }
            if (z0 < -1e-9 && z0 > -1e299) {
                std::unique_ptr<ON_Geometry> up(run.result->Duplicate());
                if (up && up->Translate(ON_3dVector(0, 0, -z0))) d.geometry = std::shared_ptr<const ON_Geometry>(up.release());
            }
        }
        d.role = "tint:" + lighter(run.colour, 0.72);
        d.layer = run.id;
        // Card 59D2's weighted lines: the silhouette heavy, the folds and edges lighter, the soft seams of fillets faint,
        // so a rounded product or a smooth sculpture reads by its outline rather than by a tangle of tangent edges.
        d.outline = "weighted";
        step.objects.push_back(std::move(d));
    }
    return step;
}

const DiagramStyle& formSheetStyle()
{
    static const DiagramStyle s = [] {
        DiagramStyle d = diagramStyle();
        d.hiddenEdges = "none";
        d.columns = 4;
        return d;
    }();
    return s;
}

std::vector<std::string> defaultSheetLanguages() { return {"restrained-industrial", "streamline", "henry-moore", "dieter-rams"}; }

bool formSheet(const ON_Geometry& shape, const std::vector<std::string>& tokens, double tol, FormSheetResult& out, std::string& why, double stepSeconds,
               double totalSeconds, double sheetSeconds)
{
    out = FormSheetResult{};
    if (tokens.empty()) return why = "no form languages named", false;
    if (tokens.size() > 8) return why = "at most 8 form languages on one sheet (" + std::to_string(tokens.size()) + " named)", false;
    const auto t0 = std::chrono::steady_clock::now();
    for (const std::string& t : tokens) {
        // The whole sheet within sheetSeconds (an AI's call must come back): a language left when the time is up says so.
        const double left = sheetSeconds > 0 ? sheetSeconds - std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() : 1e9;
        if (left < 3) {
            LanguageRun r;
            r.token = t;
            r.why = "not made in this sheet's time (" + std::to_string(int(sheetSeconds)) + " s for all): compare fewer at once, or see it in the Form language window";
            out.notes.push_back(t + ": " + r.why);
            out.runs.push_back(std::move(r));
            continue;
        }
        LanguageRun r = runLanguage(shape, t, tol, std::min(stepSeconds, left), std::min(totalSeconds, left));
        if (!r.ok) out.notes.push_back(t + ": " + r.why);
        else out.steps.push_back(tileOf(r));
        out.runs.push_back(std::move(r));
    }
    if (out.steps.empty()) return why = out.notes.empty() ? std::string("nothing made") : out.notes.front(), false;
    return true;
}

std::vector<std::string> labelOverlaps(const DiagramSheet& sheet)
{
    struct Box {
        double x0, y0, x1, y1;
        std::string what;
    };
    std::vector<Box> boxes;
    for (const DiagramTile& t : sheet.tiles)
        for (const DiagramItem& it : t.items) {
            if (it.kind != DiagramItem::Kind::Text || it.text.empty()) continue;
            const ON_BoundingBox b = it.box();
            if (!b.IsValid()) continue;
            boxes.push_back({b.m_min.x, b.m_min.y, b.m_max.x, b.m_max.y, "tile " + std::to_string(t.index + 1) + " \"" + it.text + "\""});
            // A text must stay inside its tile too.
            if (b.m_min.x < t.x - 0.5 || b.m_max.x > t.x + t.w + 0.5)
                boxes.back().what += " (out of its tile)";
        }
    std::vector<std::string> out;
    for (const Box& b : boxes)
        if (b.what.find("(out of its tile)") != std::string::npos) out.push_back(b.what);
    for (size_t i = 0; i < boxes.size(); ++i)
        for (size_t j = i + 1; j < boxes.size(); ++j) {
            const double w = std::min(boxes[i].x1, boxes[j].x1) - std::max(boxes[i].x0, boxes[j].x0);
            const double h = std::min(boxes[i].y1, boxes[j].y1) - std::max(boxes[i].y0, boxes[j].y0);
            if (w > 0.5 && h > 0.5) out.push_back(boxes[i].what + " overlaps " + boxes[j].what);
        }
    return out;
}

}  // namespace dn::form
