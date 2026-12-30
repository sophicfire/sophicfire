// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card PROV (docs/legal/provenance.md): the build record built into the program, the writer stamp in saved files
// (3dm application details, "generator" in Sophicfire's own JSON files), and files written before it still read.
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#if defined(__APPLE__) || defined(__linux__)
#include <mach-o/dyld.h>
#endif

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Provenance.h"
#include "core/Storyboard.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"

namespace fs = std::filesystem;
namespace pv = dn::provenance;

namespace {

std::string slurp(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

void readModel(const std::string& path, ONX_Model& m)
{
    FILE* fp = ON::OpenFile(path.c_str(), "rb");
    if (fp) {
        ON_BinaryFile archive(ON::archive_mode::read3dm, fp);
        m.Read(archive);
        ON::CloseFile(fp);
    }
}

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}

}  // namespace

TEST(prov_record)
{
    CHECK(std::string(pv::appName()) == "Sophicfire");
    CHECK(std::string(pv::version()) == DNURBS_APP_VERSION);  // card RELEASE: project() in CMakeLists.txt
    CHECK(std::string(pv::author()) == "Wendong Wang");
    CHECK(std::string(pv::copyright()) == "Copyright (c) 2026 Wendong Wang");
    CHECK(std::string(pv::licence()) == "MPL-2.0");
    CHECK(std::string(pv::firstCommit()) == "2026-11-06");
    CHECK(pv::writer() == std::string("Sophicfire ") + pv::version());
    // The build id: 12 hex digits of the source hash, "+" when built with changes not committed.
    const std::string id = pv::buildId(), hash = pv::sourceHash(), kind = pv::sourceKind();
    CHECK(id.size() == 12 || (id.size() == 13 && id.back() == '+'));
    CHECK(hash.size() >= 40 && hash.compare(0, 12, id.substr(0, 12)) == 0);
    CHECK(kind == "git tree" || kind == "content");
    CHECK(kind != "git tree" || std::strlen(pv::commit()) == 40);
    const std::string rec = pv::record(), version = std::string("version=") + pv::version();
    for (const char* part : {"SOPHICFIRE-BUILD-RECORD", "name=Sophicfire", version.c_str(), "author=Wendong Wang",
                             "copyright=Copyright (c) 2026 Wendong Wang", "licence=MPL-2.0", "first-commit=2026-11-06"})
        CHECK(has(rec, part));
    CHECK(has(rec, "build=" + id) && has(rec, hash));
    CHECK(has(pv::fileDetails(), pv::writer()) && has(pv::fileDetails(), id) && has(pv::fileDetails(), pv::copyright()));
#if defined(__APPLE__) || defined(__linux__)
    // In the program file itself, as one string (what `strings` finds in a copy).
    char exe[4096];
    uint32_t size = sizeof exe;
    if (_NSGetExecutablePath(exe, &size) == 0) {
        const std::string bytes = slurp(exe);
        CHECK(has(bytes, rec));
    }
#endif
}

TEST(prov_3dm_stamp)
{
    const fs::path dir = fs::temp_directory_path() / "dnurbs_test_prov";
    fs::create_directories(dir);
    dn::Document doc;
    const std::string file = (dir / "stamped.3dm").string();
    CHECK(dn::write3dm(doc, file));
    ONX_Model m;
    readModel(file, m);
    CHECK(utf8(m.m_properties.m_Application.m_application_name) == "Sophicfire");
    const std::string details = utf8(m.m_properties.m_Application.m_application_details);
    CHECK(has(details, pv::writer()) && has(details, "Copyright (c) 2026 Wendong Wang") && has(details, "MPL-2.0"));
    CHECK(has(details, pv::buildId()));
    // Read back as a document as before.
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    fs::remove_all(dir);
}

TEST(prov_json_stamp)
{
    // A node graph's text: stamped at the end, read back the same, stamped once only.
    dn::nodes::Graph g;
    const std::string text = dn::nodes::writeGraph(g);
    const std::string stamped = pv::stampJson(text);
    CHECK(stamped != text && has(stamped, "\"generator\": \"" + pv::writer() + "\""));
    CHECK(pv::stampJson(stamped) == stamped);
    const auto root = dn::json::parse(stamped);
    CHECK(root && root->isObject() && root->str("generator") == pv::writer() && root->str("format") == "dnurbs-nodes");
    dn::nodes::Graph back;
    std::string why;
    CHECK(dn::nodes::readGraph(stamped, back, &why));
    // One line, empty, not an object: the right JSON, or unchanged.
    const std::string one = pv::stampJson("{\"a\": 1}");
    CHECK(dn::json::parse(one) && dn::json::parse(one)->str("generator") == pv::writer() && dn::json::parse(one)->num("a", 0) == 1);
    const std::string empty = pv::stampJson("{}");
    CHECK(dn::json::parse(empty) && dn::json::parse(empty)->str("generator") == pv::writer());
    CHECK(pv::stampJson("[1, 2]") == "[1, 2]" && pv::stampJson("not json") == "not json");
    // A file that names a generator of its own keeps it.
    CHECK(pv::stampJson("{\"generator\": \"someone\"}") == "{\"generator\": \"someone\"}");
    // A storyboard's file: read as a board with the stamp.
    dn::board::Board b;
    b.kind = "prov";
    const std::string boardText = pv::stampJson(dn::json::write(dn::board::boardJson(b), 1));
    const auto bv = dn::json::parse(boardText);
    CHECK(bv && dn::board::readBoard(*bv, &why) && dn::board::readBoard(*bv, &why)->kind == "prov");
}

TEST(prov_saved_kind_file)
{
    // A node kind saved to a file has the stamp and reads back.
    const fs::path dir = fs::temp_directory_path() / "dnurbs_test_prov_kinds";
    fs::remove_all(dir);
    fs::create_directories(dir);
    dn::nodes::ScriptSpec spec;
    spec.name = "Prov Twice";
    spec.inputs = {{"x", dn::nodes::Type::Number, false}};
    spec.outputs = {{"y", dn::nodes::Type::Number, false}};
    spec.code = "y = x * 2\n";
    std::string why;
    const std::string path = dn::nodes::saveKindFile(dir.string(), spec, &why);
    CHECK(!path.empty());
    const std::string text = slurp(path);
    CHECK(has(text, "\"generator\": \"" + pv::writer() + "\""));
    dn::nodes::ScriptSpec back;
    CHECK(dn::nodes::readKindFile(text, back, &why) && back.name == spec.name && back.code == spec.code);
    fs::remove_all(dir);
}

TEST(prov_old_files)
{
    // Files written before the stamp: a 3dm Sophicfire saved (no details), and the built-in node examples.
    const std::string old = DNURBS_SOURCE_DIR "/examples/rhino_made_objects_saved_by_dnurbs.3dm";
    if (fs::exists(old)) {
        dn::Document doc;
        CHECK(dn::read3dm(doc, old));
        CHECK(!doc.objects().empty());
        ONX_Model m;
        readModel(old, m);
        CHECK(utf8(m.m_properties.m_Application.m_application_details).empty());
    } else {
        std::printf("  (skipped: %s is not in the public source)\n", old.c_str());
    }
    int read = 0, all = 0;
    for (const auto& e : fs::directory_iterator(DNURBS_SOURCE_DIR "/data/node_examples")) {
        if (e.path().extension() != ".dnnodes") continue;
        ++all;
        const std::string text = slurp(e.path());
        dn::nodes::Graph g;
        std::string why;
        if (!has(text, "\"generator\"") && dn::nodes::readGraph(text, g, &why)) ++read;
    }
    CHECK(all > 0 && read == all);
}
