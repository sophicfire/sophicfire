// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshPrimitiveCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <vector>

#include "core/PointInput.h"
#include "core/commands/BoxCommand.h"
#include "core/commands/CylinderCommand.h"
#include "core/commands/EllipsoidCommand.h"
#include "core/commands/PlaneCommand.h"
#include "core/commands/RoundSolidCommand.h"
#include "core/commands/SphereCommand.h"

namespace dn {

namespace {

using Kind = PrimitiveShape::Kind;

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool round(Kind k) { return k == Kind::Cylinder || k == Kind::Cone || k == Kind::TruncatedCone; }

std::vector<std::string> optionNames(Kind k)
{
    if (k == Kind::Box) return {"XFaces", "YFaces", "ZFaces"};
    if (k == Kind::Plane) return {"XFaces", "YFaces"};
    if (round(k)) return {"VerticalFaces", "AroundFaces", "CapStyle"};
    return {"VerticalFaces", "AroundFaces"};
}

const char* capName(MeshCapStyle c)
{
    switch (c) {
    case MeshCapStyle::None: return "None";
    case MeshCapStyle::Triangles: return "Triangles";
    case MeshCapStyle::Quads: return "Quads";
    }
    return "";
}

// The fewest faces each count may have.
int least(Kind k, const std::string& option)
{
    if (option == "AroundFaces") return 3;
    if (option == "VerticalFaces") return k == Kind::Torus ? 3 : (k == Kind::Sphere || k == Kind::Ellipsoid) ? 2 : 1;
    return 1;
}

constexpr int kMost = 1000;

std::unique_ptr<Command> innerFor(Kind k)
{
    switch (k) {
    case Kind::Box: return std::make_unique<BoxCommand>();
    case Kind::Plane: return std::make_unique<PlaneCommand>();
    case Kind::Sphere: return std::make_unique<SphereCommand>();
    case Kind::Cylinder: return std::make_unique<CylinderCommand>();
    case Kind::Cone: return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::Cone);
    case Kind::TruncatedCone: return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::TruncatedCone);
    case Kind::Torus: return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::Torus);
    case Kind::Ellipsoid: return std::make_unique<EllipsoidCommand>();
    }
    return nullptr;
}

template <class C> void sinkInto(Command& inner, PrimitiveSink sink)
{
    if (auto* c = dynamic_cast<C*>(&inner)) c->setShapeSink(std::move(sink));
}

}  // namespace

MeshFaceCounts& MeshPrimitiveCommand::remembered(Kind kind)
{
    static std::map<Kind, MeshFaceCounts> counts;
    return counts[kind];
}

MeshPrimitiveCommand::MeshPrimitiveCommand(Kind kind) : m_kind(kind), m_inner(innerFor(kind)), m_counts(remembered(kind))
{
    PrimitiveSink sink = [this](CommandContext& ctx, const PrimitiveShape& s, std::string& why) { return make(ctx, s, why); };
    sinkInto<BoxCommand>(*m_inner, sink);
    sinkInto<PlaneCommand>(*m_inner, sink);
    sinkInto<SphereCommand>(*m_inner, sink);
    sinkInto<CylinderCommand>(*m_inner, sink);
    sinkInto<RoundSolidCommand>(*m_inner, sink);
    sinkInto<EllipsoidCommand>(*m_inner, sink);
}

const char* MeshPrimitiveCommand::name() const
{
    switch (m_kind) {
    case Kind::Box: return "MeshBox";
    case Kind::Plane: return "MeshPlane";
    case Kind::Sphere: return "MeshSphere";
    case Kind::Cylinder: return "MeshCylinder";
    case Kind::Cone: return "MeshCone";
    case Kind::TruncatedCone: return "MeshTruncatedCone";
    case Kind::Torus: return "MeshTorus";
    case Kind::Ellipsoid: return "MeshEllipsoid";
    }
    return "";
}

int* MeshPrimitiveCommand::countFor(const std::string& option)
{
    if (option == "XFaces") return &m_counts.x;
    if (option == "YFaces") return &m_counts.y;
    if (option == "ZFaces") return &m_counts.z;
    if (option == "VerticalFaces") return &m_counts.vertical;
    if (option == "AroundFaces") return &m_counts.around;
    return nullptr;
}

int MeshPrimitiveCommand::countOf(const std::string& option) const
{
    const int* n = const_cast<MeshPrimitiveCommand*>(this)->countFor(option);
    return n ? *n : 0;
}

Prompt MeshPrimitiveCommand::decorated(Prompt p) const
{
    for (const std::string& n : optionNames(m_kind)) {
        if (n == "CapStyle") p.options.push_back({n, capName(m_counts.cap)});
        else p.options.push_back({n, std::to_string(countOf(n))});
    }
    return p;
}

Prompt MeshPrimitiveCommand::valuePrompt() const
{
    Prompt p;
    if (m_pending == "CapStyle") {
        p.text = std::string("Cap style <") + capName(m_counts.cap) + ">";
        p.options = {{"None", ""}, {"Triangles", ""}, {"Quads", ""}};
        return p;
    }
    p.text = "Number of faces (" + m_pending + ") <" + std::to_string(countOf(m_pending)) + ">";
    return p;
}

bool MeshPrimitiveCommand::set(const std::string& option, const std::string& value, std::string& why)
{
    if (option == "CapStyle") {
        const std::string v = lower(value);
        for (MeshCapStyle c : {MeshCapStyle::None, MeshCapStyle::Triangles, MeshCapStyle::Quads})
            if (!v.empty() && lower(capName(c)).rfind(v, 0) == 0) {
                m_counts.cap = c;
                return true;
            }
        why = "Choose None, Triangles or Quads.";
        return false;
    }
    int* n = countFor(option);
    const auto v = parseNumber(value);
    const int lo = least(m_kind, option);
    if (!n || !v || std::abs(*v - std::round(*v)) > 1e-9 || *v < lo || *v > kMost) {
        why = "Type a whole number from " + std::to_string(lo) + " to " + std::to_string(kMost) + ".";
        return false;
    }
    *n = int(std::lround(*v));
    return true;
}

Step MeshPrimitiveCommand::after(Step s)
{
    if (s.state == Step::State::Continue) {
        m_last = s.prompt;
        s.prompt = decorated(std::move(s.prompt));
        return s;
    }
    if (s.state == Step::State::Done && m_made) remembered(m_kind) = m_counts;  // kept only when a mesh was made
    return s;
}

bool MeshPrimitiveCommand::make(CommandContext& ctx, const PrimitiveShape& shape, std::string& why)
{
    auto mesh = meshForShape(shape, m_counts);
    if (!mesh) {
        why = std::string("The ") + name() + " could not be made.";
        return false;
    }
    const ObjectId id = ctx.doc.add(*mesh);
    if (!id) {
        why = std::string("The ") + name() + " could not be added.";
        return false;
    }
    ctx.doc.clearSelection();
    ctx.doc.setSelection({id});
    m_made = true;
    return true;
}

Step MeshPrimitiveCommand::start(CommandContext& ctx, const std::string& args)
{
    return after(m_inner->start(ctx, args));
}

Step MeshPrimitiveCommand::input(CommandContext& ctx, const Input& in)
{
    auto cont = [](Prompt p, std::string msg = {}) { return Step{Step::State::Continue, std::move(p), std::move(msg)}; };
    if (!m_pending.empty()) {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            m_pending.clear();
            return cont(decorated(m_last));
        }
        if (in.kind != Input::Kind::Text) return cont(valuePrompt());
        std::string why;
        if (!set(m_pending, in.text, why)) return cont(valuePrompt(), why);
        m_pending.clear();
        return cont(decorated(m_last));
    }
    if (in.kind == Input::Kind::Text) {
        // A count option by its whole name ("AroundFaces", or "AroundFaces=20"); anything else goes to the
        // primitive's own command (its options are matched there by their first letters).
        const auto eq = in.text.find('=');
        const std::string typed = lower(in.text.substr(0, eq));
        for (const std::string& n : optionNames(m_kind)) {
            if (typed != lower(n)) continue;
            if (eq == std::string::npos) {
                m_pending = n;
                return cont(valuePrompt());
            }
            std::string why;
            if (!set(n, in.text.substr(eq + 1), why)) return cont(decorated(m_last), why);
            return cont(decorated(m_last));
        }
    }
    return after(m_inner->input(ctx, in));
}

Preview MeshPrimitiveCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    return m_inner->preview(ctx, cursor);
}

}  // namespace dn

DN_COMMAND("MeshBox", dn::MeshPrimitiveCommand(dn::PrimitiveShape::Kind::Box))
DN_COMMAND("MeshPlane", dn::MeshPrimitiveCommand(dn::PrimitiveShape::Kind::Plane))
DN_COMMAND("MeshSphere", dn::MeshPrimitiveCommand(dn::PrimitiveShape::Kind::Sphere))
DN_COMMAND("MeshCylinder", dn::MeshPrimitiveCommand(dn::PrimitiveShape::Kind::Cylinder))
DN_COMMAND("MeshCone", dn::MeshPrimitiveCommand(dn::PrimitiveShape::Kind::Cone))
DN_COMMAND("MeshTruncatedCone", dn::MeshPrimitiveCommand(dn::PrimitiveShape::Kind::TruncatedCone))
DN_COMMAND("MeshTorus", dn::MeshPrimitiveCommand(dn::PrimitiveShape::Kind::Torus))
DN_COMMAND("MeshEllipsoid", dn::MeshPrimitiveCommand(dn::PrimitiveShape::Kind::Ellipsoid))
