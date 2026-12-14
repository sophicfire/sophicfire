// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45E (docs/commands/procedural_architecture.md, 地图导入): OpenStreetMap XML files (.osm) the user downloaded
// themselves, read into the model as site context. Never fetched from the network: only a file on disk (or its text).
//
//  - parse(): our own small XML reader for the format's public description (osm > bounds, node, way > nd, relation >
//    member, tag). Malformed files are refused with the line and what is wrong; entities deleted in an editor
//    (action="delete", visible="false") are left out.
//  - Projection: latitude / longitude to metres east and north of a site origin on the WGS 84 ellipsoid's tangent plane
//    there (exact through earth-centred coordinates, not a spherical approximation).
//  - features(): roads by their highway type (centre lines with a width from the width / lanes tags or the type's
//    default), building outlines with heights (height, building:levels times a storey height, or a default; min_height
//    lifts a part), water and green areas, multipolygon relations with holes (outer and inner ways joined into rings,
//    courtyards). Names and every tag are kept. Clipped to a radius or a box round the origin: roads and areas are cut
//    at the edge, buildings are kept whole when their middle is inside (half a building looks wrong in a site model).
//  - geometry(): the features as model objects in the model's unit (buildings as closed polysurfaces extruded from
//    their outlines, courtyards as holes; planar water / green / road surfaces; road centre lines), each with its layer,
//    name and user text (class, type, name, levels, height ..., and the diagram role: context, guide, water, landscape).
// Plain C++ and openNURBS, no Qt.

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::arch::osm {

using Tags = std::vector<std::pair<std::string, std::string>>;
const std::string* tagOf(const Tags& t, const std::string& key);

struct Node {
    long long id = 0;
    double lat = 0, lon = 0;
    Tags tags;
};
struct Way {
    long long id = 0;
    std::vector<long long> refs;
    Tags tags;
};
struct Member {
    char type = 'w';  // 'n', 'w', 'r'
    long long ref = 0;
    std::string role;
};
struct Relation {
    long long id = 0;
    std::vector<Member> members;
    Tags tags;
};
struct Data {
    std::vector<Node> nodes;
    std::vector<Way> ways;
    std::vector<Relation> relations;
    bool hasBounds = false;
    double minLat = 0, minLon = 0, maxLat = 0, maxLon = 0;
    std::string generator;
};

// The file's text read into `out`; false with `why` ("line 12: ...") when it is not an OSM XML file or is malformed.
bool parse(const std::string& text, Data& out, std::string& why);
// The file at `path` read and parsed (why: cannot be read / is a .pbf / ...).
bool readFile(const std::string& path, Data& out, std::string& why);

// The tangent plane at (lat0, lon0) on the WGS 84 ellipsoid: east (x) and north (y) in metres.
class Projection {
public:
    Projection(double lat0, double lon0);
    ON_2dPoint toLocal(double lat, double lon) const;
    void toGeo(const ON_2dPoint& p, double& lat, double& lon) const;  // back (on the ellipsoid, height 0)
    double lat0() const { return m_lat0; }
    double lon0() const { return m_lon0; }

private:
    double m_lat0, m_lon0;
    ON_3dPoint m_origin;            // earth-centred coordinates of the origin
    ON_3dVector m_east, m_north, m_up;
};

enum class Class { Road, RoadArea, Building, Water, Green };
const char* className(Class c);  // "road", "road area", "building", "water", "green"
// The layer each class goes on ("Roads", "Road Areas", "Buildings", "Water", "Green").
const char* layerName(Class c);

// A road's default width (metres, the whole carriageway and its edges) by its highway type; 0 for unknown types.
double roadWidth(const std::string& highway);
// "12", "12 m", "12.5m", "40'", "40 ft", "3,5" -> metres; false when not a length.
bool readLength(const std::string& text, double& metres);

struct Feature {
    Class cls = Class::Building;
    std::string type;     // the tag value that made it ("residential", "yes", "apartments", "water", "park" ...)
    std::string name;     // name (or name:en, ref)
    char osmType = 'w';   // 'w' way, 'r' relation
    long long osmId = 0;
    std::vector<ON_2dPoint> line;                  // roads (and waterway lines): the centre line, metres
    std::vector<std::vector<ON_2dPoint>> loops;    // areas: the outer ring (counterclockwise) then its holes (clockwise)
    double width = 0;          // roads, metres
    double height = 0;         // buildings, metres above the base
    double base = 0;           // buildings: min_height (metres)
    int levels = 0;            // buildings: the levels used (from the tag, or the height / storey, or the default)
    std::string heightFrom;    // "height", "levels", "default"
    // Card 46E: the roof from roof:shape (as 45A's type: gable, hip, shed, half-hip, mansard; empty: flat), its height
    // (roof:height, else roof:levels times the storey; 0: from a 30 degree pitch) and where the walls stop (eave, metres;
    // 0: height less the roof's height, worked out with the outline).
    std::string roof, roofShape;  // 45A's type; the tag as written
    double roofHeight = 0, eave = 0;
    double roofDirection = -1;    // roof:direction (degrees from north the slope faces down), -1: none
    bool hasParts = false;        // an outline drawn by its building:part ways (no mass of its own)
    bool joined = false;          // a road whose surface is in the joined carriageway (no band of its own)
    Tags tags;
};

enum class Clip { None, Radius, Box };

struct Options {
    bool originGiven = false;  // else the bounds' middle (or the data's)
    double lat0 = 0, lon0 = 0;
    Clip clip = Clip::None;
    double radius = 250;           // metres (Clip::Radius)
    double boxX = 500, boxY = 500; // metres, the box's full width (east) and depth (north), round the origin
    double storey = 3.0;           // metres per level
    int defaultLevels = 3;         // buildings without height or levels
    bool roads = true, roadAreas = true, buildings = true, water = true, green = true;
    // Card 46E: road surfaces joined at junctions (45B's carriageway: one surface, kerb corners rounded, nothing
    // overlapping) for the vehicle roads; paths and tracks keep their own bands. False: a band per road (45E).
    bool joinRoads = true;
    double kerbRadius = 6;         // metres
};

struct Result {
    std::vector<Feature> features;
    double lat0 = 0, lon0 = 0;     // the origin used
    int buildings = 0, roads = 0, water = 0, green = 0, roadAreas = 0;
    int clippedOut = 0;            // features wholly outside the clip
    int openRings = 0;             // multipolygon rings that did not close (left out)
    int missingNodes = 0;          // ways naming nodes the file does not have (those points left out)
    int outlinesWithParts = 0;     // building outlines drawn by their building:part ways (46E)
    int roofs = 0;                 // buildings with a roof shape (46E)
    std::vector<std::string> warnings;
};

// The features of the data, in metres round the origin. False with `why` when nothing could be read.
bool features(const Data& d, const Options& o, Result& r, std::string& why);

// ---- as model geometry
struct Placed {
    std::unique_ptr<ON_Geometry> geometry;
    Class cls = Class::Building;
    std::string layer;   // layerName(cls)
    std::string name;
    Tags userText;       // class, type, name, levels, height, width, osm:id, every tag as "osm:<key>", Diagram.Role
    size_t feature = 0;  // index into Result::features
};
struct GeometryOptions {
    double unitScale = 1;   // model units per metre
    ON_Xform place = ON_Xform::IdentityTransformation;  // after scaling (north rotation, the model point)
    double tolerance = 0.001;
    bool roads = true, roadAreas = true;  // road centre lines; road surfaces (bands round them)
    bool roofs = true;                    // 46E: roof:shape as 45A roofs on the masses (false: flat-topped masses)
};
std::vector<Placed> geometry(const Result& r, const GeometryOptions& g);

// The layers' display colours (quiet context: light grey masses, grey roads, pale blue water, pale green).
ON_Color layerColour(Class c);

}  // namespace dn::arch::osm
