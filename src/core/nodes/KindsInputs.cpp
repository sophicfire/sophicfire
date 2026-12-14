// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N (docs/commands/model_inputs_nodes.md): the special input nodes and the data flow tools. Their settings
// live in the node's props (edited with the widgets under the node on the canvas, src/NodeInputsUi.*, or the control
// channel's `nodes prop`); what only lasts while the program runs (a timer's ticks, a pressed button, a dam's held data)
// is kept outside the graph by the node's id. Added with addKindSource.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include "core/PolyMesh.h"
#include "core/NamedViews.h"
#include "core/Tr.h"
#include "core/nodes/Evolve.h"
#include "core/nodes/Explore.h"
#include "core/nodes/Json.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/SpecialInputs.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::special {

// ---- what lasts only while the program runs, by node id (kept out of the graph, which the computing thread copies)
namespace {
std::mutex& liveMutex()
{
    static std::mutex m;
    return m;
}
std::map<std::string, long long>& counters()
{
    static std::map<std::string, long long> c;
    return c;
}
}  // namespace

long long counter(const std::string& key)
{
    std::lock_guard<std::mutex> lock(liveMutex());
    const auto it = counters().find(key);
    return it == counters().end() ? 0 : it->second;
}
void setCounter(const std::string& key, long long v)
{
    std::lock_guard<std::mutex> lock(liveMutex());
    counters()[key] = v;
}

std::string liveKey(const Node& n, const char* what) { return std::string(what) + ":" + std::to_string(n.id) + n.prop("key"); }

}  // namespace dn::nodes::special

namespace dn::nodes::kindlib {

using namespace dn::nodes::special;

namespace {

[[maybe_unused]] const char* const kInputWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Input"), QT_TRANSLATE_NOOP("DNURBS", "Value List"), QT_TRANSLATE_NOOP("DNURBS", "Graph Mapper"),
    QT_TRANSLATE_NOOP("DNURBS", "Gradient"), QT_TRANSLATE_NOOP("DNURBS", "MD Slider"), QT_TRANSLATE_NOOP("DNURBS", "Button"),
    QT_TRANSLATE_NOOP("DNURBS", "Colour Swatch"), QT_TRANSLATE_NOOP("DNURBS", "Image Sampler"), QT_TRANSLATE_NOOP("DNURBS", "Timer"),
    QT_TRANSLATE_NOOP("DNURBS", "Gene Pool"), QT_TRANSLATE_NOOP("DNURBS", "Data Dam"), QT_TRANSLATE_NOOP("DNURBS", "Timeline"),
    QT_TRANSLATE_NOOP("DNURBS", "Context Bake"), QT_TRANSLATE_NOOP("DNURBS", "Context Print"), QT_TRANSLATE_NOOP("DNURBS", "Data Output"),
    QT_TRANSLATE_NOOP("DNURBS", "Data Input"), QT_TRANSLATE_NOOP("DNURBS", "Evolutionary Solver"), QT_TRANSLATE_NOOP("DNURBS", "Fitness Landscape"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Value"), QT_TRANSLATE_NOOP("DNURBS", "Values"), QT_TRANSLATE_NOOP("DNURBS", "Mapped"), QT_TRANSLATE_NOOP("DNURBS", "Lower"),
    QT_TRANSLATE_NOOP("DNURBS", "Upper"), QT_TRANSLATE_NOOP("DNURBS", "Parameter"), QT_TRANSLATE_NOOP("DNURBS", "Colour"), QT_TRANSLATE_NOOP("DNURBS", "Point"),
    QT_TRANSLATE_NOOP("DNURBS", "Pressed"), QT_TRANSLATE_NOOP("DNURBS", "UV"), QT_TRANSLATE_NOOP("DNURBS", "Channel"), QT_TRANSLATE_NOOP("DNURBS", "Interval"),
    QT_TRANSLATE_NOOP("DNURBS", "Tick"), QT_TRANSLATE_NOOP("DNURBS", "Seconds"), QT_TRANSLATE_NOOP("DNURBS", "Genes"), QT_TRANSLATE_NOOP("DNURBS", "Data"),
    QT_TRANSLATE_NOOP("DNURBS", "Waiting"), QT_TRANSLATE_NOOP("DNURBS", "Time"), QT_TRANSLATE_NOOP("DNURBS", "Written"), QT_TRANSLATE_NOOP("DNURBS", "Genome"),
    QT_TRANSLATE_NOOP("DNURBS", "Fitness"), QT_TRANSLATE_NOOP("DNURBS", "Count"), QT_TRANSLATE_NOOP("DNURBS", "Size"), QT_TRANSLATE_NOOP("DNURBS", "Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Landscape"), QT_TRANSLATE_NOOP("DNURBS", "Text"), QT_TRANSLATE_NOOP("DNURBS", "Content"), QT_TRANSLATE_NOOP("DNURBS", "X"),
    QT_TRANSLATE_NOOP("DNURBS", "Y"),
};

std::string hexColour(unsigned rgb)
{
    char b[16];
    std::snprintf(b, sizeof b, "#%06x", rgb & 0xffffffu);
    return b;
}

std::vector<double> numbersOf(const std::string& text)
{
    std::vector<double> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ',')) {
        char* end = nullptr;
        const double v = std::strtod(part.c_str(), &end);
        if (end != part.c_str()) out.push_back(v);
    }
    return out;
}

// ---- the widgets' kinds

NodeKind valueList()
{
    NodeKind k = kind("input.valuelist", "Value List", "Input");
    k.outputs = {out("Value", Type::Any), out("Name", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto items = readListItems(a.node.prop("valuelist.items", "Circle=0\nSquare=1\nTriangle=2"));
        if (items.empty()) return error = tr("The list has no values: add some (one per line, Name=Value)."), false;
        for (int i : readSelection(a.node.prop("valuelist.selected", "0"), items.size())) {
            a.out[0].push_back(readTyped(items[size_t(i)].value));
            a.out[1].push_back(Value::text(items[size_t(i)].name));
        }
        return true;
    };
    return k;
}

NodeKind graphMapper()
{
    NodeKind k = kind("input.graphmapper", "Graph Mapper", "Input");
    k.inputs = {in("Values", Type::Number, num(0.5))};
    k.outputs = {out("Mapped", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string type = a.node.prop("graph.type", "bezier");
        if (std::find(graphTypes().begin(), graphTypes().end(), type) == graphTypes().end())
            return error = tr("Unknown graph type: %1", type), false;
        const auto params = readParams(type, a.node.prop("graph.params"));
        std::vector<double> dom = numbersOf(a.node.prop("graph.domain", "0,1,0,1"));
        if (dom.size() < 4) dom = {0, 1, 0, 1};
        if (dom[1] == dom[0]) return error = tr("The graph's X range is empty."), false;
        const double x = std::clamp((number(a.in[0]) - dom[0]) / (dom[1] - dom[0]), 0.0, 1.0);
        const double y = dom[2] + (dom[3] - dom[2]) * graphValue(type, params, x);
        if (!std::isfinite(y)) return error = tr("The result is not a finite number."), false;
        a.out[0].push_back(Value::number(y));
        return true;
    };
    return k;
}

NodeKind gradient()
{
    NodeKind k = kind("input.gradient", "Gradient", "Input");
    k.inputs = {in("Lower", Type::Number, num(0)), in("Upper", Type::Number, num(1)), in("Parameter", Type::Number, num(0.5))};
    k.outputs = {out("Colour", Type::Text)};
    k.run = [](RunArgs& a, std::string&) {
        const double lo = number(a.in[0]), hi = number(a.in[1]);
        const double t = hi == lo ? 0 : (number(a.in[2]) - lo) / (hi - lo);
        a.out[0].push_back(Value::text(hexColour(gradientAt(readStops(a.node.prop("gradient.stops", gradientPresets()[0].second)), t))));
        return true;
    };
    return k;
}

NodeKind mdSlider()
{
    NodeKind k = kind("input.mdslider", "MD Slider", "Input");
    k.outputs = {out("Point", Type::Point), out("X", Type::Number), out("Y", Type::Number)};
    k.run = [](RunArgs& a, std::string&) {
        std::vector<double> v = numbersOf(a.node.prop("md.value", "0.5,0.5"));
        std::vector<double> dom = numbersOf(a.node.prop("md.domain", "0,1,0,1"));
        v.resize(2, 0.5);
        if (dom.size() < 4) dom = {0, 1, 0, 1};
        const double x = dom[0] + (dom[1] - dom[0]) * std::clamp(v[0], 0.0, 1.0), y = dom[2] + (dom[3] - dom[2]) * std::clamp(v[1], 0.0, 1.0);
        a.out[0].push_back(Value::point(ON_3dPoint(x, y, 0)));
        a.out[1].push_back(Value::number(x));
        a.out[2].push_back(Value::number(y));
        return true;
    };
    return k;
}

NodeKind button()
{
    NodeKind k = kind("input.button", "Button", "Input");
    k.outputs = {out("Pressed", Type::Boolean)};
    k.run = [](RunArgs& a, std::string&) {
        a.out[0].push_back(Value::boolean(counter(liveKey(a.node, "button")) != 0));
        return true;
    };
    return k;
}

NodeKind colourSwatch()
{
    NodeKind k = kind("input.colour", "Colour Swatch", "Input");
    k.outputs = {out("Colour", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string t = a.node.prop("colour.value", "#2080e0");
        const auto c = model::readColour(t);
        if (!c) return error = tr("Not a colour: %1 (write #rrggbb or r,g,b).", t), false;
        a.out[0].push_back(Value::text(model::colourText(*c)));
        return true;
    };
    return k;
}

// One sample of a picture at a UV point (tiled) on a channel; false and `error` for an unknown channel.
bool samplePicture(const Image& img, const ON_3dPoint& uv, const std::string& channel, unsigned& colour, double& val, std::string& error)
{
    const double u = uv.x - std::floor(uv.x), v = uv.y - std::floor(uv.y);  // tiled
    const int x = std::clamp(int(u * img.width), 0, img.width - 1), y = std::clamp(int((1 - v) * img.height), 0, img.height - 1);
    const unsigned p = img.argb[size_t(y) * size_t(img.width) + size_t(x)];
    const double r = ((p >> 16) & 255) / 255.0, g = ((p >> 8) & 255) / 255.0, b = (p & 255) / 255.0, al = ((p >> 24) & 255) / 255.0;
    std::string ch = channel;
    for (char& c : ch) c = char(std::tolower(static_cast<unsigned char>(c)));
    val = 0.2126 * r + 0.7152 * g + 0.0722 * b;  // brightness (and "colour")
    if (ch == "red") val = r;
    else if (ch == "green") val = g;
    else if (ch == "blue") val = b;
    else if (ch == "alpha") val = al;
    else if (ch == "hue" || ch == "saturation") {
        const double mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
        if (ch == "saturation") val = mx > 0 ? d / mx : 0;
        else {
            double h = 0;
            if (d > 0) h = mx == r ? std::fmod((g - b) / d, 6.0) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
            val = (h < 0 ? h + 6 : h) / 6.0;
        }
    } else if (ch != "colour" && ch != "color" && ch != "brightness")
        return error = tr("Channel: Colour, Brightness, Red, Green, Blue, Alpha, Hue or Saturation."), false;
    colour = p & 0xffffff;
    return true;
}

// One run of the Image Sampler; `img` and `path` keep the picture between runs of one batch.
bool samplePictureRun(const std::vector<Data>& in, std::vector<Data>& out, std::shared_ptr<const Image>& img, std::string& path, std::string& error)
{
    const std::string file = words(in[0]);
    if (!img || file != path) {
        img = loadImage(file, error);
        path = file;
        if (!img) return false;
    }
    unsigned colour = 0;
    double val = 0;
    if (!samplePicture(*img, pointOf(in[1]), words(in[2]), colour, val, error)) return false;
    out[0].push_back(Value::text(hexColour(colour)));
    out[1].push_back(Value::number(val));
    return true;
}

NodeKind imageSampler()
{
    NodeKind k = kind("input.imagesampler", "Image Sampler", "Input");
    k.mainThread = true;  // the picture is read by the window's picture reader
    k.inputs = {in("File", Type::Text, text("")), in("UV", Type::Point, point(0.5, 0.5, 0)), in("Channel", Type::Text, text("Colour"))};
    k.outputs = {out("Colour", Type::Text), out("Value", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        std::shared_ptr<const Image> img;
        std::string path;
        return samplePictureRun(a.in, a.out, img, path, error);
    };
    // Card NODEGAP: every sample in one go (one trip to the model's thread, the picture looked up once), not one trip
    // to the model's thread per UV point, which made a few thousand samples take seconds.
    k.runBatch = [](const Node&, std::vector<BatchItem>& items, EvalContext&) {
        std::shared_ptr<const Image> img;
        std::string path;
        for (BatchItem& b : items) {
            b.done = true;
            if (b.skip) continue;
            b.ok = samplePictureRun(b.in, b.out, img, path, b.error);
        }
    };
    return k;
}

NodeKind timer()
{
    NodeKind k = kind("input.timer", "Timer", "Input");
    k.inputs = {in("Interval", Type::Integer, integer(500))};
    k.outputs = {out("Tick", Type::Integer), out("Seconds", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const long long ms = integerOf(a.in[0]);
        if (ms < 20 || ms > 3600000) return error = tr("Interval: 20 to 3600000 milliseconds."), false;
        const long long tick = counter(liveKey(a.node, "timer"));
        a.out[0].push_back(Value::integer(tick));
        a.out[1].push_back(Value::number(double(tick) * double(ms) / 1000.0));
        return true;
    };
    return k;
}

NodeKind genePool()
{
    NodeKind k = kind("input.genepool", "Gene Pool", "Input");
    k.outputs = {out("Genes", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const int count = std::atoi(a.node.prop("genes.count", "5").c_str());
        if (count < 1 || count > 1000) return error = tr("A gene pool holds 1 to 1000 genes."), false;
        const double lo = std::strtod(a.node.prop("genes.min", "0").c_str(), nullptr), hi = std::strtod(a.node.prop("genes.max", "1").c_str(), nullptr);
        std::vector<double> v = numbersOf(a.node.prop("genes.values"));
        v.resize(size_t(count), (lo + hi) / 2);
        for (double x : v) a.out[0].push_back(Value::number(std::clamp(x, std::min(lo, hi), std::max(lo, hi))));
        return true;
    };
    return k;
}

std::string treeSignature(const Tree& t)
{
    std::string s;
    for (const Branch& b : t.branches) {
        s += pathText(b.path) + "[";
        for (const Value& v : b.items) {
            if (const auto* g = v.asGeometry()) s += std::to_string(reinterpret_cast<std::uintptr_t>(g->get()));
            else s += toText(v);
            s += "|";
        }
        s += "]";
    }
    return s;
}

NodeKind dataDam()
{
    NodeKind k = kind("input.dam", "Data Dam", "Input");
    k.inputs = {in("Data", Type::Any)};
    k.inputs[0].optional = true;
    k.outputs = {out("Data", Type::Any), out("Waiting", Type::Boolean)};
    k.wholeTree = true;
    k.run = [](RunArgs& a, std::string&) {
        const std::string key = liveKey(a.node, "dam");
        const long long released = counter(key + ":release");
        DamStore s = damGet(key);
        const Tree& now = (*a.inTrees)[0];
        if (!s.any || s.released != released) {
            s.held = now;
            s.released = released;
            s.any = true;
            damPut(key, s);
        }
        (*a.outTrees)[0] = s.held;
        const bool waiting = treeSignature(now) != treeSignature(s.held);
        (*a.outTrees)[1] = Tree::list({Value::boolean(waiting)});
        if (waiting) a.warnings.push_back(tr("New data is waiting: press Release to let it through."));
        return true;
    };
    return k;
}

NodeKind timeline()
{
    NodeKind k = kind("input.timeline", "Timeline", "Input");
    k.outputs = {out("Value", Type::Number), out("Time", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto keys = readKeys(a.node.prop("timeline.keys", "0:0;1:10"));
        if (keys.empty()) return error = tr("The timeline has no keys (write time:value;time:value, times 0 to 1)."), false;
        const double t = std::clamp(std::strtod(a.node.prop("timeline.t", "0").c_str(), nullptr), 0.0, 1.0);
        a.out[0].push_back(Value::number(keysAt(keys, t)));
        a.out[1].push_back(Value::number(t));
        return true;
    };
    return k;
}

NodeKind contextBake()
{
    NodeKind k = kind("ctx.bake", "Context Bake", "Input");
    k.inputs = {whole("Content", Type::Any)};
    k.outputs = {out("Content", Type::Any)};
    k.run = [](RunArgs& a, std::string&) {
        a.out[0] = a.in[0];
        return true;
    };
    return k;
}

NodeKind contextPrint()
{
    NodeKind k = kind("ctx.print", "Context Print", "Input");
    k.inputs = {whole("Text", Type::Text)};
    k.outputs = {out("Text", Type::Text)};
    k.run = [](RunArgs& a, std::string&) {
        a.out[0] = a.in[0];
        return true;
    };
    return k;
}

// ---- Data Output / Data Input: a tree written to a file and read back (our own JSON; geometry as openNURBS archives)

json::Value valueJson(const Value& v)
{
    json::Value o = json::Value::object();
    if (const double* d = v.asNumber()) o.set("number", json::Value::number(*d));
    else if (const long long* i = v.asInteger()) o.set("integer", json::Value::number(double(*i)));
    else if (const bool* b = v.asBoolean()) o.set("boolean", json::Value::boolean(*b));
    else if (const std::string* t = v.asText()) o.set("text", json::Value::string(*t));
    else if (v.asPoint()) o.set("point", json::Value::string(toText(v)));
    else if (v.asVector()) o.set("vector", json::Value::string(toText(v)));
    else if (const ON_Plane* pl = v.asPlane()) {
        json::Value a = json::Value::array();
        for (double d : {pl->origin.x, pl->origin.y, pl->origin.z, pl->xaxis.x, pl->xaxis.y, pl->xaxis.z, pl->yaxis.x, pl->yaxis.y, pl->yaxis.z})
            a.push(json::Value::number(d));
        o.set("plane", a);
    } else if (const auto* g = v.asGeometry(); g && *g && !model::contentOf(v)) {
        ON_Write3dmBufferArchive ar(0, 0, 0, ON::Version());
        if (ar.WriteObject(g->get())) {
            const auto* bytes = static_cast<const unsigned char*>(ar.Buffer());
            o.set("geometry", json::Value::string(toBase64(std::vector<unsigned char>(bytes, bytes + ar.SizeOfArchive()))));
            o.set("archive", json::Value::number(ar.Archive3dmVersion()));
        }
    }
    return o;
}

std::optional<Value> jsonValue(const json::Value& o)
{
    if (const auto* d = o.get("number")) return Value::number(d->n);
    if (const auto* d = o.get("integer")) return Value::integer((long long)std::llround(d->n));
    if (const auto* d = o.get("boolean")) return Value::boolean(d->b);
    if (const auto* d = o.get("text")) return Value::text(d->s);
    if (const auto* d = o.get("point")) return convert(Value::text(d->s), Type::Point);
    if (const auto* d = o.get("vector")) return convert(Value::text(d->s), Type::Vector);
    if (const auto* d = o.get("plane"); d && d->items.size() == 9) {
        const auto& i = d->items;
        return Value::plane(ON_Plane(ON_3dPoint(i[0].n, i[1].n, i[2].n), ON_3dVector(i[3].n, i[4].n, i[5].n), ON_3dVector(i[6].n, i[7].n, i[8].n)));
    }
    if (const auto* d = o.get("geometry")) {
        const std::vector<unsigned char> bytes = fromBase64(d->s);
        ON_Read3dmBufferArchive ar(bytes.size(), bytes.data(), false, int(o.num("archive", 0)), ON::Version());
        ON_Object* obj = nullptr;
        if (ar.ReadObject(&obj) && obj) {
            if (auto* g = ON_Geometry::Cast(obj)) return geometry(g);
            delete obj;
        }
    }
    return std::nullopt;
}

NodeKind dataOutput()
{
    NodeKind k = kind("data.output", "Data Output", "Input");
    k.inputs = {in("Data", Type::Any), in("File", Type::Text, text("")), in("Write", Type::Boolean, boolean(false))};
    k.outputs = {out("Written", Type::Integer)};
    k.wholeTree = true;
    k.run = [](RunArgs& a, std::string& error) {
        const Data file = (*a.inTrees)[1].flatten(), write = (*a.inTrees)[2].flatten();
        const std::string path = file.empty() ? std::string() : toText(file[0]);
        const auto w = write.empty() ? std::nullopt : convert(write[0], Type::Boolean);
        if (!w || !*w->asBoolean()) {
            (*a.outTrees)[0] = Tree::list({Value::integer(0)});
            a.warnings.push_back(tr("Nothing written: switch Write on to write the file."));
            return true;
        }
        if (path.empty() || !std::filesystem::path(path).is_absolute()) return error = tr("Give the whole path of the file to write."), false;
        json::Value root = json::Value::object();
        root.set("format", json::Value::string("dnurbs-data"));
        root.set("version", json::Value::number(1));
        json::Value branches = json::Value::array();
        long long n = 0;
        for (const Branch& b : (*a.inTrees)[0].branches) {
            json::Value br = json::Value::object();
            br.set("path", json::Value::string(pathText(b.path)));
            json::Value items = json::Value::array();
            for (const Value& v : b.items) items.push(valueJson(v)), ++n;
            br.set("items", items);
            branches.push(br);
        }
        root.set("branches", branches);
        std::ofstream f(std::filesystem::path(path), std::ios::binary);
        if (!f) return error = tr("Cannot write %1.", path), false;
        f << json::write(root, 1);
        (*a.outTrees)[0] = Tree::list({Value::integer(n)});
        return true;
    };
    return k;
}

NodeKind dataInput()
{
    NodeKind k = kind("data.input", "Data Input", "Input");
    k.inputs = {in("File", Type::Text, text(""))};
    k.outputs = {out("Data", Type::Any)};
    k.wholeTree = true;
    k.run = [](RunArgs& a, std::string& error) {
        const Data file = (*a.inTrees)[0].flatten();
        const std::string path = file.empty() ? std::string() : toText(file[0]);
        std::ifstream f(std::filesystem::path(path), std::ios::binary);
        if (path.empty() || !f) return error = tr("Cannot read %1.", path), false;
        std::stringstream ss;
        ss << f.rdbuf();
        std::string why;
        const auto root = json::parse(ss.str(), &why);
        if (!root || root->str("format") != "dnurbs-data") return error = tr("%1 is not a data file written by Data Output.", path), false;
        if (root->num("version") > 1) return error = tr("%1 was written by a newer Sophicfire.", path), false;
        Tree t;
        int bad = 0;
        if (const auto* bs = root->get("branches"))
            for (const json::Value& b : bs->items) {
                const auto p = readPath(b.str("path", "{0}"));
                Data& items = t.at(p ? *p : Path{0});
                if (const auto* is = b.get("items"))
                    for (const json::Value& i : is->items) {
                        if (auto v = jsonValue(i)) items.push_back(*v);
                        else ++bad;
                    }
            }
        if (bad) a.warnings.push_back(tr("%1 items could not be read.", bad));
        (*a.outTrees)[0] = t;
        return true;
    };
    return k;
}

// ---- the solver

NodeKind solver()
{
    NodeKind k = kind("solver.evolve", "Evolutionary Solver", "Input");
    // Card 72C: several numbers into Fitness are several objectives; Show is what a solution's thumbnail draws (else the
    // previewed nodes), Metrics extra numbers kept with each solution in the catalogue.
    k.inputs = {maybe(whole("Genome", Type::Any)), maybe(whole("Fitness", Type::Number)), maybe(whole("Show", Type::Geometry)),
                maybe(whole("Metrics", Type::Number))};
    k.outputs = {out("Fitness", Type::Number), out("Best", Type::Number), out("Pareto Front", Type::Number), out("Pareto Genes", Type::Number)};
    k.run = [](RunArgs& a, std::string&) {
        for (const Value& v : a.in[1]) a.out[0].push_back(v);
        const evolve::Record r = evolve::recordFromProps(a.node);
        if (!r.top.empty()) a.out[1].push_back(Value::number(r.top[0].fitness));
        // Card 72C: the Pareto front, a branch a solution (its objectives; its genes).
        const auto front = explore::frontFromProps(a.node);
        if (a.groups && a.groups->size() >= 4 && !front.empty()) {
            for (const auto& s : front) {
                for (double v : s.objectives) a.out[2].push_back(Value::number(v));
                for (double v : s.genes) a.out[3].push_back(Value::number(v));
                (*a.groups)[2].push_back(s.objectives.size());
                (*a.groups)[3].push_back(s.genes.size());
            }
        }
        if (a.in[0].empty()) a.warnings.push_back(tr("Link sliders or gene pools to Genome, a number to Fitness, then press Solve on the node."));
        return true;
    };
    return k;
}

NodeKind fitnessLandscape()
{
    NodeKind k = kind("solver.landscape", "Fitness Landscape", "Input");
    k.inputs = {whole("Values", Type::Number), in("Count", Type::Integer, integer(10)), in("Size", Type::Number, num(10)), in("Height", Type::Number, num(1))};
    k.outputs = {out("Landscape", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const int n = int(integerOf(a.in[1]));
        const Data vals = withoutEmpty(a, 0, "Values");
        if (n < 2 || vals.size() < size_t(n) * 2) return error = tr("Give at least two rows of Count values."), false;
        const int rows = int(vals.size()) / n;
        double lo = 1e300, hi = -1e300;
        for (const Value& v : vals) lo = std::min(lo, *v.asNumber()), hi = std::max(hi, *v.asNumber());
        const double size = number(a.in[2]), h = number(a.in[3]);
        auto mesh = std::make_unique<ON_Mesh>((n - 1) * (rows - 1), n * rows, false, false);
        const auto stops = readStops(gradientPresets()[1].second);
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < n; ++i) {
                const double f = *vals[size_t(j * n + i)].asNumber();
                const double t = hi > lo ? (f - lo) / (hi - lo) : 0;
                mesh->m_V.Append(ON_3fPoint(float(size * i / (n - 1)), float(size * j / std::max(1, rows - 1)), float(t * h * size / 2)));
                const unsigned c = gradientAt(stops, t);
                mesh->m_C.Append(ON_Color(int((c >> 16) & 255), int((c >> 8) & 255), int(c & 255)));
            }
        for (int j = 0; j + 1 < rows; ++j)
            for (int i = 0; i + 1 < n; ++i) mesh->SetQuad(mesh->FaceCount(), j * n + i, j * n + i + 1, (j + 1) * n + i + 1, (j + 1) * n + i);
        setAngleWeightedNormals(*mesh);  // card 39S
        a.out[0].push_back(geometry(std::move(mesh)));
        return true;
    };
    return k;
}

std::vector<NodeKind> inputKinds()
{
    return {valueList(), graphMapper(), gradient(),    mdSlider(),  button(),   colourSwatch(), imageSampler(), timer(),
            genePool(),  dataDam(),     timeline(),    contextBake(), contextPrint(), dataOutput(), dataInput(),   solver(),
            fitnessLandscape()};
}

const bool kDescribed = [] {
    const std::pair<const char*, const char*> d[] = {
        {"input.valuelist", QT_TRANSLATE_NOOP("DNURBS", "Named values to choose from on the node (Name=Value lines)")},
        {"input.graphmapper", QT_TRANSLATE_NOOP("DNURBS", "Numbers through a curve drawn on the node: linear, Bezier, sine, parabola, Gaussian ...")},
        {"input.gradient", QT_TRANSLATE_NOOP("DNURBS", "The colour at a parameter between Lower and Upper along colour stops edited on the node")},
        {"input.mdslider", QT_TRANSLATE_NOOP("DNURBS", "A point dragged on a square pad on the node")},
        {"input.button", QT_TRANSLATE_NOOP("DNURBS", "Yes while the button on the node is held down")},
        {"input.colour", QT_TRANSLATE_NOOP("DNURBS", "A colour picked on the node's swatch")},
        {"input.imagesampler", QT_TRANSLATE_NOOP("DNURBS", "The colour or brightness of a picture at UV points (0 to 1)")},
        {"input.timer", QT_TRANSLATE_NOOP("DNURBS", "Counts up every interval while playing (paused when added), so what follows computes again")},
        {"input.genepool", QT_TRANSLATE_NOOP("DNURBS", "A list of number sliders in one node (genes for the solver)")},
        {"input.dam", QT_TRANSLATE_NOOP("DNURBS", "Holds data back until Release is pressed (or after a delay)")},
        {"input.timeline", QT_TRANSLATE_NOOP("DNURBS", "A value between keys at a time scrubbed or played on the node")},
        {"ctx.bake", QT_TRANSLATE_NOOP("DNURBS", "What NodePlayer adds to the model when it finishes")},
        {"ctx.print", QT_TRANSLATE_NOOP("DNURBS", "Text NodePlayer prints when it finishes")},
        {"data.output", QT_TRANSLATE_NOOP("DNURBS", "Writes a tree of data to a file when Write is on (Data Input reads it)")},
        {"data.input", QT_TRANSLATE_NOOP("DNURBS", "Reads a tree of data written by Data Output")},
        {"solver.evolve", QT_TRANSLATE_NOOP("DNURBS", "Searches the genes (sliders, gene pools) for the smallest or largest fitness, or the Pareto front of several: press Solve on the node")},
        {"solver.landscape", QT_TRANSLATE_NOOP("DNURBS", "A coloured height field of a grid of fitness values")},
    };
    for (const auto& [key, text] : d) addKindDescription(key, text);
    return true;
}();

[[maybe_unused]] const bool kInputsAdded = addKindSource([] { return inputKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
