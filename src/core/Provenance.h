// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Who made this build and from what (docs/legal/provenance.md): the program's name, version, author and licence, and a
// record built in at build time (tools/license/provenance.cmake): the source tree's hash and the commit it was built
// from, or a hash of the source files' content when there is no git. The About window shows the short build id; saved
// files carry the writer stamp (3dm: the application name and details; Sophicfire's own JSON files: "generator").
// Nothing here changes what the program does.

#include <string>

namespace dn::provenance {

const char* appName();        // "Sophicfire"
const char* version();        // "0.0.1" (the CMake project's version)
const char* author();         // the copyright holder
const char* copyright();      // "Copyright (c) 2026 <author>"
const char* licence();        // "MPL-2.0"
const char* licenceUrl();     // where the licence's full text is
const char* firstCommit();    // the date of the project's first commit
const char* buildId();        // short: the first 12 of the source tree's hash, "+" when built with changes not committed
const char* sourceHash();     // the source tree's full hash (git), or the source files' content hash (no git)
const char* sourceKind();     // "git tree" or "content"
const char* commit();         // the commit built from ("" without git)
const char* record();         // all of the above in one line, as built into the program

std::string writer();         // "Sophicfire 0.0.1": a saved file's writer stamp
std::string fileDetails();    // the 3dm application details: writer, build id, copyright, licence

// A JSON file's text with "generator": writer() added at the end of its top-level object; the text unchanged when it is
// not one object or already says its generator. Readers ignore the key, so older Sophicfires read the file as before.
std::string stampJson(const std::string& text);

}  // namespace dn::provenance
