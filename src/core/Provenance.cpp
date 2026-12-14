// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The build's record (core/Provenance.h). generated/core/ProvenanceData.inc is written at every build by
// tools/license/provenance.cmake (only when it changes); it defines DN_PROV_SOURCE_HASH, DN_PROV_SOURCE_KIND,
// DN_PROV_COMMIT and DN_PROV_DIRTY.
#include "core/Provenance.h"

#include "core/nodes/Json.h"

#include "core/ProvenanceData.inc"

#ifndef DNURBS_APP_VERSION
#define DNURBS_APP_VERSION "0.0.1"
#endif

#define DN_PROV_NAME "Sophicfire"
#define DN_PROV_AUTHOR "Wendong Wang"
#define DN_PROV_FIRST "2026-11-06"

namespace dn::provenance {

namespace {

constexpr const char kBuildId[] = DN_PROV_BUILD_ID;

}  // namespace

// The whole record as one string in the program's data, kept by the linker whether or not anything reads it.
extern "C" __attribute__((used)) const char sophicfire_build_record[] =
    "SOPHICFIRE-BUILD-RECORD name=" DN_PROV_NAME "; version=" DNURBS_APP_VERSION "; author=" DN_PROV_AUTHOR
    "; copyright=Copyright (c) 2026 " DN_PROV_AUTHOR "; licence=MPL-2.0; first-commit=" DN_PROV_FIRST "; source=" DN_PROV_SOURCE_KIND
    " " DN_PROV_SOURCE_HASH "; commit=" DN_PROV_COMMIT "; build=" DN_PROV_BUILD_ID;

const char* appName() { return DN_PROV_NAME; }
const char* version() { return DNURBS_APP_VERSION; }
const char* author() { return DN_PROV_AUTHOR; }
const char* copyright() { return "Copyright (c) 2026 " DN_PROV_AUTHOR; }
const char* licence() { return "MPL-2.0"; }
const char* licenceUrl() { return "https://mozilla.org/MPL/2.0/"; }
const char* firstCommit() { return DN_PROV_FIRST; }
const char* buildId() { return kBuildId; }
const char* sourceHash() { return DN_PROV_SOURCE_HASH; }
const char* sourceKind() { return DN_PROV_SOURCE_KIND; }
const char* commit() { return DN_PROV_COMMIT; }
const char* record() { return sophicfire_build_record; }

std::string writer() { return std::string(appName()) + " " + version(); }

std::string fileDetails()
{
    return writer() + " (build " + buildId() + "). " + copyright() + ". Licence: " + licence() + ".";
}

std::string stampJson(const std::string& text)
{
    const auto root = json::parse(text);
    if (!root || !root->isObject() || root->get("generator")) return text;
    const size_t close = text.find_last_of('}');
    if (close == std::string::npos) return text;
    // Before the closing brace, after the last value (its line's end kept), in the file's own indent.
    size_t end = close;
    while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\n' || text[end - 1] == '\r' || text[end - 1] == '\t')) --end;
    const bool empty = end > 0 && text[end - 1] == '{';
    const bool lines = text.find('\n') < close;
    std::string indent;
    if (lines) {
        // The indent of the object's first key.
        const size_t nl = text.find('\n');
        size_t k = nl + 1;
        while (k < text.size() && (text[k] == ' ' || text[k] == '\t')) indent += text[k++];
        if (indent.empty()) indent = " ";
    }
    const std::string item = std::string(empty ? "" : ",") + (lines ? "\n" + indent : std::string(empty ? "" : " ")) +
                             "\"generator\": " + json::write(json::Value::string(writer()));
    return text.substr(0, end) + item + text.substr(end);
}

}  // namespace dn::provenance
