// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43B (docs/commands/nodes_code.md): the per-element code language. Read in one pass (lexer, then a recursive
// descent that checks types and writes bytecode as it goes), run by a small stack machine, element by element, on all
// cores. Our own design; the grammar of expressions is the Expression node's (Expression.cpp) so its expressions mean
// the same here.
#include "core/nodes/ElementCode.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>

#include "core/Interrupt.h"
#include "core/nodes/AttrOps.h"

namespace dn::nodes::code {

using namespace dn::nodes::attr;

double hash01(long long seed, size_t i, unsigned k)
{
    unsigned long long z = (unsigned long long)seed * 0x9E3779B97F4A7C15ull + i * 0xBF58476D1CE4E5B9ull + k * 0x94D049BB133111EBull + 0x2545F4914F6CDD1Dull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return double(z >> 11) * (1.0 / 9007199254740992.0);
}

namespace {

constexpr double kPi = 3.141592653589793238462643;

// ================================================================ tokens

enum class T { Num, Name, At, Sym, Newline, End };
struct Tok {
    T t = T::End;
    std::string s;  // a name or a symbol
    double v = 0;
    int line = 1, col = 1;
};

struct CompileError {
    std::string msg;
    int line, col;
};

std::vector<Tok> lex(const std::string& src, bool legacy)
{
    std::vector<Tok> out;
    int line = 1, col = 1, depth = 0;
    size_t i = 0;
    auto adv = [&](size_t n = 1) {
        for (size_t k = 0; k < n && i < src.size(); ++k, ++i) {
            if (src[i] == '\n') ++line, col = 1;
            else ++col;
        }
    };
    static const char* two[] = {"..", "<=", ">=", "==", "!=", "&&", "||", "+=", "-=", "*=", "/=", "//"};
    while (i < src.size()) {
        const char c = src[i];
        const int l = line, cc = col;
        if (c == '\n') {
            if (!legacy && depth == 0) out.push_back({T::Newline, "\n", 0, l, cc});
            adv();
            continue;
        }
        if (std::isspace((unsigned char)c)) {
            adv();
            continue;
        }
        if (!legacy && (c == '#' || (c == '/' && i + 1 < src.size() && src[i + 1] == '/'))) {
            while (i < src.size() && src[i] != '\n') adv();
            continue;
        }
        if (std::isdigit((unsigned char)c) || (c == '.' && i + 1 < src.size() && std::isdigit((unsigned char)src[i + 1]))) {
            size_t j = i;
            while (j < src.size() && std::isdigit((unsigned char)src[j])) ++j;
            if (j < src.size() && src[j] == '.' && !(j + 1 < src.size() && src[j + 1] == '.')) {
                ++j;
                while (j < src.size() && std::isdigit((unsigned char)src[j])) ++j;
            }
            if (j < src.size() && (src[j] == 'e' || src[j] == 'E')) {
                size_t k = j + 1;
                if (k < src.size() && (src[k] == '+' || src[k] == '-')) ++k;
                if (k < src.size() && std::isdigit((unsigned char)src[k])) {
                    while (k < src.size() && std::isdigit((unsigned char)src[k])) ++k;
                    j = k;
                }
            }
            Tok t{T::Num, src.substr(i, j - i), 0, l, cc};
            t.v = std::strtod(t.s.c_str(), nullptr);
            out.push_back(t);
            adv(j - i);
            continue;
        }
        if (std::isalpha((unsigned char)c) || c == '_') {
            size_t j = i;
            while (j < src.size() && (std::isalnum((unsigned char)src[j]) || src[j] == '_')) ++j;
            out.push_back({T::Name, src.substr(i, j - i), 0, l, cc});
            adv(j - i);
            continue;
        }
        if (c == '@') {
            out.push_back({T::At, "@", 0, l, cc});
            adv();
            continue;
        }
        std::string s(1, c);
        for (const char* w : two)
            if (src.compare(i, 2, w) == 0) s = w;
        if (s == "(" || s == "[") ++depth;
        if ((s == ")" || s == "]") && depth > 0) --depth;
        static const std::string single = "+-*/%^(){}[],.=<>!:;";
        if (s.size() == 1 && single.find(c) == std::string::npos)
            throw CompileError{std::string("unexpected '") + c + "'", l, cc};
        out.push_back({T::Sym, s, 0, l, cc});
        adv(s.size());
    }
    out.push_back({T::End, "", 0, line, col});
    return out;
}

// ================================================================ bytecode

enum Op : unsigned char {
    PUSH, POPN, LOADL, LOADL3, STOREL, STOREL3,
    ELI, ELN, POS, POS3, NRM, NRM3, PARAM,
    ATTR, ATTR3, ATTRI, ATTRI3, SET, SET3, SETI, SETI3,
    ADD, SUB, MUL, DIV, MOD, POW, NEG,
    VADD, VSUB, VNEG, VMUL, VDIV, VSMUL, SVMUL, VSDIV, VSETC, COMP, SPLAT,
    LT, LE, GT, GE, EQ, NE, AND, OR, NOT,
    JMP, JZ, LOOP,
    F1, F2, MINN, MAXN, CLAMP, FIT, SMOOTH, LERP, LERP3,
    DOT, CROSS, LEN, NORMALIZE, DIST,
    RAND1, RAND2, NOISE,
    CNT, BB, NBCOUNT,
    SETBEGIN, SETNEXT, SETPOP,
    REMOVE, ADDPOINT, ADDFACE,
    NEAR2, NEAR2V, CNT2,  // card 44C: the second geometry
    OUT, END
};

struct Ins {
    Op op;
    int a = 0, b = 0;
    double c = 0;
    int line = 0;
};

enum class Ty { Num, Vec, Void };
const char* tyWord(Ty t) { return t == Ty::Num ? "a number" : t == Ty::Vec ? "a vector" : "nothing"; }
int width(Ty t) { return t == Ty::Vec ? 3 : t == Ty::Num ? 1 : 0; }

enum class BindKind { Column, P, N };
struct Bind {
    std::string name;
    BindKind kind = BindKind::Column;
    Domain dom = Domain::Point;
    AType type = AType::Number;
    ColumnPtr in;  // null: made by the program
    bool written = false, pendingRead = false;
    bool other = false;  // card 44C: the second geometry's (read only; name kept as "@name" so it is apart from ours)
    int line = 0, col = 0;
};

enum SetKind { SetRange, SetNeighbours, SetPoints, SetFaces, SetNear, SetNear2 };
enum CntKind { CntPoints, CntFaces, CntEdges, CntCorners };

using F1Fn = double (*)(double);
const std::vector<std::pair<std::string, F1Fn>>& oneArg()
{
    static const std::vector<std::pair<std::string, F1Fn>> f = {
        {"sin", [](double x) { return std::sin(x); }},     {"cos", [](double x) { return std::cos(x); }},
        {"tan", [](double x) { return std::tan(x); }},     {"asin", [](double x) { return std::asin(x); }},
        {"acos", [](double x) { return std::acos(x); }},   {"atan", [](double x) { return std::atan(x); }},
        {"sqrt", [](double x) { return std::sqrt(x); }},   {"abs", [](double x) { return std::abs(x); }},
        {"floor", [](double x) { return std::floor(x); }}, {"ceil", [](double x) { return std::ceil(x); }},
        {"round", [](double x) { return std::round(x); }}, {"log", [](double x) { return std::log(x); }},
        {"log10", [](double x) { return std::log10(x); }}, {"exp", [](double x) { return std::exp(x); }},
        {"rad", [](double x) { return x * kPi / 180.0; }}, {"deg", [](double x) { return x * 180.0 / kPi; }},
        {"sign", [](double x) { return double((x > 0) - (x < 0)); }},
        {"fract", [](double x) { return x - std::floor(x); }},
    };
    return f;
}
using F2Fn = double (*)(double, double);
const std::vector<std::pair<std::string, F2Fn>>& twoArg()
{
    static const std::vector<std::pair<std::string, F2Fn>> f = {
        {"atan2", [](double a, double b) { return std::atan2(a, b); }},
        {"pow", [](double a, double b) { return std::pow(a, b); }},
        {"mod", [](double a, double b) { const double r = std::fmod(a, b); return r != 0 && ((r < 0) != (b < 0)) ? r + b : r; }},
        {"step", [](double e, double x) { return x >= e ? 1.0 : 0.0; }},
    };
    return f;
}

// What a program is: its code, and what it needs from the geometry.
struct Program {
    std::vector<Ins> code;
    std::vector<Bind> binds;
    int locals = 0, stack = 0;
    bool legacy = false;
    bool needNormals = false, needNeighbours = false, needPoints = false, needFaces = false, needNear = false, needPointNormals = false;
    bool removes = false, addsPoints = false, addsFaces = false, movesPoints = false;
    unsigned need2 = 0;  // card 44C: the second geometry's domains looked up by nearest (bit per Domain)
    bool needOther = false;
};

// ================================================================ the compiler

struct Schema {
    const Attributes* attrs = nullptr;
    Domain domain = Domain::Point;
    const Attributes* attrs2 = nullptr;  // card 44C: the second geometry's (when there is one)
    bool hasOther = false;
};

class Compiler {
public:
    Compiler(const std::string& src, const Schema& s, bool legacy) : m_s(s), m_legacy(legacy)
    {
        m_p.legacy = legacy;
        m_t = lex(src, legacy);
    }

    Program compile()
    {
        if (m_legacy) {
            if (peek().t == T::End) fail("an expression ends too early");
            const Ty t = expr();
            if (t != Ty::Num) fail("the expression gives " + std::string(tyWord(t)) + ", not a number");
            if (peek().t != T::End) fail("unexpected text");
            emit(OUT);
            pop(1);
        } else {
            statements(false);
            if (peek().t != T::End) fail("unexpected '" + peek().s + "'");
        }
        emit(END);
        for (const Bind& b : m_p.binds)
            if (b.pendingRead && !b.written)
                throw CompileError{"there is no attribute @" + b.name + " on this geometry" + known(), b.line, b.col};
        m_p.stack = m_max + 8;
        return std::move(m_p);
    }

private:
    const Schema& m_s;
    bool m_legacy;
    std::vector<Tok> m_t;
    size_t m_i = 0;
    Program m_p;
    int m_depth = 0, m_max = 0, m_rand = 0;
    struct Local {
        int slot;
        Ty ty;
    };
    std::map<std::string, Local> m_locals;
    struct Loop {
        std::vector<size_t> breaks, continues;
    };
    std::vector<Loop> m_loops;

    const Tok& peek(int k = 0) const { return m_t[std::min(m_i + size_t(k), m_t.size() - 1)]; }
    const Tok& next() { return m_t[std::min(m_i++, m_t.size() - 1)]; }
    [[noreturn]] void fail(const std::string& m) const { throw CompileError{m, peek().line, peek().col}; }
    [[noreturn]] void failAt(const Tok& t, const std::string& m) const { throw CompileError{m, t.line, t.col}; }
    bool isSym(const char* s, int k = 0) const { return peek(k).t == T::Sym && peek(k).s == s; }
    bool isWord(const char* s, int k = 0) const { return peek(k).t == T::Name && peek(k).s == s; }
    bool eatSym(const char* s)
    {
        if (!isSym(s)) return false;
        ++m_i;
        return true;
    }
    bool eatWord(const char* s)
    {
        if (!isWord(s)) return false;
        ++m_i;
        return true;
    }
    void expectSym(const char* s, const char* what = nullptr)
    {
        if (!eatSym(s)) fail(what ? what : (std::string("a '") + s + "' is missing"));
    }

    size_t emit(Op op, int a = 0, int b = 0, double c = 0)
    {
        const int line = m_i > 0 ? m_t[std::min(m_i - 1, m_t.size() - 1)].line : 1;
        m_p.code.push_back({op, a, b, c, line});
        return m_p.code.size() - 1;
    }
    void push(int n)
    {
        m_depth += n;
        m_max = std::max(m_max, m_depth);
    }
    void pop(int n) { m_depth -= n; }
    size_t here() const { return m_p.code.size(); }
    void patch(size_t at) { m_p.code[at].a = int(here()); }

    std::string known() const
    {
        std::string s;
        if (m_s.attrs)
            for (const ColumnPtr& c : m_s.attrs->columns)
                if (c->type != AType::Text) s += (s.empty() ? "" : ", ") + std::string("@") + c->name + " (" + domainWord(c->domain) + ")";
        return s.empty() ? " (it carries none yet; writing @name = ... makes one)" : " (it has " + s + ")";
    }

    // ---- attributes
    int bindOf(const std::string& name) const
    {
        for (size_t k = 0; k < m_p.binds.size(); ++k)
            if (m_p.binds[k].name == name) return int(k);
        return -1;
    }
    static Ty tyOf(AType t) { return t == AType::Vector || t == AType::Colour ? Ty::Vec : Ty::Num; }

    struct Notes {
        std::optional<AType> type;
        std::optional<Domain> dom;
    };
    Notes notes()
    {
        Notes n;
        while (isSym(":") && peek(1).t == T::Name) {
            ++m_i;
            const Tok& w = next();
            if (auto d = w.s == "point" || w.s == "points" || !readType(w.s) ? readDomain(w.s) : std::nullopt) n.dom = *d;  // "point" is the domain here
            else if (auto t = readType(w.s)) n.type = *t;
            else failAt(w, "\"" + w.s + "\" is neither a type (number, integer, vector, colour, group) nor a domain (point, face, corner, edge, whole)");
        }
        return n;
    }

    // The attribute @name for reading (made pending when unknown: a later write may make it).
    int readBind(const Tok& at, const std::string& name, const Notes& n)
    {
        if (name == "P" || name == "N") {
            const int k = bindOf(name);
            if (k >= 0) return k;
            Bind b;
            b.name = name;
            b.kind = name == "P" ? BindKind::P : BindKind::N;
            b.type = AType::Vector;
            b.dom = Domain::Point;
            m_p.binds.push_back(b);
            return int(m_p.binds.size() - 1);
        }
        int k = bindOf(name);
        if (k >= 0) return k;
        Bind b;
        b.name = name;
        b.line = at.line, b.col = at.col;
        if (const Column* c = m_s.attrs ? m_s.attrs->find(name) : nullptr) {
            if (c->type == AType::Text)
                failAt(at, "@" + name + " is a text attribute: the code reads numbers, integers, vectors, colours and groups (the Python variant reads text)");
            b.in = m_s.attrs->findPtr(name);
            b.dom = c->domain;
            b.type = c->type;
        } else {
            b.pendingRead = true;
            b.type = n.type.value_or(AType::Number);
            b.dom = n.dom.value_or(m_s.domain == Domain::Detail ? Domain::Detail : m_s.domain);
        }
        m_p.binds.push_back(b);
        return int(m_p.binds.size() - 1);
    }

    // Card 44C: @@name, the second geometry's attribute (read only).
    int otherBind(const Tok& at, const std::string& name)
    {
        if (!m_s.hasOther)
            failAt(at, "@@" + name + " reads the second geometry (the node's Other input), and nothing is connected there");
        const std::string key = "@" + name;
        if (const int k = bindOf(key); k >= 0) return k;
        Bind b;
        b.name = key;
        b.other = true;
        b.line = at.line, b.col = at.col;
        if (name == "P" || name == "N") {
            b.kind = name == "P" ? BindKind::P : BindKind::N;
            b.type = AType::Vector;
            b.dom = Domain::Point;
        } else {
            const Column* c = m_s.attrs2 ? m_s.attrs2->find(name) : nullptr;
            if (!c) {
                std::string have;
                if (m_s.attrs2)
                    for (const ColumnPtr& o : m_s.attrs2->columns)
                        if (o->type != AType::Text) have += (have.empty() ? "" : ", ") + std::string("@@") + o->name + " (" + domainWord(o->domain) + ")";
                failAt(at, "the second geometry has no attribute @@" + name +
                               (have.empty() ? std::string(" (it carries none; @@P[j] and @@N[j] read its points)") : " (it has " + have + ")"));
            }
            if (c->type == AType::Text) failAt(at, "@@" + name + " is a text attribute: the code reads numbers, integers, vectors, colours and groups");
            b.in = m_s.attrs2->findPtr(name);
            b.dom = c->domain;
            b.type = c->type;
        }
        m_p.binds.push_back(b);
        m_p.needOther = true;
        return int(m_p.binds.size() - 1);
    }

    // The attribute @name for writing a value of type `t` (null: decided by the notes, else a number).
    int writeBind(const Tok& at, const std::string& name, const Notes& n, std::optional<Ty> t, bool indexed)
    {
        const bool whole = m_s.domain == Domain::Detail;
        if (name == "N") failAt(at, "@N (the normal) is read only");
        if (name == "P") {
            if (!whole && m_s.domain != Domain::Point) failAt(at, "@P (where a point is) is written only by code run on points (or on the whole, as @P[j])");
            if (indexed && !whole) failAt(at, "code run on each point writes only its own point: @P = ..., not @P[j]");
            if (!indexed && whole) failAt(at, "code run on the whole moves a point by its number: @P[j] = ...");
            if (t && *t != Ty::Vec) failAt(at, "@P takes a vector (vec(x, y, z)), not a number");
            const int k = readBind(at, "P", {});
            m_p.binds[size_t(k)].written = true;
            m_p.movesPoints = true;
            return k;
        }
        int k = bindOf(name);
        if (k < 0) {
            Bind b;
            b.name = name;
            b.line = at.line, b.col = at.col;
            if (const Column* c = m_s.attrs ? m_s.attrs->find(name) : nullptr) {
                if (c->type == AType::Text) failAt(at, "@" + name + " is a text attribute: the code writes numbers, integers, vectors, colours and groups");
                b.in = m_s.attrs->findPtr(name);
                b.dom = c->domain;
                b.type = c->type;
                if (n.type && *n.type != c->type && tyOf(*n.type) != tyOf(c->type))
                    failAt(at, "@" + name + " is already " + typeWord(c->type) + " on this geometry");
            } else {
                b.type = n.type ? *n.type : (t && *t == Ty::Vec ? AType::Vector : AType::Number);
                b.dom = n.dom ? *n.dom : (indexed ? Domain::Point : m_s.domain);
                if (b.type == AType::Text) failAt(at, "the code cannot make text attributes");
            }
            m_p.binds.push_back(b);
            k = int(m_p.binds.size() - 1);
        }
        Bind& b = m_p.binds[size_t(k)];
        if (b.kind != BindKind::Column) failAt(at, "@" + name + " cannot be written");
        if (b.pendingRead && !b.written && !b.in) {  // read before: typed then as a number unless noted
            if (n.type) b.type = *n.type;
            else if (t && *t == Ty::Vec && b.type == AType::Number) b.type = AType::Vector;
            if (n.dom) b.dom = *n.dom;
        }
        if (t && *t != Ty::Void && *t != tyOf(b.type))
            failAt(at, "@" + name + " is " + typeWord(b.type) + " (" + tyWord(tyOf(b.type)) + "), and this gives " + tyWord(*t));
        if (!whole) {
            if (indexed) failAt(at, "code run on each " + std::string(domainWord(m_s.domain)) + " writes only that element's values (@" + name +
                                        " = ...); writing @" + name + "[j] would depend on the order elements run (write it from code run on the whole)");
            if (b.dom != m_s.domain)
                failAt(at, "@" + name + " is on the " + domainWord(b.dom) + " elements and this code runs on each " + domainWord(m_s.domain) +
                               (b.dom == Domain::Detail ? " (the whole is written from code run on the whole)" : " (choose that domain on the node, or another name)"));
        } else {
            if (!indexed && b.dom != Domain::Detail)
                failAt(at, "@" + name + " is on the " + std::string(domainWord(b.dom)) + " elements: code run on the whole writes it by number, @" + name + "[j] = ...");
            if (indexed && b.dom == Domain::Detail) failAt(at, "@" + name + " is on the whole: write it without [j]");
        }
        b.written = true;
        return k;
    }

    void emitRead(int k, bool indexed, const Tok& at)
    {
        const Bind& b = m_p.binds[size_t(k)];
        const Ty t = b.kind == BindKind::Column ? tyOf(b.type) : Ty::Vec;
        if (!indexed && b.kind == BindKind::Column && b.dom != Domain::Detail && b.dom != m_s.domain) {
            if (m_s.domain == Domain::Detail)
                failAt(at, "@" + b.name + " is on the " + std::string(domainWord(b.dom)) + " elements: code run on the whole reads it by number, @" + b.name + "[j]");
            failAt(at, "@" + b.name + " is on the " + std::string(domainWord(b.dom)) + " elements and this code runs on each " + domainWord(m_s.domain) +
                           ": read one by its number, @" + b.name + "[j] (for j in points ... gives the numbers)");
        }
        if (b.kind == BindKind::P && !indexed) {
            emit(POS3);
        } else if (b.kind == BindKind::N && !indexed) {
            m_p.needNormals = true;
            emit(NRM3);
        } else {
            if (b.kind == BindKind::N) m_p.needPointNormals = true;
            emit(indexed ? (t == Ty::Vec ? ATTRI3 : ATTRI) : (t == Ty::Vec ? ATTR3 : ATTR), k);
        }
        if (indexed) pop(1);
        push(width(t));
    }

    // ---- expressions (the Expression node's grammar: or, and, not, one comparison, + -, * / %, unary, ^, primary)
    Ty expr() { return orExpr(); }
    Ty needNum(Ty t, const Tok& at, const char* what)
    {
        if (t != Ty::Num) failAt(at, std::string(what) + " takes numbers, not " + tyWord(t));
        return t;
    }
    Ty orExpr()
    {
        Ty t = andExpr();
        while (isWord("or") || isSym("||")) {
            const Tok& o = next();
            needNum(t, o, "or");
            needNum(andExpr(), o, "or");
            emit(OR), pop(1);
        }
        return t;
    }
    Ty andExpr()
    {
        Ty t = notExpr();
        while (isWord("and") || isSym("&&")) {
            const Tok& o = next();
            needNum(t, o, "and");
            needNum(notExpr(), o, "and");
            emit(AND), pop(1);
        }
        return t;
    }
    Ty notExpr()
    {
        if (isWord("not") || (isSym("!") && !isSym("!=", 0))) {
            const Tok& o = next();
            needNum(notExpr(), o, "not");
            emit(NOT);
            return Ty::Num;
        }
        return compare();
    }
    Ty compare()
    {
        Ty t = add();
        static const std::pair<const char*, Op> ops[] = {{"<=", LE}, {">=", GE}, {"==", EQ}, {"!=", NE}, {"<", LT}, {">", GT}};
        for (const auto& [s, op] : ops)
            if (isSym(s)) {
                const Tok& o = next();
                needNum(t, o, "a comparison");
                needNum(add(), o, "a comparison");
                emit(op), pop(1);
                return Ty::Num;
            }
        return t;
    }
    Ty add()
    {
        Ty t = mul();
        while (isSym("+") || isSym("-")) {
            const Tok& o = next();
            const Ty r = mul();
            const bool plus = o.s == "+";
            if (t == Ty::Num && r == Ty::Num) emit(plus ? ADD : SUB), pop(1);
            else if (t == Ty::Vec && r == Ty::Vec) emit(plus ? VADD : VSUB), pop(3);
            else failAt(o, std::string("cannot ") + (plus ? "add " : "take ") + tyWord(r) + (plus ? " to " : " from ") + tyWord(t));
        }
        return t;
    }
    Ty mul()
    {
        Ty t = unary();
        while (isSym("*") || isSym("/") || isSym("%")) {
            const Tok& o = next();
            const Ty r = unary();
            if (t == Ty::Void || r == Ty::Void) failAt(o, "this function gives nothing to work with");
            if (o.s == "%") {
                if (t != Ty::Num || r != Ty::Num) failAt(o, "% takes numbers");
                emit(MOD), pop(1);
            } else if (o.s == "*") {
                if (t == Ty::Num && r == Ty::Num) emit(MUL), pop(1);
                else if (t == Ty::Vec && r == Ty::Num) emit(VSMUL), pop(1);
                else if (t == Ty::Num && r == Ty::Vec) emit(SVMUL), pop(1), t = Ty::Vec;
                else emit(VMUL), pop(3);
            } else {
                if (t == Ty::Num && r == Ty::Num) emit(DIV), pop(1);
                else if (t == Ty::Vec && r == Ty::Num) emit(VSDIV), pop(1);
                else if (t == Ty::Vec && r == Ty::Vec) emit(VDIV), pop(3);
                else failAt(o, "cannot divide a number by a vector");
            }
        }
        return t;
    }
    Ty unary()
    {
        if (isSym("-")) {
            const Tok& o = next();
            const Ty t = unary();
            if (t == Ty::Void) failAt(o, "this function gives nothing to work with");
            emit(t == Ty::Vec ? VNEG : NEG);
            return t;
        }
        if (eatSym("+")) return unary();
        return power();
    }
    Ty power()
    {
        Ty t = postfix();
        if (isSym("^")) {
            const Tok& o = next();
            needNum(t, o, "^");
            needNum(unary(), o, "^");  // right to left: 2^3^2 = 2^9
            emit(POW), pop(1);
        }
        return t;
    }
    int component(const Tok& w)
    {
        if (w.s == "x" || w.s == "r") return 0;
        if (w.s == "y" || w.s == "g") return 1;
        if (w.s == "z" || w.s == "b") return 2;
        failAt(w, "a vector's parts are .x, .y and .z (or .r, .g, .b), not ." + w.s);
    }
    Ty postfix()
    {
        Ty t = primary();
        while (!m_legacy && isSym(".") && peek(1).t == T::Name) {
            ++m_i;
            const Tok& w = next();
            if (t != Ty::Vec) failAt(w, "." + w.s + " takes a vector's part; this is " + std::string(tyWord(t)));
            emit(COMP, component(w)), pop(3), push(1);
            t = Ty::Num;
        }
        return t;
    }

    Ty variable(const Tok& w)
    {
        const std::string& name = w.s;
        if (m_legacy) {
            // As card 43A's expressions: the domain's (and the whole's) attributes by name first, a vector's parts as
            // name_x ...; then i, n, x y z, nx ny nz; then the constants.
            if (m_s.attrs) {
                for (const ColumnPtr& c : m_s.attrs->columns) {
                    if (c->domain != m_s.domain && c->domain != Domain::Detail) continue;
                    if (c->type == AType::Vector) {
                        for (int q = 0; q < 3; ++q)
                            if (name == c->name + "_" + "xyz"[q]) {
                                const int k = legacyBind(c);
                                emit(ATTR3, k), push(3);
                                emit(COMP, q), pop(3), push(1);
                                return Ty::Num;
                            }
                    } else if (c->type != AType::Text && name == c->name) {
                        const int k = legacyBind(c);
                        emit(ATTR, k, 1), push(1);  // b = 1: as a plain number (a colour's grey level)
                        return Ty::Num;
                    }
                }
            }
        } else if (const auto it = m_locals.find(name); it != m_locals.end()) {
            emit(it->second.ty == Ty::Vec ? LOADL3 : LOADL, it->second.slot), push(width(it->second.ty));
            return it->second.ty;
        }
        if (name == "i") return emit(ELI), push(1), Ty::Num;
        if (name == "n") return emit(ELN), push(1), Ty::Num;
        if (name == "x" || name == "y" || name == "z") return emit(POS, name[0] - 'x'), push(1), Ty::Num;
        if (name == "nx" || name == "ny" || name == "nz") return m_p.needNormals = true, emit(NRM, name[1] - 'x'), push(1), Ty::Num;
        if (!m_legacy) {
            if (name == "P") return emit(POS3), push(3), Ty::Vec;
            if (name == "N") return m_p.needNormals = true, emit(NRM3), push(3), Ty::Vec;
            if (name == "A" || name == "B" || name == "C") return emit(PARAM, name[0] - 'A'), push(1), Ty::Num;
        }
        if (name == "pi") return emit(PUSH, 0, 0, kPi), push(1), Ty::Num;
        if (name == "e" || name == "euler") return emit(PUSH, 0, 0, 2.718281828459045235360287), push(1), Ty::Num;
        failAt(w, "unknown name " + name);
    }
    int legacyBind(const ColumnPtr& c)
    {
        int k = bindOf(c->name);
        if (k >= 0) return k;
        Bind b;
        b.name = c->name;
        b.in = c;
        b.dom = c->domain;
        b.type = c->type;
        m_p.binds.push_back(b);
        return int(m_p.binds.size() - 1);
    }

    std::vector<Ty> args(const Tok& fn)
    {
        std::vector<Ty> a;
        if (!isSym(")"))
            while (true) {
                a.push_back(expr());
                if (a.back() == Ty::Void) failAt(fn, "a function that gives nothing cannot be an argument of " + fn.s);
                if (eatSym(",")) continue;
                break;
            }
        expectSym(")");
        return a;
    }
    [[noreturn]] void badArgs(const Tok& fn, const char* form) { failAt(fn, fn.s + " is written " + form); }
    static bool all(const std::vector<Ty>& a, std::initializer_list<Ty> want)
    {
        if (a.size() != want.size()) return false;
        size_t k = 0;
        for (Ty w : want)
            if (a[k++] != w) return false;
        return true;
    }

    Ty call(const Tok& fn)
    {
        const std::string& f = fn.s;
        if (f == "if") {  // if(c, a, b): only the branch taken is worked out (the values are the same)
            needNum(expr(), fn, "if's condition");
            expectSym(",", "if is written if(condition, then, else)");
            const size_t jz = emit(JZ);
            pop(1);
            const int base = m_depth;
            const Ty a = expr();
            expectSym(",", "if is written if(condition, then, else)");
            const size_t jmp = emit(JMP);
            patch(jz);
            m_depth = base;
            const Ty b = expr();
            if (a != b) failAt(fn, "if's two values must be alike (both numbers or both vectors)");
            if (a == Ty::Void) failAt(fn, "if's values must be numbers or vectors");
            expectSym(")", "if is written if(condition, then, else)");
            patch(jmp);
            return a;
        }
        if (f == "near" || f == "near2" || f == "neighbours" || f == "neighbors" || f == "points" || f == "faces")
            failAt(fn, f + "(...) is used in a loop: for j in " + f + (f == "near" ? "(radius) { ... }" : " { ... }"));
        const std::vector<Ty> a = args(fn);
        for (size_t k = 0; k < oneArg().size(); ++k)
            if (oneArg()[k].first == f) {
                if (!all(a, {Ty::Num})) badArgs(fn, (f + "(number)").c_str());
                emit(F1, int(k));
                return Ty::Num;
            }
        for (size_t k = 0; k < twoArg().size(); ++k)
            if (twoArg()[k].first == f) {
                if (!all(a, {Ty::Num, Ty::Num})) badArgs(fn, (f + "(number, number)").c_str());
                emit(F2, int(k)), pop(1);
                return Ty::Num;
            }
        if (f == "min" || f == "max") {
            if (a.empty()) failAt(fn, f + " needs at least one value");
            for (Ty t : a) needNum(t, fn, f.c_str());
            emit(f == "min" ? MINN : MAXN, int(a.size())), pop(int(a.size()) - 1);
            return Ty::Num;
        }
        if (m_legacy) failAt(fn, "unknown function " + f);
        if (f == "clamp") {
            if (!all(a, {Ty::Num, Ty::Num, Ty::Num})) badArgs(fn, "clamp(value, low, high)");
            return emit(CLAMP), pop(2), Ty::Num;
        }
        if (f == "fit") {
            if (!all(a, {Ty::Num, Ty::Num, Ty::Num, Ty::Num, Ty::Num})) badArgs(fn, "fit(value, from low, from high, to low, to high)");
            return emit(FIT), pop(4), Ty::Num;
        }
        if (f == "smoothstep") {
            if (!all(a, {Ty::Num, Ty::Num, Ty::Num})) badArgs(fn, "smoothstep(low, high, value)");
            return emit(SMOOTH), pop(2), Ty::Num;
        }
        if (f == "lerp" || f == "mix") {
            if (all(a, {Ty::Num, Ty::Num, Ty::Num})) return emit(LERP), pop(2), Ty::Num;
            if (all(a, {Ty::Vec, Ty::Vec, Ty::Num})) return emit(LERP3), pop(4), Ty::Vec;
            badArgs(fn, "lerp(a, b, t) (a and b both numbers or both vectors)");
        }
        if (f == "vec" || f == "vector") {
            if (all(a, {Ty::Num, Ty::Num, Ty::Num})) return Ty::Vec;
            if (all(a, {Ty::Num})) return emit(SPLAT), push(2), Ty::Vec;
            if (all(a, {Ty::Vec})) return Ty::Vec;
            badArgs(fn, "vec(x, y, z) or vec(v)");
        }
        if (f == "dot") {
            if (!all(a, {Ty::Vec, Ty::Vec})) badArgs(fn, "dot(vector, vector)");
            return emit(DOT), pop(5), Ty::Num;
        }
        if (f == "cross") {
            if (!all(a, {Ty::Vec, Ty::Vec})) badArgs(fn, "cross(vector, vector)");
            return emit(CROSS), pop(3), Ty::Vec;
        }
        if (f == "length") {
            if (!all(a, {Ty::Vec})) badArgs(fn, "length(vector)");
            return emit(LEN), pop(2), Ty::Num;
        }
        if (f == "normalize" || f == "normalise" || f == "unit") {
            if (!all(a, {Ty::Vec})) badArgs(fn, (f + "(vector)").c_str());
            return emit(NORMALIZE), Ty::Vec;
        }
        if (f == "distance") {
            if (!all(a, {Ty::Vec, Ty::Vec})) badArgs(fn, "distance(vector, vector)");
            return emit(DIST), pop(5), Ty::Num;
        }
        if (f == "rand" || f == "random") {
            if (all(a, {Ty::Num})) return emit(RAND1, m_rand++), Ty::Num;
            if (all(a, {Ty::Num, Ty::Num})) return emit(RAND2), pop(1), Ty::Num;
            badArgs(fn, "rand(seed) (one for this element) or rand(a, b) (the same on every element)");
        }
        if (f == "noise") {
            if (all(a, {Ty::Vec}) || all(a, {Ty::Num, Ty::Num, Ty::Num})) return emit(NOISE), pop(2), Ty::Num;
            badArgs(fn, "noise(point) or noise(x, y, z)");
        }
        if (f == "npoints" || f == "nfaces" || f == "nedges" || f == "ncorners") {
            if (!a.empty()) badArgs(fn, (f + "()").c_str());
            return emit(CNT, f == "npoints" ? CntPoints : f == "nfaces" ? CntFaces : f == "nedges" ? CntEdges : CntCorners), push(1), Ty::Num;
        }
        if (f == "bbmin" || f == "bbmax" || f == "centre" || f == "center") {
            if (!a.empty()) badArgs(fn, (f + "()").c_str());
            return emit(BB, f == "bbmin" ? 0 : f == "bbmax" ? 1 : 2), push(3), Ty::Vec;
        }
        if (f == "neighbourcount" || f == "neighborcount") {
            if (!a.empty()) badArgs(fn, (f + "()").c_str());
            m_p.needNeighbours = true;
            return emit(NBCOUNT), push(1), Ty::Num;
        }
        if (f == "nearest2") {  // card 44C: the second geometry's point nearest this element (or a position)
            if (!m_s.hasOther) failAt(fn, "nearest2() looks in the second geometry (the node's Other input), and nothing is connected there");
            m_p.need2 |= 1u << unsigned(Domain::Point);
            if (a.empty()) return emit(NEAR2, int(Domain::Point)), push(1), Ty::Num;
            if (all(a, {Ty::Vec})) return emit(NEAR2V, int(Domain::Point)), pop(2), Ty::Num;
            badArgs(fn, "nearest2() or nearest2(position) (the number of the second geometry's nearest point)");
        }
        if (f == "npoints2" || f == "nfaces2") {
            if (!m_s.hasOther) failAt(fn, f + "() counts the second geometry's elements (the node's Other input), and nothing is connected there");
            if (!a.empty()) badArgs(fn, (f + "()").c_str());
            m_p.needOther = true;
            return emit(CNT2, f == "npoints2" ? CntPoints : CntFaces), push(1), Ty::Num;
        }
        if (f == "remove" || f == "delete") {
            if (!a.empty()) badArgs(fn, (f + "()").c_str());
            if (m_s.domain == Domain::Detail) failAt(fn, f + "() deletes the point, face, corner or edge the code runs on: run it on those, not the whole");
            m_p.removes = true;
            return emit(REMOVE), Ty::Void;
        }
        if (f == "addpoint") {
            if (!all(a, {Ty::Vec})) badArgs(fn, "addpoint(position) (it gives the new point's handle for addface)");
            m_p.addsPoints = true;
            return emit(ADDPOINT), pop(2), Ty::Num;
        }
        if (f == "addface") {
            if (a.size() < 3 || a.size() > 4) badArgs(fn, "addface(a, b, c) or addface(a, b, c, d) with point numbers or addpoint handles");
            for (Ty t : a) needNum(t, fn, "addface");
            m_p.addsFaces = true;
            return emit(ADDFACE, int(a.size())), pop(int(a.size())), Ty::Void;
        }
        failAt(fn, "unknown function " + f);
    }

    Ty primary()
    {
        const Tok& t = peek();
        if (t.t == T::End || t.t == T::Newline) fail("an expression ends too early");
        if (t.t == T::Num) {
            ++m_i;
            emit(PUSH, 0, 0, t.v), push(1);
            return Ty::Num;
        }
        if (eatSym("(")) {
            const Ty r = expr();
            expectSym(")");
            return r;
        }
        if (t.t == T::At && !m_legacy && peek(1).t == T::At) {  // card 44C: @@name, the second geometry's
            m_i += 2;
            if (peek().t != T::Name) fail("@@ is followed by an attribute's name of the second geometry (@@height)");
            const Tok w = next();
            const int k = otherBind(t, w.s);
            const Bind& b = m_p.binds[size_t(k)];
            const Ty ty = b.kind == BindKind::Column ? tyOf(b.type) : Ty::Vec;
            const Domain dom = b.dom;
            const bool normals = b.kind == BindKind::N;
            if (eatSym("[")) {
                needNum(expr(), w, "an element's number");
                expectSym("]");
            } else {  // the element of its domain nearest this one
                m_p.need2 |= 1u << unsigned(dom);
                emit(NEAR2, int(dom)), push(1);
            }
            if (normals) m_p.needOther = true;
            emit(ty == Ty::Vec ? ATTRI3 : ATTRI, k), pop(1), push(width(ty));
            return ty;
        }
        if (t.t == T::At && !m_legacy) {
            ++m_i;
            if (peek().t != T::Name) fail("@ is followed by an attribute's name (@height)");
            const Tok w = next();
            const Notes n = notes();
            const int k = readBind(t, w.s, n);
            bool indexed = false;
            if (eatSym("[")) {
                needNum(expr(), w, "an element's number");
                expectSym("]");
                indexed = true;
            }
            emitRead(k, indexed, w);
            return m_p.binds[size_t(k)].kind == BindKind::Column ? tyOf(m_p.binds[size_t(k)].type) : Ty::Vec;
        }
        if (t.t == T::Name) {
            const Tok w = next();
            if (isSym("(")) {
                ++m_i;
                return call(w);
            }
            return variable(w);
        }
        fail(t.t == T::At ? "an expression here cannot read attributes" : "unexpected '" + t.s + "'");
    }

    // ---- statements
    void endOfStatement()
    {
        if (peek().t == T::Newline || isSym(";")) {
            ++m_i;
            return;
        }
        if (isSym("}") || peek().t == T::End) return;
        fail("unexpected '" + peek().s + "' after a statement (one statement a line, or ; between them)");
    }
    void statements(bool inBlock)
    {
        while (true) {
            while (peek().t == T::Newline || isSym(";")) ++m_i;
            if (peek().t == T::End) {
                if (inBlock) fail("a '}' is missing");
                return;
            }
            if (isSym("}")) {
                if (!inBlock) fail("a '}' without its '{'");
                return;
            }
            statement();
        }
    }
    void block()
    {
        while (peek().t == T::Newline) ++m_i;
        expectSym("{", "a block starts with '{' (if z > 3 { ... })");
        statements(true);
        expectSym("}");
    }
    int localSlot(const Tok& w, Ty t)
    {
        static const std::set<std::string> builtin = {"i", "n", "x", "y", "z", "nx", "ny", "nz", "P", "N", "A", "B", "C", "pi"};
        if (builtin.count(w.s))
            failAt(w, w.s + " is given (the element's " + (w.s == "i" ? "number" : w.s == "n" ? "count" : w.s == "A" || w.s == "B" || w.s == "C" ? "node input" : w.s == "pi" ? "constant" : "position or normal") +
                          "): use another name" + (w.s == "P" || w.s == "x" || w.s == "y" || w.s == "z" ? " (move a point with @P = ...)" : ""));
        static const std::set<std::string> words = {"if", "elif", "else", "for", "in", "while", "break", "continue", "and", "or", "not"};
        if (words.count(w.s)) failAt(w, w.s + " is a word of the language");
        auto it = m_locals.find(w.s);
        if (it == m_locals.end()) {
            Local l{m_p.locals, t};
            m_p.locals += width(t);
            it = m_locals.emplace(w.s, l).first;
        } else if (it->second.ty != t)
            failAt(w, w.s + " holds " + std::string(tyWord(it->second.ty)) + " and cannot take " + tyWord(t));
        return it->second.slot;
    }
    int hiddenSlot()
    {
        const int s = m_p.locals;
        m_p.locals += 1;
        return s;
    }

    static Op arith(const std::string& op, Ty l, Ty r, const Tok& at, const Compiler& c)
    {
        if (l == Ty::Num && r == Ty::Num) return op == "+=" ? ADD : op == "-=" ? SUB : op == "*=" ? MUL : DIV;
        if (l == Ty::Vec && r == Ty::Vec) return op == "+=" ? VADD : op == "-=" ? VSUB : op == "*=" ? VMUL : VDIV;
        if (l == Ty::Vec && r == Ty::Num && (op == "*=" || op == "/=")) return op == "*=" ? VSMUL : VSDIV;
        c.failAt(at, "cannot " + op + " " + tyWord(r) + " to " + tyWord(l));
    }
    void arithPop(Op op)
    {
        if (op == VADD || op == VSUB || op == VMUL || op == VDIV) pop(3);
        else pop(1);
    }

    void statement()
    {
        const Tok first = peek();
        if (eatWord("if")) {
            std::vector<size_t> ends;
            needNum(expr(), first, "if's condition");
            size_t jz = emit(JZ);
            pop(1);
            block();
            while (true) {
                bool elif = false;
                size_t save = m_i;
                while (peek().t == T::Newline) ++m_i;
                if (eatWord("elif")) elif = true;
                else if (isWord("else") && isWord("if", 1)) m_i += 2, elif = true;
                if (elif) {
                    ends.push_back(emit(JMP));
                    patch(jz);
                    needNum(expr(), first, "elif's condition");
                    jz = emit(JZ);
                    pop(1);
                    block();
                    continue;
                }
                if (eatWord("else")) {
                    ends.push_back(emit(JMP));
                    patch(jz);
                    block();
                    jz = size_t(-1);
                } else m_i = save;
                break;
            }
            if (jz != size_t(-1)) patch(jz);
            for (size_t e : ends) patch(e);
            return endOfStatement();
        }
        if (eatWord("while")) {
            const size_t top = here();
            needNum(expr(), first, "while's condition");
            const size_t jz = emit(JZ);
            pop(1);
            m_loops.push_back({});
            block();
            for (size_t c : m_loops.back().continues) m_p.code[c].a = int(top);
            emit(LOOP, int(top));
            patch(jz);
            for (size_t b : m_loops.back().breaks) patch(b);
            m_loops.pop_back();
            return endOfStatement();
        }
        if (eatWord("for")) {
            if (peek().t != T::Name) fail("for is written for j in 0..10 { ... } (or in neighbours, points, faces, near(radius))");
            const Tok var = next();
            if (!eatWord("in")) fail("for is written for j in 0..10 { ... } (or in neighbours, points, faces, near(radius))");
            const int slot = localSlot(var, Ty::Num);
            const Tok& what = peek();
            int kind = -1;
            if (what.t == T::Name && !isSym("(", 1) && !isSym("..", 1)) {
                if (what.s == "neighbours" || what.s == "neighbors") kind = SetNeighbours, m_p.needNeighbours = true;
                else if (what.s == "points") kind = SetPoints, m_p.needPoints = true;
                else if (what.s == "faces") kind = SetFaces, m_p.needFaces = true;
                if (kind >= 0) ++m_i;
            } else if (isWord("near2") && isSym("(", 1)) {  // card 44C: the second geometry's points round this element
                if (!m_s.hasOther) fail("near2(...) looks in the second geometry (the node's Other input), and nothing is connected there");
                m_i += 2;
                needNum(expr(), what, "near2's radius");
                if (eatSym(",")) needNum(expr(), what, "near2's count");
                else emit(PUSH, 0, 0, 32), push(1);
                expectSym(")");
                kind = SetNear2, m_p.need2 |= 1u << unsigned(Domain::Point);
                pop(2);
            } else if (isWord("near") && isSym("(", 1)) {
                m_i += 2;
                needNum(expr(), what, "near's radius");
                if (eatSym(",")) needNum(expr(), what, "near's count");
                else emit(PUSH, 0, 0, 32), push(1);
                expectSym(")");
                kind = SetNear, m_p.needNear = true;
                pop(2);
            }
            m_loops.push_back({});
            if (kind >= 0) {
                emit(SETBEGIN, kind);
                const size_t top = emit(SETNEXT, slot);
                block();
                for (size_t c : m_loops.back().continues) m_p.code[c].a = int(top);
                emit(LOOP, int(top));
                m_p.code[top].b = int(here());
                for (size_t b : m_loops.back().breaks) patch(b);
                emit(SETPOP);
            } else {
                needNum(expr(), what, "a range");
                if (!eatSym("..")) fail("a range is written a..b (from a up to but not including b): for j in 0..10");
                emit(STOREL, slot), pop(1);
                needNum(expr(), what, "a range");
                const int end = hiddenSlot();
                emit(STOREL, end), pop(1);
                const size_t top = emit(LOADL, slot);
                emit(LOADL, end), emit(LT);
                push(1);
                const size_t jz = emit(JZ);
                pop(1);
                block();
                const size_t cont = here();
                emit(LOADL, slot), emit(PUSH, 0, 0, 1), emit(ADD), emit(STOREL, slot);
                push(2), pop(2);
                for (size_t c : m_loops.back().continues) m_p.code[c].a = int(cont);
                emit(LOOP, int(top));
                patch(jz);
                for (size_t b : m_loops.back().breaks) patch(b);
            }
            m_loops.pop_back();
            return endOfStatement();
        }
        if (isWord("break") || isWord("continue")) {
            ++m_i;
            if (m_loops.empty()) failAt(first, first.s + " is used inside a loop");
            (first.s == "break" ? m_loops.back().breaks : m_loops.back().continues).push_back(emit(JMP));
            return endOfStatement();
        }
        if (isWord("elif") || isWord("else")) fail(first.s + " without its if");
        static const std::set<std::string> assignOps = {"=", "+=", "-=", "*=", "/="};
        // @name[:type][:domain][[index]][.x] op value
        if (first.t == T::At && peek(1).t == T::At)
            fail("@@ reads the second geometry, which the code does not change: write the value on this one (@name = @@name)");
        if (first.t == T::At) {
            ++m_i;
            if (peek().t != T::Name) fail("@ is followed by an attribute's name (@height = z)");
            const Tok w = next();
            const Notes n = notes();
            int tmp = -1;
            if (eatSym("[")) {
                needNum(expr(), w, "an element's number");
                expectSym("]");
                tmp = hiddenSlot();
                emit(STOREL, tmp), pop(1);
            }
            int comp = -1;
            if (isSym(".") && peek(1).t == T::Name) {
                ++m_i;
                comp = component(next());
            }
            if (peek().t != T::Sym || !assignOps.count(peek().s)) {
                // an expression statement starting with an attribute: not useful
                fail("an attribute here is given a value: @" + w.s + " = ...");
            }
            const Tok opTok = next();
            const std::string op = opTok.s;
            const bool indexed = tmp >= 0;
            if (op == "=" && comp < 0) {
                if (indexed) emit(LOADL, tmp), push(1);
                const Ty t = expr();
                if (t == Ty::Void) failAt(opTok, "this function gives nothing to store");
                const int k = writeBind(w, w.s, n, t, indexed);
                emitWrite(k, indexed, t);
                return endOfStatement();
            }
            // read, change, write
            const int k = writeBind(w, w.s, n, comp >= 0 ? std::optional<Ty>(Ty::Vec) : std::nullopt, indexed);
            const Ty at = m_p.binds[size_t(k)].kind == BindKind::Column ? tyOf(m_p.binds[size_t(k)].type) : Ty::Vec;
            if (comp >= 0 && at != Ty::Vec) failAt(w, "@" + w.s + " is a number: it has no ." + "xyz"[comp]);
            if (indexed) emit(LOADL, tmp), push(1);  // where the write goes
            if (indexed) emit(LOADL, tmp), push(1);
            emitRead(k, indexed, w);
            if (comp >= 0) {
                if (op == "=") {
                    needNum(expr(), opTok, "a vector's part");
                } else {
                    if (indexed) emit(LOADL, tmp), push(1);
                    emitRead(k, indexed, w);
                    emit(COMP, comp), pop(3), push(1);
                    const Ty r = expr();
                    const Op o = arith(op, Ty::Num, r, opTok, *this);
                    emit(o), arithPop(o);
                }
                emit(VSETC, comp), pop(1);
            } else {
                const Ty r = expr();
                const Op o = arith(op, at, r, opTok, *this);
                emit(o), arithPop(o);
            }
            emitWrite(k, indexed, at);
            return endOfStatement();
        }
        if (first.t == T::Name && isSym("(", 1)) {  // a call for what it does (remove(), addface(...))
            ++m_i, ++m_i;
            const Ty t = call(first);
            if (t != Ty::Void) emit(POPN, width(t)), pop(width(t));
            return endOfStatement();
        }
        if (first.t == T::Name) {
            ++m_i;
            int comp = -1;
            if (isSym(".") && peek(1).t == T::Name) {
                ++m_i;
                comp = component(next());
            }
            if (peek().t != T::Sym || !assignOps.count(peek().s)) {
                m_i -= comp >= 0 ? 3 : 1;
                fail("a statement is name = value, @attribute = value, if, for, while, or a call like remove()");
            }
            const Tok opTok = next();
            const std::string op = opTok.s;
            if (comp < 0 && op == "=") {
                const Ty t = expr();
                if (t == Ty::Void) failAt(opTok, "this function gives nothing to store");
                const int slot = localSlot(first, t);
                emit(t == Ty::Vec ? STOREL3 : STOREL, slot), pop(width(t));
                return endOfStatement();
            }
            const auto it = m_locals.find(first.s);
            if (it == m_locals.end()) failAt(first, first.s + " has no value yet (give it one with " + first.s + " = ...)");
            const Local l = it->second;
            if (comp >= 0) {
                if (l.ty != Ty::Vec) failAt(first, first.s + " is a number: it has no ." + "xyz"[comp]);
                emit(LOADL3, l.slot), push(3);
                if (op == "=") needNum(expr(), opTok, "a vector's part");
                else {
                    emit(LOADL3, l.slot), push(3);
                    emit(COMP, comp), pop(3), push(1);
                    const Ty r = expr();
                    const Op o = arith(op, Ty::Num, r, opTok, *this);
                    emit(o), arithPop(o);
                }
                emit(VSETC, comp), pop(1);
                emit(STOREL3, l.slot), pop(3);
                return endOfStatement();
            }
            emit(l.ty == Ty::Vec ? LOADL3 : LOADL, l.slot), push(width(l.ty));
            const Ty r = expr();
            const Op o = arith(op, l.ty, r, opTok, *this);
            emit(o), arithPop(o);
            emit(l.ty == Ty::Vec ? STOREL3 : STOREL, l.slot), pop(width(l.ty));
            return endOfStatement();
        }
        fail("a statement is name = value, @attribute = value, if, for, while, or a call like remove()");
    }

    void emitWrite(int k, bool indexed, Ty t)
    {
        emit(indexed ? (t == Ty::Vec ? SETI3 : SETI) : (t == Ty::Vec ? SET3 : SET), k);
        pop(width(t) + (indexed ? 1 : 0));
    }
};

// ================================================================ running

struct View {  // a column (or the positions or normals) as raw arrays
    AType type = AType::Number;
    const double* num = nullptr;
    const long long* ints = nullptr;
    const unsigned char* flag = nullptr;
    const ON_3dVector* vec = nullptr;
    const ON_Color* col = nullptr;
    const ON_3dPoint* pts = nullptr;
    size_t size = 0;
};
View viewOf(const Column& c)
{
    View v;
    v.type = c.type;
    v.num = c.num.data(), v.ints = c.ints.data(), v.flag = c.flag.data(), v.vec = c.vec.data(), v.col = c.col.data();
    v.size = c.size();
    return v;
}

struct RunBind {
    View cur, idx;           // what reading this element, and element j, see
    Column* out = nullptr;   // where writes go (a column of the result's own)
    std::shared_ptr<Column> own;
    ON_3dPoint* outPts = nullptr;
    size_t outSize = 0;
};

struct NewFace {
    size_t elem;
    int nv;
    double v[4];
};

struct Shared {
    const Program* prog = nullptr;
    const ON_Geometry* g = nullptr;
    Domain d = Domain::Point;
    size_t n = 0;
    std::vector<ON_3dPoint> pos;      // the run domain's positions
    std::vector<ON_3dPoint> outPos;   // points as moved (code on points or the whole writing @P)
    const ON_3dPoint* curPos = nullptr;
    std::vector<ON_3dPoint> ptPos;    // the points' positions (for @P[j], near)
    std::vector<ON_3dVector> nrm, ptNrm;
    std::vector<std::vector<int>> neighbours, elemPoints, facesOfPoint;
    std::unique_ptr<NearestPoints> near;
    // card 44C: the second geometry: each domain's positions and nearest-point trees (the ones the code asks for)
    const ON_Geometry* g2 = nullptr;
    std::vector<ON_3dPoint> pos2[5];
    std::unique_ptr<NearestPoints> near2[5];
    std::vector<ON_3dVector> nrm2;
    double counts2[4] = {0, 0, 0, 0};
    double counts[4] = {0, 0, 0, 0};
    ON_3dPoint bb[3];
    std::vector<RunBind> binds;
    std::vector<unsigned char> removed;
    std::vector<double>* out = nullptr;  // legacy: the values
    Options opt;
    std::atomic<bool> stop{false};
    std::atomic<size_t> firstError{size_t(-1)};
};

struct Iter {
    const int* p = nullptr;
    size_t len = 0, pos = 0;
    std::vector<int> own;
};

struct Worker {
    std::vector<double> stack, locals;
    std::vector<Iter> iters;
    size_t errElem = size_t(-1);
    std::string err;
    std::vector<std::pair<size_t, ON_3dPoint>> newPoints;
    std::vector<NewFace> newFaces;
    size_t madeHere = 0;  // this element's points so far (handles)
    long long rounds = 0;
    bool stopped = false;
};

double noise3(double x, double y, double z)
{
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const long long ix = (long long)fx, iy = (long long)fy, iz = (long long)fz;
    auto fade = [](double t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    const double u = fade(x - fx), v = fade(y - fy), w = fade(z - fz);
    auto at = [&](long long a, long long b, long long c) { return hash01(a * 73856093ll ^ b * 19349663ll, size_t(c * 83492791ll), 7u); };
    auto l = [](double a, double b, double t) { return a + (b - a) * t; };
    const double x00 = l(at(ix, iy, iz), at(ix + 1, iy, iz), u), x10 = l(at(ix, iy + 1, iz), at(ix + 1, iy + 1, iz), u);
    const double x01 = l(at(ix, iy, iz + 1), at(ix + 1, iy, iz + 1), u), x11 = l(at(ix, iy + 1, iz + 1), at(ix + 1, iy + 1, iz + 1), u);
    return l(l(x00, x10, v), l(x01, x11, v), w);
}

long long seedOf(double s)
{
    if (std::isfinite(s) && s == std::floor(s) && std::abs(s) < 9e15) return (long long)s;
    long long b;
    std::memcpy(&b, &s, sizeof b);
    return b;
}

double readView(const View& v, size_t k, bool plain)
{
    switch (v.type) {
    case AType::Number: return v.num[k];
    case AType::Integer: return double(v.ints[k]);
    case AType::Flag: return v.flag[k] ? 1 : 0;
    case AType::Colour:
        if (plain) return (v.col[k].Red() + v.col[k].Green() + v.col[k].Blue()) / (3.0 * 255.0);  // as Column::numberAt
        return v.col[k].Red() / 255.0;
    case AType::Vector: return v.vec[k].Length();
    case AType::Text: return 0;
    }
    return 0;
}
void readView3(const View& v, size_t k, double* o)
{
    if (v.pts) {
        o[0] = v.pts[k].x, o[1] = v.pts[k].y, o[2] = v.pts[k].z;
    } else if (v.type == AType::Colour) {
        o[0] = v.col[k].Red() / 255.0, o[1] = v.col[k].Green() / 255.0, o[2] = v.col[k].Blue() / 255.0;
    } else if (v.vec) {
        o[0] = v.vec[k].x, o[1] = v.vec[k].y, o[2] = v.vec[k].z;
    } else o[0] = o[1] = o[2] = 0;
}

std::string elemWord(Domain d)
{
    return d == Domain::Detail ? std::string("the whole") : std::string(domainWord(d));
}

// Runs the program on element i. False: an error (in w.err) or stopped.
bool exec(Shared& S, Worker& w, size_t i)
{
    const Program& P = *S.prog;
    const Ins* code = P.code.data();
    double* s = w.stack.data();
    double* L = w.locals.data();
    std::fill(w.locals.begin(), w.locals.end(), 0.0);
    w.iters.clear();
    w.madeHere = 0;
    w.rounds = 0;
    int sp = 0;
    size_t pc = 0;
    const size_t self = S.d == Domain::Detail ? 0 : i;
    auto fail = [&](const Ins& in, const std::string& m) {
        w.err = "line " + std::to_string(in.line) + ", " + (S.d == Domain::Detail ? std::string("the whole") : elemWord(S.d) + " " + std::to_string(i)) + ": " + m;
        w.errElem = i;
        return false;
    };
    auto indexOf = [&](const Ins& in, double v, size_t size, const Bind& b, size_t& k) {
        if (!(v >= 0) || v >= double(size) || v != std::floor(v)) {
            w.err.clear();
            fail(in, "@" + b.name + "[" + (std::isfinite(v) ? std::to_string((long long)std::floor(v)) : std::string("not a number")) + "]: " +
                         (v != std::floor(v) && std::isfinite(v) ? "an element's number is a whole number"
                                                                 : "there are " + std::to_string(size) + " " + domainWord(b.dom) + " elements (0 to " +
                                                                       std::to_string(size ? size - 1 : 0) + ")"));
            return false;
        }
        k = size_t(v);
        return true;
    };
    auto finite = [&](const Ins& in, const Bind& b, const double* v, int nv) {
        for (int q = 0; q < nv; ++q)
            if (!std::isfinite(v[q])) {
                fail(in, "@" + b.name + " was given " + (std::isnan(v[q]) ? "NaN (not a number)" : "an infinite value") +
                             ": look for a division by zero, or sqrt / log / acos of a value outside their range");
                return false;
            }
        return true;
    };
    auto store = [&](const Ins& in, int bk, size_t k, const double* v, int nv) {
        const Bind& b = P.binds[size_t(bk)];
        RunBind& rb = S.binds[size_t(bk)];
        if (!finite(in, b, v, nv)) return false;
        if (b.kind == BindKind::P) {
            rb.outPts[k] = ON_3dPoint(v[0], v[1], v[2]);
            return true;
        }
        Column& c = *rb.out;
        switch (c.type) {
        case AType::Number: c.num[k] = v[0]; break;
        case AType::Integer: c.ints[k] = (long long)std::llround(v[0]); break;
        case AType::Flag: c.flag[k] = v[0] != 0 ? 1 : 0; break;
        case AType::Vector: c.vec[k] = ON_3dVector(v[0], v[1], v[2]); break;
        case AType::Colour: {
            auto byte = [](double x) { return int(std::clamp(std::lround(x * 255.0), 0l, 255l)); };
            c.col[k] = ON_Color(byte(v[0]), byte(v[1]), byte(v[2]), c.col[k].Alpha());
            break;
        }
        case AType::Text: break;
        }
        return true;
    };
    for (;;) {
        const Ins& in = code[pc++];
        switch (in.op) {
        case PUSH: s[sp++] = in.c; break;
        case POPN: sp -= in.a; break;
        case LOADL: s[sp++] = L[in.a]; break;
        case LOADL3: s[sp] = L[in.a], s[sp + 1] = L[in.a + 1], s[sp + 2] = L[in.a + 2], sp += 3; break;
        case STOREL: L[in.a] = s[--sp]; break;
        case STOREL3: sp -= 3, L[in.a] = s[sp], L[in.a + 1] = s[sp + 1], L[in.a + 2] = s[sp + 2]; break;
        case ELI: s[sp++] = double(i); break;
        case ELN: s[sp++] = double(S.n); break;
        case POS: s[sp++] = S.curPos[self][in.a]; break;
        case POS3: s[sp] = S.curPos[self].x, s[sp + 1] = S.curPos[self].y, s[sp + 2] = S.curPos[self].z, sp += 3; break;
        case NRM: s[sp++] = self < S.nrm.size() ? S.nrm[self][in.a] : 0.0; break;
        case NRM3: {
            const ON_3dVector v = self < S.nrm.size() ? S.nrm[self] : ON_3dVector::ZeroVector;
            s[sp] = v.x, s[sp + 1] = v.y, s[sp + 2] = v.z, sp += 3;
            break;
        }
        case PARAM: s[sp++] = S.opt.params[in.a]; break;
        case ATTR: {
            const RunBind& rb = S.binds[size_t(in.a)];
            const size_t k = P.binds[size_t(in.a)].dom == Domain::Detail ? 0 : self;
            s[sp++] = readView(rb.cur, k, P.legacy || in.b);
            break;
        }
        case ATTR3: {
            const RunBind& rb = S.binds[size_t(in.a)];
            const size_t k = P.binds[size_t(in.a)].dom == Domain::Detail ? 0 : self;
            readView3(rb.cur, k, s + sp), sp += 3;
            break;
        }
        case ATTRI:
        case ATTRI3: {
            const RunBind& rb = S.binds[size_t(in.a)];
            size_t k = 0;
            if (!indexOf(in, s[sp - 1], rb.idx.size, P.binds[size_t(in.a)], k)) return false;
            --sp;
            if (in.op == ATTRI) s[sp++] = readView(rb.idx, k, false);
            else readView3(rb.idx, k, s + sp), sp += 3;
            break;
        }
        case SET:
        case SET3: {
            const int nv = in.op == SET ? 1 : 3;
            sp -= nv;
            if (!store(in, in.a, P.binds[size_t(in.a)].dom == Domain::Detail ? 0 : self, s + sp, nv)) return false;
            break;
        }
        case SETI:
        case SETI3: {
            const int nv = in.op == SETI ? 1 : 3;
            sp -= nv;
            size_t k = 0;
            if (!indexOf(in, s[sp - 1], S.binds[size_t(in.a)].outSize, P.binds[size_t(in.a)], k)) return false;
            --sp;
            if (!store(in, in.a, k, s + sp + 1, nv)) return false;
            break;
        }
        case ADD: --sp, s[sp - 1] += s[sp]; break;
        case SUB: --sp, s[sp - 1] -= s[sp]; break;
        case MUL: --sp, s[sp - 1] *= s[sp]; break;
        case DIV: --sp, s[sp - 1] /= s[sp]; break;
        case MOD: --sp, s[sp - 1] = std::fmod(s[sp - 1], s[sp]); break;
        case POW: --sp, s[sp - 1] = std::pow(s[sp - 1], s[sp]); break;
        case NEG: s[sp - 1] = -s[sp - 1]; break;
        case VADD: sp -= 3, s[sp - 3] += s[sp], s[sp - 2] += s[sp + 1], s[sp - 1] += s[sp + 2]; break;
        case VSUB: sp -= 3, s[sp - 3] -= s[sp], s[sp - 2] -= s[sp + 1], s[sp - 1] -= s[sp + 2]; break;
        case VMUL: sp -= 3, s[sp - 3] *= s[sp], s[sp - 2] *= s[sp + 1], s[sp - 1] *= s[sp + 2]; break;
        case VDIV: sp -= 3, s[sp - 3] /= s[sp], s[sp - 2] /= s[sp + 1], s[sp - 1] /= s[sp + 2]; break;
        case VNEG: s[sp - 3] = -s[sp - 3], s[sp - 2] = -s[sp - 2], s[sp - 1] = -s[sp - 1]; break;
        case VSMUL: --sp, s[sp - 3] *= s[sp], s[sp - 2] *= s[sp], s[sp - 1] *= s[sp]; break;
        case VSDIV: --sp, s[sp - 3] /= s[sp], s[sp - 2] /= s[sp], s[sp - 1] /= s[sp]; break;
        case SVMUL: {
            const double k = s[sp - 4];
            s[sp - 4] = s[sp - 3] * k, s[sp - 3] = s[sp - 2] * k, s[sp - 2] = s[sp - 1] * k;
            --sp;
            break;
        }
        case VSETC: --sp, s[sp - 3 + in.a] = s[sp]; break;
        case COMP: {
            const double v = s[sp - 3 + in.a];
            sp -= 3;
            s[sp++] = v;
            break;
        }
        case SPLAT: s[sp] = s[sp + 1] = s[sp - 1], sp += 2; break;
        case LT: --sp, s[sp - 1] = s[sp - 1] < s[sp]; break;
        case LE: --sp, s[sp - 1] = s[sp - 1] <= s[sp]; break;
        case GT: --sp, s[sp - 1] = s[sp - 1] > s[sp]; break;
        case GE: --sp, s[sp - 1] = s[sp - 1] >= s[sp]; break;
        case EQ: --sp, s[sp - 1] = std::abs(s[sp - 1] - s[sp]) <= 1e-12; break;
        case NE: --sp, s[sp - 1] = std::abs(s[sp - 1] - s[sp]) > 1e-12; break;
        case AND: --sp, s[sp - 1] = (s[sp - 1] != 0 && s[sp] != 0) ? 1 : 0; break;
        case OR: --sp, s[sp - 1] = (s[sp - 1] != 0 || s[sp] != 0) ? 1 : 0; break;
        case NOT: s[sp - 1] = s[sp - 1] == 0 ? 1 : 0; break;
        case JMP: pc = size_t(in.a); break;
        case JZ:
            if (s[--sp] == 0) pc = size_t(in.a);
            break;
        case LOOP:
            if (++w.rounds > S.opt.maxLoopRounds)
                return fail(in, "a loop ran more than " + std::to_string(S.opt.maxLoopRounds) + " rounds (is its condition ever false?)");
            if ((w.rounds & 4095) == 0) {
                if ((S.opt.cancel && S.opt.cancel->load()) || std::chrono::steady_clock::now() > S.opt.deadline) {
                    S.stop = true;
                    w.stopped = true;
                    return false;
                }
            }
            pc = size_t(in.a);
            break;
        case F1: s[sp - 1] = oneArg()[size_t(in.a)].second(s[sp - 1]); break;
        case F2: --sp, s[sp - 1] = twoArg()[size_t(in.a)].second(s[sp - 1], s[sp]); break;
        case MINN:
        case MAXN: {
            const int k = in.a;
            double v = s[sp - k];
            for (int q = 1; q < k; ++q) v = in.op == MINN ? std::min(v, s[sp - k + q]) : std::max(v, s[sp - k + q]);
            sp -= k;
            s[sp++] = v;
            break;
        }
        case CLAMP: sp -= 2, s[sp - 1] = std::min(std::max(s[sp - 1], s[sp]), s[sp + 1]); break;
        case FIT: {
            sp -= 4;
            const double x = s[sp - 1], a = s[sp], b = s[sp + 1], c = s[sp + 2], d = s[sp + 3];
            double t = b != a ? (x - a) / (b - a) : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            s[sp - 1] = c + (d - c) * t;
            break;
        }
        case SMOOTH: {
            sp -= 2;
            const double a = s[sp - 1], b = s[sp], x = s[sp + 1];
            double t = b != a ? std::clamp((x - a) / (b - a), 0.0, 1.0) : (x < a ? 0.0 : 1.0);
            s[sp - 1] = t * t * (3 - 2 * t);
            break;
        }
        case LERP: sp -= 2, s[sp - 1] = s[sp - 1] + (s[sp] - s[sp - 1]) * s[sp + 1]; break;
        case LERP3: {
            const double t = s[--sp];
            sp -= 3;
            for (int q = 0; q < 3; ++q) s[sp - 3 + q] += (s[sp + q] - s[sp - 3 + q]) * t;
            break;
        }
        case DOT: sp -= 5, s[sp - 1] = s[sp - 1] * s[sp + 2] + s[sp] * s[sp + 3] + s[sp + 1] * s[sp + 4]; break;
        case CROSS: {
            sp -= 3;
            const double ax = s[sp - 3], ay = s[sp - 2], az = s[sp - 1], bx = s[sp], by = s[sp + 1], bz = s[sp + 2];
            s[sp - 3] = ay * bz - az * by, s[sp - 2] = az * bx - ax * bz, s[sp - 1] = ax * by - ay * bx;
            break;
        }
        case LEN: sp -= 2, s[sp - 1] = std::sqrt(s[sp - 1] * s[sp - 1] + s[sp] * s[sp] + s[sp + 1] * s[sp + 1]); break;
        case NORMALIZE: {
            const double l = std::sqrt(s[sp - 3] * s[sp - 3] + s[sp - 2] * s[sp - 2] + s[sp - 1] * s[sp - 1]);
            if (l > 0) s[sp - 3] /= l, s[sp - 2] /= l, s[sp - 1] /= l;
            break;
        }
        case DIST: {
            sp -= 5;
            const double dx = s[sp - 1] - s[sp + 2], dy = s[sp] - s[sp + 3], dz = s[sp + 1] - s[sp + 4];
            s[sp - 1] = std::sqrt(dx * dx + dy * dy + dz * dz);
            break;
        }
        case RAND1: s[sp - 1] = hash01(seedOf(s[sp - 1]), i, unsigned(in.a) + 1u); break;
        case RAND2: --sp, s[sp - 1] = hash01(seedOf(s[sp - 1]), size_t(seedOf(s[sp])), 0x5eedu); break;
        case NOISE: sp -= 2, s[sp - 1] = noise3(s[sp - 1], s[sp], s[sp + 1]); break;
        case CNT: s[sp++] = S.counts[in.a]; break;
        case BB: s[sp] = S.bb[in.a].x, s[sp + 1] = S.bb[in.a].y, s[sp + 2] = S.bb[in.a].z, sp += 3; break;
        case NBCOUNT: s[sp++] = self < S.neighbours.size() ? double(S.neighbours[self].size()) : 0.0; break;
        case SETBEGIN: {
            w.iters.emplace_back();
            Iter& it = w.iters.back();
            auto span = [&](const std::vector<std::vector<int>>& t) {
                if (S.d == Domain::Detail) return;
                if (self < t.size()) it.p = t[self].data(), it.len = t[self].size();
            };
            switch (in.a) {
            case SetNeighbours: span(S.neighbours); break;
            case SetPoints:
                if (S.d == Domain::Detail) {
                    it.own.resize(size_t(S.counts[CntPoints]));
                    for (size_t k = 0; k < it.own.size(); ++k) it.own[k] = int(k);
                    it.p = it.own.data(), it.len = it.own.size();
                } else span(S.elemPoints);
                break;
            case SetFaces:
                if (S.d == Domain::Point) span(S.facesOfPoint);
                else {
                    std::set<int> f;
                    if (S.d == Domain::Detail)
                        for (size_t k = 0; k < size_t(S.counts[CntFaces]); ++k) f.insert(int(k));
                    else if (self < S.elemPoints.size())
                        for (int p : S.elemPoints[self])
                            if (p >= 0 && size_t(p) < S.facesOfPoint.size()) f.insert(S.facesOfPoint[size_t(p)].begin(), S.facesOfPoint[size_t(p)].end());
                    it.own.assign(f.begin(), f.end());
                    it.p = it.own.data(), it.len = it.own.size();
                }
                break;
            case SetNear2: {  // card 44C: the second geometry's points within r of this element
                sp -= 2;
                const double r = s[sp], kk = s[sp + 1];
                const NearestPoints* t = S.near2[int(Domain::Point)].get();
                if (t && r > 0 && kk >= 1) {
                    it.own = t->within(S.curPos[self], r, int(std::min(kk, 100000.0)));
                    it.p = it.own.data(), it.len = it.own.size();
                }
                break;
            }
            case SetNear: {
                sp -= 2;
                const double r = s[sp], kk = s[sp + 1];
                if (S.near && r > 0 && kk >= 1) {
                    const bool onPoints = S.d == Domain::Point;
                    const int want = int(std::min(kk, 100000.0)) + (onPoints ? 1 : 0);
                    it.own = S.near->within(S.curPos[self], r, want);
                    if (onPoints) it.own.erase(std::remove(it.own.begin(), it.own.end(), int(i)), it.own.end());
                    if (it.own.size() > size_t(kk)) it.own.resize(size_t(kk));
                    it.p = it.own.data(), it.len = it.own.size();
                }
                break;
            }
            }
            break;
        }
        case SETNEXT: {
            Iter& it = w.iters.back();
            if (it.pos >= it.len) {
                pc = size_t(in.b);
                break;
            }
            L[in.a] = double(it.p[it.pos++]);
            break;
        }
        case SETPOP: w.iters.pop_back(); break;
        case REMOVE: S.removed[i] = 1; break;
        case ADDPOINT:
            sp -= 2;
            w.newPoints.emplace_back(i, ON_3dPoint(s[sp - 1], s[sp], s[sp + 1]));
            s[sp - 1] = -double(++w.madeHere);
            break;
        case ADDFACE: {
            NewFace f{i, in.a, {0, 0, 0, 0}};
            sp -= in.a;
            for (int q = 0; q < in.a; ++q) f.v[q] = s[sp + q];
            w.newFaces.push_back(f);
            break;
        }
        case NEAR2:
        case NEAR2V: {  // card 44C
            ON_3dPoint q = S.curPos[self];
            if (in.op == NEAR2V) sp -= 3, q = ON_3dPoint(s[sp], s[sp + 1], s[sp + 2]);
            const Domain dom = Domain(in.a);
            if (dom == Domain::Detail) {
                s[sp++] = 0;
                break;
            }
            const NearestPoints* t = S.near2[in.a].get();
            const int k = t ? t->nearest(q) : -1;
            if (k < 0) return fail(in, std::string("the second geometry has no ") + domainWord(dom) + " elements to look in");
            s[sp++] = double(k);
            break;
        }
        case CNT2: s[sp++] = S.counts2[in.a]; break;
        case OUT: (*S.out)[i] = s[--sp]; break;
        case END: return true;
        }
    }
}

// Every element, on `threads` threads (dynamic chunks; each element's result depends on itself only).
void runAll(Shared& S, std::vector<Worker>& workers)
{
    const size_t n = S.d == Domain::Detail ? 1 : S.n;
    int threads = S.opt.threads > 0 ? S.opt.threads : int(std::max(1u, std::thread::hardware_concurrency()));
    if (n < 4096 || S.d == Domain::Detail) threads = 1;
    threads = int(std::min<size_t>(size_t(threads), std::max<size_t>(1, n / 1024)));
    workers.resize(size_t(threads));
    for (Worker& w : workers) {
        w.stack.assign(size_t(S.prog->stack), 0.0);
        w.locals.assign(size_t(std::max(1, S.prog->locals)), 0.0);
    }
    const size_t chunk = std::max<size_t>(256, std::min<size_t>(16384, n / (size_t(threads) * 16) + 1));
    std::atomic<size_t> nextAt{0};
    auto work = [&](Worker& w) {
        while (!S.stop.load(std::memory_order_relaxed)) {
            const size_t a = nextAt.fetch_add(chunk);
            if (a >= n) break;
            if (a > S.firstError.load()) break;
            const size_t b = std::min(n, a + chunk);
            if ((S.opt.cancel && S.opt.cancel->load()) || std::chrono::steady_clock::now() > S.opt.deadline) {
                S.stop = true;
                w.stopped = true;
                break;
            }
            for (size_t i = a; i < b; ++i) {
                if (!exec(S, w, i)) {
                    if (w.stopped) return;
                    size_t cur = S.firstError.load();
                    while (i < cur && !S.firstError.compare_exchange_weak(cur, i)) {
                    }
                    return;
                }
            }
        }
    };
    if (threads == 1) work(workers[0]);
    else {
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t) pool.emplace_back(work, std::ref(workers[size_t(t)]));
        for (auto& th : pool) th.join();
    }
}

bool compileFor(const std::string& text, const Schema& sc, bool legacy, Program& prog, std::string& error)
{
    try {
        Compiler c(text, sc, legacy);
        prog = c.compile();
        return true;
    } catch (const CompileError& e) {
        error = legacy ? "Element 0: " + e.msg + " (at " + std::to_string(e.col) + ")"
                       : "line " + std::to_string(e.line) + ", column " + std::to_string(e.col) + ": " + e.msg;
        return false;
    }
}

// Fills what the program needs from the geometry; binds its attributes (writes into fresh columns).
void prepare(Shared& S, const Program& prog, const ON_Geometry& g, Domain d)
{
    S.prog = &prog;
    S.g = &g;
    S.d = d;
    S.n = elementCount(g, d);
    S.pos = elementPositions(g, d);
    const bool wantPts = d != Domain::Point &&
                         (prog.needNear || std::any_of(prog.binds.begin(), prog.binds.end(), [](const Bind& b) { return b.kind != BindKind::Column; }));
    if (d == Domain::Point) S.ptPos = S.pos;
    else if (wantPts) S.ptPos = elementPositions(g, Domain::Point);
    if (prog.needNormals) S.nrm = elementNormals(g, d);
    if (prog.needPointNormals) S.ptNrm = d == Domain::Point && !S.nrm.empty() ? S.nrm : elementNormals(g, Domain::Point);
    if (prog.needNeighbours && d != Domain::Detail) S.neighbours = elementNeighbours(g, d);
    if (prog.needPoints || prog.needFaces) S.elemPoints = elementPoints(g, d == Domain::Detail ? Domain::Point : d);
    if (prog.needFaces) {
        const auto fp = d == Domain::Face ? S.elemPoints : elementPoints(g, Domain::Face);
        S.facesOfPoint.assign(elementCount(g, Domain::Point), {});
        for (size_t f = 0; f < fp.size(); ++f)
            for (int p : fp[f])
                if (p >= 0 && size_t(p) < S.facesOfPoint.size()) S.facesOfPoint[size_t(p)].push_back(int(f));
    }
    if (prog.needNear) S.near = std::make_unique<NearestPoints>(d == Domain::Point ? S.pos : S.ptPos);
    S.counts[CntPoints] = double(elementCount(g, Domain::Point));
    S.counts[CntFaces] = double(elementCount(g, Domain::Face));
    S.counts[CntEdges] = prog.code.end() != std::find_if(prog.code.begin(), prog.code.end(), [](const Ins& in) { return in.op == CNT && in.a == CntEdges; })
                             ? double(elementCount(g, Domain::Edge))
                             : 0.0;
    S.counts[CntCorners] = double(elementCount(g, Domain::Vertex));
    ON_BoundingBox box;
    g.GetBoundingBox(box);
    S.bb[0] = box.IsValid() ? box.m_min : ON_3dPoint::Origin;
    S.bb[1] = box.IsValid() ? box.m_max : ON_3dPoint::Origin;
    S.bb[2] = box.IsValid() ? box.Center() : ON_3dPoint::Origin;
    S.curPos = S.pos.data();
    if (S.pos.empty()) S.pos.push_back(S.bb[2]), S.curPos = S.pos.data();
    const bool whole = d == Domain::Detail;
    if (S.g2) {  // card 44C: the second geometry, as much of it as the code reads
        const ON_Geometry& o = *S.g2;
        bool wantPts = (prog.need2 & (1u << unsigned(Domain::Point))) != 0;
        bool wantNrm = false;
        for (const Bind& b : prog.binds)
            if (b.other && b.kind != BindKind::Column) wantPts = true, wantNrm = wantNrm || b.kind == BindKind::N;
        for (int dm = 0; dm < 5; ++dm)
            if ((prog.need2 & (1u << unsigned(dm))) || (dm == int(Domain::Point) && wantPts)) {
                if (dm == int(Domain::Detail)) continue;
                S.pos2[dm] = elementPositions(o, Domain(dm));
                if (prog.need2 & (1u << unsigned(dm))) S.near2[dm] = std::make_unique<NearestPoints>(S.pos2[dm]);
            }
        if (wantNrm) S.nrm2 = elementNormals(o, Domain::Point);
        S.counts2[CntPoints] = double(elementCount(o, Domain::Point));
        S.counts2[CntFaces] = double(elementCount(o, Domain::Face));
    }
    S.binds.resize(prog.binds.size());
    for (size_t k = 0; k < prog.binds.size(); ++k) {
        const Bind& b = prog.binds[k];
        RunBind& rb = S.binds[k];
        if (b.other) {  // card 44C: read only, by number (the nearest's number when not given)
            if (b.kind == BindKind::P) rb.idx.pts = S.pos2[int(Domain::Point)].data(), rb.idx.size = S.pos2[int(Domain::Point)].size();
            else if (b.kind == BindKind::N) rb.idx.vec = S.nrm2.data(), rb.idx.size = S.nrm2.size(), rb.idx.type = AType::Vector;
            else if (b.in) rb.cur = rb.idx = viewOf(*b.in);
            continue;
        }
        if (b.kind == BindKind::P) {
            const std::vector<ON_3dPoint>& pts = d == Domain::Point ? S.pos : S.ptPos;
            rb.idx.pts = pts.data(), rb.idx.size = pts.size();
            if (b.written) {
                S.outPos = pts;
                rb.outPts = S.outPos.data(), rb.outSize = S.outPos.size();
                if (d == Domain::Point) S.curPos = S.outPos.data();
                if (whole) rb.idx.pts = S.outPos.data();
            }
            continue;
        }
        if (b.kind == BindKind::N) {
            rb.idx.vec = S.ptNrm.data(), rb.idx.size = S.ptNrm.size(), rb.idx.type = AType::Vector;
            continue;
        }
        const size_t count = elementCount(g, b.dom);
        if (b.written) {
            std::shared_ptr<Column> c;
            if (b.in && b.in->size() == count) c = std::make_shared<Column>(*b.in);  // never change a column handed out: a copy
            else c = makeColumn(b.name, b.dom, b.type, count);
            rb.out = c.get();
            rb.outSize = count;
            rb.cur = viewOf(*c);
            rb.idx = whole ? viewOf(*c) : (b.in && b.in->size() == count ? viewOf(*b.in) : viewOf(*c));
            rb.own = std::move(c);
        } else if (b.in) {
            rb.cur = rb.idx = viewOf(*b.in);
        }
    }
}

// ---- the geometry afterwards

// The points moved to `pts` (meshes, point clouds, curves' control points, a point).
GeomPtr movedPoints(const ON_Geometry& g, const std::vector<ON_3dPoint>& pts, std::string& error)
{
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) {
        auto out = std::make_shared<ON_Mesh>(*m);
        for (size_t i = 0; i < pts.size() && int(i) < out->VertexCount(); ++i) out->SetVertex(int(i), pts[i]);
        out->InvalidateBoundingBoxes();  // card 43D: the copy kept the old box (MCP's extents said the mesh had not moved)
        out->m_FN.Empty();
        out->ComputeFaceNormals();
        if (m->HasVertexNormals()) {
            out->m_N.Empty();
            out->ComputeVertexNormals();
        }
        return out;
    }
    if (const ON_PointCloud* pc = ON_PointCloud::Cast(&g)) {
        auto out = std::make_shared<ON_PointCloud>(*pc);
        for (size_t i = 0; i < pts.size() && int(i) < out->m_P.Count(); ++i) out->m_P[int(i)] = pts[i];
        out->InvalidateBoundingBox();
        return out;
    }
    if (ON_Point::Cast(&g)) return pts.empty() ? nullptr : std::make_shared<ON_Point>(pts[0]);
    if (const ON_Curve* c = ON_Curve::Cast(&g)) {
        auto out = std::make_shared<ON_NurbsCurve>();
        if (c->GetNurbForm(*out) <= 0) {
            error = "this curve has no control points to move";
            return nullptr;
        }
        for (size_t i = 0; i < pts.size() && int(i) < out->CVCount(); ++i) {
            if (out->IsRational()) {
                const double w = out->Weight(int(i));
                out->SetCV(int(i), ON_4dPoint(pts[i].x * w, pts[i].y * w, pts[i].z * w, w));
            } else out->SetCV(int(i), pts[i]);
        }
        return out;
    }
    error = std::string("moving points (@P) works on meshes, point clouds, curves and points, not on a ") +
            (ON_Brep::Cast(&g) ? "polysurface" : ON_SubD::Cast(&g) ? "SubD" : "geometry of this kind");
    return nullptr;
}

std::shared_ptr<Column> remapped(const Column& src, size_t n, const std::vector<long long>& from)
{
    auto c = makeColumn(src.name, src.domain, src.type, n);
    for (size_t i = 0; i < n && i < from.size(); ++i)
        if (from[i] >= 0 && size_t(from[i]) < src.size()) c->copyFrom(i, src, size_t(from[i]));
    return c;
}

struct Made {
    std::vector<std::pair<size_t, ON_3dPoint>> points;  // creator, where
    std::vector<NewFace> faces;
};

// A mesh again: elements removed, points and faces added; attributes kept exactly for the elements kept, new points
// (faces) take the values of the point (face) that made them when the code runs on points (faces), else the default.
void rebuildMesh(const ON_Mesh& m, Domain d, const std::vector<unsigned char>& removed, const Made& made, const Attributes& at, GeomPtr& outG,
                 AttrPtr& outA, Result& r)
{
    const int nv = m.VertexCount(), nf = m.FaceCount();
    std::vector<unsigned char> keepPt(size_t(nv), 1), keepF(size_t(nf), 1);
    if (d == Domain::Point)
        for (size_t i = 0; i < removed.size() && i < keepPt.size(); ++i) keepPt[i] = removed[i] ? 0 : 1;
    if (d == Domain::Face)
        for (size_t i = 0; i < removed.size() && i < keepF.size(); ++i) keepF[i] = removed[i] ? 0 : 1;
    for (int f = 0; f < nf; ++f) {
        const ON_MeshFace& F = m.m_F[f];
        for (int k = 0; k < 4; ++k)
            if (!keepPt[size_t(F.vi[k])]) keepF[size_t(f)] = 0;
    }
    if (d == Domain::Face) {  // points left without a face go with the faces removed
        std::vector<unsigned char> used(size_t(nv), 0), keptUse(size_t(nv), 0);
        for (int f = 0; f < nf; ++f)
            for (int k = 0; k < 4; ++k) {
                used[size_t(m.m_F[f].vi[k])] = 1;
                if (keepF[size_t(f)]) keptUse[size_t(m.m_F[f].vi[k])] = 1;
            }
        for (const NewFace& f : made.faces)  // a point a new face uses stays
            for (int q = 0; q < f.nv; ++q)
                if (f.v[q] >= 0 && f.v[q] < double(nv) && f.v[q] == std::floor(f.v[q])) keptUse[size_t(f.v[q])] = 1;
        for (int v = 0; v < nv; ++v)
            if (used[size_t(v)] && !keptUse[size_t(v)]) keepPt[size_t(v)] = 0;
    }
    auto out = std::make_shared<ON_Mesh>();
    std::vector<int> ptMap(size_t(nv), -1);
    std::vector<long long> ptFrom, faceFrom, cornerFrom;
    const bool colours = m.HasVertexColors(), tex = m.HasTextureCoordinates();
    for (int v = 0; v < nv; ++v) {
        if (!keepPt[size_t(v)]) continue;
        ptMap[size_t(v)] = out->m_V.Count();
        out->m_V.Append(ON_3fPoint(m.Vertex(v)));
        if (colours) out->m_C.Append(m.m_C[v]);
        if (tex) out->m_T.Append(m.m_T[v]);
        ptFrom.push_back(v);
    }
    const size_t kept = ptFrom.size();
    // New points, in the order of the elements that made them; handle -k of element e is its k-th.
    std::unordered_map<size_t, size_t> base, countOf;
    for (const auto& [e, p] : made.points) {
        base.emplace(e, size_t(out->m_V.Count()));
        ++countOf[e];
        out->m_V.Append(ON_3fPoint(p));
        if (colours) out->m_C.Append(ON_Color(255, 255, 255));
        if (tex) out->m_T.Append(ON_2fPoint(0, 0));
        ptFrom.push_back(d == Domain::Point ? (long long)e : -1);
    }
    std::vector<int> cornerStart(size_t(nf) + 1, 0);
    for (int f = 0; f < nf; ++f) cornerStart[size_t(f) + 1] = cornerStart[size_t(f)] + (m.m_F[f].IsQuad() ? 4 : 3);
    for (int f = 0; f < nf; ++f) {
        if (!keepF[size_t(f)]) continue;
        ON_MeshFace F = m.m_F[f];
        for (int k = 0; k < 4; ++k) F.vi[k] = ptMap[size_t(F.vi[k])];
        out->m_F.Append(F);
        faceFrom.push_back(f);
        for (int c = cornerStart[size_t(f)]; c < cornerStart[size_t(f) + 1]; ++c) cornerFrom.push_back(c);
    }
    size_t dropped = 0;
    for (const NewFace& nf2 : made.faces) {
        ON_MeshFace F;
        bool ok = true;
        for (int q = 0; q < nf2.nv; ++q) {
            const double v = nf2.v[q];
            int idx = -1;
            if (v >= 0 && v == std::floor(v) && v < double(nv)) idx = ptMap[size_t(v)];
            else if (v < 0 && v == std::floor(v)) {
                const size_t k = size_t(-v);
                const auto b = base.find(nf2.elem);
                if (b != base.end() && k >= 1 && k <= countOf[nf2.elem]) idx = int(b->second + k - 1);
            }
            if (idx < 0) ok = false;
            F.vi[q] = idx;
        }
        if (nf2.nv == 3) F.vi[3] = F.vi[2];
        if (!ok) {
            ++dropped;
            continue;
        }
        out->m_F.Append(F);
        faceFrom.push_back(d == Domain::Face ? (long long)nf2.elem : -1);
        for (int q = 0; q < nf2.nv; ++q) cornerFrom.push_back(-1);
    }
    if (dropped)
        r.warnings.push_back(std::to_string(dropped) +
                             " faces from addface were left out: a point they name is not there (deleted, or not a point number or addpoint handle)");
    if (out->m_C.Count() != out->m_V.Count()) out->m_C.Empty();
    if (out->m_T.Count() != out->m_V.Count()) out->m_T.Empty();
    out->ComputeFaceNormals();
    out->ComputeVertexNormals();
    auto attrs = std::make_shared<Attributes>();
    std::vector<ColumnPtr> edges;
    for (const ColumnPtr& c : at.columns) {
        switch (c->domain) {
        case Domain::Point: attrs->columns.push_back(remapped(*c, ptFrom.size(), ptFrom)); break;
        case Domain::Face: attrs->columns.push_back(remapped(*c, faceFrom.size(), faceFrom)); break;
        case Domain::Vertex: attrs->columns.push_back(remapped(*c, cornerFrom.size(), cornerFrom)); break;
        case Domain::Detail: attrs->columns.push_back(c); break;
        case Domain::Edge: edges.push_back(c); break;
        }
    }
    if (!edges.empty()) {  // edges are numbered anew: by nearest, as card 43A carries them
        auto e = std::make_shared<Attributes>();
        e->columns = edges;
        bool near = false;
        std::vector<std::string> gone;
        auto src = std::make_shared<ON_Mesh>(m);
        if (AttrPtr got = carry({withAttributes(GeomPtr(src), e)}, size_t(-1), *out, near, gone, false))
            for (const ColumnPtr& c : got->columns) attrs->columns.push_back(c);
    }
    const size_t keptFaces = size_t(std::count(keepF.begin(), keepF.end(), 1));
    r.removed = d == Domain::Point ? size_t(nv) - kept : d == Domain::Face ? size_t(nf) - keptFaces : 0;
    r.added = made.points.size() + made.faces.size() - dropped;
    outG = out;
    outA = attrs;
}

void rebuildCloud(const ON_PointCloud& pc, const std::vector<unsigned char>& removed, const Made& made, const Attributes& at, GeomPtr& outG, AttrPtr& outA,
                  Result& r)
{
    auto out = std::make_shared<ON_PointCloud>();
    std::vector<long long> from;
    const bool colours = pc.HasPointColors(), normals = pc.HasPointNormals();
    for (int i = 0; i < pc.PointCount(); ++i) {
        if (size_t(i) < removed.size() && removed[size_t(i)]) continue;
        out->m_P.Append(pc.m_P[i]);
        if (colours) out->m_C.Append(pc.m_C[i]);
        if (normals) out->m_N.Append(pc.m_N[i]);
        from.push_back(i);
    }
    const size_t kept = from.size();
    for (const auto& [e, p] : made.points) {
        out->m_P.Append(p);
        if (colours) out->m_C.Append(ON_Color(255, 255, 255));
        if (normals) out->m_N.Append(ON_3dVector::ZAxis);
        from.push_back((long long)e);
    }
    auto attrs = std::make_shared<Attributes>();
    for (const ColumnPtr& c : at.columns) attrs->columns.push_back(c->domain == Domain::Point ? ColumnPtr(remapped(*c, from.size(), from)) : c);
    r.removed = size_t(pc.PointCount()) - kept;
    r.added = made.points.size();
    outG = out;
    outA = attrs;
}

const char* kindWord(const ON_Geometry& g)
{
    if (ON_Mesh::Cast(&g)) return "mesh";
    if (ON_SubD::Cast(&g)) return "SubD";
    if (ON_Brep::Cast(&g) || ON_Extrusion::Cast(&g) || ON_Surface::Cast(&g)) return "surface or polysurface";
    if (ON_Curve::Cast(&g)) return "curve";
    if (ON_PointCloud::Cast(&g)) return "point cloud";
    if (ON_Point::Cast(&g)) return "point";
    return "geometry";
}

}  // namespace

Result run(const GeomPtr& gIn, Domain d, const std::string& code, const Options& o)
{
    Result r;
    if (!gIn) {
        r.error = "there is no geometry";
        return r;
    }
    const ON_Geometry& g = *gIn;
    AttrPtr attrs = attributesOf(gIn);
    if (!attrs) attrs = std::make_shared<Attributes>();
    if (d != Domain::Detail && elementCount(g, d) == 0) {
        r.error = std::string("this ") + kindWord(g) + " has no " + domainWord(d) + " elements";
        return r;
    }
    Program prog;
    const AttrPtr attrs2 = o.other ? attributesOf(o.other) : nullptr;  // card 44C
    if (!compileFor(code, Schema{attrs.get(), d, attrs2.get(), o.other != nullptr}, false, prog, r.error)) return r;
    const bool mesh = ON_Mesh::Cast(&g) != nullptr, cloud = ON_PointCloud::Cast(&g) != nullptr;
    if (prog.addsFaces && !mesh) {
        r.error = std::string("addface makes faces on meshes; this is a ") + kindWord(g);
        return r;
    }
    if (prog.addsPoints && !mesh && !cloud) {
        r.error = std::string("addpoint makes points on meshes and point clouds; this is a ") + kindWord(g);
        return r;
    }
    if (prog.movesPoints && !mesh && !cloud && !ON_Curve::Cast(&g) && !ON_Point::Cast(&g)) {
        movedPoints(g, {}, r.error);
        return r;
    }
    Shared S;
    S.opt = o;
    S.g2 = o.other ? o.other.get() : nullptr;
    prepare(S, prog, g, d);
    if (prog.removes) S.removed.assign(S.n, 0);
    std::vector<Worker> workers;
    runAll(S, workers);
    if (S.stop) {
        r.stopped = true;
        const bool cancelled = o.cancel && o.cancel->load();
        r.error = cancelled ? "stopped" : "stopped at the node's time limit";
        dn::interrupted();  // the evaluator's own scope notes the time limit or Stop (and says so its way)
        return r;
    }
    if (const size_t fe = S.firstError.load(); fe != size_t(-1))
        for (const Worker& w : workers)
            if (w.errElem == fe) {
                r.error = w.err;
                return r;
            }
    Made made;
    for (Worker& w : workers) {
        made.points.insert(made.points.end(), w.newPoints.begin(), w.newPoints.end());
        made.faces.insert(made.faces.end(), w.newFaces.begin(), w.newFaces.end());
    }
    // Each worker's lists are in element order and an element is run by one worker only: a stable sort by element gives
    // the order one thread would have made them in.
    std::stable_sort(made.points.begin(), made.points.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::stable_sort(made.faces.begin(), made.faces.end(), [](const NewFace& a, const NewFace& b) { return a.elem < b.elem; });
    if ((long long)(made.points.size() + made.faces.size()) > o.maxNewElements) {
        r.error = "the code made " + std::to_string(made.points.size()) + " points and " + std::to_string(made.faces.size()) +
                  " faces, over the limit of " + std::to_string(o.maxNewElements) + " new elements";
        return r;
    }
    auto out = std::make_shared<Attributes>(*attrs);
    for (size_t k = 0; k < prog.binds.size(); ++k)
        if (S.binds[k].own) out = out->with(S.binds[k].own);
    GeomPtr geo = bareGeometry(gIn);
    if (prog.movesPoints && !S.outPos.empty()) {
        geo = movedPoints(g, S.outPos, r.error);
        if (!geo) return r;
    }
    const bool anyRemoved = std::find(S.removed.begin(), S.removed.end(), 1) != S.removed.end();
    if (anyRemoved && (d == Domain::Vertex || d == Domain::Edge)) {  // card 44B: a corner or edge removed takes its faces
        S.removed = attr::facesTouching(*geo, d, S.removed);
        d = Domain::Face;
    }
    if (anyRemoved || !made.points.empty() || !made.faces.empty()) {
        GeomPtr ng;
        AttrPtr na;
        if (const ON_Mesh* m = ON_Mesh::Cast(geo.get())) rebuildMesh(*m, d, S.removed, made, *out, ng, na, r);
        else if (const ON_PointCloud* pc = ON_PointCloud::Cast(geo.get())) rebuildCloud(*pc, S.removed, made, *out, ng, na, r);
        else {
            std::vector<unsigned char> keep(S.removed.size());
            for (size_t i = 0; i < keep.size(); ++i) keep[i] = S.removed[i] ? 0 : 1;
            r.removed = keep.size() - size_t(std::count(keep.begin(), keep.end(), 1));
            ng = attr::keepElementsCarrying(withAttributes(geo, out), d, keep, r.error);
            if (!ng) {
                if (r.error.empty()) r.error = "nothing is left";
                return r;
            }
            na = attributesOf(ng);
            ng = bareGeometry(ng);
        }
        r.geometry = withAttributes(ng, na ? na : std::make_shared<Attributes>());
        r.ok = true;
        return r;
    }
    r.geometry = withAttributes(geo, out);
    r.ok = true;
    return r;
}

Result apply(const GeomPtr& gIn, Domain d, const std::vector<std::shared_ptr<Column>>& columns, const std::vector<ON_3dPoint>* moved,
             const std::vector<unsigned char>* removed)
{
    Result r;
    AttrPtr attrs = attributesOf(gIn);
    auto out = std::make_shared<Attributes>(attrs ? *attrs : Attributes());
    for (const auto& c : columns) out = out->with(c);
    GeomPtr geo = bareGeometry(gIn);
    if (moved) {
        geo = movedPoints(*gIn, *moved, r.error);
        if (!geo) return r;
    }
    std::vector<unsigned char> faceRemoved;
    if (removed && (d == Domain::Vertex || d == Domain::Edge) && std::find(removed->begin(), removed->end(), 1) != removed->end()) {  // card 44B
        faceRemoved = attr::facesTouching(*geo, d, *removed);
        removed = &faceRemoved;
        d = Domain::Face;
    }
    if (removed && std::find(removed->begin(), removed->end(), 1) != removed->end()) {
        GeomPtr ng;
        AttrPtr na;
        if (const ON_Mesh* m = ON_Mesh::Cast(geo.get())) rebuildMesh(*m, d, *removed, Made{}, *out, ng, na, r);
        else if (const ON_PointCloud* pc = ON_PointCloud::Cast(geo.get())) rebuildCloud(*pc, *removed, Made{}, *out, ng, na, r);
        else {
            std::vector<unsigned char> keep(removed->size());
            for (size_t i = 0; i < keep.size(); ++i) keep[i] = (*removed)[i] ? 0 : 1;
            ng = attr::keepElementsCarrying(withAttributes(geo, out), d, keep, r.error);
            if (!ng) {
                if (r.error.empty()) r.error = "nothing is left";
                return r;
            }
            na = attributesOf(ng);
            ng = bareGeometry(ng);
        }
        r.geometry = withAttributes(ng, na ? na : std::make_shared<Attributes>());
        r.ok = true;
        return r;
    }
    r.geometry = withAttributes(geo, out);
    r.ok = true;
    return r;
}

std::string check(const GeomPtr& g, Domain d, const std::string& code, const GeomPtr& other)
{
    AttrPtr a = g ? attributesOf(g) : nullptr;
    AttrPtr a2 = other ? attributesOf(other) : nullptr;
    Program prog;
    std::string error;
    if (!compileFor(code, Schema{a.get(), d, a2.get(), other != nullptr}, false, prog, error)) return error;
    return {};
}

bool expressionPerElement(const GeomPtr& g, Domain d, const std::string& text, std::vector<double>& out, std::string& error, const Options& o)
{
    AttrPtr a = attributesOf(g);
    Program prog;
    if (!compileFor(text, Schema{a.get(), d}, true, prog, error)) return false;
    Shared S;
    S.opt = o;
    prepare(S, prog, *g, d);
    out.assign(d == Domain::Detail ? 1 : S.n, 0.0);
    S.out = &out;
    std::vector<Worker> workers;
    runAll(S, workers);
    if (S.stop) {
        dn::interrupted();
        error = "stopped";
        return false;
    }
    if (const size_t fe = S.firstError.load(); fe != size_t(-1))
        for (const Worker& w : workers)
            if (w.errElem == fe) {
                error = "Element " + std::to_string(fe) + ": " + w.err;
                return false;
            }
    return true;
}

const char* languageSummary()
{
    return "Element code runs once per element of the chosen domain (point, face, corner, edge; whole: once). "
           "Statements one a line (or ; between): name = value (a local: a number or a vector), @attr = value (this element's attribute; "
           "@attr:integer / :colour / :group / :vector picks the type of a new one), if c { } elif c { } else { }, for j in 0..10 { } (up to 9), "
           "for j in neighbours / points / faces / near(radius[, count]) { }, while c { }, break, continue, += -= *= /=, # comments. "
           "Read: i (element number), n (count), P (position, a vector; x y z its parts), N (normal; nx ny nz), A B C (the node's inputs), "
           "@attr (this element's), @attr[j] (element j's, in that attribute's own domain), @P[j] / @N[j] (point j), v.x v.y v.z. "
           "Maths: + - * / % ^, and or not, < <= > >= == !=, vec(x,y,z), dot, cross, length, normalize, distance, lerp, clamp, fit(v,a,b,c,d), "
           "smoothstep(a,b,v), min, max, abs, floor, ceil, round, sqrt, pow, exp, log, sin cos tan asin acos atan atan2 (radians; rad(), deg()), sign, "
           "fract, mod, step, if(c,a,b), rand(seed) (this element's), rand(a,b) (the same everywhere), noise(P) (0..1), npoints(), nfaces(), bbmin(), "
           "bbmax(), centre(), neighbourcount(). Change the geometry: @P = ... (move this point), remove() (this point or face; on corners or edges, the faces they belong to), addpoint(p) (gives a "
           "handle), addface(a,b,c[,d]) (point numbers or handles; meshes). Groups are 0/1 attributes: @roof:group = nz > 0.7. Elements run in "
           "parallel and read the geometry as it came in (their own writes excepted); code on the whole runs once and may write any element: @h[j] = ... "
           "A second geometry (the Other input) is read, never changed: @@name (its element nearest this one, in that attribute's domain), "
           "@@name[j], @@P[j] / @@N[j] (its point j), nearest2() / nearest2(p) (its nearest point's number), for j in near2(radius[, count]) { } "
           "(its points round this element), npoints2(), nfaces2().";
}

}  // namespace dn::nodes::code
