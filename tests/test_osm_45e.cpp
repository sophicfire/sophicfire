// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45E (docs/commands/procedural_architecture.md, 地图导入): OpenStreetMap XML read as site context. The test map
// tests/data/osm_45e_site.osm is made up for these tests (not OpenStreetMap data): about 500 m square round 31.23 N,
// 121.47 E, with streets, buildings with levels and heights, a courtyard multipolygon, a park, a pond and a stream.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/Measure.h"
#include "core/arch/Osm.h"
#include "testing.h"
#include "timing.h"

using namespace dn::arch;

namespace {

std::string sitePath() { return std::string(DNURBS_SOURCE_DIR) + "/tests/data/osm_45e_site.osm"; }

const osm::Feature* named(const osm::Result& r, const std::string& name)
{
    for (const auto& f : r.features)
        if (f.name == name) return &f;
    return nullptr;
}

double area(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) a += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
    return a / 2;
}

double length(const std::vector<ON_2dPoint>& p)
{
    double l = 0;
    for (size_t i = 1; i < p.size(); ++i) l += p[i].DistanceTo(p[i - 1]);
    return l;
}

int count(const osm::Result& r, osm::Class c)
{
    int n = 0;
    for (const auto& f : r.features) n += f.cls == c;
    return n;
}

const std::string* userText(const osm::Placed& p, const std::string& key)
{
    for (const auto& kv : p.userText)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

}  // namespace

TEST(osm_45e_parse)
{
    osm::Data d;
    std::string why;
    CHECK(osm::readFile(sitePath(), d, why));
    CHECK(why.empty());
    CHECK(d.hasBounds);
    CHECK(d.nodes.size() > 50);
    CHECK(d.ways.size() == 18);
    CHECK(d.relations.size() == 1);
    CHECK(d.relations[0].members.size() == 3);
    CHECK(d.relations[0].members[2].role == "inner");
    CHECK(osm::tagOf(d.relations[0].tags, "name") && *osm::tagOf(d.relations[0].tags, "name") == "Courtyard House");
    // Entities, a deleted node, a note element, a processing instruction, CRLF lines.
    const std::string text =
        "<?xml version=\"1.0\"?>\r\n<osm version=\"0.6\">\r\n <note>words &amp; more</note>\r\n"
        " <node id=\"1\" lat=\"10\" lon=\"20\"><tag k=\"name\" v=\"Caf&#233; &amp; Bar &#x4E2D;\"/></node>\r\n"
        " <node id=\"2\" lat=\"10.001\" lon=\"20\" action=\"delete\"/>\r\n"
        " <node id=\"3\" lat=\"-10.5\" lon=\"-170.25\" visible=\"true\"/>\r\n"
        " <way id=\"5\"><nd ref=\"1\"/><nd ref=\"3\"/><tag k='highway' v='residential'/></way>\r\n</osm>\r\n";
    CHECK(osm::parse(text, d, why));
    CHECK(d.nodes.size() == 2);
    CHECK(d.nodes[0].tags.size() == 1 && d.nodes[0].tags[0].second == "Caf\xC3\xA9 & Bar \xE4\xB8\xAD");
    CHECK(d.nodes[1].lat == -10.5 && d.nodes[1].lon == -170.25);
    CHECK(d.ways.size() == 1 && d.ways[0].refs.size() == 2);
}

TEST(osm_45e_malformed)
{
    struct Bad {
        const char* text;
        const char* says;
    };
    const Bad bad[] = {
        {"", "empty"},
        {"   \n ", "empty"},
        {"{\"elements\": []}", "JSON"},
        {"\x1F\x8B\x08\x00", "gzip"},
        {"\x0A\x0DOSMHeader", "not OpenStreetMap XML"},
        {"<gpx version=\"1.1\"></gpx>", "not an OpenStreetMap file"},
        {"<osmChange version=\"0.6\"></osmChange>", "change file"},
        {"<osm><node id=\"1\" lat=\"1\" lon=\"2\"></osm>", "does not close <node>"},
        {"<osm><node id=\"1\" lat=\"1\" lon=\"2\"/>", "ends before </osm>"},
        {"<osm>\n<node id=\"1\" lon=\"2\"/></osm>", "line 2: node 1 has no lat / lon"},
        {"<osm><node id=\"1\" lat=\"91\" lon=\"2\"/></osm>", "off the earth"},
        {"<osm><node id=\"x\" lat=\"1\" lon=\"2\"/></osm>", "numeric id"},
        {"<osm><nd ref=\"1\"/></osm>", "<nd> outside a way"},
        {"<osm><way id=\"1\"><nd ref=\"a\"/></way></osm>", "numeric ref"},
        {"<osm><node id=\"1\" lat=1 lon=\"2\"/></osm>", "not quoted"},
        {"<osm><node id=\"1\" lat=\"1\" lon=\"2></osm>", "not closed"},
        {"<osm><tag k=\"a\"/></osm>", "<tag> without k and v"},
        {"<osm><relation id=\"1\"><member type=\"area\" ref=\"1\"/></relation></osm>", "type \"area\""},
        {"<osm><node id=\"1\" lat=\"1\" lon=\"2\"><tag k=\"a\" v=\"&bogus;\"/></node></osm>", "entity"},
        {"<osm></osm><node id=\"1\" lat=\"1\" lon=\"2\"/>", "after the end"},
        {"<osm><!-- never closed </osm>", "unclosed comment"},
    };
    for (const Bad& b : bad) {
        osm::Data d;
        std::string why;
        const bool ok = osm::parse(b.text, d, why);
        CHECK(!ok);
        const bool says = why.find(b.says) != std::string::npos;
        CHECK(says);
        if (ok || !says) std::printf("    %s -> %s\n", b.text, why.c_str());
    }
    // A file that does not exist; an OSM file with nothing to import.
    osm::Data d;
    std::string why;
    CHECK(!osm::readFile("/nonexistent/map.osm", d, why) && why.find("cannot read") != std::string::npos);
    CHECK(osm::parse("<osm><node id=\"1\" lat=\"1\" lon=\"2\"/></osm>", d, why));
    osm::Result r;
    CHECK(!osm::features(d, {}, r, why) && why.find("no roads, buildings") != std::string::npos);
    CHECK(osm::parse("<osm/>", d, why));
    CHECK(!osm::features(d, {}, r, why) && why.find("no nodes") != std::string::npos);
}

TEST(osm_45e_projection)
{
    // On the equator one degree of longitude is a * pi / 180 = 111319.49 m; 0.001 degree is 111.3195 m (the tangent
    // plane's sin is 5e-14 shorter).
    {
        const osm::Projection p(0, 0);
        const ON_2dPoint e = p.toLocal(0, 0.001);
        CHECK(std::fabs(e.x - 111.319491) < 1e-5);
        CHECK(std::fabs(e.y) < 1e-6);
        // A degree of latitude at the equator: 110574.3 m (the meridian's radius there is a(1-e^2)); 0.001 degree:
        const ON_2dPoint n = p.toLocal(0.001, 0);
        CHECK(std::fabs(n.y - 110.574) < 2e-3);
    }
    // At 31.23 N: the local radii of the WGS 84 ellipsoid (meridian M, prime vertical N) give the distances of small
    // steps; a 500 m step agrees to a millimetre.
    {
        const double lat0 = 31.23, lon0 = 121.47;
        const double a = 6378137.0, f = 1 / 298.257223563, e2 = f * (2 - f), phi = lat0 * ON_PI / 180;
        const double w = std::sqrt(1 - e2 * std::sin(phi) * std::sin(phi));
        const double N = a / w, M = a * (1 - e2) / (w * w * w);
        const osm::Projection p(lat0, lon0);
        const double dLat = 500 / M * 180 / ON_PI, dLon = 500 / (N * std::cos(phi)) * 180 / ON_PI;
        const ON_2dPoint north = p.toLocal(lat0 + dLat, lon0), east = p.toLocal(lat0, lon0 + dLon);
        CHECK(std::fabs(north.y - 500) < 0.01 && std::fabs(north.x) < 1e-6);
        CHECK(std::fabs(east.x - 500) < 0.01);
        std::printf("    500 m north: %.4f m, 500 m east: %.4f m (y %.4f: the parallel curves away from the tangent)\n", north.y, east.x, east.y);
        // Back again.
        double la = 0, lo = 0;
        p.toGeo(ON_2dPoint(-321.5, 456.25), la, lo);
        const ON_2dPoint q = p.toLocal(la, lo);
        CHECK(q.DistanceTo(ON_2dPoint(-321.5, 456.25)) < 1e-6);
        // The test map's Block A is 30 m by 20 m (its corners rounded to 1e-7 degree, about a centimetre).
        osm::Data d;
        std::string why;
        CHECK(osm::readFile(sitePath(), d, why));
        osm::Result r;
        CHECK(osm::features(d, {}, r, why));
        CHECK(std::fabs(r.lat0 - 31.23) < 1e-6 && std::fabs(r.lon0 - 121.47) < 1e-6);
        const osm::Feature* b = named(r, "Block A");
        CHECK(b && b->loops.size() == 1);
        if (b) {
            ON_BoundingBox bb;
            for (const auto& q2 : b->loops[0]) bb.Set(ON_3dPoint(q2.x, q2.y, 0), true);
            CHECK(std::fabs(bb.m_min.x + 60) < 0.02 && std::fabs(bb.m_max.x + 30) < 0.02);
            CHECK(std::fabs(bb.m_min.y - 20) < 0.02 && std::fabs(bb.m_max.y - 40) < 0.02);
            CHECK(std::fabs(area(b->loops[0]) - 600) < 0.5);
        }
    }
}

TEST(osm_45e_features_and_heights)
{
    osm::Data d;
    std::string why;
    CHECK(osm::readFile(sitePath(), d, why));
    osm::Result r;
    CHECK(osm::features(d, {}, r, why));
    CHECK(r.buildings == 6);
    CHECK(r.roads == 5);  // the bus stop is not a road
    CHECK(r.water == 2);  // the pond and the stream
    CHECK(r.green == 2);
    CHECK(r.warnings.empty());
    CHECK(count(r, osm::Class::Building) == 6);
    // Heights from the tags.
    const osm::Feature* a = named(r, "Block A");
    CHECK(a && a->height == 18 && a->levels == 6 && a->heightFrom == "levels" && a->type == "residential");
    const osm::Feature* office = nullptr;
    const osm::Feature* plain = nullptr;
    const osm::Feature* raised = nullptr;
    for (const auto& f : r.features) {
        if (f.cls != osm::Class::Building) continue;
        if (f.type == "office") office = &f;
        if (f.type == "yes") plain = &f;
        if (f.type == "retail") raised = &f;
    }
    CHECK(office && office->height == 24 && office->heightFrom == "height" && office->levels == 8);
    CHECK(plain && plain->height == 9 && plain->levels == 3 && plain->heightFrom == "default");
    CHECK(raised && raised->height == 12 && raised->base == 4 && raised->levels == 3);
    // Another storey height and default.
    osm::Options o;
    o.storey = 3.5, o.defaultLevels = 2;
    CHECK(osm::features(d, o, r, why));
    CHECK(named(r, "Block A")->height == 21);
    for (const auto& f : r.features)
        if (f.type == "yes") CHECK(f.height == 7);
    // Roads: widths by type, lanes and the width tag.
    CHECK(osm::features(d, {}, r, why));
    const osm::Feature* garden = named(r, "Garden Road");
    CHECK(garden && garden->cls == osm::Class::Road && garden->width == 16 && std::fabs(length(garden->line) - 500) < 0.05);
    CHECK(named(r, "Lake Street")->width == 13);
    for (const auto& f : r.features)
        if (f.type == "service") CHECK(f.width == 5);
    CHECK(named(r, "Clear Brook") && named(r, "Clear Brook")->cls == osm::Class::Water && !named(r, "Clear Brook")->line.empty());
    CHECK(named(r, "Willow Pond") && named(r, "Willow Pond")->cls == osm::Class::Water && named(r, "Willow Pond")->loops.size() == 1);
    CHECK(named(r, "West Park") && named(r, "West Park")->cls == osm::Class::Green && std::fabs(area(named(r, "West Park")->loops[0]) - 120 * 180) < 5);
    // Lengths as people write them.
    double m = 0;
    CHECK(osm::readLength("12", m) && m == 12);
    CHECK(osm::readLength("12.5 m", m) && m == 12.5);
    CHECK(osm::readLength("3,5", m) && m == 3.5);
    CHECK(osm::readLength("40'", m) && std::fabs(m - 12.192) < 1e-9);
    CHECK(osm::readLength("10'6\"", m) && std::fabs(m - 3.2004) < 1e-9);
    CHECK(!osm::readLength("tall", m));
    CHECK(osm::roadWidth("motorway") > osm::roadWidth("primary") && osm::roadWidth("primary") > osm::roadWidth("residential"));
    CHECK(osm::roadWidth("bus_stop") == 0);
    // Only some classes.
    o = osm::Options{};
    o.roads = o.roadAreas = o.green = false;
    CHECK(osm::features(d, o, r, why));
    CHECK(count(r, osm::Class::Road) == 0 && count(r, osm::Class::Green) == 0 && count(r, osm::Class::Building) == 6);
}

TEST(osm_45e_multipolygons)
{
    // The test map's courtyard: two outer ways joined, one inner way; the hole runs clockwise.
    osm::Data d;
    std::string why;
    CHECK(osm::readFile(sitePath(), d, why));
    osm::Result r;
    CHECK(osm::features(d, {}, r, why));
    const osm::Feature* c = named(r, "Courtyard House");
    CHECK(c && c->osmType == 'r' && c->loops.size() == 2);
    if (c && c->loops.size() == 2) {
        CHECK(std::fabs(area(c->loops[0]) - 1600) < 1);
        CHECK(std::fabs(area(c->loops[1]) + 256) < 1);
        CHECK(c->height == 15 && c->levels == 5);
    }
    // Outer ring in three pieces, two of them reversed; two holes; a second outer ring (an island of the same
    // multipolygon); an old style multipolygon (tags on its outer way); a relation with a member missing.
    const std::string text = R"(<osm>
 <node id="1" lat="0" lon="0"/><node id="2" lat="0" lon="0.001"/><node id="3" lat="0.001" lon="0.001"/><node id="4" lat="0.001" lon="0"/>
 <node id="11" lat="0.0001" lon="0.0001"/><node id="12" lat="0.0001" lon="0.0003"/><node id="13" lat="0.0003" lon="0.0003"/><node id="14" lat="0.0003" lon="0.0001"/>
 <node id="21" lat="0.0005" lon="0.0005"/><node id="22" lat="0.0005" lon="0.0008"/><node id="23" lat="0.0008" lon="0.0008"/>
 <node id="31" lat="0.002" lon="0"/><node id="32" lat="0.002" lon="0.0005"/><node id="33" lat="0.0025" lon="0.0005"/>
 <node id="41" lat="0" lon="0.003"/><node id="42" lat="0" lon="0.004"/><node id="43" lat="0.001" lon="0.004"/><node id="44" lat="0.001" lon="0.003"/>
 <node id="51" lat="0.0003" lon="0.0033"/><node id="52" lat="0.0003" lon="0.0037"/><node id="53" lat="0.0007" lon="0.0037"/><node id="54" lat="0.0007" lon="0.0033"/>
 <way id="100"><nd ref="1"/><nd ref="2"/></way>
 <way id="101"><nd ref="3"/><nd ref="2"/></way>
 <way id="102"><nd ref="1"/><nd ref="4"/><nd ref="3"/></way>
 <way id="103"><nd ref="11"/><nd ref="12"/><nd ref="13"/><nd ref="14"/><nd ref="11"/></way>
 <way id="104"><nd ref="21"/><nd ref="22"/><nd ref="23"/><nd ref="21"/></way>
 <way id="105"><nd ref="31"/><nd ref="32"/><nd ref="33"/><nd ref="31"/></way>
 <relation id="200"><member type="way" ref="100" role="outer"/><member type="way" ref="101" role="outer"/><member type="way" ref="102" role="outer"/>
  <member type="way" ref="103" role="inner"/><member type="way" ref="104" role="inner"/><member type="way" ref="105" role="outer"/>
  <tag k="type" v="multipolygon"/><tag k="leisure" v="park"/><tag k="name" v="Split Park"/></relation>
 <way id="110"><nd ref="41"/><nd ref="42"/><nd ref="43"/><nd ref="44"/><nd ref="41"/><tag k="building" v="yes"/><tag k="building:levels" v="4"/></way>
 <way id="111"><nd ref="51"/><nd ref="52"/><nd ref="53"/><nd ref="54"/><nd ref="51"/></way>
 <relation id="201"><member type="way" ref="110" role="outer"/><member type="way" ref="111" role="inner"/><tag k="type" v="multipolygon"/></relation>
 <relation id="202"><member type="way" ref="100" role="outer"/><member type="way" ref="999" role="outer"/><tag k="type" v="multipolygon"/><tag k="natural" v="water"/></relation>
</osm>)";
    CHECK(osm::parse(text, d, why));
    if (!why.empty()) std::printf("    %s\n", why.c_str());
    CHECK(osm::features(d, {}, r, why));
    int parks = 0, holes = 0, buildings = 0, buildingHoles = 0;
    for (const auto& f : r.features) {
        if (f.name == "Split Park") ++parks, holes += int(f.loops.size()) - 1;
        if (f.cls == osm::Class::Building) {
            ++buildings, buildingHoles += int(f.loops.size()) - 1;
            CHECK(f.levels == 4 && f.osmType == 'r');
            CHECK(area(f.loops[0]) > 0 && area(f.loops[1]) < 0);
        }
    }
    CHECK(parks == 2);   // the big ring with its two holes, and the island
    CHECK(holes == 2);
    CHECK(buildings == 1);  // the old style outer way is not taken twice
    CHECK(buildingHoles == 1);
    CHECK(r.openRings == 1);  // relation 202's ring cannot close
    CHECK(!r.warnings.empty());
}

TEST(osm_45e_clipping)
{
    osm::Data d;
    std::string why;
    CHECK(osm::readFile(sitePath(), d, why));
    osm::Result r;
    osm::Options o;
    o.clip = osm::Clip::Radius;
    o.radius = 200;
    CHECK(osm::features(d, o, r, why));
    CHECK(r.buildings == 5);  // the house in the far corner is out
    CHECK(r.clippedOut >= 1);
    for (const auto& f : r.features) {
        for (const auto& l : f.loops)
            for (const auto& p : l)
                if (f.cls != osm::Class::Building) CHECK(p.DistanceTo(ON_2dPoint::Origin) <= 200 + 1e-6);
        for (const auto& p : f.line) CHECK(p.DistanceTo(ON_2dPoint::Origin) <= 200 + 1e-6);
    }
    const osm::Feature* g = named(r, "Garden Road");
    CHECK(g && std::fabs(length(g->line) - 400) < 0.1);
    const osm::Feature* park = named(r, "West Park");
    CHECK(park && area(park->loops[0]) < 120 * 180 - 100 && area(park->loops[0]) > 1000);
    // A box 200 m wide and 300 m deep: the park (from 120 m west) is out, the street at x = -100 is on its edge.
    o.clip = osm::Clip::Box;
    o.boxX = 200, o.boxY = 300;
    CHECK(osm::features(d, o, r, why));
    CHECK(!named(r, "West Park"));
    CHECK(named(r, "Garden Road") && std::fabs(length(named(r, "Garden Road")->line) - 200) < 0.1);
    const osm::Feature* elm = named(r, "Elm Lane");
    CHECK(elm && elm->line.back().x <= 100 + 1e-6);
    // The bent lane cut in two by a narrow box: two pieces.
    o.boxX = 60, o.boxY = 1000;
    CHECK(osm::features(d, o, r, why));
    int lake = 0;
    for (const auto& f : r.features) lake += f.name == "Lake Street";
    CHECK(lake == 0);  // x = -100 is outside a 60 m box
    // Nothing inside.
    o.clip = osm::Clip::Radius;
    o.originGiven = true, o.lat0 = 31.3, o.lon0 = 121.47;  // 7.7 km north
    o.radius = 100;
    CHECK(!osm::features(d, o, r, why) && why.find("inside the clip") != std::string::npos);
}

TEST(osm_45e_geometry)
{
    osm::Data d;
    std::string why;
    CHECK(osm::readFile(sitePath(), d, why));
    osm::Result r;
    CHECK(osm::features(d, {}, r, why));
    osm::GeometryOptions g;
    g.unitScale = 1000;  // a millimetre model
    const auto placed = osm::geometry(r, g);
    int buildings = 0, roads = 0, roadAreas = 0, water = 0, green = 0;
    for (const auto& p : placed) {
        CHECK(p.geometry && p.geometry->IsValid());
        CHECK(p.layer == osm::layerName(p.cls));
        switch (p.cls) {
        case osm::Class::Building: ++buildings; break;
        case osm::Class::Road: ++roads; break;
        case osm::Class::RoadArea: ++roadAreas; break;
        case osm::Class::Water: ++water; break;
        case osm::Class::Green: ++green; break;
        }
        const std::string* cls = userText(p, "class");
        CHECK(cls && *cls == osm::className(r.features[p.feature].cls));
        CHECK(userText(p, "osm:id"));
        if (p.name == "Courtyard House") {
            const auto* b = ON_Brep::Cast(p.geometry.get());
            CHECK(b && b->IsSolid() && b->m_F.Count() == 10);  // 4 + 4 walls, a roof and a floor with the courtyard's hole
            if (b) {
                const double v = dn::brepVolume(*b).value;
                CHECK(std::fabs(v - (1600 - 256) * 15 * 1e9) < 1e-4 * v);
                ON_BoundingBox bb;  // of its corners (the caps' planes reach past their trims)
                for (int v = 0; v < b->m_V.Count(); ++v) bb.Set(b->m_V[v].point, true);
                CHECK(std::fabs(bb.m_max.z - 15000) < 1e-6 && std::fabs(bb.m_min.z) < 1e-6);
                CHECK(std::fabs(bb.m_min.x - 40000) < 20 && std::fabs(bb.m_max.y + 40000) < 20);
            }
            CHECK(*userText(p, "levels") == "5" && *userText(p, "height") == "15" && *userText(p, "type") == "apartments");
            CHECK(*userText(p, "osm:building:levels") == "5" && *userText(p, "osm:id") == "relation/3001");
        }
        if (p.cls == osm::Class::Building && r.features[p.feature].type == "retail") {
            const ON_BoundingBox bb = p.geometry->BoundingBox();
            CHECK(std::fabs(bb.m_min.z - 4000) < 1e-6 && std::fabs(bb.m_max.z - 12000) < 1e-6);
            CHECK(*userText(p, "base") == "4");
        }
        if (p.cls == osm::Class::Road) {
            const std::string* w = userText(p, "width");
            CHECK(w && std::atof(w->c_str()) > 0);
        }
    }
    // Card 46E: the four vehicle roads' surfaces are joined into one carriageway (rounded kerbs at the junctions); the
    // footway keeps a band of its own. One band per road with Options::joinRoads off (osm_46e_roofs_parts_and_junctions).
    CHECK(buildings == 6 && roads == 5 && roadAreas == 2 && green == 2);
    CHECK(water == 2);  // the pond's surface and the stream's band
    // North turned (north 60 degrees from x) and the origin at a model point: the transform goes on every object.
    g.unitScale = 1;
    ON_Xform turn;
    turn.Rotation(-30 * ON_PI / 180, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    g.place = ON_Xform::TranslationTransformation(ON_3dVector(100, 200, 0)) * turn;
    g.roadAreas = false;
    const auto turned = osm::geometry(r, g);
    int lines = 0;
    for (const auto& p : turned) {
        CHECK(p.cls != osm::Class::RoadArea);
        if (p.name == "Garden Road") {
            ++lines;
            const auto* c = ON_Curve::Cast(p.geometry.get());
            CHECK(c);
            if (c) {
                const ON_3dPoint s = c->PointAtStart(), e = c->PointAtEnd();
                const ON_3dVector dir = e - s;
                CHECK(std::fabs(std::atan2(dir.y, dir.x) * 180 / ON_PI + 30) < 1e-3);
                CHECK(std::fabs((s + 0.5 * dir - ON_3dPoint(100, 200, 0.04)).Length()) < 0.05);
            }
        }
    }
    CHECK(lines == 1);
}

// A town-sized file made up on the spot: 50 x 50 blocks of 4 buildings (10 000 buildings, 40 000 points) and 100
// streets. Read, projected and made into objects in well under a second (100 x 100 blocks, 15.5 MB: about 2 s).
TEST(osm_45e_speed)
{
    std::string t = "<osm>\n";
    long long id = 1;
    std::string ways;
    const double step = 0.0009;  // about 100 m
    for (int i = 0; i < 50; ++i)
        for (int j = 0; j < 50; ++j)
            for (int k = 0; k < 4; ++k) {
                const double lat = 31 + i * step + (k / 2) * 0.0003, lon = 121 + j * step + (k % 2) * 0.0003;
                const long long first = id;
                const double d[4][2] = {{0, 0}, {0.0002, 0}, {0.0002, 0.0002}, {0, 0.0002}};
                for (const auto& q : d) {
                    char b[128];
                    std::snprintf(b, sizeof b, "<node id='%lld' lat='%.7f' lon='%.7f'/>\n", id++, lat + q[1], lon + q[0]);
                    t += b;
                }
                char w[320];
                std::snprintf(w, sizeof w,
                              "<way id='%lld'><nd ref='%lld'/><nd ref='%lld'/><nd ref='%lld'/><nd ref='%lld'/><nd ref='%lld'/><tag k='building' "
                              "v='yes'/><tag k='building:levels' v='%d'/></way>\n",
                              id++, first, first + 1, first + 2, first + 3, first, 2 + (i + j + k) % 10);
                ways += w;
            }
    for (int i = 0; i < 100; ++i) {
        const long long a = id++, b = id++;
        char s[256];
        std::snprintf(s, sizeof s, "<node id='%lld' lat='%.7f' lon='121'/><node id='%lld' lat='%.7f' lon='121.09'/>\n", a, 31 + i * step - 0.0001, b,
                      31 + i * step - 0.0001);
        t += s;
        std::snprintf(s, sizeof s, "<way id='%lld'><nd ref='%lld'/><nd ref='%lld'/><tag k='highway' v='residential'/></way>\n", id++, a, b);
        ways += s;
    }
    t += ways + "</osm>\n";
    const auto t0 = std::chrono::steady_clock::now();
    osm::Data d;
    std::string why;
    CHECK(osm::parse(t, d, why));
    const auto t1 = std::chrono::steady_clock::now();
    osm::Result r;
    CHECK(osm::features(d, {}, r, why));
    const auto t2 = std::chrono::steady_clock::now();
    osm::GeometryOptions g;
    g.unitScale = 1000;
    const auto placed = osm::geometry(r, g);
    const auto t3 = std::chrono::steady_clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::printf("    %.1f MB: parse %.0f ms, features %.0f ms, objects %.0f ms (%d buildings, %zu objects)\n", double(t.size()) / 1e6, ms(t0, t1),
                ms(t1, t2), ms(t2, t3), r.buildings, placed.size());
    CHECK(r.buildings == 10000 && r.roads == 100);
    CHECK(placed.size() == 10000 + 200);  // 46E: the 100 streets never cross, so the joined carriageway is still 100 pieces
    CHECK(ms(t0, t3) < testing::loadScaled(60000));
    // 46E: what joining the road surfaces costs (the same file, one band per road).
    osm::Options apart;
    apart.joinRoads = false;
    osm::Result r2;
    const auto t4 = std::chrono::steady_clock::now();
    CHECK(osm::features(d, apart, r2, why));
    std::printf("    features with joined roads %.0f ms, one band per road %.0f ms\n", ms(t1, t2), ms(t4, std::chrono::steady_clock::now()));
}
