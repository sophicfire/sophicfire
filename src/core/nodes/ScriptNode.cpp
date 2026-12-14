// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 22, node player card: the Python script node and node packs (ScriptNode.h).
#include "core/nodes/ScriptNode.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/Subnet.h"  // batch 23: saved subnets in node packs

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#define DN_WINPOSIX_NAMES
#include "core/WinPosix.h"
#ifndef _WIN32
#include <spawn.h>
#endif

#include "core/GeometryEval.h"  // card 39D: dn in Python
#include "core/Tr.h"
#include "core/nodes/Json.h"
#include "core/Provenance.h"  // card PROV

#ifndef _WIN32
extern char** environ;
#endif

namespace fs = std::filesystem;

namespace dn::nodes {

namespace {

// The Python side. Card 40A: a worker that stays: it waits for a request (one JSON line from DNURBS on fd 4: the code,
// the outputs and every item's inputs), forks a child that runs the code once per item (each item in fresh variables)
// and writes each item's result as one JSON line on fd 3, then {"end": true}; the worker waits for the child and takes
// the next request. A child that dies without its end is reported ({"dead": status}). Standard library only; our own
// small Point / Vector / Plane / Geometry classes. Card 39D: `dn` reads geometry while the code runs: each call writes
// one JSON line to DNURBS on fd 3 and waits for the one-line answer on fd 4 (a list of items is one call). Card 40A: the
// rest of run_code's dn (making and changing geometry) is reached the same way, each call one call of that API.
const char* kDriver = R"PY(
import sys, json, io, os, math, time, traceback, contextlib, select

_buf = [b""]
def _line(fd, wait=None):
    """One line from fd (raw: what follows the line stays in _buf for the next); b"" at its end; None when `wait` ran out."""
    while b"\n" not in _buf[0]:
        if wait is not None and not select.select([fd], [], [], wait)[0]:
            return None
        chunk = os.read(fd, 65536)
        if not chunk:
            return b""
        _buf[0] += chunk
    line, _, rest = _buf[0].partition(b"\n")
    _buf[0] = rest
    return line + b"\n"

def _send(b):
    while b:
        n = os.write(3, b)
        b = b[n:]

class Point(tuple):
    """A point: a tuple (x, y, z) with .x .y .z."""
    __slots__ = ()
    def __new__(cls, x=0.0, y=0.0, z=0.0):
        return tuple.__new__(cls, (float(x), float(y), float(z)))
    x = property(lambda s: s[0])
    y = property(lambda s: s[1])
    z = property(lambda s: s[2])
    def __add__(s, o):
        return type(s)(s[0] + o[0], s[1] + o[1], s[2] + o[2])
    def __sub__(s, o):
        return Vector(s[0] - o[0], s[1] - o[1], s[2] - o[2])
    def __mul__(s, k):
        return type(s)(s[0] * k, s[1] * k, s[2] * k)
    __rmul__ = __mul__
    def __repr__(s):
        return "%s(%r, %r, %r)" % (type(s).__name__, s[0], s[1], s[2])

class Vector(Point):
    """A vector: like a point, with length()."""
    __slots__ = ()
    def length(s):
        return (s[0] ** 2 + s[1] ** 2 + s[2] ** 2) ** 0.5

class Plane(object):
    """A plane: origin, xaxis, yaxis."""
    def __init__(self, origin=(0, 0, 0), xaxis=(1, 0, 0), yaxis=(0, 1, 0)):
        self.origin = Point(*origin)
        self.xaxis = Vector(*xaxis)
        self.yaxis = Vector(*yaxis)
    def __repr__(self):
        return "Plane(%r, %r, %r)" % (self.origin, self.xaxis, self.yaxis)

class Geometry(object):
    """Geometry from Sophicfire or made with dn (a curve, surface, mesh ...): read it and change it with dn, give it to an
    output; .kind says what it is."""
    def __init__(self, index, kind):
        self._index = index
        self.kind = kind
    def __repr__(self):
        return "<%s>" % self.kind

class Result(dict):
    """An answer of dn: a dict whose fields are also attributes (r.point is r["point"]). What a making function answers
    has id (the first new geometry), ids (all of it), made, changed, removed; give it to an output or to dn as it is."""
    __slots__ = ()
    def __getattr__(s, k):
        try:
            return s[k]
        except KeyError:
            raise AttributeError(k)

_VECTORS = ("normal", "tangent", "du", "dv")
_POINTS = ("point", "min", "max", "center", "origin")

def _res(d):
    if isinstance(d, dict):
        if "g" in d and len(d) <= 2:
            return Geometry(d["g"], d.get("k", "Geometry"))
        r = Result()
        for k, v in d.items():
            if k in _POINTS and isinstance(v, list) and len(v) == 3: r[k] = Point(*v)
            elif k in _VECTORS and isinstance(v, list) and len(v) == 3: r[k] = Vector(*v)
            elif isinstance(v, list): r[k] = tuple(_res(x) for x in v)
            elif isinstance(v, dict): r[k] = _res(v)
            else: r[k] = v
        return r
    if isinstance(d, list):
        return [_res(x) for x in d]
    return d

def _isnum(x):
    return isinstance(x, (int, float)) and not isinstance(x, bool) and math.isfinite(x)

def _num(f, x, what):
    if not _isnum(x):
        raise TypeError("%s: %s is a number; got %r" % (f, what, x))
    return float(x)

def _many(x):
    return isinstance(x, (list, tuple, range)) or (hasattr(x, "__iter__") and not isinstance(x, (str, bytes, dict, Geometry)))

def _ispoint(p):
    return isinstance(p, (list, tuple)) and len(p) in (2, 3) and all(_isnum(c) for c in p)

def _point(f, p):
    if not _ispoint(p):
        raise TypeError("%s: the point is (x, y, z); got %r" % (f, p))
    return [float(p[0]), float(p[1]), float(p[2]) if len(p) == 3 else 0.0]

def _geo(f, g):
    if isinstance(g, Geometry):
        return g._index
    if isinstance(g, Result) and isinstance(g.get("id"), Geometry):
        return g["id"]._index
    if isinstance(g, (list, tuple)) and len(g) == 1 and isinstance(g[0], Geometry):
        raise TypeError("%s: one geometry, not a list of one (its input is a list: take [0])" % f)
    raise TypeError("%s: the first argument is a geometry (a curve, surface ... from an input or dn); got %r" % (f, g))

def _camel(n):
    p = n.split("_")
    return p[0] + "".join(w[:1].upper() + w[1:] for w in p[1:])

def _arg(x, f, depth=0):
    """A Python value as dn's JavaScript takes it: points as lists, geometry as itself."""
    if depth > 20:
        raise TypeError("%s: the argument is nested too deep" % f)
    if x is None or isinstance(x, (bool, int, str)):
        return x
    if isinstance(x, float):
        if not math.isfinite(x):
            raise TypeError("%s: %r is not a number dn takes" % (f, x))
        return x
    if isinstance(x, Geometry):
        return {"__g": x._index}
    if isinstance(x, Plane):
        o, a, b = x.origin, x.xaxis, x.yaxis
        z = [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
        return {"origin": list(o), "x": list(a), "y": list(b), "z": z}
    if isinstance(x, dict):
        return {str(k): _arg(v, f, depth + 1) for k, v in x.items()}
    if isinstance(x, (list, tuple, range)) or hasattr(x, "__iter__"):
        return [_arg(v, f, depth + 1) for v in x]
    raise TypeError("%s: dn does not take a %s" % (f, type(x).__name__))

class _Fn(object):
    """dn.<name> of run_code's dn, called from Python (snake_case names; keyword arguments are its options)."""
    def __init__(self, dn, path):
        self._dn, self._path = dn, path
    def __call__(self, *args, **kw):
        return self._dn._js(self._path, [args], kw)[0]
    def __getattr__(self, k):
        if k.startswith("_"):
            raise AttributeError(k)
        return _Fn(self._dn, self._path + "." + _camel(k))
    def __repr__(self):
        return "<dn.%s>" % self._path

class _Dn(object):
    """Sophicfire's geometry functions: run_code's dn (the JavaScript node's) in Python's names. The reading functions
    also take a list and do the whole list in one call; dn.map(name, list) does any other function once per item of the
    list in one call: use these for many items."""
    def __init__(self, ask, answer):
        self.__ask, self.__answer = ask, answer

    def __call(self, f, g, items, **opt):
        q = {"f": f, "g": g, "items": items}
        q.update(opt)
        self.__ask((json.dumps(q) + "\n").encode("utf-8"))
        line = self.__answer()
        if not line:
            os._exit(3)  # Sophicfire is gone
        a = json.loads(line)
        if not a.get("ok"):
            raise ValueError(a.get("error", f))
        return a["r"]

    def _js(self, path, calls, kw):
        name = path.split(".")[-1]
        items = []
        for args in calls:
            a = [_arg(x, name) for x in args]
            if kw:
                a.append({_camel(k): _arg(v, name) for k, v in kw.items()})
            items.append(a)
        return [_res(r) for r in self.__call("js", -1, items, name=path)]

    def __getattr__(self, k):
        if k.startswith("_"):
            raise AttributeError(k)
        return _Fn(self, _camel(k))

    def map(self, name, items, **kw):
        """map("circle", [((0, 0, 0), 1), ((5, 0, 0), 2)]): dn.circle once per item (a tuple is its arguments), all in one call."""
        path = ".".join(_camel(p) for p in str(name).split("."))
        calls = [tuple(x) if isinstance(x, tuple) else (x,) for x in items]
        return self._js(path, calls, kw) if calls else []

    def __ts(self, f, x, what):
        return (True, [_num(f, t, what) for t in x]) if _many(x) else (False, [_num(f, x, what)])

    def surface_at(self, surface, u, v=None, normalized=False, face=0):
        """surface_at(s, u, v) -> point, normal, du, dv, u, v; surface_at(s, [(u, v), ...]) -> a list of them."""
        f = "surface_at"
        g = _geo(f, surface)
        if v is None and _many(u):
            items = []
            for p in u:
                if not (isinstance(p, (list, tuple)) and len(p) == 2):
                    raise TypeError("%s: each item is (u, v); got %r" % (f, p))
                items.append([_num(f, p[0], "u"), _num(f, p[1], "v")])
            return [_res(r) for r in self.__call(f, g, items, normalized=bool(normalized), face=int(face))]
        return _res(self.__call(f, g, [[_num(f, u, "u"), _num(f, v, "v")]], normalized=bool(normalized), face=int(face))[0])

    def surface_domain(self, surface, face=0):
        """surface_domain(s) -> u: (min, max), v: (min, max)."""
        f = "surface_domain"
        return _res(self.__call(f, _geo(f, surface), [0], face=int(face))[0])

    def closest_point(self, x, point):
        """closest_point(x, p) -> on a curve point, t, distance; on a surface point, u, v, normal, face, distance;
        on a mesh point, distance. closest_point(x, [p1, p2, ...]) -> a list of them."""
        f = "closest_point"
        g = _geo(f, x)
        if _ispoint(point) or not _many(point):
            return _res(self.__call(f, g, [_point(f, point)])[0])
        return [_res(r) for r in self.__call(f, g, [_point(f, p) for p in point])]

    def isocurve(self, surface, direction, t, normalized=False, face=0):
        """isocurve(s, "u", t): the curve along u at v = t ("v": along v at u = t); a list of t: a list of curves."""
        f = "isocurve"
        g = _geo(f, surface)
        d = str(direction).lower()
        if d not in ("u", "v"):
            raise TypeError("%s: the direction is \"u\" or \"v\"; got %r" % (f, direction))
        many, ts = self.__ts(f, t, "t")
        r = [_res(x) for x in self.__call(f, g, ts, dir=d, normalized=bool(normalized), face=int(face))]
        return r if many else r[0]

    def curve_at(self, curve, t, normalized=False):
        """curve_at(c, t) -> point, tangent, t; a list of t: a list of them."""
        f = "curve_at"
        g = _geo(f, curve)
        many, ts = self.__ts(f, t, "t")
        r = [_res(x) for x in self.__call(f, g, ts, normalized=bool(normalized))]
        return r if many else r[0]

    def point_at_length(self, curve, length):
        """point_at_length(c, l) -> point, tangent, t at that length from the start; a list of lengths: a list of them."""
        f = "point_at_length"
        g = _geo(f, curve)
        many, ls = self.__ts(f, length, "length")
        r = [_res(x) for x in self.__call(f, g, ls)]
        return r if many else r[0]

    def length_at(self, curve, t):
        """length_at(c, t) -> the length from the start to t; a list of t: a list of lengths."""
        f = "length_at"
        g = _geo(f, curve)
        many, ts = self.__ts(f, t, "t")
        r = self.__call(f, g, ts)
        return r if many else r[0]

    def curve_length(self, curve):
        """curve_length(c) -> its length; a list of curves: a list of lengths."""
        f = "curve_length"
        if _many(curve):
            return self.__call(f, -1, [_geo(f, c) for c in curve])
        return self.__call(f, -1, [_geo(f, curve)])[0]

    def curve_domain(self, curve):
        """curve_domain(c) -> (min, max)."""
        f = "curve_domain"
        return tuple(self.__call(f, _geo(f, curve), [0])[0])

def dec(v, base):
    if "n" in v: return float(v["n"])
    if "i" in v: return int(v["i"])
    if "b" in v: return bool(v["b"])
    if "t" in v: return v["t"]
    if "p" in v: return Point(*v["p"])
    if "v" in v: return Vector(*v["v"])
    if "pl" in v:
        a = v["pl"]
        return Plane(a[0:3], a[3:6], a[6:9])
    if "g" in v: return Geometry(v["g"] + base, v.get("k", "Geometry"))
    return None

def num(c):
    return isinstance(c, (int, float)) and not isinstance(c, bool)

def enc(x, out, warn, name, depth=0):
    if x is None: return
    if isinstance(x, bool): out.append({"b": x})
    elif isinstance(x, int): out.append({"i": x})
    elif isinstance(x, float): out.append({"n": x})
    elif isinstance(x, str): out.append({"t": x})
    elif isinstance(x, Vector): out.append({"v": list(x)})
    elif isinstance(x, Point): out.append({"p": list(x)})
    elif isinstance(x, Plane): out.append({"pl": list(x.origin) + list(x.xaxis) + list(x.yaxis)})
    elif isinstance(x, Geometry): out.append({"g": x._index})
    elif isinstance(x, Result) and "ids" in x: enc(x["ids"], out, warn, name, depth + 1)
    elif isinstance(x, tuple) and len(x) in (2, 3) and all(num(c) for c in x):
        out.append({"p": [float(c) for c in x] + [0.0] * (3 - len(x))})
    elif hasattr(x, "__iter__") and not isinstance(x, (dict, bytes)) and depth < 8:
        for y in x:
            enc(y, out, warn, name, depth + 1)
    else:
        out.append({"t": str(x)})
        warn.append("%s: a %s was given as its text" % (name, type(x).__name__))

def watch(sophicfire):
    while True:  # Sophicfire gone (crashed, killed): end too
        time.sleep(0.5)
        try:
            os.kill(sophicfire, 0)
        except OSError:
            os._exit(3)
        if os.getppid() == 1:
            os._exit(3)

def one(code, item, outputs, dn):
    ns = {"__name__": "__dnurbs_node__", "Point": Point, "Vector": Vector, "Plane": Plane, "Geometry": Geometry, "dn": dn}
    base = item.get("base", 0)
    for name, lst, vals in item["in"]:
        vals = [dec(v, base) for v in vals]
        ns[name] = vals if lst else (vals[0] if vals else None)
    for name in outputs:
        ns.setdefault(name, None)
    log = io.StringIO()
    error = ""
    try:
        if isinstance(code, BaseException):
            raise code
        with contextlib.redirect_stdout(log), contextlib.redirect_stderr(log):
            exec(code, ns)
    except SyntaxError as e:
        error = "line %s: SyntaxError: %s" % (e.lineno, e.msg)
    except BaseException as e:
        line = None
        for fr in traceback.extract_tb(e.__traceback__):
            if fr.filename == "<script>":
                line = fr.lineno
        error = ("line %s: " % line if line else "") + "%s: %s" % (type(e).__name__, e)
    outs, warn = {}, []
    if not error:
        for name in outputs:
            vals = []
            try:
                enc(ns.get(name), vals, warn, name)
            except BaseException as e:
                warn.append("%s: %s" % (name, e))
            outs[name] = vals
    return {"ok": not error, "error": error, "log": log.getvalue(), "outputs": outs, "warnings": warn}

def child(req, sophicfire):
    import threading
    threading.Thread(target=watch, args=(sophicfire,), daemon=True).start()
    dn = _Dn(_send, lambda: _line(4))
    try:
        code = compile(req["code"], "<script>", "exec")
    except SyntaxError as e:
        code = e
    for k, item in enumerate(req["items"]):
        r = one(code, item, req["outputs"], dn)
        r["item"] = k
        _send((json.dumps(r) + "\n").encode("utf-8"))
    _send(b'{"end": true}\n')

def main_windows():  # no fork there: the request runs here, each item still in fresh variables; the pipes' end is the end
    while True:
        line = _line(4)
        if not line:
            os._exit(0)
        req = json.loads(line)
        dn = _Dn(_send, lambda: _line(4))
        try:
            code = compile(req["code"], "<script>", "exec")
        except SyntaxError as e:
            code = e
        for k, item in enumerate(req["items"]):
            r = one(code, item, req["outputs"], dn)
            r["item"] = k
            _send((json.dumps(r) + "\n").encode("utf-8"))
        sys.stdout.flush()
        sys.stderr.flush()
        _send(b'{"end": true}\n')

def main():
    if os.name == "nt":
        return main_windows()
    sophicfire = os.getppid()
    while True:
        line = _line(4, 0.5)
        if line is None:
            if os.getppid() != sophicfire:
                os._exit(3)
            continue
        if not line:
            os._exit(0)  # Sophicfire closed the channel: done
        req = json.loads(line)
        sys.stdout.flush()
        pid = os.fork()
        if pid == 0:
            code = 0
            try:
                child(req, sophicfire)
            except BaseException:
                code = 4
            sys.stdout.flush()
            sys.stderr.flush()
            os._exit(code)
        _, status = os.waitpid(pid, 0)
        if status != 0:
            _send(('\n{"dead": %d, "seq": %d}\n' % (status, req.get("seq", 0))).encode("utf-8"))

main()
)PY";

std::mutex& pyMutex()
{
    static std::mutex m;
    return m;
}
std::string& pythonSet()
{
    static std::string p;
    return p;
}

json::Value triple(double a, double b, double c)
{
    return json::Value::array({json::Value::number(a), json::Value::number(b), json::Value::number(c)});
}

// A value for Python; geometry as an index into `geometry` (kept to give it back).
json::Value encode(const Value& v, std::vector<Value::Geometry>& geometry)
{
    json::Value o = json::Value::object();
    if (const double* d = v.asNumber()) o.set("n", json::Value::number(*d));
    else if (const long long* i = v.asInteger()) o.set("i", json::Value::number(double(*i)));
    else if (const bool* b = v.asBoolean()) o.set("b", json::Value::boolean(*b));
    else if (const std::string* s = v.asText()) o.set("t", json::Value::string(*s));
    else if (const ON_3dPoint* p = v.asPoint()) o.set("p", triple(p->x, p->y, p->z));
    else if (const ON_3dVector* d = v.asVector()) o.set("v", triple(d->x, d->y, d->z));
    else if (const ON_Plane* p = v.asPlane()) {
        json::Value a = json::Value::array();
        for (const ON_3dVector& w : {ON_3dVector(p->origin), p->xaxis, p->yaxis})
            for (int k = 0; k < 3; ++k) a.push(json::Value::number(w[k]));
        o.set("pl", a);
    } else if (const ON_Color* c = v.asColour()) o.set("t", json::Value::string(colourText(*c)));  // batch 24: as its text
    else if (const auto* g = v.asGeometry(); g && *g) {
        o.set("g", json::Value::number(double(geometry.size())));
        o.set("k", json::Value::string(geometryKind(**g)));
        geometry.push_back(*g);
    }
    return o;
}

std::optional<ON_3dVector> readTriple(const json::Value* a, size_t at = 0)
{
    if (!a || !a->isArray() || a->items.size() < at + 3) return std::nullopt;
    for (size_t k = at; k < at + 3; ++k)
        if (!a->items[k].isNumber()) return std::nullopt;
    return ON_3dVector(a->items[at].n, a->items[at + 1].n, a->items[at + 2].n);
}

// Card 39D: JSON numbers only (a NaN or an infinity would make the line unreadable to Python): those become null.
void finiteOnly(json::Value& v)
{
    if (v.isNumber() && !std::isfinite(v.n)) v = json::Value();
    for (json::Value& x : v.items) finiteOnly(x);
    for (auto& [k, x] : v.fields) finiteOnly(x);
}

// Card 39D: one call of the Python script's dn: {f, g (the geometry's index), items, options} -> {ok, r: [one answer
// an item]} or {ok: false, error}. The computing is core/GeometryEval's (the JavaScript node's too). A curve the call
// makes (isocurve) joins `geometry`, so the script can read it again or give it to an output.
json::Value dnCall(const json::Value& q, std::vector<Value::Geometry>& geometry)
{
    const std::string f = q.str("f");
    json::Value answer = json::Value::object();
    auto fail = [&](const std::string& why) {
        answer = json::Value::object();
        answer.set("ok", json::Value::boolean(false));
        answer.set("error", json::Value::string(f + ": " + why));
        return answer;
    };
    const json::Value* items = q.get("items");
    if (!items || !items->isArray()) return fail("a call Sophicfire cannot read");
    auto geometryAt = [&](const json::Value* x) -> const ON_Geometry* {
        if (!x || !x->isNumber() || x->n < 0 || size_t(x->n) >= geometry.size()) return nullptr;
        return geometry[size_t(x->n)].get();
    };
    const size_t count = items->items.size();
    auto which = [&](size_t k) { return count > 1 ? " (item " + std::to_string(k) + ")" : std::string(); };
    auto number = [&](const json::Value& x) { return x.isNumber() ? x.n : 0.0; };
    json::Value r = json::Value::array();
    std::string why;
    if (f == "curve_length") {  // items are curves
        for (size_t k = 0; k < count; ++k) {
            const ON_Geometry* g = geometryAt(&items->items[k]);
            const ON_Curve* c = g ? ON_Curve::Cast(g) : nullptr;
            if (!c) return fail((g ? "the " + geometryKind(*g) + " given is not a curve" : std::string("no such geometry")) + which(k));
            r.push(json::Value::number(geval::curveLength(*c)));
        }
    } else {
        const ON_Geometry* g = geometryAt(q.get("g"));
        if (!g) return fail("no such geometry");
        const std::string kind = geometryKind(*g);
        const bool normalized = q.flag("normalized");
        const int face = int(q.num("face"));
        if (f == "curve_at" || f == "point_at_length" || f == "length_at" || f == "curve_domain") {
            const ON_Curve* c = ON_Curve::Cast(g);
            if (!c) return fail("the " + kind + " given is not a curve");
            if (f == "curve_domain") r.push(geval::curveDomain(*c));
            else if (f == "length_at")
                for (const json::Value& t : items->items) r.push(json::Value::number(geval::lengthAt(*c, number(t))));
            else {
                std::vector<double> ts;
                for (const json::Value& t : items->items) ts.push_back(number(t));
                if (f == "point_at_length") ts = geval::parametersAtLengths(*c, ts);
                for (size_t k = 0; k < ts.size(); ++k) {
                    json::Value out;
                    if (!geval::curveAt(*c, ts[k], f == "curve_at" && normalized, out, why)) return fail(why + which(k));
                    r.push(std::move(out));
                }
            }
        } else if (f == "surface_at" || f == "surface_domain" || f == "isocurve") {
            std::unique_ptr<ON_Brep> holder;
            const ON_Surface* s = geval::surfaceOf(*g, face, holder, why);
            if (!s) return fail("the " + kind + " given " + why);
            if (f == "surface_domain") r.push(geval::surfaceDomain(*s));
            else if (f == "surface_at")
                for (size_t k = 0; k < count; ++k) {
                    const json::Value& uv = items->items[k];
                    json::Value out;
                    const double u = uv.items.size() == 2 ? number(uv.items[0]) : 0, v = uv.items.size() == 2 ? number(uv.items[1]) : 0;
                    if (!geval::surfaceAt(*s, u, v, normalized, out, why)) return fail(why + which(k));
                    r.push(std::move(out));
                }
            else {
                const bool alongV = q.str("dir") == "v";
                for (size_t k = 0; k < count; ++k) {
                    std::unique_ptr<ON_Curve> c = geval::isocurve(*s, alongV, number(items->items[k]), normalized, why);
                    if (!c) return fail(why + which(k));
                    json::Value out = json::Value::object();
                    out.set("g", json::Value::number(double(geometry.size())));
                    out.set("k", json::Value::string(geometryKind(*c)));
                    geometry.push_back(Value::Geometry(c.release()));
                    r.push(std::move(out));
                }
            }
        } else if (f == "closest_point") {
            const geval::ClosestPoint near(*g);
            for (size_t k = 0; k < count; ++k) {
                const json::Value& p = items->items[k];
                if (p.items.size() != 3) return fail("the point is (x, y, z)" + which(k));
                json::Value out;
                if (!near.at(ON_3dPoint(number(p.items[0]), number(p.items[1]), number(p.items[2])), out, why))
                    return fail(why + which(k));
                r.push(std::move(out));
            }
        } else return fail("not a function of dn");
    }
    finiteOnly(r);
    answer.set("ok", json::Value::boolean(true));
    answer.set("r", std::move(r));
    return answer;
}

// ---- card 40A: run_code's dn for Python (DnSession, made by src/code), and what one Python run keeps.

std::mutex& sessionMutex()
{
    static std::mutex m;
    return m;
}
DnSessionMaker& sessionMakerSlot()
{
    static DnSessionMaker m;
    return m;
}

// One run of the Python node (all its items): the geometry the script sees (by index: the inputs, then what dn made),
// and the model of its own dn makes geometry in (made at the first such call, on the model's thread).
struct PyRun {
    std::vector<Value::Geometry> geometry;
    std::map<size_t, std::uint64_t> docOf;    // geometry index -> its object in the session's model
    std::map<std::uint64_t, size_t> indexOf;  // and back
    std::unique_ptr<DnSession> session;
    bool sessionTried = false;
    std::string sessionWhy;
    OnMain onMain;
    double seconds = 20;
    // The geometry at an index as it is now (an object dn changed in place is read again).
    Value::Geometry at(size_t i)
    {
        if (i >= geometry.size()) return {};
        if (session)
            if (const auto it = docOf.find(i); it != docOf.end())
                if (Value::Geometry g = session->geometry(it->second)) geometry[i] = g;
        return geometry[i];
    }
    void onModel(const std::function<void()>& fn)
    {
        if (onMain) onMain(fn);
        else fn();
    }
    bool open(std::string& why)
    {
        if (session) return true;
        if (sessionTried) return why = sessionWhy, false;
        sessionTried = true;
        DnSessionMaker make;
        {
            std::lock_guard<std::mutex> l(sessionMutex());
            make = sessionMakerSlot();
        }
        if (!make) {
            sessionWhy = tr("dn's making functions run in Sophicfire itself: this program has no JavaScript engine for them.");
            return why = sessionWhy, false;
        }
        bool ran = false;
        onModel([&] {
            ran = true;
            session = make(seconds);
        });
        if (!session) sessionWhy = ran ? tr("dn could not start its model.") : tr("Stopped.");
        return why = sessionWhy, bool(session);
    }
    void close()
    {
        if (!session) return;
        std::unique_ptr<DnSession> s = std::move(session);
        onModel([&] { s.reset(); });
        s.reset();  // not run on the model's thread (stopped): the session hands itself over there (DnSession)
    }
    ~PyRun() { close(); }
};

std::optional<Value> decode(const json::Value& o, PyRun& run)
{
    if (const auto* n = o.get("n"); n && n->isNumber()) return Value::number(n->n);
    if (const auto* i = o.get("i"); i && i->isNumber()) return Value::integer((long long)i->n);
    if (const auto* b = o.get("b"); b && b->isBool()) return Value::boolean(b->b);
    if (const auto* t = o.get("t"); t && t->isString()) return Value::text(t->s);
    if (const auto p = readTriple(o.get("p"))) return Value::point(ON_3dPoint(*p));
    if (const auto d = readTriple(o.get("v"))) return Value::vector(*d);
    if (const auto* pl = o.get("pl")) {
        const auto a = readTriple(pl, 0), x = readTriple(pl, 3), y = readTriple(pl, 6);
        if (a && x && y) return Value::plane(ON_Plane(ON_3dPoint(*a), *x, *y));
    }
    if (const auto* g = o.get("g"); g && g->isNumber() && g->n >= 0 && size_t(g->n) < run.geometry.size())
        if (Value::Geometry geo = run.at(size_t(g->n))) return Value::geometry(geo);
    return std::nullopt;
}

// Card 40A: a call of run_code's dn (making, changing, reading objects): {f: "js", name: "circle", items: [[args ...],
// ...]} -> one answer per list of arguments. Geometry in the arguments ({"__g": index}) is put into the session's model
// (once) and given to the JavaScript as {id, kind}; ids in the answers (id, ids, made, changed) come back as geometry
// ({"g": index, "k": kind}).
json::Value jsCall(const json::Value& q, PyRun& run)
{
    const std::string name = q.str("name");
    json::Value answer = json::Value::object();
    auto fail = [&](const std::string& why) {
        answer = json::Value::object();
        answer.set("ok", json::Value::boolean(false));
        answer.set("error", json::Value::string(why));
        return answer;
    };
    const json::Value* items = q.get("items");
    if (!items || !items->isArray() || name.empty()) return fail("dn: a call Sophicfire cannot read");
    std::string why;
    if (!run.open(why)) return fail(name + ": " + why);
    std::string error;
    // Geometry going in.
    std::function<bool(json::Value&)> in = [&](json::Value& v) -> bool {
        if (v.isObject()) {
            if (const auto* g = v.get("__g"); g && v.fields.size() == 1) {
                if (!g->isNumber() || g->n < 0 || size_t(g->n) >= run.geometry.size()) return error = name + ": no such geometry", false;
                const size_t i = size_t(g->n);
                std::uint64_t id = 0;
                if (const auto it = run.docOf.find(i); it != run.docOf.end()) id = it->second;
                else {
                    const Value::Geometry geo = run.geometry[i];
                    if (geo) run.onModel([&] { id = run.session->add(geo); });
                    if (!id) return error = name + ": this geometry cannot be given to dn", false;
                    run.docOf[i] = id;
                    run.indexOf[id] = i;
                }
                json::Value o = json::Value::object();
                o.set("id", json::Value::number(double(id)));
                o.set("kind", json::Value::string(run.geometry[i] ? geometryKind(*run.geometry[i]) : std::string("Geometry")));
                v = std::move(o);
                return true;
            }
            for (auto& [k, x] : v.fields)
                if (!in(x)) return false;
        } else if (v.isArray())
            for (json::Value& x : v.items)
                if (!in(x)) return false;
        return true;
    };
    json::Value calls = *items;
    if (!in(calls)) return fail(error);
    std::string answers;
    bool ok = false;
    bool ran = false;
    run.onModel([&] {
        ran = true;
        ok = run.session->call(name, json::write(calls), answers, error);
    });
    if (!ran) return fail(tr("Stopped."));
    if (!ok) return fail(error);
    std::string perr;
    auto back = json::parse(answers, &perr);
    if (!back || !back->isArray()) return fail(name + ": dn's answer could not be read: " + perr);
    // Geometry coming out.
    auto geometryOf = [&](double idNumber, json::Value& v) {
        const std::uint64_t id = std::uint64_t(idNumber);
        size_t i = 0;
        if (const auto it = run.indexOf.find(id); it != run.indexOf.end()) i = it->second;
        else {
            Value::Geometry geo = run.session->geometry(id);
            if (!geo) return;  // gone (removed): the number stays
            i = run.geometry.size();
            run.geometry.push_back(geo);
            run.docOf[i] = id;
            run.indexOf[id] = i;
        }
        const Value::Geometry geo = run.at(i);
        json::Value o = json::Value::object();
        o.set("g", json::Value::number(double(i)));
        o.set("k", json::Value::string(geo ? geometryKind(*geo) : std::string("Geometry")));
        v = std::move(o);
    };
    std::function<void(json::Value&)> out = [&](json::Value& v) {
        if (v.isObject()) {
            for (auto& [k, x] : v.fields) {
                if ((k == "id") && x.isNumber()) geometryOf(x.n, x);
                else if ((k == "ids" || k == "made" || k == "changed") && x.isArray()) {
                    for (json::Value& e : x.items)
                        if (e.isNumber()) geometryOf(e.n, e);
                } else out(x);
            }
        } else if (v.isArray())
            for (json::Value& x : v.items) out(x);
    };
    out(*back);
    finiteOnly(*back);
    answer.set("ok", json::Value::boolean(true));
    answer.set("r", std::move(*back));
    return answer;
}

// ---- card 40A: the Python workers. Each is a python3 on kDriver, in its own process group, its channels kept open;
// a run takes an idle one (or starts one), and gives it back when it ended well. A worker that ran too long, was
// stopped, or whose child ended without answering is killed (with its group) and not used again.
struct Worker {
    pid_t pid = -1;
    int out = -1, err = -1, ask = -1, answer = -1;
    std::string python;
    ~Worker()
    {
        for (int fd : {out, err, ask, answer})
            if (fd >= 0) close(fd);
        if (pid > 0) {
            kill(-pid, SIGKILL);
            kill(pid, SIGKILL);
            int status = 0;
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
        }
    }
};

std::unique_ptr<Worker> startWorker(const std::string& python, std::string& why)
{
    int po[2] = {-1, -1}, pe[2] = {-1, -1}, rq[2] = {-1, -1}, rp[2] = {-1, -1};
    auto closeAll = [](std::initializer_list<int> fds) {
        for (int fd : fds)
            if (fd >= 0) close(fd);
    };
    if (pipe(po) || pipe(pe) || pipe(rq) || pipe(rp)) {
        why = std::strerror(errno);
        closeAll({po[0], po[1], pe[0], pe[1], rq[0], rq[1], rp[0], rp[1]});
        return nullptr;
    }
#ifdef _WIN32
    auto w = std::make_unique<Worker>();
    w->python = python;
    w->out = po[0], w->err = pe[0], w->ask = rq[0], w->answer = rp[1];
    // A command line there holds 32767 characters, the driver is most of that: it comes first on the channel instead.
    static const char* const kStart =
        "import os\nb = b''\nwhile not b.endswith(b'\\0'):\n    c = os.read(4, 1)\n    if not c: os._exit(0)\n    b += c\n"
        "exec(compile(b[:-1].decode('utf-8'), '<sophicfire>', 'exec'))\n";
    const int files[5] = {-1, po[1], pe[1], rq[1], rp[0]};
    pid_t pid = 0;
    std::string said;
    const int rc = winposix::spawnProcess(&pid, {python, "-X", "utf8", "-I", "-c", kStart}, files, {}, said);
    closeAll({po[1], pe[1], rq[1], rp[0]});
    if (rc != 0) {
        why = tr("Could not run %1: %2", python, said);
        return nullptr;
    }
    w->pid = pid;
    const char* driver = kDriver;
    for (size_t left = std::strlen(driver) + 1; left;) {
        const ssize_t n = write(w->answer, driver, left);
        if (n <= 0) break;  // it ended already: found at the first request
        driver += n;
        left -= size_t(n);
    }
    return w;
#else
    // The child's ends moved above the standard files, so putting them in place cannot overwrite each other.
    auto high = [](int fd) {
        const int h = fcntl(fd, F_DUPFD_CLOEXEC, 20);
        close(fd);
        return h;
    };
    const int cOut = high(po[1]), cErr = high(pe[1]), cAsk = high(rq[1]), cAnswer = high(rp[0]);
    auto w = std::make_unique<Worker>();
    w->python = python;
    w->out = po[0], w->err = pe[0], w->ask = rq[0], w->answer = rp[1];
    for (int fd : {w->out, w->err, w->ask, w->answer}) {
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    }
#ifdef F_SETNOSIGPIPE
    fcntl(w->answer, F_SETNOSIGPIPE, 1);  // a worker that ended does not take DNURBS down with SIGPIPE
#endif
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, cOut, 1);
    posix_spawn_file_actions_adddup2(&fa, cErr, 2);
    posix_spawn_file_actions_adddup2(&fa, cAsk, 3);
    posix_spawn_file_actions_adddup2(&fa, cAnswer, 4);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);  // its own group: stopping it stops what it started too
    std::vector<std::string> args = {python, "-I", "-c", kDriver};
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, python.c_str(), &fa, &attr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    closeAll({cOut, cErr, cAsk, cAnswer});
    if (rc != 0) {
        why = tr("Could not run %1: %2", python, std::string(std::strerror(rc)));
        return nullptr;
    }
    w->pid = pid;
    return w;
#endif
}

struct Pool {
    std::mutex m;
    std::vector<std::unique_ptr<Worker>> idle;
    int started = 0;  // workers started since DNURBS began (the tests read it)
    ~Pool() { idle.clear(); }  // at exit: the idle workers are killed and waited for
};
Pool& pool()
{
    static Pool p;
    return p;
}

std::unique_ptr<Worker> takeWorker(const std::string& python, std::string& why)
{
    {
        std::lock_guard<std::mutex> l(pool().m);
        auto& idle = pool().idle;
        while (!idle.empty()) {
            std::unique_ptr<Worker> w = std::move(idle.back());
            idle.pop_back();
            int status = 0;
            if (w->python == python && waitpid(w->pid, &status, WNOHANG) == 0) return w;
            if (w->python == python) w->pid = -1;  // it has ended (and was waited for just now)
        }
    }
    auto w = startWorker(python, why);
    if (w) {
        std::lock_guard<std::mutex> l(pool().m);
        ++pool().started;
    }
    return w;
}

void giveBack(std::unique_ptr<Worker> w)
{
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    std::lock_guard<std::mutex> l(pool().m);
    if (pool().idle.size() < std::min<size_t>(4, std::max<size_t>(1, cores / 2))) pool().idle.push_back(std::move(w));
    // else: more idle than kept (several nodes ran at once): this one ends
}

struct CacheEntry {
    std::string key;
    ScriptResult result;
};
std::deque<CacheEntry>& cache()
{
    static std::deque<CacheEntry> c;
    return c;
}
// Batch 23: script nodes may run on the editor's computing thread while the window clears the cache.
std::mutex& cacheMutex()
{
    static std::mutex m;
    return m;
}

// One item's result line from the child.
ScriptResult itemResult(const json::Value& a, PyRun& run)
{
    ScriptResult r;
    r.ok = a.flag("ok");
    r.error = a.str("error");
    r.log = a.str("log");
    if (const auto* w = a.get("warnings"); w && w->isArray())
        for (const json::Value& x : w->items)
            if (x.isString()) r.warnings.push_back(x.s);
    if (const auto* o = a.get("outputs"); o && o->isObject())
        for (const auto& [name, list] : o->fields) {
            Data d;
            if (list.isArray())
                for (const json::Value& v : list.items)
                    if (auto x = decode(v, run)) d.push_back(*x);
            r.outputs[name] = std::move(d);
        }
    return r;
}

enum class Ended { Done, Stopped, TimedOut, Died };

// Hands a request (`items` of them) to the worker and answers its dn calls until it has given every item's result (each
// put into `results[at[k]]` as it comes) or it fails: which item was running then is `running`.
Ended drive(Worker& w, const std::string& request, const std::vector<size_t>& at, std::vector<ScriptResult>& results, PyRun& run,
            double timeout, const std::function<bool(const std::string&, double)>& progress, size_t total, size_t& doneBefore,
            size_t& running, std::string& why)
{
    using clock = std::chrono::steady_clock;
    auto itemStart = clock::now();
    auto seconds = [&] { return std::chrono::duration<double>(clock::now() - itemStart).count(); };
    std::string pending = request + "\n", asked, raw;
    double lastProgress = -1;
    const auto t0 = clock::now();
    running = 0;
    char buf[65536];
    auto rawToItem = [&] {
        if (raw.empty()) return;
        if (running < at.size()) results[at[running]].log += raw;
        else if (!at.empty()) results[at.back()].log += raw;
        raw.clear();
    };
    for (;;) {
        pollfd fds[4];
        int n = 0;
        fds[n++] = {w.out, POLLIN, 0};
        fds[n++] = {w.err, POLLIN, 0};
        fds[n++] = {w.ask, POLLIN, 0};
        if (!pending.empty()) fds[n++] = {w.answer, POLLOUT, 0};
        const int r = poll(fds, nfds_t(n), 50);
        if (r < 0 && errno != EINTR) return why = std::strerror(errno), Ended::Died;
        bool gone = false;
        for (int i = 0; i < n && r > 0; ++i) {
            if (!fds[i].revents) continue;
            const int fd = fds[i].fd;
            if (fd == w.answer) {
                if (fds[i].revents & (POLLERR | POLLHUP)) {
                    gone = true;
                    continue;
                }
                const ssize_t wr = write(fd, pending.data(), pending.size());
                if (wr > 0) pending.erase(0, size_t(wr));
                else if (wr < 0 && errno != EAGAIN && errno != EINTR) gone = true;
                continue;
            }
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            const ssize_t got = read(fd, buf, sizeof buf);
            if (got < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (got <= 0) {
                gone = true;  // the worker closed a channel: it has ended
                continue;
            }
            if (fd != w.ask) {
                raw.append(buf, size_t(got));
                continue;
            }
            asked.append(buf, size_t(got));
            for (size_t nl; (nl = asked.find('\n')) != std::string::npos;) {
                const std::string line = asked.substr(0, nl);
                asked.erase(0, nl + 1);
                if (line.empty()) continue;
                std::string perr;
                const auto q = json::parse(line, &perr);
                if (q && q->isObject() && q->get("f")) {
                    pending += json::write(q->str("f") == "js" ? jsCall(*q, run) : dnCall(*q, run.geometry)) + "\n";
                    continue;
                }
                if (q && q->isObject() && q->get("item")) {
                    const size_t k = size_t(q->num("item"));
                    if (k < at.size()) {
                        ScriptResult res = itemResult(*q, run);
                        res.log = results[at[k]].log + res.log;
                        results[at[k]] = std::move(res);
                        running = k + 1;
                        rawToItem();
                    }
                    itemStart = clock::now();
                    continue;
                }
                if (q && q->isObject() && q->get("end")) {
                    // What it printed straight to its output just before: read what is there now.
                    for (int fd2 : {w.out, w.err}) {
                        ssize_t more;
                        while ((more = read(fd2, buf, sizeof buf)) > 0) raw.append(buf, size_t(more));
                    }
                    rawToItem();
                    return Ended::Done;
                }
                if (q && q->isObject() && q->get("dead")) {
                    const int status = int(q->num("dead"));
                    rawToItem();
                    why = WIFSIGNALED(status) ? tr("Python stopped (signal %1) without answering.", WTERMSIG(status))
                                              : tr("Python ended (exit code %1) without answering.", WEXITSTATUS(status));
                    return Ended::Died;
                }
                if (!q) {
                    rawToItem();
                    why = tr("Python's answer could not be read: %1", perr);
                    return Ended::Died;
                }
            }
        }
        if (gone) {
            rawToItem();
            why = tr("Python did not answer: %1", raw.empty() ? std::string("it ended") : raw);
            return Ended::Died;
        }
        if (seconds() > timeout) {
            rawToItem();
            why = tr("The script ran longer than %1 seconds and was stopped.", int(timeout));
            return Ended::TimedOut;
        }
        const double now = std::chrono::duration<double>(clock::now() - t0).count();
        if (progress && now - lastProgress >= 0.05) {  // not once a dn call: thousands of them
            lastProgress = now;
            if (!progress("Python", total ? double(doneBefore + running) / double(total) : 0.5)) {
                rawToItem();
                why = tr("Stopped.");
                return Ended::Stopped;
            }
        }
    }
}

const std::set<std::string>& pythonKeywords()
{
    static const std::set<std::string> k = {"False", "None", "True", "and", "as", "assert", "async", "await", "break", "class",
                                            "continue", "def", "del", "elif", "else", "except", "finally", "for", "from", "global",
                                            "if", "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass", "raise",
                                            "return", "try", "while", "with", "yield", "Point", "Vector", "Plane", "Geometry", "dn"};
    return k;
}

std::uint64_t fnv(const std::string& s)
{
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

Port portOf(const ScriptPort& s, bool input)
{
    Port p;
    p.name = s.name;
    p.type = s.type;
    p.wholeList = input && s.list;
    p.optional = input;
    return p;
}

// Card 38A: the JavaScript engine, handed in from src/code.
std::mutex& jsMutex()
{
    static std::mutex m;
    return m;
}
JsRunner& jsRunnerSlot()
{
    static JsRunner r;
    return r;
}
JsRunner jsRunner()
{
    std::lock_guard<std::mutex> l(jsMutex());
    return jsRunnerSlot();
}

// Card 40A: the JavaScript engine's batch runner (every item of a node in one go), handed in from src/code too.
JsBatchRunner& jsBatchSlot()
{
    static JsBatchRunner r;
    return r;
}
JsBatchRunner jsBatchRunner()
{
    std::lock_guard<std::mutex> l(jsMutex());
    return jsBatchSlot();
}

std::vector<std::pair<ScriptPort, Data>> scriptInputs(const NodeKind& kind, const std::vector<Data>& in)
{
    std::vector<std::pair<ScriptPort, Data>> ins;
    for (size_t i = 0; i < kind.inputs.size() && i < in.size(); ++i)
        ins.push_back({{kind.inputs[i].name, kind.inputs[i].type, kind.inputs[i].wholeList}, in[i]});
    return ins;
}
std::vector<ScriptPort> scriptOutputs(const NodeKind& kind, bool logOutput)
{
    std::vector<ScriptPort> outs;
    for (const Port& p : kind.outputs)
        if (!(logOutput && p.name == kScriptLog)) outs.push_back({p.name, p.type, false});
    return outs;
}

// A script's result as the node's outputs (converted to the ports' types); false and `error` when the script failed.
bool takeResult(const ScriptResult& r, const NodeKind& kind, bool logOutput, std::vector<Data>& out, std::vector<std::string>& warnings,
                std::string& error)
{
    for (const std::string& w : r.warnings) warnings.push_back(w);
    if (!r.ok) {
        error = r.error;
        if (!r.log.empty()) warnings.push_back(tr("Printed: %1", r.log));
        return false;
    }
    for (size_t o = 0; o < kind.outputs.size() && o < out.size(); ++o) {
        const Port& p = kind.outputs[o];
        if (logOutput && p.name == kScriptLog) {
            if (!r.log.empty()) out[o].push_back(Value::text(r.log.back() == '\n' ? r.log.substr(0, r.log.size() - 1) : r.log));
            continue;
        }
        const auto it = r.outputs.find(p.name);
        if (it == r.outputs.end()) continue;
        for (const Value& v : it->second) {
            const auto c = convert(v, p.type);
            if (c) out[o].push_back(*c);
            else warnings.push_back(tr("%1 is a %2 output; %3 (\"%4\") left out.", p.name, typeName(p.type), typeName(v.type()), toText(v)));
        }
    }
    if (!logOutput && !r.log.empty()) warnings.push_back(tr("Printed: %1", r.log));
    return true;
}

// Card 40A: runs `fn` on the model's thread when the node is computed on another one (the editor's computing thread),
// else here. The evaluator's runOnMain takes a kind and its arguments: a small kind that calls fn.
OnMain mainOf(const Node& node, EvalContext& ctx)
{
    if (!ctx.runOnMain) return {};
    return [&node, &ctx](const std::function<void()>& fn) {
        NodeKind k;
        k.key = "script.main";
        k.run = [&fn](RunArgs&, std::string&) {
            fn();
            return true;
        };
        const std::vector<Data> in;
        std::vector<Data> out;
        std::vector<std::string> warnings;
        RunArgs a{node, in, out, warnings, ctx};
        std::string error;
        ctx.runOnMain(k, a, error);
    };
}

// The code on each item's inputs (Python: one request to a worker; JavaScript: one model for all of them).
// Card 41A: JavaScript is the script.js node's, and a saved kind's whose file says so (kind.mainThread: JavaScript runs on
// the model's thread; a saved Python kind does not).
static bool runsJavaScript(const NodeKind& kind) { return kind.key.rfind(kJsScriptKind, 0) == 0 || (kind.key.rfind("user:", 0) == 0 && kind.mainThread); }

std::vector<ScriptResult> runScripts(const Node& node, EvalContext& ctx, const NodeKind& kind, const std::string& code, bool logOutput,
                                     const std::vector<std::vector<std::pair<ScriptPort, Data>>>& items)
{
    const std::vector<ScriptPort> outs = scriptOutputs(kind, logOutput);
    if (runsJavaScript(kind)) {  // card 38A: JavaScript
        if (const JsBatchRunner batch = jsBatchRunner(); batch && items.size() > 1) return batch(code, items, outs, 20);
        std::vector<ScriptResult> rs(items.size());
        const JsRunner run = jsRunner();
        for (size_t k = 0; k < items.size(); ++k) {
            if (!run) rs[k].error = tr("JavaScript script nodes run in Sophicfire itself: this program has no JavaScript engine.");
            else rs[k] = run(code, items[k], outs, 20);
        }
        return rs;
    }
    return runPythonBatch(code, items, outs, ctx.progress, mainOf(node, ctx));
}

// What a script kind's run does: the code (the node's own, or the saved kind's) on this item's inputs.
bool runScript(RunArgs& a, std::string& error, const NodeKind& kind, const std::string& code, bool logOutput)
{
    const std::vector<ScriptResult> r = runScripts(a.node, a.ctx, kind, code, logOutput, {scriptInputs(kind, a.in)});
    return takeResult(r.front(), kind, logOutput, a.out, a.warnings, error);
}

// Card 40A: every item of the node at once.
void runScriptBatch(const Node& node, std::vector<BatchItem>& items, EvalContext& ctx, const NodeKind& kind, const std::string& code,
                    bool logOutput)
{
    std::vector<size_t> at;
    for (size_t k = 0; k < items.size(); ++k)
        if (!items[k].skip && !items[k].done) at.push_back(k);
    if (at.empty()) return;
    auto runPart = [&](size_t from, size_t count) {
        std::vector<std::vector<std::pair<ScriptPort, Data>>> ins;
        for (size_t j = from; j < from + count; ++j) ins.push_back(scriptInputs(kind, items[at[j]].in));
        const std::vector<ScriptResult> rs = runScripts(node, ctx, kind, code, logOutput, ins);
        for (size_t j = 0; j < count && j < rs.size(); ++j) {
            BatchItem& b = items[at[from + j]];
            b.ok = takeResult(rs[j], kind, logOutput, b.out, b.warnings, b.error);
            b.done = true;
            b.in.clear();
        }
    };
    if (!runsJavaScript(kind)) {  // Python: all of them in one request (the work is in the worker)
        runPart(0, at.size());
        return;
    }
    // JavaScript runs on the model's thread: a part at a time (about a tenth of a second), so the window keeps up
    // between parts; the evaluator asks for the rest when their turn comes.
    const auto t0 = std::chrono::steady_clock::now();
    size_t i = 0, chunk = 16;
    while (i < at.size()) {
        const size_t n = std::min(chunk, at.size() - i);
        runPart(i, n);
        i += n;
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > 0.1) break;
        chunk *= 2;
    }
}

NodeKind scriptKind(const ScriptSpec& spec)
{
    NodeKind k;
    k.key = scriptKindKey(spec);
    k.name = spec.js ? "JavaScript Script" : "Python Script";
    k.category = "Script";
    // Card 38A: a JavaScript node makes a model of its own and runs commands on it: on the model's thread, as commands are.
    k.mainThread = spec.js;
    for (const ScriptPort& p : spec.inputs) k.inputs.push_back(portOf(p, true));
    for (const ScriptPort& p : spec.outputs) k.outputs.push_back(portOf(p, false));
    Port log;
    log.name = kScriptLog;
    log.type = Type::Text;
    k.outputs.push_back(log);
    const std::string key = k.key;
    k.run = [key](RunArgs& a, std::string& error) {
        const NodeKind* self = findKind(key);
        if (!self) return error = tr("This kind of node is not known."), false;
        return runScript(a, error, *self, scriptSpecOf(a.node).code, true);
    };
    k.runBatch = [key](const Node& node, std::vector<BatchItem>& items, EvalContext& ctx) {  // card 40A
        const NodeKind* self = findKind(key);
        if (!self) {
            for (BatchItem& b : items) b.error = tr("This kind of node is not known."), b.done = true;
            return;
        }
        runScriptBatch(node, items, ctx, *self, scriptSpecOf(node).code, true);
    };
    return k;
}

[[maybe_unused]] const bool kMakerRegistered = [] {
    addKindSource([] { return std::vector<NodeKind>{scriptKind(defaultScript()), scriptKind(defaultJsScript())}; });
    registerKindMaker("script:", [](const Node& n) -> std::optional<NodeKind> { return scriptKind(scriptSpecOf(n)); });
    registerKindMaker("script.js:", [](const Node& n) -> std::optional<NodeKind> { return scriptKind(scriptSpecOf(n)); });
    // Card 39D: what describe_node and nodes_kinds tell an AI client: which language to write, and one example each.
    addKindDescription(kJsScriptKind,
                       "Runs JavaScript sandboxed in Sophicfire (Modeling permission, not asked): the script node to build by default "
                       "(faster than Python, no permission). Inputs are variables; geometry comes as {id, kind} read with dn.surfaceAt, "
                       "dn.closestPoint, dn.isocurve, dn.pointAtLength, dn.curveLength, dn.lengthAt, dn.curveAt, dn.surfaceDomain, "
                       "dn.curveDomain; the outputs are declared: assign them. Example, a point and its normal on a surface: props "
                       "{\"script.inputs\": \"s:Geometry\", \"script.outputs\": \"mid:Point;n:Vector\", \"script.code\": \"const e = "
                       "dn.surfaceAt(s, 0.5, 0.5, {normalized: true});\\nmid = e.point;\\nn = e.normal;\"}.");
    addKindDescription(kScriptKind,
                       "Runs Python (the computer's python3); needs Full permission and the user's yes. Write it only when the user's "
                       "graph already has Python script nodes or the user asks for Python; otherwise build script.js. Inputs are "
                       "Python variables (Point, Vector, Plane; geometry as a Geometry read with dn: dn.surface_at(s, u, v, "
                       "normalized=False, face=0), dn.closest_point(x, p), dn.isocurve(s, \"u\", t), dn.point_at_length(c, l), "
                       "dn.curve_length(c), dn.length_at(c, t), dn.curve_at(c, t), dn.surface_domain(s), dn.curve_domain(c): the "
                       "JavaScript node's dn in Python's names, the same answers, fields also as attributes: e.point, e.normal). Each "
                       "also takes a list and does it in one call (dn.surface_at(s, [(u, v), ...]), dn.closest_point(s, [p1, p2, "
                       "...]), dn.point_at_length(c, [l1, l2, ...])): use that for many points. dn also makes and changes "
                       "geometry: every function of run_code's dn (describe_script_api) in snake_case, options as keywords "
                       "(dn.circle((0, 0, 0), 5), dn.loft([c1, c2]), dn.box(a, b), dn.move(x, (10, 0, 0)), dn.interp_curve(pts, "
                       "degree=3)); what they answer (id, ids) goes to a Geometry output as it is; dn.map(\"circle\", [((0, 0, 0), "
                       "1), ((5, 0, 0), 2)]) does one function for a whole list in one call. A node run item by item hands all "
                       "its items to one python3 worker at once. Outputs are read back by name. "
                       "Example, a point and its normal on a surface: build it with props {\"script.inputs\": \"s:Geometry\", "
                       "\"script.outputs\": \"mid:Point;n:Vector\"}, then give its code with op=script (the user is asked once): "
                       "{\"op\": \"script\", \"id\": \"py\", \"code\": \"e = dn.surface_at(s, 0.5, 0.5, normalized=True)\\nmid = "
                       "e.point\\nn = e.normal\"}.");
    return true;
}();

std::vector<NodePack>& packs()
{
    static std::vector<NodePack> p;
    return p;
}
std::map<std::string, std::string>& descriptions()
{
    static std::map<std::string, std::string> d;
    return d;
}
std::set<std::string>& hidden()
{
    static std::set<std::string> h;
    return h;
}

std::string readFile(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

json::Value portsJson(const std::vector<ScriptPort>& ports)
{
    json::Value a = json::Value::array();
    for (const ScriptPort& p : ports) {
        json::Value o = json::Value::object();
        o.set("name", json::Value::string(p.name));
        o.set("type", json::Value::string(typeName(p.type)));
        if (p.list) o.set("list", json::Value::boolean(true));
        a.push(o);
    }
    return a;
}

std::vector<ScriptPort> portsFrom(const json::Value* a)
{
    std::vector<ScriptPort> out;
    if (!a || !a->isArray()) return out;
    for (const json::Value& o : a->items) out.push_back({o.str("name"), typeFromName(o.str("type")), o.flag("list")});
    return out;
}

}  // namespace

void setPythonExecutable(const std::string& path)
{
    std::lock_guard<std::mutex> l(pyMutex());
    pythonSet() = path;
}

std::string pythonExecutable()
{
    {
        std::lock_guard<std::mutex> l(pyMutex());
        if (!pythonSet().empty()) return pythonSet();
    }
#ifdef _WIN32  // where python.org's installer puts it, newest first (the app's own choice is set above)
    std::string best;
    int newest = 0;
    for (const char* name : {"LOCALAPPDATA", "ProgramFiles"}) {
        const char* base = std::getenv(name);
        if (!base) continue;
        std::filesystem::path root(base);
        if (std::string(name) == "LOCALAPPDATA") root = root / "Programs" / "Python";
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(root, ec)) {
            const std::string folder = e.path().filename().string();
            if (folder.rfind("Python3", 0) != 0) continue;
            const int v = std::atoi(folder.c_str() + 6);
            std::error_code no;
            if (v > newest && std::filesystem::is_regular_file(e.path() / "python.exe", no)) newest = v, best = (e.path() / "python.exe").string();
        }
    }
    return best;
#else
    for (const char* p : {"/opt/homebrew/bin/python3", "/usr/local/bin/python3", "/usr/bin/python3"})
        if (access(p, X_OK) == 0) return p;
    return {};
#endif
}

Type typeFromName(const std::string& name)
{
    for (Type t : {Type::Any, Type::Number, Type::Integer, Type::Boolean, Type::Text, Type::Point, Type::Vector, Type::Plane, Type::Geometry})
        if (name == typeName(t)) return t;
    return Type::Any;
}

std::string writePorts(const std::vector<ScriptPort>& ports)
{
    std::string s;
    for (const ScriptPort& p : ports) {
        if (!s.empty()) s += ';';
        s += p.name + ':' + typeName(p.type);
        if (p.list) s += ":list";
    }
    return s;
}

std::vector<ScriptPort> readPorts(const std::string& text)
{
    std::vector<ScriptPort> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ';')) {
        if (part.empty()) continue;
        std::vector<std::string> f;
        std::stringstream ps(part);
        std::string x;
        while (std::getline(ps, x, ':')) f.push_back(x);
        if (f.empty() || f[0].empty()) continue;
        ScriptPort p;
        p.name = f[0];
        if (f.size() > 1) p.type = typeFromName(f[1]);
        p.list = f.size() > 2 && f[2] == "list";
        out.push_back(p);
    }
    return out;
}

bool validPortName(const std::string& name, std::string* why)
{
    auto fail = [&](std::string w) {
        if (why) *why = std::move(w);
        return false;
    };
    if (name.empty()) return fail(tr("A name is needed."));
    if (name == kScriptLog) return fail(tr("\"%1\" is the script node's own output.", name));
    if (std::isdigit(static_cast<unsigned char>(name[0]))) return fail(tr("\"%1\": a name cannot start with a digit.", name));
    for (char c : name)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_'))
            return fail(tr("\"%1\": use only letters, digits and _ (a Python name).", name));
    if (pythonKeywords().count(name)) return fail(tr("\"%1\" is a word Python keeps for itself.", name));
    return true;
}

ScriptSpec defaultScript()
{
    ScriptSpec s;
    s.inputs = {{"x", Type::Any, false}, {"y", Type::Any, false}};
    s.outputs = {{"a", Type::Any, false}};
    // An input with nothing in it is None: the example waits for both instead of failing on a new node.
    s.code = "# x, y: the inputs (None while empty); a: the output\nif x is not None and y is not None:\n    a = x + y\n";
    return s;
}

namespace {
// Before 2026-11-18 the starting code was just "a = x + y", which fails while x or y is empty; that code as it was
// (a node saved with it, a node kind file) reads as today's starting code.
std::string upgradedCode(const std::string& code)
{
    std::string t = code;
    while (!t.empty() && std::isspace((unsigned char)t.back())) t.pop_back();
    return t == "a = x + y" ? defaultScript().code : code;
}
}  // namespace

bool isPythonScriptNode(const Node& node) { return node.kind == kScriptKind || node.kind.rfind("script:", 0) == 0; }
bool isJsScriptNode(const Node& node) { return node.kind == kJsScriptKind || node.kind.rfind("script.js:", 0) == 0; }
bool isScriptNode(const Node& node) { return isPythonScriptNode(node) || isJsScriptNode(node); }

ScriptSpec defaultJsScript()
{
    ScriptSpec s;
    s.js = true;
    s.inputs = {{"x", Type::Any, false}, {"y", Type::Any, false}};
    s.outputs = {{"a", Type::Any, false}};
    s.code = "// x, y: the inputs (null while empty); a: the output (declared already: assign it)\nif (x !== null && y !== null) a = x + y;\n";
    return s;
}

void setJavaScriptRunner(JsRunner run)
{
    std::lock_guard<std::mutex> l(jsMutex());
    jsRunnerSlot() = std::move(run);
}

bool javaScriptAvailable() { return bool(jsRunner()); }

ScriptSpec scriptSpecOf(const Node& node)
{
    ScriptSpec s = isJsScriptNode(node) ? defaultJsScript() : defaultScript();
    if (const auto it = node.props.find("script.inputs"); it != node.props.end()) s.inputs = readPorts(it->second);
    if (const auto it = node.props.find("script.outputs"); it != node.props.end()) s.outputs = readPorts(it->second);
    if (const auto it = node.props.find("script.code"); it != node.props.end()) s.code = s.js ? it->second : upgradedCode(it->second);
    return s;
}

std::string scriptKindKey(const ScriptSpec& spec)
{
    const ScriptSpec d = spec.js ? defaultJsScript() : defaultScript();
    if (spec.inputs == d.inputs && spec.outputs == d.outputs) return spec.js ? kJsScriptKind : kScriptKind;
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long)fnv(writePorts(spec.inputs) + "|" + writePorts(spec.outputs)));
    return std::string(spec.js ? "script.js:" : "script:") + std::string(hex, 12);
}

bool isJavaScriptWord(const std::string& name)
{
    static const std::set<std::string> jsWords = {"var", "let", "const", "function", "new", "this", "typeof", "void", "delete", "switch",
                                                  "case", "default", "do", "catch", "throw", "instanceof", "null", "undefined", "true",
                                                  "false", "params", "dn", "print", "console", "arguments", "eval", "enum", "export",
                                                  "extends", "super", "static", "yield", "package", "private", "public", "__in"};
    return jsWords.count(name) > 0;
}

bool setScriptSpec(Graph& graph, NodeId id, const ScriptSpec& given, std::string* why)
{
    const Node* n = graph.node(id);
    if (!n || !isScriptNode(*n)) {
        if (why) *why = tr("That is not a script node.");
        return false;
    }
    ScriptSpec spec = given;
    spec.js = isJsScriptNode(*n);  // card 38A: the node's language stays
    std::set<std::string> seen;
    for (const auto* list : {&spec.inputs, &spec.outputs})
        for (const ScriptPort& p : *list) {
            if (!validPortName(p.name, why)) return false;
            if (spec.js && isJavaScriptWord(p.name)) {
                if (why) *why = tr("\"%1\" is a JavaScript word (or one the script uses): give the port another name.", p.name);
                return false;
            }
            if (!seen.insert(p.name).second) {
                if (why) *why = tr("Two ports are called \"%1\".", p.name);
                return false;
            }
        }
    const std::string key = scriptKindKey(spec);
    if (!findKind(key)) {
        NodeKind k = scriptKind(spec);
        registerKind(std::move(k));
    }
    const ScriptSpec d = spec.js ? defaultJsScript() : defaultScript();
    graph.setProp(id, "script.inputs", spec.inputs == d.inputs ? std::string() : writePorts(spec.inputs));
    graph.setProp(id, "script.outputs", spec.outputs == d.outputs ? std::string() : writePorts(spec.outputs));
    graph.setProp(id, "script.code", spec.code == d.code ? std::string() : spec.code);
    graph.changeKind(id, key);
    graph.markDirty(id);
    return true;
}

std::vector<ScriptResult> runPythonBatch(const std::string& code, const std::vector<std::vector<std::pair<ScriptPort, Data>>>& items,
                                         const std::vector<ScriptPort>& outputs, const std::function<bool(const std::string&, double)>& progress,
                                         const OnMain& onMain, double timeoutSeconds)
{
    std::vector<ScriptResult> results(items.size());
    PyRun run;
    run.onMain = onMain;
    run.seconds = timeoutSeconds;
    json::Value outs = json::Value::array();
    for (const ScriptPort& p : outputs) outs.push(json::Value::string(p.name));
    const std::string outsText = json::write(outs);
    std::vector<json::Value> encoded(items.size());
    std::vector<std::string> keys(items.size());
    std::vector<size_t> todo;
    for (size_t k = 0; k < items.size(); ++k) {
        std::vector<Value::Geometry> local;
        json::Value ins = json::Value::array();
        for (const auto& [port, data] : items[k]) {
            json::Value vals = json::Value::array();
            for (const Value& v : data) vals.push(encode(v, local));
            ins.push(json::Value::array({json::Value::string(port.name), json::Value::boolean(port.list), vals}));
        }
        std::string geoKey;
        for (const auto& g : local) geoKey += std::to_string(reinterpret_cast<std::uintptr_t>(g.get())) + ",";
        keys[k] = code + "\n" + json::write(ins) + "\n" + outsText + "\n" + geoKey;
        bool cached = false;
        {
            std::lock_guard<std::mutex> l(cacheMutex());
            for (const CacheEntry& e : cache())
                if (e.key == keys[k]) {
                    results[k] = e.result;
                    cached = true;
                    break;
                }
        }
        if (cached) continue;
        json::Value it = json::Value::object();
        it.set("in", std::move(ins));
        it.set("base", json::Value::number(double(run.geometry.size())));
        for (auto& g : local) run.geometry.push_back(std::move(g));
        encoded[k] = std::move(it);
        todo.push_back(k);
    }
    if (todo.empty()) return results;
    const std::string python = pythonExecutable();
    if (python.empty()) {
        for (size_t k : todo) results[k].error = tr("No python3 found. Install Python 3, or put its path in the setting scripting/python.");
        return results;
    }
    auto keep = [&](size_t k) {
        std::lock_guard<std::mutex> l(cacheMutex());
        cache().push_back({keys[k], results[k]});
        if (cache().size() > 500) cache().pop_front();
    };
    size_t done = items.size() - todo.size();
    unsigned seq = 0;
    while (!todo.empty()) {
        std::string why;
        std::unique_ptr<Worker> w = takeWorker(python, why);
        if (!w) {
            for (size_t k : todo) results[k].error = why;
            break;
        }
        json::Value req = json::Value::object();
        req.set("seq", json::Value::number(double(++seq)));
        req.set("code", json::Value::string(code));
        req.set("outputs", outs);
        json::Value list = json::Value::array();
        for (size_t k : todo) list.push(encoded[k]);
        req.set("items", std::move(list));
        size_t running = 0;
        const Ended e = drive(*w, json::write(req), todo, results, run, timeoutSeconds, progress, items.size(), done, running, why);
        if (e == Ended::Done) {
            giveBack(std::move(w));
            for (size_t k : todo) keep(k);
            break;
        }
        w.reset();  // ran too long, stopped, or its child died: killed with its group, not used again
        for (size_t i = 0; i < running && i < todo.size(); ++i) keep(todo[i]);
        if (e == Ended::Stopped) {
            for (size_t i = running; i < todo.size(); ++i) {
                results[todo[i]].ok = false;
                results[todo[i]].error = why;
            }
            break;
        }
        // The item running then fails; the ones after it go to a new worker.
        if (running < todo.size()) {
            results[todo[running]].ok = false;
            results[todo[running]].error = why;
        }
        const size_t gone = std::min(running + 1, todo.size());
        done += gone;
        todo.erase(todo.begin(), todo.begin() + long(gone));
    }
    run.close();
    return results;
}

ScriptResult runPython(const std::string& code, const std::vector<std::pair<ScriptPort, Data>>& inputs, const std::vector<ScriptPort>& outputs,
                       const std::function<bool(const std::string&, double)>& progress, double timeoutSeconds)
{
    return runPythonBatch(code, {inputs}, outputs, progress, {}, timeoutSeconds).front();
}

void setDnSessionMaker(DnSessionMaker make)
{
    std::lock_guard<std::mutex> l(sessionMutex());
    sessionMakerSlot() = std::move(make);
}

void setJavaScriptBatchRunner(JsBatchRunner run)
{
    std::lock_guard<std::mutex> l(jsMutex());
    jsBatchSlot() = std::move(run);
}

void shutdownPythonWorkers()
{
    std::vector<std::unique_ptr<Worker>> idle;
    {
        std::lock_guard<std::mutex> l(pool().m);
        idle.swap(pool().idle);
    }
    idle.clear();  // killed and waited for
}

PythonWorkerCounts pythonWorkerCounts()
{
    std::lock_guard<std::mutex> l(pool().m);
    PythonWorkerCounts c;
    c.started = pool().started;
    c.idle = int(pool().idle.size());
    for (const auto& w : pool().idle) c.pids.push_back(int(w->pid));
    return c;
}

void clearScriptCache()
{
    std::lock_guard<std::mutex> l(cacheMutex());
    cache().clear();
}

// ---------------------------------------------------------------- kinds as files, packs

std::string writeKindFile(const ScriptSpec& spec)
{
    json::Value o = json::Value::object();
    o.set("format", json::Value::string(kKindFileFormat));
    // Card 41A: a JavaScript kind is version 2, so a Sophicfire from before (which runs every kind file as Python) says it
    // needs a newer one instead of running JavaScript as Python. Python kinds stay version 1.
    o.set("version", json::Value::number(spec.js ? 2 : 1));
    o.set("name", json::Value::string(spec.name));
    o.set("description", json::Value::string(spec.description));
    o.set("language", json::Value::string(spec.js ? "javascript" : "python"));
    o.set("inputs", portsJson(spec.inputs));
    o.set("outputs", portsJson(spec.outputs));
    o.set("code", json::Value::string(spec.code));
    return json::write(o, 1);
}

bool readKindFile(const std::string& text, ScriptSpec& spec, std::string* why)
{
    std::string err;
    const auto o = json::parse(text, &err);
    if (!o || !o->isObject() || o->str("format") != kKindFileFormat) {
        if (why) *why = tr("Not a Sophicfire node kind file.");
        return false;
    }
    if (o->num("version") > 2) {
        if (why) *why = tr("This node kind file is of version %1; a newer Sophicfire is needed.", int(o->num("version")));
        return false;
    }
    ScriptSpec s;
    s.name = o->str("name");
    s.description = o->str("description");
    const std::string language = o->str("language");
    if (!language.empty() && language != "python" && language != "javascript") {
        if (why) *why = tr("The node kind is written in %1, which Sophicfire does not run.", language);
        return false;
    }
    s.js = language == "javascript";  // card 41A
    s.code = s.js ? o->str("code") : upgradedCode(o->str("code"));
    s.inputs = portsFrom(o->get("inputs"));
    s.outputs = portsFrom(o->get("outputs"));
    if (s.name.empty()) {
        if (why) *why = tr("The node kind has no name.");
        return false;
    }
    std::set<std::string> seen;
    for (const auto* list : {&s.inputs, &s.outputs})
        for (const ScriptPort& p : *list)
            if (!validPortName(p.name, why) || !seen.insert(p.name).second) {
                if (why && seen.count(p.name)) *why = tr("Two ports are called \"%1\".", p.name);
                return false;
            } else if (s.js && isJavaScriptWord(p.name)) {
                if (why) *why = tr("\"%1\" is a JavaScript word (or one the script uses): give the port another name.", p.name);
                return false;
            }
    spec = std::move(s);
    return true;
}

NodeKind makeUserKind(const std::string& key, const ScriptSpec& spec)
{
    NodeKind k;
    k.key = key;
    k.name = spec.name;
    k.category = "User";
    k.mainThread = spec.js;  // card 41A: a JavaScript kind makes a model of its own, on the model's thread (as script.js)
    const size_t slash = key.find('/');
    k.group = slash == std::string::npos || key.size() < 5 ? std::string(kMyNodesPack) : key.substr(5, slash - 5);
    for (const ScriptPort& p : spec.inputs) k.inputs.push_back(portOf(p, true));
    for (const ScriptPort& p : spec.outputs) k.outputs.push_back(portOf(p, false));
    descriptions()[key] = spec.description;
    const std::string code = spec.code;
    k.run = [key, code](RunArgs& a, std::string& error) {
        const NodeKind* self = findKind(key);
        if (!self) return error = tr("This kind of node is not known."), false;
        if (kindHidden(key)) {
            error = tr("Its node pack is turned off (NodePluginList).");
            return false;
        }
        return runScript(a, error, *self, code, false);
    };
    k.runBatch = [key, code](const Node& node, std::vector<BatchItem>& items, EvalContext& ctx) {  // card 40A
        const NodeKind* self = findKind(key);
        const std::string error = !self ? tr("This kind of node is not known.") : kindHidden(key) ? tr("Its node pack is turned off (NodePluginList).") : std::string();
        if (!error.empty()) {
            for (BatchItem& b : items) b.error = error, b.done = true;
            return;
        }
        runScriptBatch(node, items, ctx, *self, code, false);
    };
    return k;
}

std::string kindFileName(const std::string& name)
{
    std::string s;
    for (char c : name) s += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || (c & 0x80)) ? c : '_';
    if (s.empty()) s = "Node";
    return s + kKindFileExtension;
}

std::string saveKindFile(const std::string& folder, const ScriptSpec& spec, std::string* why)
{
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path p = fs::path(folder) / kindFileName(spec.name);
    std::ofstream f(p, std::ios::binary);
    if (!f) {
        if (why) *why = tr("Could not write %1.", p.string());
        return {};
    }
    f << provenance::stampJson(writeKindFile(spec));  // card PROV: the writer stamp
    return f ? p.string() : std::string();
}

static std::vector<PluginNodePack>& pluginPacks()
{
    static std::vector<PluginNodePack> p;
    return p;
}

void setPluginNodePacks(std::vector<PluginNodePack> packs) { pluginPacks() = std::move(packs); }

std::vector<NodePack> loadNodePacks(const std::string& folder, const std::set<std::string>& userDisabled)
{
    std::vector<NodePack> out;
    std::set<std::string> disabled = userDisabled;  // and the packs of plugins turned off (batch 23)
    for (const PluginNodePack& pp : pluginPacks())
        if (!pp.enabled) disabled.insert(pp.name);
    hidden().clear();
    auto readPack = [&](const std::string& name, const fs::path& dir) {
        NodePack pack;
        pack.name = name;
        pack.folder = dir.string();
        pack.enabled = !disabled.count(name);
        std::vector<fs::path> files;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(dir, ec))
            if (e.is_regular_file() && e.path().extension() == kKindFileExtension) files.push_back(e.path());
        std::sort(files.begin(), files.end());
        for (const fs::path& f : files) {
            ScriptSpec spec;
            std::string why;
            const std::string text = readFile(f);
            if (isAssetFile(text)) {  // batch 23: a saved subnet (Subnet.h)
                SubnetAsset asset;
                if (!readAssetFile(text, asset, &why)) {
                    pack.problems.push_back(f.filename().string() + ": " + why);
                    continue;
                }
                const std::string key = "user:" + name + "/" + f.stem().string();
                registerKind(makeAssetKind(key, asset));
                descriptions()[key] = asset.description;
                pack.kinds.push_back(key);
                if (!pack.enabled) hidden().insert(key);
                continue;
            }
            if (!readKindFile(text, spec, &why)) {
                pack.problems.push_back(f.filename().string() + ": " + why);
                continue;
            }
            const std::string key = "user:" + name + "/" + f.stem().string();
            registerKind(makeUserKind(key, spec));
            pack.kinds.push_back(key);
            if (!pack.enabled) hidden().insert(key);
        }
        // Card 40D: a sub-folder that holds only a native library is listed by the native pack itself.
        if (pack.kinds.empty() && pack.problems.empty() && name != kMyNodesPack) {
            std::error_code ec2;
            for (const auto& e : fs::directory_iterator(dir, ec2))
                if (e.is_regular_file() && isNativeLibraryFile(e.path().string())) return;
        }
        out.push_back(std::move(pack));
    };
    std::error_code ec;
    if (fs::is_directory(folder, ec)) {
        readPack(kMyNodesPack, folder);
        std::vector<fs::path> dirs;
        for (const auto& e : fs::directory_iterator(folder, ec))
            if (e.is_directory()) dirs.push_back(e.path());
        std::sort(dirs.begin(), dirs.end());
        for (const fs::path& d : dirs) readPack(d.filename().string(), d);
    } else {
        NodePack pack;
        pack.name = kMyNodesPack;
        pack.folder = folder;
        pack.enabled = !disabled.count(kMyNodesPack);
        out.push_back(pack);
    }
    for (const PluginNodePack& pp : pluginPacks())
        if (fs::is_directory(pp.folder, ec)) readPack(pp.name, pp.folder);
    // Card 40D: native packs (NativePacks.h), built-in ones and the user's; one that failed is listed with its reason.
    for (const NativePackStatus& n : loadNativePacks(folder)) {
        NodePack pack;
        pack.name = n.name;
        pack.folder = n.file;
        pack.enabled = !disabled.count(n.name);
        pack.kinds = n.kinds;
        if (!n.error.empty()) pack.problems.push_back(fs::path(n.file).filename().string() + ": " + n.error);
        for (const std::string& k : n.kinds)
            if (!pack.enabled) hidden().insert(k);
        out.push_back(std::move(pack));
    }
    packs() = out;
    return out;
}

const std::vector<NodePack>& nodePacks() { return packs(); }

bool kindHidden(const std::string& key) { return hidden().count(key) > 0; }

std::string userKindDescription(const std::string& key)
{
    const auto it = descriptions().find(key);
    if (it == descriptions().end() && key.rfind("native:", 0) == 0) return nativeKindDescription(key);  // card 40D
    return it == descriptions().end() ? std::string() : it->second;
}

bool kindPrivate(const std::string& key)
{
    // batch 24 card L: an Evaluate node's own kind (its variables) too
    return key.rfind("script:", 0) == 0 || key.rfind("subnet:", 0) == 0 || key.rfind("maths.evaluate:", 0) == 0 ||
           key.rfind("loop:", 0) == 0 || key.rfind("script.js:", 0) == 0 ||  // card 38A
           key.rfind("foreach:", 0) == 0 || key.rfind("branch:", 0) == 0 ||  // card 43C
           key.rfind("cache:", 0) == 0 ||                                       // card 44B
           (key.rfind("user:", 0) == 0 && key.find("@v") != std::string::npos);  // card 44F: a saved node's earlier version
}

}  // namespace dn::nodes
