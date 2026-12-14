// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37F (docs/commands/batch37_plan.md): run_code's library, the global `dn` a script works through, of DNURBS's own
// design (names as DNURBS's commands and intents say them). Its JavaScript (the prelude, written over the engine's
// native functions in CodeEngine.cpp) and its documentation: every function with its form, what it does and an example
// that runs (the tests run each one), for describe_script_api.

#include <QString>

#include <vector>

namespace dn::code {

// The library's JavaScript, run before each script.
const char* codePrelude();

struct ApiFunction {
    const char* name;       // "box", "arch.walls"
    const char* group;      // "points", "curves", "surfaces", "solids", "operations", "subd", "transforms", "reading",
                            // "evaluating" (card 38A), "organising", "calls"
    const char* signature;  // "dn.box(min, max)"
    const char* summary;    // what it does, what it returns
    const char* example;    // a script that runs on an empty model
    bool window;            // the example needs DNURBS's window (intents, nodes, check): not run in the core tests
};
const std::vector<ApiFunction>& apiFunctions();

// describe_script_api: `name` one function by name ("box" or "dn.box"); otherwise the functions whose name or words
// match `query`; with neither, the overview (groups and every function's form).
QString describeScriptApi(const QString& name, const QString& query);

}  // namespace dn::code
