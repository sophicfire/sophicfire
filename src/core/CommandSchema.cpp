// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 30A (docs/commands/ai_native_schema.md): every command's structure, from walking the command (core/CommandSchema.h).
#include "core/CommandSchema.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <thread>

#include "core/Blocks.h"
#include "core/CommandGuides.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/GuidePlay.h"
#include "core/MeshSubDParts.h"
#include "core/PartsByIndex.h"
#include "core/SubDPicking.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Json.h"

#if defined(__unix__) || defined(__APPLE__)
#define DN_SCHEMA_FORK 1
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace dn {

// Card 39M2b: a stand-in for the window's viewport (Perspective active, the four model viewports), so the view, camera,
// grid and snap commands walk as they run in the app instead of ending at once with "no viewport". It keeps what they
// set (the grid, the gumball, a background bitmap, the construction plane) and says yes to view operations; panels and
// toolbars are not there (the command answers on the command line, as without a window). Card 39M2d: shared with
// tests/test_command_guides.cpp (the view commands' examples run there the same way), and the construction plane can
// be set (NudgeCPlane, NamedCPlane Restore).
std::shared_ptr<void> installStandInViewport(CommandRunner& run)
{
    struct State {
        GridSnapState grid;
        CommandContext::GumballState gumball;
        std::optional<ViewBitmap> bitmap;
    };
    auto st = std::make_shared<State>();
    run.setScriptedCheck([] { return true; });  // as MCP drives it
    run.setGridSnapHooks([st] { return std::optional<GridSnapState>(st->grid); }, [st](const GridSnapState& s, bool) { st->grid = s; });
    run.setCameraInfo([] {
        CommandContext::CameraInfo c;
        c.perspective = true;
        c.eye = ON_3dPoint(60, -80, 50);
        c.target = ON_3dPoint(10, 10, 0);
        return std::optional<CommandContext::CameraInfo>(c);
    });
    run.setCameraNow([](ON_3dPoint& eye, ON_3dPoint& target) {
        eye = ON_3dPoint(60, -80, 50);
        target = ON_3dPoint(10, 10, 0);
    });
    run.setViewActions([](const std::string& op, double) { return op.rfind("panel:", 0) != 0 && op.rfind("flyout:", 0) != 0; });
    run.setZoomTo([](const ON_BoundingBox&) {});
    run.setViewLookup([](const std::string& n) -> std::optional<Make2DView> {
        if (n == "Top" || n == "Front" || n == "Right" || n == "Bottom" || n == "Back" || n == "Left") return Make2DView::standard(n);
        Make2DView v = Make2DView::standard("Top");
        v.name = "Perspective";
        return v;
    });
    run.setNamedViewHooks(
        [](const std::string& name, ON_3dmView& v, std::vector<unsigned char>&) {
            v.m_name = ON_wString(name.c_str());
            ON_Viewport vp;
            vp.SetProjection(ON::perspective_view);
            vp.SetCameraLocation(ON_3dPoint(60, -80, 50));
            vp.SetCameraDirection(ON_3dPoint(10, 10, 0) - ON_3dPoint(60, -80, 50));
            vp.SetCameraUp(ON_3dVector::ZAxis);
            v.m_vp = vp;
            return true;
        },
        [](const ON_3dmView&, bool) { return true; });
    run.setTransformCPlaneHooks([] { return std::vector<std::string>{"Top", "Front", "Right", "Perspective"}; },
                                [](const std::string& n) -> std::optional<ON_Plane> {
                                    if (n == "Front") return ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
                                    if (n == "Right") return ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
                                    if (n == "Top" || n == "Perspective") return ON_xy_plane;
                                    return std::nullopt;
                                },
                                [st] { return st->gumball; }, [st](const CommandContext::GumballState& g) { st->gumball = g; },
                                [](const std::string& op, std::uint64_t) { return op == "detach" ? std::string("CPlane detached.") : std::string("CPlane attached."); });
    run.setViewBitmapHooks([st] { return st->bitmap; },
                           [st](const std::optional<ViewBitmap>& b) {
                               st->bitmap = b;
                               return true;
                           },
                           [](const ON_3dPoint& p) { return std::optional<ON_2dPoint>(ON_2dPoint(400 + p.x, 300 - p.y)); });
    run.setCPlaneSetter([&run](const ON_Plane& p) { run.setCPlane(p); }, [](int) { return false; });
    // TextObject's letters come from the window's fonts; here each letter (not a space) stands as one closed outline,
    // a block of the letter's height, so the walk goes on to the place and makes one piece per letter as a font with
    // one outline per letter does (L, T ...).
    run.setTextMaker([](const TextGiven& g) -> std::optional<TextRequest> {
        TextRequest r;
        const double h = g.height.value_or(1);
        r.output = g.output.value_or(TextOutput::Curves);
        r.thickness = g.thickness.value_or(1);
        double x = 0;
        for (char c : g.text) {
            if (c != ' ') {
                ON_Polyline pl;
                for (const ON_3dPoint& p : {ON_3dPoint(x, 0, 0), ON_3dPoint(x + 0.6 * h, 0, 0), ON_3dPoint(x + 0.6 * h, h, 0), ON_3dPoint(x, h, 0), ON_3dPoint(x, 0, 0)})
                    pl.Append(p);
                r.loops.push_back(std::make_shared<ON_PolylineCurve>(pl));
            }
            x += 0.7 * h;
        }
        return r;
    });
    return st;
}


namespace {

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::optional<double> numberOf(const std::string& s)
{
    if (s.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (!end || *end != '\0') return std::nullopt;
    return v;
}

bool yesNoWord(const std::string& v)
{
    const std::string l = lowered(v);
    return l == "yes" || l == "no" || l == "on" || l == "off" || l == "true" || l == "false";
}

std::string otherYesNo(const std::string& v)
{
    const std::string l = lowered(v);
    if (l == "yes") return "No";
    if (l == "no") return "Yes";
    if (l == "on") return "Off";
    if (l == "off") return "On";
    if (l == "true") return "False";
    return "True";
}

bool sameShown(const std::string& a, const std::string& b)
{
    const auto x = numberOf(a), y = numberOf(b);
    if (x && y) return std::abs(*x - *y) <= 1e-9 * std::max(1.0, std::abs(*x));
    return lowered(a) == lowered(b);
}

// ---------------------------------------------------------------- the kinds of object, in words

const std::vector<std::pair<unsigned, const char*>>& kindWords()
{
    static const std::vector<std::pair<unsigned, const char*>> k = {
        {SelectCurves, "curve"},          {SelectPoints, "point"},
        {SelectSurfaces, "surface"},      {SelectPolysurfaces, "polysurface"},
        {SelectMeshes, "mesh"},           {SelectAnnotations, "annotation"},
        {SelectBlocks, "block instance"}, {SelectSubD, "SubD"},
        {SelectClippingPlanes, "clipping plane"}, {SelectLights, "light"},
        {SelectControlPoints, "control point"},   {SelectOthers, "other"},
        {SelectSubDVertices, "SubD vertex"},      {SelectSubDEdges, "SubD edge"},
        {SelectSubDFaces, "SubD face"},
    };
    return k;
}

std::vector<std::string> kindsOf(unsigned bits)
{
    std::vector<std::string> out;
    if (bits == SelectAnyKind) return out;
    for (const auto& [b, w] : kindWords())
        if (bits & b) out.emplace_back(w);
    return out;
}

// What a prompt wants, from its fields (the walk adds point / number / text / Enter for plain prompts by what was taken).
std::vector<std::string> wantsOf(const Prompt& p)
{
    std::vector<std::string> w;
    if (p.selectObjects) w.push_back(p.pickPoints ? "control points" : "objects");
    if (p.subdParts) {
        std::string s = "SubD ";
        std::vector<std::string> parts;
        if (p.subdParts & SubDPickVertices) parts.push_back("vertices");
        if (p.subdParts & SubDPickEdges) parts.push_back("edges");
        if (p.subdParts & SubDPickFaces) parts.push_back("faces");
        for (size_t i = 0; i < parts.size(); ++i) s += (i ? i + 1 == parts.size() ? " or " : ", " : "") + parts[i];
        w.push_back(s);
    }
    if (p.pickCurve) w.push_back("curve");
    if (p.curveUnderCursor) w.push_back("point on a curve or edge");
    if (p.pickEdges) w.push_back(p.edgeChains ? "edges (a double click takes the tangent chain)" : "edges");
    if (p.pickFaces) w.push_back(p.pickMeshFaces ? "mesh faces" : "faces");
    if (p.pickMeshEdges) w.push_back("mesh edges");
    if (p.pickMeshVertices) w.push_back("mesh vertices");
    if (p.faceUnderCursor) w.push_back(p.pointOffFace ? "point (on a face, or off every face)" : "point on a face");
    if (p.hoverFace) w.push_back("point on the face");
    if (!p.boxGroups.empty()) w.push_back("a box over its marks");
    if (p.pickControlPoint) w.push_back("control point");
    if (p.stroke == 1) w.push_back("lasso drag");
    if (p.stroke == 2) w.push_back(p.strokePoints ? "brush drag over control points" : "brush drag");
    if (p.brushDrag) w.push_back(p.sculpt ? "sculpt brush drags" : "brush drags");
    if (p.dragHandle || !p.moreHandles.empty()) w.push_back("drag of its arrow (or a number typed)");
    if (p.balloonLab) w.push_back("drags and keys in the view (BalloonLab)");
    if (p.foldedShell) w.push_back("its panel (FoldedShell)");
    if (p.constrainTo) w.push_back("point on a line (or a distance typed)");
    return w;
}

// Plain prompts: the input the walk tries first, from the prompt's words.
enum class Plain { Point, Number, Text, Option };
Plain plainGuess(const std::string& words)
{
    static const std::regex number(
        "radius|diameter|distance|height|length|width|depth|thickness|number of|count|angle|factor|scale|offset|amount|"
        "tolerance|spacing|size|degree|steps|segments|percent|weight|strength|iterations|times|how many|value|gap|"
        "rows|columns|sides|level|spans|density|samples|seed|resolution|ratio|rate",
        std::regex::icase);
    static const std::regex text("name|text|word|label|title|file|string|caption|key|url|expression|formula", std::regex::icase);
    static const std::regex point("point|corner|cent|start|end|base|origin|location|position|direction|axis|place|click|"
                                  "target|reference|pick|insert|seam|pivot",
                                  std::regex::icase);
    const bool num = std::regex_search(words, number), pt = std::regex_search(words, point), tx = std::regex_search(words, text);
    if (!num && !pt && !tx) return Plain::Option;  // the caller falls back to a point when it has no word to choose
    if (num && !pt) return Plain::Number;
    if (tx && !pt) return Plain::Text;
    if (num) {
        // Both: whichever word comes first ("Radius or point", "Start point, or a length").
        std::smatch a, b;
        std::regex_search(words, a, number);
        std::regex_search(words, b, point);
        return a.position(0) < b.position(0) ? Plain::Number : Plain::Point;
    }
    return Plain::Point;
}

std::string pointText(const ON_3dPoint& p)
{
    auto f = [](double v) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", v);
        return std::string(b);
    };
    return f(p.x) + "," + f(p.y) + "," + f(p.z);
}

// ---------------------------------------------------------------- a session: one document and its runner

// The model the walk starts from when a command has no guide: one object of each common kind, apart from each other.
const char* const kFixture[] = {
    "Line 0,0,0 10,0,0",            // 0 an open curve
    "Circle 20,5,0 5",              // 1 a closed curve
    "Plane 0,20,0 10,30,0",         // 2 a surface
    "Box 20,20,0 30,30,0 10",       // 3 a closed polysurface
    "MeshBox 40,0,0 50,10,0 10",    // 4 a closed mesh
    "SubDBox 40,20,0 50,30,0 10",   // 5 a closed SubD
    "Point 0,-10,0",                // 6 a point
};

struct Look {
    const ON_Geometry* geometry;
    bool hidden, locked;
    int layer;
    size_t groups;
    // Card 39M2d: the object's layer on and locked (OneLayerOff / OneLayerOn change these, as the MCP reply says).
    bool layerShown = true, layerLocked = false;
    std::size_t block = 0;  // card 39M2d: what the block an instance shows holds (AddObjectsToBlock)
    bool operator==(const Look& o) const
    {
        return geometry == o.geometry && hidden == o.hidden && locked == o.locked && layer == o.layer && groups == o.groups &&
               layerShown == o.layerShown && layerLocked == o.layerLocked && block == o.block;
    }
};

struct Session {
    Document doc;
    CommandRunner run{doc};
    CommandFilePlayer player{run};
    std::vector<std::string> said;
    std::vector<ObjectId> made;  // the fixture's or the setup's objects, in the order made
    bool ended = false, cancelled = false;
    // Card 39M2b: a stand-in for the window's viewport (installStandInViewport above; card 39M2d shares it with the
    // guide test).
    std::shared_ptr<void> standIn = installStandInViewport(run);
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) {
            ended = true;
            player.commandEnded(true);
        });
        run.onCancelled([this](const std::string&) {
            ended = cancelled = true;
            player.commandEnded(false);
        });
    }
    bool line(const std::string& text)
    {
        player.play(commandFileLines(text), "schema");
        if (run.active()) run.input(Input::escape());
        for (const auto& o : doc.objects())
            if (std::find(made.begin(), made.end(), o.id) == made.end()) made.push_back(o.id);
        return player.stoppedAt() == -1;
    }
    std::map<ObjectId, Look> looks() const
    {
        std::map<ObjectId, Look> m;
        for (const auto& o : doc.objects())
            m[o.id] = {o.geometry.get(), o.hidden, o.locked, o.layer, o.groups.size(), doc.layerShown(o.layer), doc.layerLocked(o.layer),
                       blockContentMark(doc, o)};
        return m;
    }
    std::string lastSaid() const
    {
        for (auto it = said.rbegin(); it != said.rend(); ++it)
            if (!it->empty() && it->rfind("Command: ", 0) != 0) return *it;
        return {};
    }
};

std::string madeText(const Session& s, const std::map<ObjectId, Look>& before)
{
    const auto after = s.looks();
    std::map<std::string, int> added;
    int removed = 0, changed = 0;
    for (const auto& o : s.doc.objects())
        if (!before.count(o.id)) ++added[guideKindOf(*o.geometry)];
    for (const auto& [id, look] : before) {
        auto it = after.find(id);
        if (it == after.end()) ++removed;
        else if (!(it->second == look)) ++changed;
    }
    std::string out;
    for (const auto& [k, n] : added) out += (out.empty() ? "" : ", ") + std::to_string(n) + " " + k;
    if (removed) out += (out.empty() ? "" : ", ") + std::string("removed ") + std::to_string(removed);
    if (changed) out += (out.empty() ? "" : ", ") + std::string("changed ") + std::to_string(changed);
    return out.empty() ? "nothing" : out;
}

std::string promptKey(const Prompt& p)
{
    std::string k = p.text + "\x1f";
    for (const auto& o : p.options) k += o.name + "=" + o.value + ";";
    for (const auto& w : wantsOf(p)) k += w + "|";
    k += std::to_string(p.selectKinds);
    return k;
}

// ---------------------------------------------------------------- the walk

enum class Mode { Guide, Plain, PlainSelected };

struct WalkResult {
    std::vector<SchemaStep> steps;
    std::vector<Prompt> prompts;  // as recorded (steps[i] came from prompts[i])
    bool started = false, ended = false, cancelled = false;
    std::string stopped, made, lastSaid;
    bool atPause = false;  // stopped where asked (pauseAt)
};

// Walks `name` once. With pauseAt >= 0, calls `pause` when the step of that index is shown (and stops there).
WalkResult walk(const std::string& name, Mode mode, const CommandGuide* guide, unsigned preKinds, int pauseAt,
                const std::function<void(Session&)>& pause)
{
    Session S;
    WalkResult r;
    // The model.
    if (mode == Mode::Guide) {
        for (const auto& l : guide->setup)
            if (!S.line(l)) {
                r.stopped = "the guide's setup line '" + l + "' did not finish";
                return r;
            }
        // Objects by their number in the document's order (as tests/test_command_guides.cpp counts them).
        S.made.clear();
        for (const auto& o : S.doc.objects()) S.made.push_back(o.id);
        S.doc.clearSelection();
        if (guide->select == "all") {
            for (const auto& o : S.doc.objects()) S.doc.select(o.id);
        } else if (!guide->select.empty()) {
            std::stringstream s(guide->select);
            for (int i; s >> i;)
                if (i >= 0 && i < int(S.made.size())) S.doc.select(S.made[size_t(i)]);
        }
    } else {
        for (const char* l : kFixture) S.line(l);
        S.doc.clearSelection();
        if (mode == Mode::PlainSelected)
            for (const auto& o : S.doc.objects())
                if (selectKindAllows(preKinds, *o.geometry)) S.doc.select(o.id);
    }
    S.said.clear();
    S.ended = S.cancelled = false;
    const auto before = S.looks();

    // The guide's example: its words after the name (options right after it are held, as run_command does), then its
    // `then` inputs.
    std::vector<std::string> words;
    if (mode == Mode::Guide) {
        words = macroWords(guide->example);
        if (!words.empty()) words.erase(words.begin());
        std::vector<std::pair<std::string, std::string>> held;
        while (!words.empty()) {
            const auto nv = CommandRunner::optionAssignment(words.front());
            if (!nv) break;
            held.push_back(*nv);
            words.erase(words.begin());
        }
        S.run.holdOptions(std::move(held));
    }
    size_t nextWord = 0, nextThen = 0;
    S.run.start(name);
    r.started = true;

    std::set<ObjectId> used;
    int pointIndex = 0, repeatsHere = 0, actions = 0;
    std::map<std::string, int> asked;  // how often each prompt's words were shown
    const double points[][3] = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0, 10}, {5, 5, 5}, {15, 5, 0}, {5, 15, 0}};
    auto nextPoint = [&] {
        const double* q = points[size_t(pointIndex++) % 8];
        return ON_3dPoint(q[0], q[1], q[2]);
    };

    while (S.run.active()) {
        // Record the prompt (a prompt shown again just after its input is the same step, repeated).
        const Prompt P = S.run.prompt();
        if (!r.prompts.empty() && promptKey(r.prompts.back()) == promptKey(P)) {
            r.steps.back().repeats = true;
            ++repeatsHere;
        } else {
            repeatsHere = 0;
            SchemaStep st;
            st.prompt = P.text;
            st.wants = wantsOf(P);
            if (P.selectObjects) st.kinds = kindsOf(P.selectKinds);
            for (const auto& o : P.options) st.options.push_back(o.name);
            r.steps.push_back(st);
            r.prompts.push_back(P);
            if (pauseAt >= 0 && int(r.steps.size()) - 1 == pauseAt) {
                r.atPause = true;
                pause(S);
                return r;
            }
        }
        SchemaStep& step = r.steps.back();
        if (++actions > 30) {
            r.stopped = "still asking after 30 inputs, at '" + P.text + "'";
            S.run.input(Input::escape());
            break;
        }
        const size_t saidBefore = S.said.size();
        const unsigned long changes = S.doc.changeCount();
        // Card 39M2b: the input the walk tries last, by where the history was before it; an input the command answers
        // with "Unknown option" / "Unknown input" / "(not used)" was not used, whatever else happened (Purge's prompt
        // takes only Enter: a point there is not one of its inputs).
        size_t lastTry = saidBefore;
        auto unknownSince = [&](size_t from) {
            for (size_t i = from; i < S.said.size(); ++i) {
                const std::string& m = S.said[i];
                if (m.rfind("Unknown option", 0) == 0 || m.rfind("Unknown input", 0) == 0 || m.find("(not used)") != std::string::npos ||
                    m.find(" was not used") != std::string::npos || m.find(" were not used") != std::string::npos)
                    return true;
            }
            return false;
        };
        auto refused = [&] {
            return (S.run.active() && promptKey(S.run.prompt()) == promptKey(P) && S.said.size() > saidBefore &&
                    S.doc.changeCount() == changes) ||
                   unknownSince(lastTry);
        };
        auto note = [&](const std::string& g) {
            if (step.given.empty()) step.given = g;
            else if (step.given.find(g) == std::string::npos && step.given.size() < 160) step.given += "; " + g;
        };
        auto addWant = [&](const std::string& w) {
            if (std::find(step.wants.begin(), step.wants.end(), w) == step.wants.end()) step.wants.push_back(w);
        };

        if (mode == Mode::Guide) {
            if (nextWord < words.size()) {
                const std::string w = words[nextWord++];
                const std::string l = lowered(w);
                if (l == "enter") S.run.input(Input::enter()), note("Enter"), addWant("Enter");
                else if (l == "esc" || l == "escape") S.run.input(Input::escape());
                else {
                    S.run.typed(w);
                    note(w);
                    if (!CommandRunner::optionAssignment(w)) {
                        if (std::count(w.begin(), w.end(), ',') >= 1 && std::isdigit(static_cast<unsigned char>(w.back())) &&
                            wantsOf(P).empty())
                            addWant("point");
                        else if (numberOf(w) && wantsOf(P).empty()) addWant("number");
                    }
                }
                continue;
            }
            // Objects selected while it waits (MCP's select): not an input, the prompt stays; the next input follows.
            while (nextThen < guide->then.size() && !guide->then[nextThen].select.empty()) {
                const CommandGuideStep& t = guide->then[nextThen++];
                S.doc.clearSelection();
                if (t.select == "all") {
                    for (const auto& o : S.doc.objects()) S.doc.select(o.id);
                } else {
                    std::stringstream sel(t.select);
                    for (int i; sel >> i;)
                        if (i >= 0 && i < int(S.made.size())) S.doc.select(S.made[size_t(i)]);
                }
                note("objects selected");
            }
            if (nextThen < guide->then.size()) {
                const CommandGuideStep& t = guide->then[nextThen++];
                if (t.partObject >= 0) {
                    if (t.partObject < int(S.made.size()))
                        guideGivePart(S.doc, S.run, S.made[size_t(t.partObject)], false, t.partKind, {t.partIndex});
                    note(t.partKind + " " + std::to_string(t.partIndex));
                } else if (t.click) {
                    S.run.input(guideClickAt(S.doc, P, *t.click));
                    note("click at " + pointText(*t.click));
                    if (wantsOf(P).empty()) addWant("point");
                } else if (lowered(t.text) == "enter") {
                    S.run.input(Input::enter());
                    note("Enter");
                    addWant("Enter");
                } else if (lowered(t.text) == "escape") {
                    S.run.input(Input::escape());
                } else {
                    S.run.typed(t.text);
                    note(t.text);
                    if (numberOf(t.text) && wantsOf(P).empty()) addWant("number");
                }
                continue;
            }
            r.stopped = "the guide's example ended with the command still waiting at '" + P.text + "'";
            break;
        }

        // Plain walk: default inputs from what the prompt asks for.
        const int timesAsked = ++asked[P.text];
        if (timesAsked >= 5) {
            r.stopped = "it asked again and again for '" + P.text + "' (the default model or inputs do not suit it)";
            S.run.input(Input::escape());
            break;
        }
        if (repeatsHere >= 2 || timesAsked >= 3) {
            // The same prompt a third time: enough of it, Enter finishes.
            S.run.input(Input::enter());
            if (!refused()) {
                note("Enter");
                addWant("Enter");
                continue;
            }
        }
        auto fixtureOf = [&](auto pred) -> std::optional<ObjectId> {
            std::optional<ObjectId> any;
            for (const auto& o : S.doc.objects()) {
                if (o.hidden || !pred(*o.geometry)) continue;
                if (!used.count(o.id)) return o.id;
                if (!any) any = o.id;
            }
            return any;
        };
        auto isCurve = [](const ON_Geometry& g) { return ON_Curve::Cast(&g) != nullptr; };
        auto isBrep = [](const ON_Geometry& g) { return ON_Brep::Cast(&g) != nullptr || ON_Extrusion::Cast(&g) != nullptr; };
        auto isMesh = [](const ON_Geometry& g) { return ON_Mesh::Cast(&g) != nullptr; };
        auto isSubD = [](const ON_Geometry& g) { return ON_SubD::Cast(&g) != nullptr; };

        if (P.subdParts && !(P.selectObjects && !(P.selectKinds & SelectSubD) && (P.selectKinds & kObjectKinds))) {
            const auto id = fixtureOf(isSubD);
            const PartKind k = (P.subdParts & SubDPickFaces) ? PartKind::Face : (P.subdParts & SubDPickEdges) ? PartKind::Edge : PartKind::Vertex;
            if (id) {
                const PartGiven g = meshSubDPartInput(S.doc, P, *id, k, 0);
                if (g.input) {
                    S.run.input(*g.input);
                    note(std::string("SubD ") + (k == PartKind::Face ? "face" : k == PartKind::Edge ? "edge" : "vertex") + " 0");
                    used.insert(*id);
                    continue;
                }
                if (g.pick) {
                    S.doc.clearSelection();
                    S.doc.selectSubDPart(*g.pick, true);
                    S.run.input(Input::enter());
                    note(std::string("SubD ") + (k == PartKind::Face ? "face" : k == PartKind::Edge ? "edge" : "vertex") + " 0 picked, then Enter");
                    used.insert(*id);
                    continue;
                }
            }
        }
        if (P.selectObjects) {
            std::vector<ObjectId> ids;
            for (const auto& o : S.doc.objects())
                if (!o.hidden && !o.locked && selectKindAllows(P.selectKinds, *o.geometry) && !used.count(o.id)) ids.push_back(o.id);
            if (ids.empty())
                for (const auto& o : S.doc.objects())
                    if (!o.hidden && !o.locked && selectKindAllows(P.selectKinds, *o.geometry)) ids.push_back(o.id);
            if (!S.doc.selected().empty() && r.steps.size() == 1 && mode == Mode::PlainSelected) ids = S.doc.selected();
            S.doc.setSelection(ids);
            for (ObjectId id : ids) used.insert(id);
            S.run.input(Input::enter());
            note(ids.empty() ? std::string("Enter (no object of its kinds in the model)")
                             : "the " + std::to_string(ids.size()) + " object" + (ids.size() == 1 ? "" : "s") + " of its kinds selected, then Enter");
            continue;
        }
        if (P.pickCurve || P.curveUnderCursor) {
            const auto id = fixtureOf(isCurve);
            if (id) {
                const ObjectGiven g = objectInput(S.doc, P, *id, "");
                if (g.input) {
                    S.run.input(*g.input);
                    used.insert(*id);
                    note("a curve");
                    continue;
                }
            }
        }
        if (P.pickEdges || P.pickFaces || P.faceUnderCursor) {
            if (P.pickMeshFaces) {
                if (const auto id = fixtureOf(isMesh)) {
                    const PartGiven g = meshSubDPartInput(S.doc, P, *id, PartKind::Face, 0);
                    if (g.input) {
                        S.run.input(*g.input);
                        used.insert(*id);
                        note("mesh face 0");
                        continue;
                    }
                }
            } else if (const auto id = fixtureOf(isBrep)) {
                const Object* o = S.doc.find(*id);
                ON_Brep keep;
                const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
                if (!b)
                    if (const auto* e = ON_Extrusion::Cast(o->geometry.get()); e && e->BrepForm(&keep)) b = &keep;
                if (b && b->m_F.Count()) {
                    std::string why;
                    std::optional<Input> in;
                    if (P.pickEdges) in = partInput(S.doc, P, *id, -1, 0, why);
                    else if (P.pickFaces) in = partInput(S.doc, P, *id, 0, -1, why);
                    else in = guideClickAt(S.doc, P, facePartPoint(*b, 0));
                    if (in) {
                        S.run.input(*in);
                        used.insert(*id);
                        note(P.pickEdges ? "edge 0 of a solid" : "face 0 of a solid");
                        continue;
                    }
                }
            }
        }
        if (P.pickMeshEdges || P.pickMeshVertices) {
            if (const auto id = fixtureOf(isMesh)) {
                const PartKind k = P.pickMeshEdges ? PartKind::Edge : PartKind::Vertex;
                const PartGiven g = meshSubDPartInput(S.doc, P, *id, k, 0);
                if (g.input) {
                    S.run.input(*g.input);
                    used.insert(*id);
                    note(k == PartKind::Edge ? "mesh edge 0" : "mesh vertex 0");
                    continue;
                }
            }
        }
        if (P.hoverFace) {
            if (const Object* o = S.doc.find(ObjectId(P.hoverFace->first)))
                if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && P.hoverFace->second < b->m_F.Count()) {
                    S.run.input(Input::picked(facePartPoint(*b, P.hoverFace->second)));
                    note("a point on the face");
                    continue;
                }
        }
        if (!P.boxGroups.empty()) {
            S.run.input(Input::pickedGroups({0}));
            note("a box over its first mark");
            continue;
        }
        if (P.stroke || P.brushDrag || P.balloonLab || P.foldedShell || P.pickControlPoint || P.pickPoints) {
            S.run.input(Input::enter());
            note("Enter (a drag or click in a view is wanted)");
            if (refused()) {
                r.stopped = "wants a drag or a click in a view at '" + P.text + "'";
                S.run.input(Input::escape());
                break;
            }
            continue;
        }
        // A plain prompt: a point, a number or text, by its words; the others if that is refused, then Enter.
        std::vector<Plain> order;
        std::string word;  // the first of its words that take no value (a choice prompt's: "View to set ( Top Front ... )")
        for (const auto& o : P.options)
            if (o.value.empty()) {
                word = o.name;
                break;
            }
        const Plain guess = plainGuess(P.text);
        switch (guess) {
        case Plain::Number: order = {Plain::Number, Plain::Point}; break;
        case Plain::Text: order = {Plain::Text}; break;
        case Plain::Point: order = {Plain::Point, Plain::Number}; break;
        case Plain::Option:
            if (word.empty()) order = {Plain::Point, Plain::Number};
            else {
                order = {Plain::Option, Plain::Point, Plain::Number};
                // A prompt of words only ("View to set ( Top Front ... )"): what it offers, whatever this walk could give.
                if (std::count_if(P.options.begin(), P.options.end(), [](const OptionState& o) { return o.value.empty(); }) >= 2)
                    addWant("one of its options");
            }
            break;
        }
        bool taken = false;
        for (Plain kind : order) {
            if (!S.run.active()) break;
            lastTry = S.said.size();
            if (kind == Plain::Point) {
                const ON_3dPoint p = P.constrainTo ? ON_3dPoint(P.constrainTo->PointAt(1.0)) : nextPoint();
                // A prompt whose words do not ask for a point gets it typed, as MCP gives it, so a command that has no use
                // for a point says so (Purge, Polygroups: "Unknown option") instead of taking a click silently.
                if (guess == Plain::Option && !P.constrainTo) S.run.typed(pointText(p));
                else S.run.input(Input::picked(p));
                if (!refused()) {
                    note("point " + pointText(p));
                    addWant("point");
                    taken = true;
                    break;
                }
            } else if (kind == Plain::Number) {
                const std::string l = lowered(P.text);
                const std::string n = l.find("angle") != std::string::npos ? "30" : l.find("number") != std::string::npos || l.find("count") != std::string::npos ? "3" : "5";
                S.run.typed(n);
                if (!refused()) {
                    note(n);
                    addWant("number");
                    taken = true;
                    break;
                }
            } else if (kind == Plain::Option) {
                S.run.typed(word);
                if (!refused()) {
                    note("its option " + word);
                    addWant("one of its options");
                    taken = true;
                    break;
                }
            } else {
                S.run.typed("A1");
                if (!refused()) {
                    note("text A1");
                    addWant("text");
                    taken = true;
                    break;
                }
            }
        }
        if (taken || !S.run.active()) continue;
        lastTry = S.said.size();
        S.run.input(Input::enter());
        if (!refused()) {
            note("Enter");
            addWant("Enter");
            continue;
        }
        r.stopped = "none of a point, a number, text or Enter was taken at '" + P.text + "'";
        S.run.input(Input::escape());
        break;
    }
    if (S.run.active()) S.run.input(Input::escape());
    r.ended = S.ended && !S.cancelled && r.stopped.empty();
    r.cancelled = S.cancelled;
    r.made = madeText(S, before);
    r.lastSaid = S.lastSaid();
    if (r.stopped.empty() && S.cancelled) {
        r.stopped = r.steps.empty() ? "ended at once: " + r.lastSaid
                                    : "cancelled at step " + std::to_string(r.steps.size()) + " ('" + r.steps.back().prompt + "'): " + r.lastSaid;
    }
    return r;
}

// ---------------------------------------------------------------- child processes

#ifdef DN_SCHEMA_FORK
// Card 58G (docs/commands/batch58_scores.md, item 28): the walks are limited by the CPU time they use, not by the
// clock. With the clock the structure depended on how busy the machine was while it was built (two builds differed in
// 23 commands: FormStyle's walk and SDFToMesh's option trials cut short on the busier one). A command's own process
// (its walk and option trials, each in a child of it) has `seconds` of CPU time in all; a child the seconds it is
// given; the clock only stops what hangs (ten times as long and a minute more), and a command stopped by the clock is
// walked again alone once the others are done.
int g_cpuBudget = 0;  // in a command's own process: its CPU seconds with its children's (0: none)

double cpuSecondsUsed()
{
    rusage self{}, kids{};
    getrusage(RUSAGE_SELF, &self);
    getrusage(RUSAGE_CHILDREN, &kids);
    auto sec = [](const timeval& t) { return double(t.tv_sec) + 1e-6 * double(t.tv_usec); };
    return sec(self.ru_utime) + sec(self.ru_stime) + sec(kids.ru_utime) + sec(kids.ru_stime);
}

// In a child: SIGPROF after `cpuSeconds` of CPU time, SIGALRM after the clock's backstop.
void limitChild(int cpuSeconds, int wallSeconds)
{
    itimerval t{};
    t.it_value.tv_sec = std::max(1, cpuSeconds);
    setitimer(ITIMER_PROF, &t, nullptr);
    alarm(unsigned(std::max(1, wallSeconds)));
}
int wallBackstop(int cpuSeconds) { return 10 * std::max(1, cpuSeconds) + 60; }

std::string limitWhy(int sig, int seconds)
{
    if (sig == SIGPROF) return "took more than " + std::to_string(seconds) + " seconds of CPU time";
    if (sig == SIGALRM) return "took more than " + std::to_string(wallBackstop(seconds)) + " seconds (it hung)";
    return "crashed (signal " + std::to_string(sig) + ")";
}

// Runs `f` in a child process with `seconds` to finish. Its records (each ended by a 0 byte) come back; the last one is
// its answer. `why` says when it crashed or ran out of time.
std::vector<std::string> inChild(const std::function<void(const std::function<void(const std::string&)>&)>& f, int seconds, std::string& why)
{
    int fd[2];
    if (pipe(fd) != 0) {
        why = "no pipe";
        return {};
    }
    // The command's CPU time spent: it stops here, as its own limit would stop it (the parent says "took more than").
    int cpu = seconds;
    if (g_cpuBudget > 0) {
        const double left = g_cpuBudget - cpuSecondsUsed();
        if (left < 0.5) raise(SIGPROF);
        cpu = std::min(cpu, std::max(1, int(std::ceil(left))));
    }
    std::fflush(stdout);
    std::fflush(stderr);
    const pid_t pid = fork();
    if (pid == 0) {
        close(fd[0]);
        g_cpuBudget = 0;
        const int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, 1);
            dup2(devnull, 2);
        }
        limitChild(cpu, wallBackstop(cpu));
        auto send = [&](const std::string& s) {
            std::string rec = s;
            rec.push_back('\0');
            const char* p = rec.data();
            size_t left = rec.size();
            while (left) {
                const ssize_t n = write(fd[1], p, left);
                if (n <= 0) _exit(3);
                p += n;
                left -= size_t(n);
            }
        };
        f(send);
        _exit(0);
    }
    close(fd[1]);
    std::string all;
    char buf[65536];
    for (ssize_t n; (n = read(fd[0], buf, sizeof buf)) != 0;) {
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        all.append(buf, size_t(n));
    }
    close(fd[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    std::vector<std::string> recs;
    size_t at = 0;
    for (size_t z; (z = all.find('\0', at)) != std::string::npos; at = z + 1) recs.push_back(all.substr(at, z - at));
    if (WIFSIGNALED(status)) why = limitWhy(WTERMSIG(status), cpu);
    return recs;
}
#endif

// One trial in a child (in-process where there is no fork): `f`'s answer, or "" when it failed.
std::string trial(const std::function<std::string()>& f, int seconds)
{
#ifdef DN_SCHEMA_FORK
    std::string why;
    const auto recs = inChild([&](const std::function<void(const std::string&)>& send) { send(f()); }, seconds, why);
    return why.empty() && !recs.empty() ? recs.back() : std::string();
#else
    (void)seconds;
    return f();
#endif
}

std::vector<std::string> splitUnit(const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == '\x1f') {
            out.push_back(cur);
            cur.clear();
        } else
            cur.push_back(c);
    }
    out.push_back(cur);
    return out;
}

const OptionState* findOption(const Prompt& p, const std::string& name)
{
    for (const auto& o : p.options)
        if (lowered(o.name) == lowered(name)) return &o;
    return nullptr;
}

// ---------------------------------------------------------------- one command

json::Value toJson(const CommandSchema& s);
CommandSchema fromJson(const json::Value& o);

CommandSchema exportOne(const std::string& name, const std::string& id, const SchemaWalkSettings& settings,
                        const std::function<void(const CommandSchema&)>& snapshot)
{
    CommandSchema s;
    s.name = name;
    s.id = id;
    s.permission = isFileCommandName(name, id) ? "full" : "modeling";
    if (!createCommand(name)) {
        s.runs = "window";
        s.walkedFrom = "not walked";
        s.stopped = "carried out by the window itself (a view, a panel, a dialog or a setting), not a command with prompts; "
                    "run_command runs it";
        s.makes = "unverified";
        return s;
    }
    const CommandGuide* guide = findCommandGuide(name);
    const int trialSeconds = std::max(2, settings.seconds / 4);

    // Without OCCT first (when it can be installed), to tell whether the command needs it.
    std::string noOcctSaid;
    bool noOcctEnded = false;
    if (settings.installOcct) {
        const std::string t = trial(
            [&] {
                const WalkResult w = guide ? walk(name, Mode::Guide, guide, 0, -1, {}) : walk(name, Mode::Plain, nullptr, 0, -1, {});
                std::string all;
                for (const auto& st : w.steps) all += st.prompt + "\n";
                return std::string(w.ended ? "1" : "0") + w.lastSaid + "\n" + all;
            },
            trialSeconds);
        noOcctEnded = !t.empty() && t[0] == '1';
        noOcctSaid = t;
        settings.installOcct();
    }

    // How it takes objects: started with nothing selected, then with the model's objects of its kinds selected.
    struct Start {
        bool active = false, selects = false, ended = false, cancelled = false, changed = false;
        unsigned kinds = SelectAnyKind;
        std::string key, text;
    };
    auto startOnly = [&](bool preselect, unsigned kinds) {
        const std::string t = trial(
            [&] {
                Start st;
                WalkResult w = walk(name, preselect ? Mode::PlainSelected : Mode::Plain, nullptr, kinds, 0, [&](Session& S) {
                    st.active = true;
                    st.selects = S.run.prompt().selectObjects;
                    st.kinds = S.run.prompt().selectKinds;
                    st.key = promptKey(S.run.prompt());
                });
                if (!w.atPause) {
                    st.ended = true;
                    st.cancelled = w.cancelled;
                    st.changed = w.made != "nothing";
                }
                return std::string(st.active ? "1" : "0") + (st.selects ? "1" : "0") + (st.ended ? "1" : "0") + (st.cancelled ? "1" : "0") +
                       (st.changed ? "1" : "0") + std::to_string(st.kinds) + "\x1f" + st.key;
            },
            trialSeconds);
        Start st;
        if (t.size() < 5) return st;
        st.active = t[0] == '1';
        st.selects = t[1] == '1';
        st.ended = t[2] == '1';
        st.cancelled = t[3] == '1';
        st.changed = t[4] == '1';
        const size_t us = t.find('\x1f');
        st.kinds = unsigned(std::strtoul(t.substr(5, us - 5).c_str(), nullptr, 10));
        st.key = us == std::string::npos ? std::string() : t.substr(us + 1);
        return st;
    };
    const Start a = startOnly(false, SelectAnyKind);
    const Start b = startOnly(true, a.selects ? a.kinds : SelectAnyKind);
    bool selectFirst = false;
    if (a.active && a.selects) s.selection = (!b.active || b.key != a.key) ? "selection or asks" : "asks";
    else if (!a.active) {
        selectFirst = b.active || (b.changed && !a.changed) || (a.cancelled && b.ended && !b.cancelled);
        s.selection = selectFirst ? "selection first" : "none";
    } else if (b.active && b.key != a.key) s.selection = "selection or asks";

    // The walk recorded.
    const Mode mode = guide ? Mode::Guide : selectFirst ? Mode::PlainSelected : Mode::Plain;
    const unsigned preKinds = SelectAnyKind;
    s.walkedFrom = guide ? "guide example" : "default inputs";
    // In a child as the trials are: this process runs no command itself (OCCT's thread pool would not survive the
    // forks of the trials after it).
    auto walkApart = [&](Mode m) {
        WalkResult w;
        const std::string t = trial(
            [&] {
                const WalkResult x = walk(name, m, guide, preKinds, -1, {});
                json::Value o = json::Value::object();
                CommandSchema tmp;
                tmp.steps = x.steps;
                o.set("schema", toJson(tmp));
                json::Value opts = json::Value::array();
                for (const auto& p : x.prompts) {
                    json::Value one = json::Value::array();
                    for (const auto& op : p.options) one.push(json::Value::array({json::Value::string(op.name), json::Value::string(op.value)}));
                    opts.push(std::move(one));
                }
                o.set("prompts", std::move(opts));
                o.set("ended", json::Value::boolean(x.ended));
                o.set("cancelled", json::Value::boolean(x.cancelled));
                o.set("stopped", json::Value::string(x.stopped));
                o.set("made", json::Value::string(x.made));
                o.set("said", json::Value::string(x.lastSaid));
                return json::write(o);
            },
            settings.seconds / 2);
        const auto v = json::parse(t);
        if (!v) {
            w.stopped = "the walk crashed or took too long (no steps could be kept)";
            return w;
        }
        if (const auto* sc = v->get("schema")) w.steps = fromJson(*sc).steps;
        if (const auto* ps = v->get("prompts"))
            for (const auto& one : ps->items) {
                Prompt p;
                for (const auto& nv : one.items)
                    if (nv.items.size() == 2) p.options.push_back({nv.items[0].s, nv.items[1].s});
                w.prompts.push_back(std::move(p));
            }
        w.ended = v->flag("ended");
        w.cancelled = v->flag("cancelled");
        w.stopped = v->str("stopped");
        w.made = v->str("made");
        w.lastSaid = v->str("said");
        return w;
    };
    Mode used = mode;
    const Mode plainMode = selectFirst ? Mode::PlainSelected : Mode::Plain;
    WalkResult w = walkApart(mode);
    if (!guide && !w.ended && mode == Mode::Plain && !a.active) {
        // Ended at once with nothing selected: walk it on a selection instead.
        WalkResult w2 = walkApart(Mode::PlainSelected);
        if (w2.ended || w2.steps.size() > w.steps.size()) w = std::move(w2), used = Mode::PlainSelected;
    }
    // A guided command's options are tried in a walk with default inputs (the guide's example may set them), and when
    // its example ran at once on the selection (no prompt shown), its steps come from that walk too.
    WalkResult plain;
    bool havePlain = false, fromPlain = false;
    Mode plainUsed = Mode::Plain;
    if (guide) {
        plain = walkApart(Mode::Plain);
        havePlain = true;
        if (plain.steps.empty() && plainMode == Mode::PlainSelected) plain = walkApart(Mode::PlainSelected), plainUsed = Mode::PlainSelected;
    }
    s.steps = w.steps;
    s.walkedToEnd = w.ended;
    s.stopped = w.ended ? std::string() : w.stopped.empty() ? "did not end" : w.stopped;
    s.madeInWalk = w.made;
    s.lastSaid = w.lastSaid;
    s.makes = guide ? guide->makes : "unverified";
    std::vector<Prompt> prompts = w.prompts;
    if (guide && w.steps.empty() && !plain.steps.empty()) {
        s.steps = plain.steps;
        prompts = plain.prompts;
        fromPlain = true;
        s.walkedFrom = "guide example (it ran at once on its selection; the steps are from a walk with default inputs and nothing selected)";
    }
    if (s.selection == "none")
        for (const auto& st : s.steps)
            if (std::find(st.wants.begin(), st.wants.end(), "objects") != st.wants.end()) s.selection = "asks";
    if (guide && guide->needs == "OCCT") s.occt = "needed";
    else if (settings.installOcct) {
        const bool mentions = noOcctSaid.find("OCCT") != std::string::npos;
        if (mentions) s.occt = (!noOcctEnded && w.ended) ? "needed" : "used";
        else if (w.lastSaid.find("OCCT") != std::string::npos) s.occt = "used";
    }
    if (snapshot) snapshot(s);

    // The options: each one tried on its own at the first step it shows at.
    std::set<std::string> seen;
    for (size_t i = 0; i < prompts.size(); ++i)
        for (const auto& o : prompts[i].options) {
            if (!seen.insert(lowered(o.name)).second) continue;
            SchemaOption op;
            op.name = o.name;
            op.def = o.value;
            op.step = int(i);
            s.options.push_back(op);
        }
    const Mode kindMode = fromPlain ? plainUsed : used;
    // Where an option shows in the walk with default inputs (for the trial of whether it is remembered).
    auto plainStep = [&](const std::string& n) -> int {
        const auto& ps = havePlain ? plain.prompts : prompts;
        for (size_t i = 0; i < ps.size(); ++i)
            if (findOption(ps[i], n)) return int(i);
        return -1;
    };
    // A guided command's defaults: as a fresh run shows them (the example may set some: Polygon NumSides=6).
    if (guide && havePlain)
        for (SchemaOption& op : s.options)
            if (const int i = plainStep(op.name); i >= 0)
                if (const OptionState* o = findOption(plain.prompts[size_t(i)], op.name); o && o->value.empty() == op.def.empty()) op.def = o->value;
    for (SchemaOption& op : s.options) {
        const int at = op.step;
        if (op.def.empty()) op.kind = "action";
        else if (yesNoWord(op.def)) {
            op.kind = "toggle";
            op.values = {op.def, otherYesNo(op.def)};
            if (lowered(op.values[0]) == "no" || lowered(op.values[0]) == "off" || lowered(op.values[0]) == "false") std::swap(op.values[0], op.values[1]);
        } else {
            // Typed by its name: it shows its next value (a list), or asks (a number, a word, or a choice of its own).
            const std::string t = trial(
                [&] {
                    std::string out = "?";
                    walk(name, kindMode, guide, preKinds, at, [&](Session& S) {
                        const OptionState* shown = findOption(S.run.prompt(), op.name);
                        const std::string first = shown ? shown->value : op.def;
                        std::vector<std::string> values{first};
                        const std::string before = S.run.prompt().text;
                        S.run.typed(op.name);
                        if (!S.run.active()) {
                            out = "?";
                            return;
                        }
                        const OptionState* now = findOption(S.run.prompt(), op.name);
                        if (S.run.prompt().text == before && now && !sameShown(now->value, first)) {
                            for (int k = 0; k < 40 && now && !sameShown(now->value, first); ++k) {
                                values.push_back(now->value);
                                S.run.typed(op.name);
                                if (!S.run.active()) break;
                                now = findOption(S.run.prompt(), op.name);
                            }
                            // Card 71G (scoring l71_01): an option whose name alone empties it to ask for a word
                            // (ArchStyle's Style, a style's name) is not a list: it read as forty empty choices.
                            if (std::any_of(values.begin(), values.end(), [](const std::string& v) { return v.empty(); })) {
                                out = numberOf(first) ? "number" : "text";
                                return;
                            }
                            out = "choice";
                            for (const auto& v : values) out += "\x1f" + v;
                            return;
                        }
                        if (S.run.prompt().text != before) {
                            std::vector<std::string> words;
                            for (const auto& so : S.run.prompt().options)
                                if (so.value.empty()) words.push_back(so.name);
                            if (words.size() >= 2) {
                                out = "choice";
                                for (const auto& v : words) out += "\x1f" + v;
                                return;
                            }
                            out = numberOf(first) ? "number" : "text";
                            return;
                        }
                        out = "value";
                    });
                    return out;
                },
                trialSeconds);
            const auto parts = splitUnit(t);
            op.kind = t.empty() || parts[0] == "?" ? "value" : parts[0];
            for (size_t k = 1; k < parts.size(); ++k) op.values.push_back(parts[k]);
            if (op.kind == "value" && numberOf(op.def)) op.kind = "number";
        }
        // Remembered: change it, cancel, start again with default inputs, and look.
        if (op.kind == "action" || op.kind == "value") continue;
        std::string other;
        if (op.kind == "toggle") other = sameShown(op.values[0], op.def) ? op.values[1] : op.values[0];
        else if (op.kind == "choice") {
            for (const auto& v : op.values)
                if (!sameShown(v, op.def)) {
                    other = v;
                    break;
                }
        } else if (op.kind == "number") {
            const double d = numberOf(op.def).value_or(1);
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", d == 0 ? 1.0 : d == std::floor(d) ? d + 1 : d * 2);
            other = buf;
        } else
            other = "X";
        const int pat = guide ? plainStep(op.name) : at;
        const Mode pmode = guide ? plainUsed : used;
        if (other.empty() || pat < 0) continue;
        const std::string t = trial(
            [&] {
                bool changed = false;
                std::string before = "?";
                walk(name, pmode, guide, preKinds, pat, [&](Session& S) {
                    if (const OptionState* now = findOption(S.run.prompt(), op.name)) before = now->value;
                    S.run.typed(op.name + "=" + other);
                    const OptionState* now = S.run.active() ? findOption(S.run.prompt(), op.name) : nullptr;
                    changed = now && sameShown(now->value, other);
                    for (int k = 0; k < 5 && S.run.active(); ++k) S.run.input(Input::escape());
                });
                if (!changed || before == "?") return std::string("?");
                std::string again = "?";
                walk(name, pmode, guide, preKinds, pat, [&](Session& S) {
                    if (const OptionState* now = findOption(S.run.prompt(), op.name)) again = now->value;
                });
                if (again == "?") return again;
                return std::string(sameShown(again, before) ? "this run" : "across runs");
            },
            trialSeconds);
        if (t == "this run" || t == "across runs") op.remembered = t;
    }
    return s;
}

json::Value strings(const std::vector<std::string>& v)
{
    json::Value a = json::Value::array();
    for (const auto& s : v) a.push(json::Value::string(s));
    return a;
}

json::Value toJson(const CommandSchema& s)
{
    using json::Value;
    Value o = Value::object();
    o.set("name", Value::string(s.name));
    o.set("id", Value::string(s.id));
    o.set("runs", Value::string(s.runs));
    o.set("selection", Value::string(s.selection));
    o.set("permission", Value::string(s.permission));
    if (!s.occt.empty()) o.set("occt", Value::string(s.occt));
    Value steps = Value::array();
    for (const auto& st : s.steps) {
        Value v = Value::object();
        v.set("prompt", Value::string(st.prompt));
        v.set("wants", strings(st.wants));
        if (!st.kinds.empty()) v.set("kinds", strings(st.kinds));
        if (!st.options.empty()) v.set("options", strings(st.options));
        if (!st.given.empty()) v.set("given", Value::string(st.given));
        if (st.repeats) v.set("repeats", Value::boolean(true));
        steps.push(std::move(v));
    }
    o.set("steps", std::move(steps));
    Value opts = Value::array();
    for (const auto& op : s.options) {
        Value v = Value::object();
        v.set("name", Value::string(op.name));
        v.set("kind", Value::string(op.kind));
        if (!op.values.empty()) v.set("values", strings(op.values));
        if (!op.def.empty()) v.set("default", Value::string(op.def));
        if (!op.remembered.empty()) v.set("remembered", Value::string(op.remembered));
        if (!op.range.empty()) v.set("range", Value::string(op.range));
        if (!op.help.empty()) v.set("help", Value::string(op.help));
        v.set("step", Value::number(op.step));
        opts.push(std::move(v));
    }
    o.set("options", std::move(opts));
    o.set("walked_from", Value::string(s.walkedFrom));
    o.set("walked_to_end", Value::boolean(s.walkedToEnd));
    if (!s.stopped.empty()) o.set("stopped", Value::string(s.stopped));
    o.set("makes", Value::string(s.makes));
    if (!s.madeInWalk.empty()) o.set("made_in_walk", Value::string(s.madeInWalk));
    if (!s.lastSaid.empty()) o.set("last_said", Value::string(s.lastSaid));
    if (!s.note.empty()) o.set("note", Value::string(s.note));
    return o;
}

std::vector<std::string> stringsOf(const json::Value* v)
{
    std::vector<std::string> out;
    if (v && v->isArray())
        for (const auto& i : v->items) out.push_back(i.s);
    return out;
}

CommandSchema fromJson(const json::Value& o)
{
    CommandSchema s;
    s.name = o.str("name");
    s.id = o.str("id");
    s.runs = o.str("runs", "command");
    s.selection = o.str("selection");
    s.permission = o.str("permission");
    s.occt = o.str("occt");
    if (const auto* st = o.get("steps"); st && st->isArray())
        for (const auto& v : st->items) {
            SchemaStep x;
            x.prompt = v.str("prompt");
            x.wants = stringsOf(v.get("wants"));
            x.kinds = stringsOf(v.get("kinds"));
            x.options = stringsOf(v.get("options"));
            x.given = v.str("given");
            x.repeats = v.flag("repeats");
            s.steps.push_back(std::move(x));
        }
    if (const auto* op = o.get("options"); op && op->isArray())
        for (const auto& v : op->items) {
            SchemaOption x;
            x.name = v.str("name");
            x.kind = v.str("kind");
            x.values = stringsOf(v.get("values"));
            x.def = v.str("default");
            x.remembered = v.str("remembered");
            x.range = v.str("range");
            x.help = v.str("help");
            x.step = int(v.num("step"));
            s.options.push_back(std::move(x));
        }
    s.walkedFrom = o.str("walked_from");
    s.walkedToEnd = o.flag("walked_to_end");
    s.stopped = o.str("stopped");
    s.makes = o.str("makes");
    s.madeInWalk = o.str("made_in_walk");
    s.lastSaid = o.str("last_said");
    s.note = o.str("note");
    return s;
}

}  // namespace

bool isFileCommandName(const std::string& name, const std::string& id)
{
    if (id.rfind("file.", 0) == 0 && id != "file.document_properties") return true;
    if (name.rfind("Sel", 0) == 0) return false;
    // Card 77G: "Save" in the name but no file written: they keep named construction planes / named views in the model.
    if (name == "SaveClippingSectionCPlanes" || name == "SaveClippingSectionViews") return false;
    static const std::regex files("(Save|Export|Import|Open$|^Open|Print)");
    return std::regex_search(name, files);
}

bool fileCommandOnlyReads(const std::string& name)
{
    static const char* const reads[] = {"Open", "Import", "Insert", "ImportLayout", "ImportAnnotationStyles", "ImportOSM", "ReadMusic"};  // 45E: ImportOSM; 64A: ReadMusic
    std::string n = name;
    if (!n.empty() && (n[0] == '-' || n[0] == '_')) n.erase(0, n.find_first_not_of("-_"));  // -Open, _Open
    for (const char* r : reads)
        if (n == r) return true;
    return false;
}

CommandSchema exportCommandSchema(const std::string& name, const std::string& id, const SchemaWalkSettings& settings)
{
    return exportCommandSchemas({{name, id}}, settings).front();
}

std::vector<CommandSchema> exportCommandSchemas(const std::vector<std::pair<std::string, std::string>>& namesAndIds,
                                                const SchemaWalkSettings& settings,
                                                const std::function<void(const CommandSchema&)>& progress)
{
    std::vector<CommandSchema> out(namesAndIds.size());
#ifdef DN_SCHEMA_FORK
    const int jobs = settings.jobs > 0 ? settings.jobs : std::max(1, int(std::thread::hardware_concurrency()));
    struct Running {
        pid_t pid;
        int fd;
        size_t index;
        std::string data;
        bool retried = false;
    };
    std::vector<Running> running;
    std::vector<size_t> retry;  // stopped by the clock: walked again, one at a time, when the others are done
    size_t next = 0, done = 0, retriedNext = 0;
    auto finish = [&](Running& r) {
        int status = 0;
        while (waitpid(r.pid, &status, 0) < 0 && errno == EINTR) {
        }
        close(r.fd);
        std::vector<std::string> recs;
        size_t at = 0;
        for (size_t z; (z = r.data.find('\0', at)) != std::string::npos; at = z + 1) recs.push_back(r.data.substr(at, z - at));
        CommandSchema s;
        bool have = false;
        if (!recs.empty())
            if (const auto v = json::parse(recs.back())) {
                s = fromJson(*v);
                have = true;
            }
        if (!have) {
            s.name = namesAndIds[r.index].first;
            s.id = namesAndIds[r.index].second;
            s.permission = isFileCommandName(s.name, s.id) ? "full" : "modeling";
            s.makes = "unverified";
        }
        const bool complete = recs.size() >= 2 && recs[recs.size() - 2] == "done";
        if (!complete || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            // Stopped by the clock (it hung, or the machine was too busy for even the backstop): walked again alone.
            if (WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM && !r.retried) {
                retry.push_back(r.index);
                return;
            }
            const std::string why = WIFSIGNALED(status) ? limitWhy(WTERMSIG(status), settings.seconds) : "did not finish";
            if (have)  // the walk itself was done (its record comes after it): only the option trials were cut short
                s.note = "the option trials " + why + ": the options' kinds and whether they are remembered may be missing";
            else {
                s.walkedToEnd = false;
                s.stopped = "the walk " + why;
            }
        }
        out[r.index] = std::move(s);
        ++done;
        if (progress) progress(out[r.index]);
    };
    while (done < namesAndIds.size()) {
        const bool again = next >= namesAndIds.size() && running.empty() && retriedNext < retry.size();
        while ((next < namesAndIds.size() && int(running.size()) < jobs) || (again && running.empty() && retriedNext < retry.size())) {
            const bool isRetry = next >= namesAndIds.size();
            const size_t index = isRetry ? retry[retriedNext] : next;
            int fd[2];
            if (pipe(fd) != 0) break;
            std::fflush(stdout);
            std::fflush(stderr);
            const pid_t pid = fork();
            if (pid == 0) {
                close(fd[0]);
                for (const auto& r : running) close(r.fd);
                const int devnull = open("/dev/null", O_WRONLY);
                if (devnull >= 0) {
                    dup2(devnull, 1);
                    dup2(devnull, 2);
                }
                // The command's CPU time in all (its children's too, checked before each of them), and the clock's
                // backstop: its walks and trials run one after another, each with its own limits (inChild).
                g_cpuBudget = std::max(1, settings.seconds);
                limitChild(g_cpuBudget, wallBackstop(g_cpuBudget) * 3);
                auto send = [&](const std::string& s) {
                    std::string rec = s;
                    rec.push_back('\0');
                    const char* p = rec.data();
                    size_t left = rec.size();
                    while (left) {
                        const ssize_t n = write(fd[1], p, left);
                        if (n <= 0) _exit(3);
                        p += n;
                        left -= size_t(n);
                    }
                };
                const auto& [name, id] = namesAndIds[index];
                const CommandSchema s = exportOne(name, id, settings, [&](const CommandSchema& part) { send(json::write(toJson(part))); });
                send("done");
                send(json::write(toJson(s)));
                _exit(0);
            }
            close(fd[1]);
            if (pid < 0) {
                close(fd[0]);
                break;
            }
            running.push_back({pid, fd[0], index, {}, isRetry});
            if (isRetry) ++retriedNext;
            else ++next;
        }
        std::vector<pollfd> fds;
        for (const auto& r : running) fds.push_back({r.fd, POLLIN, 0});
        if (fds.empty()) {
            if (retriedNext < retry.size()) continue;
            break;
        }
        if (poll(fds.data(), nfds_t(fds.size()), 1000) < 0 && errno != EINTR) break;
        for (size_t i = running.size(); i-- > 0;) {
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            char buf[65536];
            const ssize_t n = read(running[i].fd, buf, sizeof buf);
            if (n > 0) running[i].data.append(buf, size_t(n));
            else if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) {
                finish(running[i]);
                running.erase(running.begin() + long(i));
            }
        }
    }
#else
    for (size_t i = 0; i < namesAndIds.size(); ++i) {
        out[i] = exportOne(namesAndIds[i].first, namesAndIds[i].second, settings, {});
        if (progress) progress(out[i]);
    }
#endif
    return out;
}

std::string commandSchemaJson(const CommandSchema& s, int indent)
{
    const json::Value o = toJson(s);
    if (indent <= 0) return json::write(o);
    // Readable: a field a line, each step and option on a line of its own.
    std::string out = "{";
    for (size_t i = 0; i < o.fields.size(); ++i) {
        const auto& [k, v] = o.fields[i];
        out += i ? ",\n " : "\n ";
        out += json::write(json::Value::string(k)) + ": ";
        if (v.isArray() && !v.items.empty() && v.items[0].isObject()) {
            out += "[";
            for (size_t j = 0; j < v.items.size(); ++j) out += std::string(j ? ",\n  " : "\n  ") + json::write(v.items[j]);
            out += "\n ]";
        } else
            out += json::write(v);
    }
    return out + "\n}";
}

std::string commandSchemasJson(const std::vector<CommandSchema>& all)
{
    using json::Value;
    Value root = Value::object();
    root.set("about", Value::string("Batch 30A (docs/commands/ai_native_schema.md): each command's structure, exported by walking the "
                                    "command when Sophicfire was built (tools/command_schema). Generated: do not edit."));
    root.set("count", Value::number(double(all.size())));
    Value list = Value::array();
    for (const auto& s : all) list.push(toJson(s));
    root.set("commands", std::move(list));
    return json::write(root, 1);
}

std::vector<CommandSchema> parseCommandSchemas(const std::string& text, std::string* why)
{
    std::vector<CommandSchema> out;
    const auto v = json::parse(text, why);
    if (!v) return out;
    if (const auto* list = v->get("commands"); list && list->isArray())
        for (const auto& o : list->items) out.push_back(fromJson(o));
    else if (why)
        *why = "no 'commands' list";
    return out;
}

std::string commandSchemaWords(const CommandSchema& s)
{
    std::string w;
    for (const auto& st : s.steps) {
        w += st.prompt + " ";
        for (const auto& x : st.wants) w += x + " ";
        for (const auto& x : st.kinds) w += x + " ";
    }
    for (const auto& op : s.options) {
        w += op.name + " ";
        for (const auto& v : op.values) w += v + " ";
    }
    return w;
}

}  // namespace dn
