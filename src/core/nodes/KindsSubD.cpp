// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD nodes and the tile nodes (docs/commands/subd_nodes_tiles.md; batch 23 card F): a SubD taken apart into its
// control net's points, edges and faces, made from points and faces or a mesh, parts picked by index, normal, area or
// box, and edits (move points, creases, extrude, inset, delete faces, subdivide), each on a copy of the SubD; and
// Tile Unit / Tile Faces, the TileFaces command as nodes. Numbers of points, edges and faces are SubDParts.h's.
#include <algorithm>
#include <cmath>

#include "core/SubD.h"
#include "core/SubDModes.h"
#include "core/SubDNet.h"
#include "core/SubDParts.h"
#include "core/TileFaces.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

const ON_SubD* subdIn(const Data& d, std::string& error)
{
    const ON_SubD* s = ON_SubD::Cast(geometryOf(d));
    if (!s) error = tr("SubD takes a SubD.");
    return s;
}

std::vector<int> indices(const Data& d, int count)
{
    std::vector<long long> v;
    for (const Value& x : d) {
        if (const long long* i = x.asInteger()) v.push_back(*i);
        else if (const auto c = convert(x, Type::Integer); c && c->asInteger()) v.push_back(*c->asInteger());
    }
    return validIndices(v, count);
}

Data integers(const std::vector<int>& list)
{
    Data d;
    for (int i : list) d.push_back(Value::integer(i));
    return d;
}

// The net made a SubD again (shown like `like`), handed over as the node's output.
bool outSubD(RunArgs& a, size_t out, const SubDNet& net, const ON_SubD* like, std::string& error)
{
    std::string why;
    std::unique_ptr<ON_SubD> s = subdOfNet(net, like, &why);
    if (!s) {
        error = why.empty() ? tr("The SubD could not be made.") : tr(why.c_str());
        return false;
    }
    a.out[out].push_back(geometry(std::move(s)));
    return true;
}

// The faces input: its faces, or every face when it is empty.
std::vector<int> facesOrAll(const Data& d, const SubDNet& net)
{
    if (d.empty()) {
        std::vector<int> all(net.faces.size());
        for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
        return all;
    }
    return indices(d, int(net.faces.size()));
}

NodeKind withWords(NodeKind k, const char* description)
{
    addKindDescription(k.key, description);
    return k;
}

std::vector<NodeKind> subdKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("subd.deconstruct", "Deconstruct SubD", "SubD");
        k.inputs = {in("SubD", Type::Geometry)};
        k.outputs = {out("Vertices", Type::Point), out("Edges", Type::Geometry), out("Edge Start", Type::Integer), out("Edge End", Type::Integer),
                     out("Creased", Type::Boolean), out("Faces", Type::Text), out("Centers", Type::Point), out("Normals", Type::Vector),
                     out("Areas", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            const SubDParts p = subdParts(subdNet(*s));
            for (const ON_3dPoint& q : p.points) a.out[0].push_back(Value::point(q));
            for (size_t e = 0; e < p.edges.size(); ++e) {
                const auto [i, j] = p.edges[e];
                a.out[1].push_back(geometry(new ON_LineCurve(p.points[size_t(i)], p.points[size_t(j)])));
                a.out[2].push_back(Value::integer(i));
                a.out[3].push_back(Value::integer(j));
                a.out[4].push_back(Value::boolean(p.creased[e]));
            }
            for (size_t f = 0; f < p.faces.size(); ++f) {
                a.out[5].push_back(Value::text(indexListText(p.faces[f])));
                a.out[6].push_back(Value::point(p.centers[f]));
                a.out[7].push_back(Value::vector(p.normals[f]));
                a.out[8].push_back(Value::number(p.areas[f]));
            }
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A SubD's control net taken apart: points, edges with their two points, faces as point lists with their centres, normals and areas")));
    }
    {
        NodeKind k = kind("subd.construct", "Construct SubD", "SubD");
        k.inputs = {whole("Vertices", Type::Point), whole("Faces", Type::Text), maybe(whole("Creases", Type::Integer))};
        k.outputs = {out("SubD", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            SubDNet net;
            for (const Value& v : a.in[0])
                if (const ON_3dPoint* p = v.asPoint()) net.pts.push_back(*p);
            for (const Value& v : a.in[1]) {
                const std::string t = toText(v);
                const auto list = readIndexList(t);
                if (!list || list->size() < 3) {
                    error = tr("A face is a list of three or more point numbers (\"0,1,2,3\"), not \"%1\".", t);
                    return false;
                }
                for (int i : *list)
                    if (i < 0 || i >= int(net.pts.size())) {
                        error = tr("Face \"%1\" names a point that is not there.", t);
                        return false;
                    }
                net.faces.push_back(*list);
            }
            if (net.faces.empty()) {
                error = tr("Construct SubD needs faces.");
                return false;
            }
            std::string why;
            if (!setSubDCreases(net, indices(a.in[2], int(net.edges().size())), true, &why)) {
                error = why;
                return false;
            }
            return outSubD(a, 0, net, nullptr, error);
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A SubD made from points and faces (each a list of point numbers), with creases on the edges given by number")));
    }
    {
        NodeKind k = kind("subd.from_mesh", "Mesh to SubD", "SubD");
        k.inputs = {in("Mesh", Type::Geometry), in("Creases", Type::Boolean, boolean(false))};
        k.outputs = {out("SubD", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = ON_Mesh::Cast(geometryOf(a.in[0]));
            if (!m) {
                error = tr("Mesh takes a mesh.");
                return false;
            }
            std::string why;
            std::unique_ptr<ON_SubD> s = subdFromMesh(*m, yes(a.in[1]), &why);
            if (!s) {
                error = why.empty() ? tr("The SubD could not be made.") : tr(why.c_str());
                return false;
            }
            a.out[0].push_back(geometry(std::move(s)));
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A SubD whose control net is the mesh (ToSubD); Creases keeps its sharp edges")));
    }
    {
        NodeKind k = kind("subd.to_mesh", "SubD to Mesh", "SubD");
        k.inputs = {in("SubD", Type::Geometry), in("Smooth", Type::Boolean, boolean(true)), in("Level", Type::Integer, integer(2))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            const long long level = integerOf(a.in[2]);
            if (yes(a.in[1]) && (level < 1 || level > 5)) {
                error = tr("Level is from 1 to 5.");
                return false;
            }
            auto m = std::make_unique<ON_Mesh>(yes(a.in[1]) ? subdSurfaceMesh(*s, int(level)) : subdControlNetMesh(*s));
            a.out[0].push_back(geometry(std::move(m)));
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The SubD as a mesh: its smooth surface subdivided Level times, or its control net")));
    }
    {
        NodeKind k = kind("subd.faces_index", "SubD Faces by Index", "SubD");
        k.inputs = {in("SubD", Type::Geometry), whole("Indices", Type::Integer, integer(0))};
        k.outputs = {out("Faces", Type::Integer), out("Centers", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            const SubDNet net = subdNet(*s);
            for (int f : indices(a.in[1], int(net.faces.size()))) {
                a.out[0].push_back(Value::integer(f));
                a.out[1].push_back(Value::point(net.center(f)));
            }
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The SubD's faces with these numbers (a negative one counts from the end), with their centres")));
    }
    {
        NodeKind k = kind("subd.faces_normal", "SubD Faces by Normal", "SubD");
        k.inputs = {in("SubD", Type::Geometry), in("Direction", Type::Vector, vector(0, 0, 1)), in("Angle", Type::Number, num(30))};
        k.outputs = {out("Faces", Type::Integer), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            if (vectorOf(a.in[1]).IsZero()) {
                error = tr("Direction must not be a zero vector.");
                return false;
            }
            const auto f = subdFacesByNormal(subdNet(*s), vectorOf(a.in[1]), number(a.in[2]));
            for (const Value& v : integers(f)) a.out[0].push_back(v);
            a.out[1].push_back(Value::integer((long long)f.size()));
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The SubD's faces whose normal is within Angle degrees of Direction")));
    }
    {
        NodeKind k = kind("subd.faces_area", "SubD Faces by Area", "SubD");
        k.inputs = {in("SubD", Type::Geometry), in("Min", Type::Number, num(0)), in("Max", Type::Number, num(1000000))};
        k.outputs = {out("Faces", Type::Integer), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            const auto f = subdFacesByArea(subdNet(*s), number(a.in[1]), number(a.in[2]));
            for (const Value& v : integers(f)) a.out[0].push_back(v);
            a.out[1].push_back(Value::integer((long long)f.size()));
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The SubD's faces whose area is from Min to Max")));
    }
    {
        NodeKind k = kind("subd.in_box", "SubD Parts in Box", "SubD");
        k.inputs = {in("SubD", Type::Geometry), in("Corner A", Type::Point, point(-1, -1, -1)), in("Corner B", Type::Point, point(1, 1, 1))};
        k.outputs = {out("Vertices", Type::Integer), out("Edges", Type::Integer), out("Faces", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            ON_BoundingBox box;
            box.Set(pointOf(a.in[1]), false);
            box.Set(pointOf(a.in[2]), true);
            const SubDBoxParts p = subdPartsInBox(subdNet(*s), box);
            for (const Value& v : integers(p.points)) a.out[0].push_back(v);
            for (const Value& v : integers(p.edges)) a.out[1].push_back(v);
            for (const Value& v : integers(p.faces)) a.out[2].push_back(v);
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The SubD's points inside the box between Corner A and Corner B, the edges and faces with every point inside")));
    }
    {
        NodeKind k = kind("subd.move", "Move SubD Vertices", "SubD");
        k.inputs = {in("SubD", Type::Geometry), whole("Vertices", Type::Integer, integer(0)), whole("Motion", Type::Vector, vector(0, 0, 1))};
        k.outputs = {out("SubD", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            SubDNet net = subdNet(*s);
            std::vector<long long> raw;
            for (const Value& v : a.in[1])
                if (const auto c = convert(v, Type::Integer); c && c->asInteger()) raw.push_back(*c->asInteger());
            // Each given point with its own motion (not made unique: the motions follow the list as given).
            std::vector<int> pts;
            for (long long i : raw) pts.push_back(int(i < 0 ? i + (long long)net.pts.size() : i));
            std::vector<ON_3dVector> motions;
            for (const Value& v : a.in[2])
                if (const ON_3dVector* d = v.asVector()) motions.push_back(*d);
            std::string why;
            if (!moveSubDPoints(net, pts, motions, &why)) {
                error = why;
                return false;
            }
            return outSubD(a, 0, net, s, error);
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A copy of the SubD with the control points given by number moved (one motion for all, or one each)")));
    }
    {
        NodeKind k = kind("subd.crease", "Set SubD Creases", "SubD");
        k.inputs = {in("SubD", Type::Geometry), whole("Edges", Type::Integer, integer(0)), in("Crease", Type::Boolean, boolean(true))};
        k.outputs = {out("SubD", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            SubDNet net = subdNet(*s);
            std::string why;
            if (!setSubDCreases(net, indices(a.in[1], int(net.edges().size())), yes(a.in[2]), &why)) {
                error = why;
                return false;
            }
            return outSubD(a, 0, net, s, error);
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A copy of the SubD with the edges given by number made creases (or smooth again)")));
    }
    {
        NodeKind k = kind("subd.extrude", "Extrude SubD Faces", "SubD");
        // Card 39J2 (docs/commands/batch39_plan.md): as ExtrudeSubD (39H2): pushed in (a negative distance) each region's
        // rim is inset first (Inset left out: Auto, a fifth of the faces' side; a number: that wide), so the recess has
        // a wall; the warnings (no inset: zero thickness; through another face: self-intersecting; 0) are the node's.
        k.inputs = {in("SubD", Type::Geometry), maybe(whole("Faces", Type::Integer)), in("Distance", Type::Number, num(1)),
                    in("Individual", Type::Boolean, boolean(false)), maybe(in("Inset", Type::Number)), in("Split Angle", Type::Number, num(0))};
        k.outputs = {out("SubD", Type::Geometry), out("Top Faces", Type::Integer), out("Side Faces", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            SubDNet net = subdNet(*s);
            const std::vector<int> faces = facesOrAll(a.in[1], net);
            if (faces.empty()) {
                error = tr("No faces to extrude.");
                return false;
            }
            std::string why;
            const double d = number(a.in[2]);
            FaceExtrude how;
            how.individual = yes(a.in[3]);
            how.inset = a.in[4].empty() ? -1 : std::max(0.0, number(a.in[4]));
            how.splitAngle = std::clamp(number(a.in[5]), 0.0, 180.0);
            const size_t before = net.faces.size();
            FaceExtrudeReport rep;
            if (!extrudeFacesInset(net, faces, d, ON_3dVector::ZeroVector, how, rep, why)) {
                error = tr(why.c_str());
                return false;
            }
            for (const auto& w : rep.warnings) a.warnings.push_back(w);
            if (!outSubD(a, 0, net, s, error)) return false;
            for (const Value& v : integers(faces)) a.out[1].push_back(v);
            std::vector<int> sides;  // every face made: the inset ring and the side faces
            for (size_t f = before; f < net.faces.size(); ++f) sides.push_back(int(f));
            for (const Value& v : integers(sides)) a.out[2].push_back(v);
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A copy of the SubD with faces pushed out along their normals and side faces grown round them (no faces given: all)")));
    }
    {
        NodeKind k = kind("subd.inset", "Inset SubD Faces", "SubD");
        k.inputs = {in("SubD", Type::Geometry), maybe(whole("Faces", Type::Integer)), in("Fraction", Type::Number, num(0.25))};
        k.outputs = {out("SubD", Type::Geometry), out("Inner Faces", Type::Integer), out("Ring Faces", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            SubDNet net = subdNet(*s);
            const std::vector<int> faces = facesOrAll(a.in[1], net);
            std::string why;
            const auto ring = insetSubDFaces(net, faces, number(a.in[2]), &why);
            if (!why.empty()) {
                error = why;
                return false;
            }
            if (!outSubD(a, 0, net, s, error)) return false;
            for (const Value& v : integers(faces)) a.out[1].push_back(v);
            for (const Value& v : integers(ring)) a.out[2].push_back(v);
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A copy of the SubD with each face shrunk towards its middle by Fraction and a ring of faces round it (no faces given: all)")));
    }
    {
        NodeKind k = kind("subd.delete", "Delete SubD Faces", "SubD");
        k.inputs = {in("SubD", Type::Geometry), whole("Faces", Type::Integer, integer(0))};
        k.outputs = {out("SubD", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            SubDNet net = subdNet(*s);
            deleteFaces(net, indices(a.in[1], int(net.faces.size())));
            return outSubD(a, 0, net, s, error);
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A copy of the SubD without the faces given by number")));
    }
    {
        NodeKind k = kind("subd.subdivide", "Subdivide SubD", "SubD");
        k.inputs = {in("SubD", Type::Geometry), in("Level", Type::Integer, integer(1))};
        k.outputs = {out("SubD", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_SubD* s = subdIn(a.in[0], error);
            if (!s) return false;
            const long long level = integerOf(a.in[1]);
            if (level < 1 || level > 4) {
                error = tr("Level is from 1 to 4.");
                return false;
            }
            std::string why;
            std::unique_ptr<ON_SubD> r = subdAppliedLevel(*s, int(level), &why);
            if (!r) {
                error = why.empty() ? tr("The SubD could not be subdivided.") : tr(why.c_str());
                return false;
            }
            a.out[0].push_back(geometry(std::move(r)));
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The SubD subdivided Level times, that made its control net (the same smooth surface, about four times the faces each time)")));
    }
    {
        NodeKind k = kind("subd.tile_unit", "Tile Unit", "SubD");
        k.inputs = {in("Name", Type::Text, text("honeycomb"))};
        k.outputs = {out("Unit", Type::Geometry), out("Names", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string name = words(a.in[0]);
            const auto unit = tileUnit(name);
            if (!unit) {
                error = tr("There is no tile unit \"%1\".", name);
                return false;
            }
            a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(*unit)));
            if (a.item == 0)
                for (const std::string& n : tileAllNames()) a.out[1].push_back(Value::text(n));
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A tile unit by name: a built-in one (weave_plain, chainmail_4in1, lattice_cubic, perf_round, quilt_tufted ... Names lists them all) or one saved with SaveTile")));
    }
    {
        NodeKind k = kind("subd.tile_faces", "Tile Faces", "SubD");
        k.inputs = {in("Geometry", Type::Geometry), in("Unit", Type::Geometry), in("Thickness", Type::Number, num(1)),
                    in("Offset", Type::Number, num(0)), in("Rotate", Type::Integer, integer(0)),
                    in("Rotate Alternate", Type::Boolean, boolean(false)), in("Flip Alternate", Type::Boolean, boolean(false)),
                    in("Smooth", Type::Boolean, boolean(false)), in("Weld", Type::Boolean, boolean(true)),
                    in("Triangles", Type::Boolean, boolean(true)), in("As SubD", Type::Boolean, boolean(false)),
                    in("Level", Type::Integer, integer(2)), in("Random Rotate", Type::Boolean, boolean(false)),
                    in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Tiles", Type::Geometry), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            TileOptions o;
            o.thickness = number(a.in[2]);
            o.offset = number(a.in[3]);
            o.rotate = int(integerOf(a.in[4]));
            o.rotateAlternate = yes(a.in[5]);
            o.flipAlternate = yes(a.in[6]);
            o.smooth = yes(a.in[7]);
            o.weld = yes(a.in[8]);
            o.triangles = yes(a.in[9]);
            o.asSubD = yes(a.in[10]);
            // Card TILE-LIB: welded and smoothed as one (a SubD output is its own smoothing: its net the welded tiles).
            o.level = o.asSubD ? 0 : int(std::clamp<long long>(integerOf(a.in[11]), 0, 4));
            o.randomRotate = yes(a.in[12]);
            o.seed = unsigned(std::max<long long>(0, integerOf(a.in[13])));
            if (o.rotate % 90 != 0) {
                error = tr("Rotate is 0, 90, 180 or 270.");
                return false;
            }
            TileCage cage;
            if (const ON_SubD* s = ON_SubD::Cast(g)) cage = tileCageOfSubD(*s, o.smooth);
            else if (const ON_Mesh* m = ON_Mesh::Cast(g)) cage = tileCageOfMesh(*m);
            else {
                error = tr("Geometry takes a SubD or a mesh.");
                return false;
            }
            const ON_Mesh* unitIn = ON_Mesh::Cast(geometryOf(a.in[1]));
            if (!unitIn) {
                error = tr("Unit takes a mesh (a Tile Unit node's).");
                return false;
            }
            const ON_Mesh unit = tileUnitMesh(*unitIn);
            if (unit.m_F.Count() == 0) {
                error = tr("Unit takes a mesh (a Tile Unit node's).");
                return false;
            }
            if (cage.faces.size() > 20000 || double(cage.faces.size()) * unit.m_V.Count() > 5e6 ||
                double(cage.faces.size()) * unit.m_F.Count() * std::pow(4.0, o.level) > 4e6) {
                error = tr("Too many tiles: at most 5 million points in all.");
                return false;
            }
            TileResult r = tileFaces(cage, unit, o);
            if (r.tiles == 0) {
                error = tr("No face could take a tile (only four-sided faces, and three-sided ones with Triangles).");
                return false;
            }
            if (r.skipped && a.item == 0) a.warnings.push_back(tr("%1 faces with more than four sides were left without a tile.", std::to_string(r.skipped)));
            if (o.asSubD) {
                std::string why;
                std::unique_ptr<ON_SubD> s = subdFromMesh(r.mesh, false, &why);
                if (!s) {
                    error = why.empty() ? tr("The SubD could not be made.") : tr(why.c_str());
                    return false;
                }
                a.out[0].push_back(geometry(std::move(s)));
            } else {
                a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(std::move(r.mesh))));
            }
            a.out[1].push_back(Value::integer(r.tiles));
            return true;
        };
        ks.push_back(withWords(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Every face of a SubD's control net or a mesh given the tile unit, fitted between the face and the face moved Thickness along the normals; the tiles welded and smoothed Level times as one")));
    }
    return ks;
}

// The words these kinds use, for the translation table (the editor translates names, ports and the category).
[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Deconstruct SubD"), QT_TRANSLATE_NOOP("DNURBS", "Construct SubD"),
    QT_TRANSLATE_NOOP("DNURBS", "Mesh to SubD"), QT_TRANSLATE_NOOP("DNURBS", "SubD to Mesh"),
    QT_TRANSLATE_NOOP("DNURBS", "SubD Faces by Index"), QT_TRANSLATE_NOOP("DNURBS", "SubD Faces by Normal"),
    QT_TRANSLATE_NOOP("DNURBS", "SubD Faces by Area"), QT_TRANSLATE_NOOP("DNURBS", "SubD Parts in Box"),
    QT_TRANSLATE_NOOP("DNURBS", "Move SubD Vertices"), QT_TRANSLATE_NOOP("DNURBS", "Set SubD Creases"),
    QT_TRANSLATE_NOOP("DNURBS", "Extrude SubD Faces"), QT_TRANSLATE_NOOP("DNURBS", "Inset SubD Faces"),
    QT_TRANSLATE_NOOP("DNURBS", "Delete SubD Faces"), QT_TRANSLATE_NOOP("DNURBS", "Subdivide SubD"),
    QT_TRANSLATE_NOOP("DNURBS", "Tile Unit"), QT_TRANSLATE_NOOP("DNURBS", "Tile Faces"),
    QT_TRANSLATE_NOOP("DNURBS", "SubD"), QT_TRANSLATE_NOOP("DNURBS", "Vertices"), QT_TRANSLATE_NOOP("DNURBS", "Edges"),
    QT_TRANSLATE_NOOP("DNURBS", "Edge Start"), QT_TRANSLATE_NOOP("DNURBS", "Edge End"), QT_TRANSLATE_NOOP("DNURBS", "Creased"),
    QT_TRANSLATE_NOOP("DNURBS", "Faces"), QT_TRANSLATE_NOOP("DNURBS", "Centers"), QT_TRANSLATE_NOOP("DNURBS", "Normals"),
    QT_TRANSLATE_NOOP("DNURBS", "Areas"), QT_TRANSLATE_NOOP("DNURBS", "Creases"), QT_TRANSLATE_NOOP("DNURBS", "Mesh"),
    QT_TRANSLATE_NOOP("DNURBS", "Smooth"), QT_TRANSLATE_NOOP("DNURBS", "Level"), QT_TRANSLATE_NOOP("DNURBS", "Indices"),
    QT_TRANSLATE_NOOP("DNURBS", "Direction"), QT_TRANSLATE_NOOP("DNURBS", "Angle"), QT_TRANSLATE_NOOP("DNURBS", "Count"),
    QT_TRANSLATE_NOOP("DNURBS", "Min"), QT_TRANSLATE_NOOP("DNURBS", "Max"), QT_TRANSLATE_NOOP("DNURBS", "Corner A"),
    QT_TRANSLATE_NOOP("DNURBS", "Corner B"), QT_TRANSLATE_NOOP("DNURBS", "Motion"), QT_TRANSLATE_NOOP("DNURBS", "Crease"),
    QT_TRANSLATE_NOOP("DNURBS", "Distance"), QT_TRANSLATE_NOOP("DNURBS", "Individual"), QT_TRANSLATE_NOOP("DNURBS", "Top Faces"),
    QT_TRANSLATE_NOOP("DNURBS", "Side Faces"), QT_TRANSLATE_NOOP("DNURBS", "Fraction"), QT_TRANSLATE_NOOP("DNURBS", "Inner Faces"),
    QT_TRANSLATE_NOOP("DNURBS", "Ring Faces"), QT_TRANSLATE_NOOP("DNURBS", "Name"), QT_TRANSLATE_NOOP("DNURBS", "Unit"),
    QT_TRANSLATE_NOOP("DNURBS", "Names"), QT_TRANSLATE_NOOP("DNURBS", "Geometry"), QT_TRANSLATE_NOOP("DNURBS", "Thickness"),
    QT_TRANSLATE_NOOP("DNURBS", "Offset"), QT_TRANSLATE_NOOP("DNURBS", "Rotate"), QT_TRANSLATE_NOOP("DNURBS", "Rotate Alternate"),
    QT_TRANSLATE_NOOP("DNURBS", "Flip Alternate"), QT_TRANSLATE_NOOP("DNURBS", "Weld"), QT_TRANSLATE_NOOP("DNURBS", "Triangles"),
    QT_TRANSLATE_NOOP("DNURBS", "As SubD"), QT_TRANSLATE_NOOP("DNURBS", "Tiles"), QT_TRANSLATE_NOOP("DNURBS", "Random Rotate"),
    QT_TRANSLATE_NOOP("DNURBS", "Seed"),
};

}  // namespace

// Made when the list of kinds is first used (NodeKinds.h, addKindSource).
[[maybe_unused]] const bool subdKindsAdded = addKindSource([] { return subdKinds(); });

}  // namespace dn::nodes::kindlib
