// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-JS, item 1 (docs/commands/three_js_scripts.md): newer JavaScript in scripts. Qt's QJSEngine takes ES2016
// syntax; a script it refuses with a SyntaxError (class fields, object spread, optional chaining, ??, async ...) is
// rewritten to ES2016 by esbuild (third_party/esbuild, MIT, run as a program: the script on its input, the rewritten
// script and a source map on its output) and tried again. A script the engine takes as it is never goes through esbuild,
// so what ran before runs exactly as before. Errors in the rewritten script are reported by the line of the script as
// written (the source map).

#include <QString>

#include <vector>

namespace dn::code {

// The esbuild program: in the source tree (a build run from its sources, the tests), in the app's
// Contents/Resources/esbuild, or esbuild/ beside the program. Empty when none is there.
QString esbuildPath();

struct Transpiled {
    bool ok = false;
    QString code;            // the script in ES2016 syntax
    std::vector<int> lines;  // for each line of code (index 0 = line 1): the line of the script as written, 0 = none (a helper)
    QString error;           // not ok: why (esbuild's own message for a script that is wrong in any syntax)
    int errorLine = 0;       // the line of the script as written esbuild's error names, 0 = none
    bool missing = false;    // not ok because esbuild is not installed with this Sophicfire
    double ms = 0;           // what the rewrite took (0 when it came from the cache)
};

// The script (a function's body: `return` at the top is fine) rewritten to ES2016. The last 64 scripts are remembered.
Transpiled transpileScript(const QString& body);

// The line of the script as written for a line of the rewritten one; a helper's line gives the nearest line after it
// that has one, else 0.
int writtenLine(const Transpiled& t, int line);

// Library functions newer than the engine's that scripts written for a browser use (esbuild rewrites syntax, not the
// library): Array.flat / flatMap / at / findLast / findLastIndex, Object.fromEntries / hasOwn, String.replaceAll / at /
// trimStart / trimEnd, globalThis. Each is added only when the engine has none. Evaluated once per engine, before dn.
const char* scriptPolyfills();

}  // namespace dn::code
