// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39E (docs/commands/batch39_plan.md): creative coding in run_code's JavaScript, written the way p5-style sketches
// are written (noise, random, createVector, circle, beginShape / vertex / endShape, push / translate / rotate / pop,
// stroke / fill ...), where what is drawn is real DNURBS geometry: a circle is a circle, a bezier a bezier, a shape a
// polyline or a curve through its points. The library is DNURBS's own: its JavaScript (the prelude, run after `dn`'s)
// and the native batch below; no p5.js or Processing code is used (the noise is Perlin's gradient noise written here
// from the published description of the method).
//
// Drawing is batched: shapes wait in the script and are made together (one call per few thousand shapes, all in the
// run's one undo step) when the script ends, when one of their ids is read, or when a 2D-to-3D step needs them.

#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <functional>
#include <string>
#include <vector>

namespace dn {
class Document;
}

namespace dn::code {

// The library's JavaScript, run after `dn`'s prelude. It takes the global __dnCreativeHost (the engine's native side) and
// removes it; it leaves the global __dnCreativeFinish, which makes what still waits (run at the end of every script).
const char* creativePrelude();

// The script as it is run: a sketch that defines setup() or draw() (and does not call them) has them called at its end,
// setup first, draw once. Anything else unchanged. Calling it twice changes nothing more.
QString creativeWrap(const QString& code);

// The native batch (CodeApi's `creative`): op "make" (data: a list of shape specs, see CodeCreative.cpp; answers one
// list of ids per spec), "extrude" ({ids, v, keep}) and "pipe" ({ids, r, cap, keep}) on objects already made (answers
// one list of new ids per id). `layerOf` finds or makes a layer by its name. A shape that cannot be extruded or piped
// keeps its curve and is counted in `notes`. On failure nothing is added and `why` says why (the spec's number and what
// drew it).
QJsonValue creativeOp(Document& doc, const QString& op, const QJsonValue& data, const std::function<int(const QString&)>& layerOf,
                      QStringList& notes, QString& why);

// The library's reference, as describe_script_api name=creative gives it (and the guide's creative topic points to).
QString creativeReference();

// The examples (Script Editor > Examples, the tests, the guide): original patterns, each one a run_code script.
struct CreativeExample {
    const char* name;   // "flow_field"
    const char* title;  // "Flow field, piped into a sculpture"
    const char* code;
};
const std::vector<CreativeExample>& creativeExamples();

}  // namespace dn::code
