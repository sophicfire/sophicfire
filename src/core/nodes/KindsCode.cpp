// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43B (docs/commands/nodes_code.md): Element Code (our own small language, ElementCode.h) and Element Python (the
// same job in Python, whole attributes at once as arrays, on card 40A's resident Python worker). Category "Attributes".
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/ElementCode.h"
#include "core/nodes/Json.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Limits.h"
#include "core/nodes/ScriptNode.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;

const char* kDefaultCode = "# once for every point: P is where it is, @name an attribute\n@height = P.z\n";

const char* kDefaultPython = "# attr: this domain's attributes as arrays (numpy when it is there), P: positions, n: how many\n"
                             "attr[\"height\"] = [p[2] for p in P]\n";

bool domainOf(const Data& d, Domain& dom, std::string& error)
{
    const std::string w = words(d);
    if (w.empty()) {
        dom = Domain::Point;
        return true;
    }
    const auto r = readDomain(w);
    if (!r) {
        error = tr("Domain is point, face, corner, edge or whole, not \"%1\".", w);
        return false;
    }
    dom = *r;
    return true;
}

// The code as one text: typed values split at ';' (MCP set, build) come back together a line each (';' and a new line
// both end a statement).
std::string codeText(const Data& d)
{
    std::string s;
    for (size_t k = 0; k < d.size(); ++k) s += (k ? "\n" : "") + toText(d[k]);
    return s;
}

code::Options optionsOf(RunArgs& a, size_t firstParam)
{
    code::Options o;
    o.deadline = a.ctx.deadline;
    o.cancel = a.ctx.cancel;
    o.maxNewElements = std::max<long long>(1000, runLimits().runs * 10);  // card N-G1's limit for one object's values
    for (int k = 0; k < 3; ++k)
        if (firstParam + size_t(k) < a.in.size() && !a.in[firstParam + size_t(k)].empty()) o.params[k] = number(a.in[firstParam + size_t(k)]);
    return o;
}

// ---- the Python variant's arrays as base64 of little-endian doubles
const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string b64(const std::vector<double>& v)
{
    const unsigned char* p = reinterpret_cast<const unsigned char*>(v.data());
    const size_t n = v.size() * sizeof(double);
    std::string o;
    o.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        const unsigned b = (unsigned)p[i] << 16 | (i + 1 < n ? (unsigned)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        o += kB64[b >> 18 & 63];
        o += kB64[b >> 12 & 63];
        o += i + 1 < n ? kB64[b >> 6 & 63] : '=';
        o += i + 2 < n ? kB64[b & 63] : '=';
    }
    return o;
}
bool unb64(const std::string& s, std::vector<double>& out)
{
    static int map[256];
    static bool made = false;
    if (!made) {
        for (int& m : map) m = -1;
        for (int k = 0; k < 64; ++k) map[(unsigned char)kB64[k]] = k;
        made = true;
    }
    std::vector<unsigned char> bytes;
    bytes.reserve(s.size() / 4 * 3);
    unsigned acc = 0;
    int bits = 0;
    for (char c : s) {
        if (c == '=' || c == '\n' || c == '\r') continue;
        const int v = map[(unsigned char)c];
        if (v < 0) return false;
        acc = acc << 6 | unsigned(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back((unsigned char)(acc >> bits & 255));
        }
    }
    if (bytes.size() % sizeof(double)) return false;
    out.resize(bytes.size() / sizeof(double));
    if (!bytes.empty()) std::memcpy(out.data(), bytes.data(), bytes.size());
    return true;
}

// Set up in Python before the person's code (one line runs it, so their line numbers are one more than they see).
const char* kPySetup = R"PY(
import json as _dn_json, base64 as _dn_b64, array as _dn_array
_dn = _dn_json.loads(__dn_in)
try:
    import numpy as np
except Exception:
    np = None
def _dn_arr(s, k):
    raw = _dn_b64.b64decode(s)
    if np is not None:
        a = np.frombuffer(raw, dtype='<f8').copy()
        return a.reshape(-1, 3) if k == 3 else a
    a = _dn_array.array('d')
    a.frombytes(raw)
    if k == 3:
        return [tuple(a[j:j + 3]) for j in range(0, len(a), 3)]
    return list(a)
n = _dn["n"]
domain = _dn["domain"]
A, B, C = _dn["params"]
P = _dn_arr(_dn["P"], 3)
N = _dn_arr(_dn["N"], 3)
attr = {}
types = {}
for _dn_c in _dn["attrs"]:
    types[_dn_c["name"]] = _dn_c["type"]
    if _dn_c["type"] == "text":
        attr[_dn_c["name"]] = list(_dn_c["data"])
    else:
        _dn_v = _dn_arr(_dn_c["data"], 3 if _dn_c["type"] in ("vector", "colour") else 1)
        if _dn_c["type"] in ("integer", "group") and np is None:
            _dn_v = [int(x) for x in _dn_v]
        elif _dn_c["type"] in ("integer", "group"):
            _dn_v = _dn_v.astype(np.int64)
        attr[_dn_c["name"]] = _dn_v
whole = dict(_dn["whole"])
remove = []
def _dn_copy(v):
    return v.copy() if hasattr(v, "copy") else list(v)
_dn_orig = {k: _dn_copy(v) for k, v in attr.items()}
_dn_types0 = dict(types)
_dn_P0 = _dn_copy(P)
_dn_whole0 = dict(whole)
)PY";

// After the person's code: what changed, back as JSON text in __dn_out.
const char* kPyFinish = R"PY(
def _dn_same(a, b):
    if np is not None and (isinstance(a, np.ndarray) or isinstance(b, np.ndarray)):
        try:
            return np.array_equal(np.asarray(a), np.asarray(b))
        except Exception:
            return False
    try:
        return list(a) == list(b)
    except Exception:
        return False
def _dn_rows(name, v):
    if isinstance(v, (int, float, bool)) or (np is not None and np.isscalar(v)):
        return [v] * n
    if isinstance(v, (tuple, list)) and len(v) == 3 and n != 3 and all(isinstance(c, (int, float)) for c in v):
        return [tuple(v)] * n
    if np is not None and isinstance(v, np.ndarray):
        if v.ndim == 1 and v.shape[0] == 3 and n != 3:
            return [tuple(v)] * n
        v = v.tolist()
    v = list(v)
    if len(v) != n:
        raise ValueError('attr["%s"] has %d values for %d %s elements' % (name, len(v), n, domain))
    return v
def _dn_kind(v):
    for x in v:
        if isinstance(x, str): return "text"
        if isinstance(x, (tuple, list)): return "vector"
        if isinstance(x, bool): return "group"
        if isinstance(x, int): return "integer"
        return "number"
    return "number"
def _dn_flat(v, k):
    a = _dn_array.array('d')
    if k == 3:
        for x in v:
            x = list(x)
            if len(x) != 3:
                raise ValueError("a vector has three numbers, not %d" % len(x))
            a.extend(float(c) for c in x)
    else:
        a.extend(float(x) for x in v)
    return _dn_b64.b64encode(a.tobytes()).decode("ascii")
_dn_res = {"attrs": [], "P": None, "remove": [], "whole": {}}
for _dn_k, _dn_v in attr.items():
    if _dn_k in _dn_orig and _dn_types0.get(_dn_k) == types.get(_dn_k) and _dn_same(_dn_v, _dn_orig[_dn_k]):
        continue
    _dn_rows_v = _dn_rows(_dn_k, _dn_v)
    _dn_t = types.get(_dn_k) or _dn_kind(_dn_rows_v)
    if _dn_t == "text":
        _dn_res["attrs"].append({"name": _dn_k, "type": "text", "data": [str(x) for x in _dn_rows_v]})
    else:
        _dn_res["attrs"].append({"name": _dn_k, "type": _dn_t, "data": _dn_flat(_dn_rows_v, 3 if _dn_t in ("vector", "colour") else 1)})
if not _dn_same(P, _dn_P0):
    if domain != "point":
        raise ValueError("P (positions) is changed only by code run on points")
    _dn_res["P"] = _dn_flat(_dn_rows("P", P), 3)
_dn_rm = remove.tolist() if hasattr(remove, "tolist") else list(remove)
if _dn_rm and len(_dn_rm) == n and all(isinstance(x, bool) for x in _dn_rm):
    _dn_rm = [j for j, x in enumerate(_dn_rm) if x]
_dn_res["remove"] = [int(j) for j in _dn_rm]
for _dn_k, _dn_v in whole.items():
    if _dn_k not in _dn_whole0 or _dn_whole0[_dn_k] != _dn_v:
        _dn_res["whole"][_dn_k] = list(_dn_v) if isinstance(_dn_v, (tuple, list)) else (_dn_v.tolist() if hasattr(_dn_v, "tolist") else _dn_v)
__dn_out = _dn_json.dumps(_dn_res)
)PY";

// The geometry's domain as the JSON the setup reads.
std::string pythonInput(const GeomPtr& g, Domain d, const double params[3])
{
    json::Value o = json::Value::object();
    const size_t n = elementCount(*g, d);
    o.set("n", json::Value::number(double(n)));
    o.set("domain", json::Value::string(domainWord(d)));
    o.set("params", json::Value::array({json::Value::number(params[0]), json::Value::number(params[1]), json::Value::number(params[2])}));
    auto flat3 = [](const auto& pts) {
        std::vector<double> v;
        v.reserve(pts.size() * 3);
        for (const auto& p : pts) v.push_back(p.x), v.push_back(p.y), v.push_back(p.z);
        return v;
    };
    o.set("P", json::Value::string(b64(flat3(elementPositions(*g, d)))));
    o.set("N", json::Value::string(b64(flat3(elementNormals(*g, d)))));
    json::Value attrs = json::Value::array();
    json::Value whole = json::Value::object();
    if (AttrPtr a = attributesOf(g))
        for (const ColumnPtr& c : a->columns) {
            if (c->domain == Domain::Detail && d != Domain::Detail) {
                if (c->type == AType::Text) whole.set(c->name, json::Value::string(c->txt.empty() ? "" : c->txt[0]));
                else if (c->type == AType::Vector)
                    whole.set(c->name, json::Value::array({json::Value::number(c->vec[0].x), json::Value::number(c->vec[0].y), json::Value::number(c->vec[0].z)}));
                else whole.set(c->name, json::Value::number(c->numberAt(0)));
                continue;
            }
            if (c->domain != d) continue;
            json::Value e = json::Value::object();
            e.set("name", json::Value::string(c->name));
            e.set("type", json::Value::string(typeWord(c->type)));
            if (c->type == AType::Text) {
                json::Value t = json::Value::array();
                for (const std::string& s : c->txt) t.push(json::Value::string(s));
                e.set("data", t);
            } else {
                std::vector<double> v;
                for (size_t i = 0; i < c->size(); ++i) {
                    if (c->type == AType::Vector) v.push_back(c->vec[i].x), v.push_back(c->vec[i].y), v.push_back(c->vec[i].z);
                    else if (c->type == AType::Colour)
                        v.push_back(c->col[i].Red() / 255.0), v.push_back(c->col[i].Green() / 255.0), v.push_back(c->col[i].Blue() / 255.0);
                    else v.push_back(c->numberAt(i));
                }
                e.set("data", json::Value::string(b64(v)));
            }
            attrs.push(e);
        }
    o.set("attrs", attrs);
    o.set("whole", whole);
    return json::write(o);
}

// The answer put on the geometry.
code::Result pythonApply(const GeomPtr& g, Domain d, const std::string& answer, std::string& error)
{
    code::Result r;
    const auto v = json::parse(answer, &error);
    if (!v || !v->isObject()) {
        if (error.empty()) error = "the Python answer could not be read";
        return r;
    }
    const size_t n = elementCount(*g, d);
    std::vector<std::shared_ptr<Column>> cols;
    if (const json::Value* as = v->get("attrs"))
        for (const json::Value& e : as->items) {
            const std::string name = e.str("name");
            const auto t = readType(e.str("type"));
            if (name.empty() || !t) continue;
            AttrPtr have = attributesOf(g);
            const Column* old = have ? have->find(name) : nullptr;
            const Domain dom = old && old->domain == d ? d : d;
            auto c = makeColumn(name, dom, *t, n);
            if (*t == AType::Text) {
                if (const json::Value* data = e.get("data"))
                    for (size_t i = 0; i < n && i < data->items.size(); ++i) c->txt[i] = data->items[i].s;
            } else {
                std::vector<double> vals;
                if (!unb64(e.str("data"), vals)) {
                    error = "attr[\"" + name + "\"] could not be read back";
                    return r;
                }
                const int k = (*t == AType::Vector || *t == AType::Colour) ? 3 : 1;
                for (size_t i = 0; i < n && (i + 1) * size_t(k) <= vals.size(); ++i) {
                    const double* x = vals.data() + i * size_t(k);
                    if (!std::isfinite(x[0]) || (k == 3 && (!std::isfinite(x[1]) || !std::isfinite(x[2])))) {
                        error = "attr[\"" + name + "\"][" + std::to_string(i) + "] is not a finite number";
                        return r;
                    }
                    switch (*t) {
                    case AType::Number: c->num[i] = x[0]; break;
                    case AType::Integer: c->ints[i] = (long long)std::llround(x[0]); break;
                    case AType::Flag: c->flag[i] = x[0] != 0 ? 1 : 0; break;
                    case AType::Vector: c->vec[i] = ON_3dVector(x[0], x[1], x[2]); break;
                    case AType::Colour: {
                        auto byte = [](double q) { return int(std::clamp(std::lround(q * 255.0), 0l, 255l)); };
                        c->col[i] = ON_Color(byte(x[0]), byte(x[1]), byte(x[2]));
                        break;
                    }
                    case AType::Text: break;
                    }
                }
            }
            cols.push_back(c);
        }
    if (const json::Value* w = v->get("whole"); w && w->isObject())
        for (const auto& [name, val] : w->fields) {
            std::shared_ptr<Column> c;
            if (val.isString()) {
                c = makeColumn(name, Domain::Detail, AType::Text, 1);
                c->txt[0] = val.s;
            } else if (val.isArray() && val.items.size() == 3) {
                c = makeColumn(name, Domain::Detail, AType::Vector, 1);
                c->vec[0] = ON_3dVector(val.items[0].n, val.items[1].n, val.items[2].n);
            } else if (val.isNumber() || val.isBool()) {
                c = makeColumn(name, Domain::Detail, AType::Number, 1);
                c->num[0] = val.isBool() ? (val.b ? 1 : 0) : val.n;
            }
            if (c) cols.push_back(c);
        }
    std::vector<ON_3dPoint> moved;
    bool move = false;
    if (const json::Value* p = v->get("P"); p && p->isString()) {
        std::vector<double> vals;
        if (!unb64(p->s, vals) || vals.size() != n * 3) {
            error = "P could not be read back (it needs one position for each point)";
            return r;
        }
        moved.resize(n);
        for (size_t i = 0; i < n; ++i) moved[i] = ON_3dPoint(vals[3 * i], vals[3 * i + 1], vals[3 * i + 2]);
        move = true;
    }
    std::vector<unsigned char> removed;
    if (const json::Value* rm = v->get("remove"); rm && !rm->items.empty()) {
        if (d != Domain::Point && d != Domain::Face) {
            error = "remove deletes points or faces: run the node on points or faces";
            return r;
        }
        removed.assign(n, 0);
        for (const json::Value& j : rm->items)
            if (j.n >= 0 && j.n < double(n)) removed[size_t(j.n)] = 1;
    }
    r = code::apply(g, d, cols, move ? &moved : nullptr, removed.empty() ? nullptr : &removed);
    if (!r.ok) error = r.error;
    return r;
}

std::vector<NodeKind> codeKinds()
{
    std::vector<NodeKind> ks;
    const char* cat = "Attributes";
    {
        NodeKind k = kind("attr.code", "Element Code", cat);
        k.inputs = {in("Geometry", Type::Geometry), in("Domain", Type::Text, text("point")), whole("Code", Type::Text, text(kDefaultCode)),
                    maybe(in("A", Type::Number, num(0))), maybe(in("B", Type::Number, num(0))), maybe(in("C", Type::Number, num(0))),
                    maybe(in("Other", Type::Geometry))};  // card 44C: a second geometry the code reads (@@name, nearest2 ...)
        k.inputs[2].multiline = true;
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const Value* v = a.in[0].empty() ? nullptr : &a.in[0][0];
            const auto* g = v ? v->asGeometry() : nullptr;
            if (!g || !*g) {
                error = tr("Geometry takes a mesh, SubD, surface, polysurface, curve or point cloud.");
                return false;
            }
            Domain d;
            if (!domainOf(a.in[1], d, error)) return false;
            code::Options o = optionsOf(a, 3);
            if (a.in.size() > 6 && !a.in[6].empty())
                if (const auto* g2 = a.in[6][0].asGeometry(); g2 && *g2) o.other = *g2;
            const code::Result r = code::run(*g, d, codeText(a.in[2]), o);
            if (!r.ok) {
                error = tr("Element Code: %1", r.error);
                return false;
            }
            for (const std::string& w : r.warnings) a.warnings.push_back(w);
            a.out[0].push_back(Value::geometry(r.geometry));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Runs a short program once for every point (face, corner, edge, or once for the whole): reads and writes attributes and groups (@name), moves points (@P), deletes elements and makes points and faces; on all cores, the same result as on one"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.python", "Element Python", cat);
        k.inputs = {in("Geometry", Type::Geometry), in("Domain", Type::Text, text("point")), whole("Code", Type::Text, text(kDefaultPython)),
                    maybe(in("A", Type::Number, num(0))), maybe(in("B", Type::Number, num(0))), maybe(in("C", Type::Number, num(0)))};
        k.inputs[2].multiline = true;
        k.outputs = {out("Geometry", Type::Geometry), out("Log", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const Value* v = a.in[0].empty() ? nullptr : &a.in[0][0];
            const auto* g = v ? v->asGeometry() : nullptr;
            if (!g || !*g) {
                error = tr("Geometry takes a mesh, SubD, surface, polysurface, curve or point cloud.");
                return false;
            }
            Domain d;
            if (!domainOf(a.in[1], d, error)) return false;
            // Python can do anything a program can: its code is only what is typed into this node (or set through MCP
            // with the user's yes), never text arriving through a wire.
            const auto own = a.node.values.find("Code");
            const std::string userCode = codeText(a.in[2]);
            const std::string typed = own != a.node.values.end() ? codeText(own->second) : std::string(kDefaultPython);
            if (userCode != typed) {
                error = tr("Element Python runs only code typed into the node itself, not code coming through a wire.");
                return false;
            }
            if (d != Domain::Detail && elementCount(**g, d) == 0) {
                error = tr("This %1 has no %2 elements.", geometryKind(**g), domainWord(d));
                return false;
            }
            const code::Options o = optionsOf(a, 3);
            std::vector<std::pair<ScriptPort, Data>> item = {{{"__dn_in", Type::Text, false}, {Value::text(pythonInput(*g, d, o.params))}},
                                                              {{"__dn_setup", Type::Text, false}, {Value::text(kPySetup)}},
                                                              {{"__dn_finish", Type::Text, false}, {Value::text(kPyFinish)}}};
            const std::string wrapped = "exec(__dn_setup)\n" + userCode + "\nexec(__dn_finish)\n";
            const double seconds = std::max(1.0, std::chrono::duration<double>(a.ctx.deadline - std::chrono::steady_clock::now()).count());
            const auto res = runPythonBatch(wrapped, {item}, {{"__dn_out", Type::Text, false}}, a.ctx.progress, {}, std::min(seconds, runLimits().seconds));
            const ScriptResult& sr = res.empty() ? ScriptResult{} : res.front();
            if (!sr.log.empty()) a.out[1].push_back(Value::text(sr.log));
            if (!sr.ok) {
                std::string e = sr.error.empty() ? std::string("Python did not run") : sr.error;
                // the person's lines are one down (the setup line); a line past their code is the reading back
                const int lines = int(std::count(userCode.begin(), userCode.end(), '\n')) + 1;
                if (e.rfind("line ", 0) == 0) {
                    const int ln = std::atoi(e.c_str() + 5);
                    const size_t colon = e.find(':');
                    if (ln >= 2 && ln <= lines + 1) e = "line " + std::to_string(ln - 1) + e.substr(colon);
                    else if (colon != std::string::npos) e = "reading the results back" + e.substr(colon);
                }
                error = tr("Element Python: %1", e);
                return false;
            }
            const auto it = sr.outputs.find("__dn_out");
            const std::string answer = it != sr.outputs.end() && !it->second.empty() ? words(it->second) : std::string();
            std::string why;
            const code::Result r = pythonApply(*g, d, answer, why);
            if (!r.ok) {
                error = tr("Element Python: %1", why);
                return false;
            }
            for (const std::string& w : r.warnings) a.warnings.push_back(w);
            a.out[0].push_back(Value::geometry(r.geometry));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Runs Python once on a whole domain: attr[name] is every element's value at once (numpy arrays when numpy is there), P the positions; write attr[name], P or remove (Full permission through MCP)"));
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool codeKindsAdded = addKindSource([] { return codeKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
