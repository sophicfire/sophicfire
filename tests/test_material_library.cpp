// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-MAT2 (docs/commands/render_window.md, "卡 THREE-MAT2"): the Materials panel's library and the user text
// it writes (material.Name, .Metallic, .Roughness, .Opacity, the colour), its undo, Remove giving the old colour back,
// and glTF / USD export carrying the values (core/SceneExport.cpp).
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>

#include <unistd.h>

#include "core/Document.h"
#include "core/MaterialLibrary.h"
#include "core/SceneExport.h"
#include "testing.h"

namespace {
std::string userKey(const dn::Document& doc, dn::ObjectId id, const std::string& k)
{
    for (const auto& [a, b] : doc.find(id)->userStrings)
        if (a == k) return b;
    return {};
}
dn::ObjectId box(dn::Document& doc)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1000, 0, 0), ON_3dPoint(1000, 1000, 0), ON_3dPoint(0, 1000, 0), ON_3dPoint(0, 0, 1000), ON_3dPoint(1000, 0, 1000), ON_3dPoint(1000, 1000, 1000), ON_3dPoint(0, 1000, 1000)};
    ON_Brep* b = ON_BrepBox(c);
    const dn::ObjectId id = doc.add(*b);
    delete b;
    return id;
}
}  // namespace

TEST(material_library_presets)
{
    namespace ml = dn::matlib;
    // Card THREE-MAT3: 108 in 12 groups, none empty.
    CHECK(ml::presets().size() == 108);
    std::set<std::string> ids, groups(ml::groups().begin(), ml::groups().end());
    std::map<std::string, int> perGroup;
    for (const auto& p : ml::presets()) {
        ids.insert(p.id);
        CHECK(groups.count(p.group) == 1);
        CHECK(std::string(p.colour).size() == 7);
        ++perGroup[p.group];
    }
    CHECK(ids.size() == 108);
    CHECK(ml::groups().size() == 12);
    for (const auto& g : ml::groups()) CHECK(perGroup[g] >= 3);
    CHECK(ml::preset(" Brushed Steel ") && std::string(ml::preset("brushed steel")->id) == "brushed steel");
    CHECK(ml::preset("unobtainium") == nullptr);
    CHECK(ml::preset("clear glass")->transmission == 1);
    CHECK(ml::nearestPreset(0, 0.1, 0.3) == "glass");
    CHECK(ml::nearestPreset(1, 0.3, 1) == "steel");
    CHECK(ml::hexOf(ml::colourOf("#d48a62")) == "#d48a62");
}

TEST(material_library_keys_undo_and_export)
{
    namespace ml = dn::matlib;
    dn::Document doc;
    const dn::ObjectId a = box(doc), b = box(doc);
    doc.setObjectColor(b, ON_Color(10, 20, 30));
    doc.beginUndo("Material Copper");
    CHECK(ml::assign(doc, {a, b}, *ml::preset("copper")) == 2);
    doc.endUndo();
    CHECK(userKey(doc, a, "material.Name") == "copper");
    CHECK(userKey(doc, a, "material.Metallic") == "1");
    CHECK(userKey(doc, a, "material.Roughness") == "0.25");
    CHECK(userKey(doc, a, "material.Opacity") == "1");
    CHECK(userKey(doc, a, "material.PreviousColour") == "layer");
    CHECK(userKey(doc, b, "material.PreviousColour") == "#0a141e");
    CHECK(doc.displayColor(*doc.find(a)) == ml::colourOf("#d48a62"));
    const auto got = ml::assigned(doc, *doc.find(a));
    CHECK(got && got->name == "copper" && got->metallic == 1 && std::fabs(got->roughness - 0.25) < 1e-9);
    CHECK(ml::summary(doc, {a, b}) == "copper");

    // A second material keeps the first colour to go back to.
    doc.beginUndo("Material Glass");
    ml::assign(doc, {b}, *ml::preset("glass"));
    doc.endUndo();
    CHECK(userKey(doc, b, "material.PreviousColour") == "#0a141e");
    CHECK(ml::summary(doc, {a, b}) == "mixed");

    // Values: only on objects that have a material; clamped.
    const dn::ObjectId c = box(doc);
    doc.beginUndo("Roughness");
    CHECK(ml::setValue(doc, {a, c}, "Roughness", 1.7) == 1);
    CHECK(ml::setValue(doc, {a}, "Colour", 0.3) == 0);
    doc.endUndo();
    CHECK(userKey(doc, a, "material.Roughness") == "1");
    CHECK(userKey(doc, c, "material.Roughness").empty());

    // Export: glTF and USD carry the values as PBR, and the name.
    doc.beginUndo("Values");
    ml::setValue(doc, {a}, "Roughness", 0.35);
    ml::setValue(doc, {a}, "Opacity", 0.5);
    doc.endUndo();
    const auto usd = dn::exportObjectFile(doc, a, dn::SceneFormat::Usda);
    CHECK(usd.ok);
    CHECK(usd.bytes.find("inputs:metallic = 1") != std::string::npos);
    CHECK(usd.bytes.find("inputs:roughness = 0.35") != std::string::npos);
    CHECK(usd.bytes.find("inputs:opacity = 0.5") != std::string::npos);
    CHECK(usd.bytes.find("\"copper\"") != std::string::npos);
    const auto glb = dn::exportObjectFile(doc, a, dn::SceneFormat::Glb);
    CHECK(glb.ok);
    CHECK(glb.bytes.find("\"metallicFactor\":1") != std::string::npos);
    CHECK(glb.bytes.find("\"roughnessFactor\":0.3499999") != std::string::npos);
    CHECK(glb.bytes.find("\"material.Name\":\"copper\"") != std::string::npos);

    // Remove: keys gone, the colour from before back; undo brings the material back.
    doc.beginUndo("Remove Material");
    CHECK(ml::remove(doc, {a, b, c}) == 2);
    doc.endUndo();
    CHECK(userKey(doc, a, "material.Name").empty() && userKey(doc, a, "material.Roughness").empty());
    CHECK(doc.find(a)->color == ON_Color::UnsetColor);
    CHECK(doc.displayColor(*doc.find(b)) == ON_Color(10, 20, 30));
    CHECK(ml::summary(doc, {a, b}) == "none");
    CHECK(doc.undo());
    CHECK(userKey(doc, b, "material.Name") == "glass");
    CHECK(doc.undo() && doc.undo() && doc.undo());
    CHECK(userKey(doc, b, "material.Name") == "copper");
    CHECK(doc.undo());
    CHECK(userKey(doc, a, "material.Name").empty());
    CHECK(doc.displayColor(*doc.find(b)) == ON_Color(10, 20, 30));
}

// Card THREE-TEX: the user's own images on a material: the keys (absolute path, the path from the 3dm's folder, tile,
// turn), plaster under an image given to an object with no material, white colour under a colour image, Remove taking
// them away, the relative paths written before a save, finding a moved file, and which files the render window serves.
TEST(material_library_textures)
{
    namespace ml = dn::matlib;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("sf_tex_" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root / "project" / "textures");
    fs::create_directories(root / "elsewhere");
    const std::string inside = (root / "project" / "textures" / "bricks.png").string();
    const std::string outside = (root / "elsewhere" / "stone.jpg").string();
    for (const std::string& f : {inside, outside}) std::ofstream(f) << "x";
    const std::string folder = (root / "project").string();

    dn::Document doc;
    const dn::ObjectId a = box(doc), b = box(doc);
    doc.beginUndo("tex");
    CHECK(ml::setTexture(doc, {a}, "Map", inside, folder) == 1);
    doc.endUndo();
    CHECK(userKey(doc, a, "material.Map") == inside);
    CHECK(userKey(doc, a, "material.MapRelative") == "textures/bricks.png");
    CHECK(userKey(doc, a, "material.Name") == "plaster");  // an image alone: plaster under it
    CHECK(doc.find(a)->color == ON_Color(255, 255, 255));  // the image is the colour
    CHECK(ml::setTexture(doc, {a}, "Bogus", inside, folder) == 0);
    CHECK(ml::setTile(doc, {a}, 0.24, 0.12) == 1);
    CHECK(userKey(doc, a, "material.TileSize") == "0.24,0.12");
    CHECK(ml::setTile(doc, {b}, 1, 1) == 0);  // no image: no tile
    CHECK(ml::setTile(doc, {a}, 0, 1) == 0);
    CHECK(ml::setTileRotation(doc, {a}, 90) == 1);
    ml::Textures t = ml::textures(*doc.find(a));
    CHECK(t.any() && t.map == inside && std::abs(t.tileW - 0.24) < 1e-9 && std::abs(t.tileH - 0.12) < 1e-9 && std::abs(t.rotation - 90) < 1e-9);
    // Outside the folder: no relative path.
    CHECK(ml::setTexture(doc, {a}, "NormalMap", outside, folder) == 1);
    CHECK(userKey(doc, a, "material.NormalMap") == outside);
    CHECK(userKey(doc, a, "material.NormalMapRelative").empty());
    CHECK(ml::relativeInside(outside, folder).empty());
    CHECK(ml::relativeInside(inside, folder) == "textures/bricks.png");
    // A preset given later keeps the image and the white colour.
    ml::assign(doc, {a}, *ml::preset("brick"));
    CHECK(userKey(doc, a, "material.Name") == "brick");
    CHECK(userKey(doc, a, "material.Map") == inside);
    CHECK(doc.find(a)->color == ON_Color(255, 255, 255));

    // References, and resolving: as stored; moved with the project (relative); a file of the same name in the folder.
    const auto refs = ml::textureReferences(doc);
    CHECK(refs.size() == 2);
    CHECK(ml::resolveTexture(inside, "textures/bricks.png", folder) == inside);
    const fs::path moved = root / "moved";
    fs::create_directories(moved / "textures");
    std::ofstream((moved / "textures" / "bricks.png").string()) << "x";
    CHECK(ml::resolveTexture("/no/such/place/bricks.png", "textures/bricks.png", moved.string()) == (moved / "textures" / "bricks.png").string());
    std::ofstream((moved / "stone.jpg").string()) << "x";
    CHECK(ml::resolveTexture("/no/such/place/stone.jpg", "", moved.string()) == (moved / "stone.jpg").string());
    CHECK(ml::resolveTexture("/no/such/place/gone.png", "", moved.string()).empty());
    CHECK(ml::resolveTexture("textures/bricks.png", "", folder) == inside);  // a relative path as stored

    // Missing images.
    CHECK(ml::missingTextures(doc, folder).empty());
    doc.beginUndo("missing");
    ml::setTexture(doc, {b}, "Map", (root / "gone.png").string(), folder);
    doc.endUndo();
    CHECK(ml::missingTextures(doc, folder).size() == 1);

    // Served: only images a material or the scene code names.
    CHECK(ml::servedImage(doc, folder, "", inside) == inside);
    CHECK(ml::servedImage(doc, folder, "", "textures/bricks.png") == inside);
    CHECK(ml::servedImage(doc, folder, "", (root / "project" / "secret.png").string()).empty());
    const std::string hdr = (root / "elsewhere" / "sky.hdr").string();
    std::ofstream(hdr) << "x";
    CHECK(ml::servedImage(doc, folder, "", hdr).empty());
    CHECK(ml::servedImage(doc, folder, "sf.environment('" + hdr + "', { intensity: 1 });", hdr) == hdr);
    CHECK(ml::servedImage(doc, folder, "// " + hdr, hdr).empty());  // not in quotes
    const std::string notImage = (root / "elsewhere" / "notes.txt").string();
    std::ofstream(notImage) << "x";
    CHECK(ml::servedImage(doc, folder, "'" + notImage + "'", notImage).empty());  // not an image

    // Before a save into another folder: the relative paths follow.
    CHECK(ml::updateRelativePaths(doc, (root / "elsewhere").string()) >= 1);
    CHECK(userKey(doc, a, "material.MapRelative").empty());
    CHECK(userKey(doc, a, "material.NormalMapRelative") == "stone.jpg");
    CHECK(ml::updateRelativePaths(doc, (root / "elsewhere").string()) == 0);  // nothing changes twice

    // Remove takes the images away with the rest; undo gives them back.
    doc.beginUndo("remove");
    ml::remove(doc, {a});
    doc.endUndo();
    CHECK(userKey(doc, a, "material.Map").empty() && userKey(doc, a, "material.TileSize").empty());
    doc.undo();
    CHECK(userKey(doc, a, "material.Map") == inside);
    // Taken away one by one.
    ml::setTexture(doc, {a}, "Map", "", folder);
    CHECK(userKey(doc, a, "material.Map").empty() && userKey(doc, a, "material.MapRelative").empty());
    fs::remove_all(root);
}

// Card THREE-MAT3: the library is the same in the panel and the page (materials.js's presets: the same ids in the same
// order), the automatic rules name only ready materials, every name and group is translated, the search, the Night scene.
TEST(material_library_mat3)
{
    namespace ml = dn::matlib;
    auto read = [](const std::string& rel) {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/" + rel, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        return ss.str();
    };
    const std::string js = read("data/render_window/materials.js");
    const size_t from = js.find("export const presets = {"), to = js.find("\n};", from);
    CHECK(from != std::string::npos && to != std::string::npos);
    std::vector<std::string> jsIds;
    const std::string block = js.substr(from, to - from);
    const std::regex entry(R"(\n    '([^']+)': \(\) =>)");
    for (auto it = std::sregex_iterator(block.begin(), block.end(), entry); it != std::sregex_iterator(); ++it) jsIds.push_back((*it)[1]);
    CHECK(jsIds.size() == ml::presets().size());
    for (size_t i = 0; i < std::min(jsIds.size(), ml::presets().size()); ++i)
        if (jsIds[i] != ml::presets()[i].id) {
            std::printf("  materials.js %zu: %s, MaterialLibrary: %s\n", i, jsIds[i].c_str(), ml::presets()[i].id);
            CHECK(false);
            break;
        }
    // The automatic rules' materials are ready materials.
    const size_t r0 = js.find("export const ruleMaterial = {"), r1 = js.find("};", r0);
    const std::string rules = js.substr(r0, r1 - r0);
    const std::regex value(R"(: '([^']+)')");
    int n = 0;
    for (auto it = std::sregex_iterator(rules.begin(), rules.end(), value); it != std::sregex_iterator(); ++it, ++n)
        if (!ml::preset((*it)[1])) { std::printf("  ruleMaterial names %s\n", std::string((*it)[1]).c_str()); CHECK(false); }
    CHECK(n >= 30);
    // Translations: every name and group has a <source> in the Chinese translations.
    const std::string ts = read("translations/dnurbs_zh_CN.ts");
    auto escaped = [](std::string t) {
        std::string o;
        for (char c : t) o += c == '&' ? std::string("&amp;") : std::string(1, c);
        return o;
    };
    for (const auto& p : ml::presets())
        if (ts.find("<source>" + escaped(p.name) + "</source>") == std::string::npos) { std::printf("  untranslated %s\n", p.name); CHECK(false); }
    for (const auto& g : ml::groups())
        if (ts.find("<source>" + escaped(g) + "</source>") == std::string::npos) { std::printf("  untranslated group %s\n", g.c_str()); CHECK(false); }
    // The search: every word, in the id, name, group or the translated name.
    CHECK(ml::matchesSearch(*ml::preset("corten steel"), "corten"));
    CHECK(ml::matchesSearch(*ml::preset("corten steel"), "Weathering"));
    CHECK(ml::matchesSearch(*ml::preset("black anodised aluminium"), "black alu"));
    CHECK(!ml::matchesSearch(*ml::preset("black anodised aluminium"), "black glass"));
    CHECK(ml::matchesSearch(*ml::preset("travertine"), "洞石", "洞石"));
    CHECK(ml::matchesSearch(*ml::preset("oak"), "wood"));  // by its group
    CHECK(ml::matchesSearch(*ml::preset("oak"), ""));
    int glass = 0;
    for (const auto& p : ml::presets()) glass += ml::matchesSearch(p, "glass") ? 1 : 0;
    CHECK(glass >= 12);
    // Patterns the panel draws.
    CHECK(std::string(ml::preset("red brick")->pattern) == "brick");
    CHECK(std::string(ml::preset("perforated metal")->pattern) == "holes");
    // The Night scene is a built-in file.
    CHECK(read("data/render_window/scenes/Night.js").find("UnrealBloomPass") != std::string::npos);
}
