// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-JS (docs/commands/three_js_scripts.md): three.js's geometry in run_code's JavaScript (and so in the
// JavaScript script node and in generator scripts). three.js r187's core (third_party/three, MIT), rewritten to ES2016
// syntax once (third_party/three/build-es2016/README.md), is loaded as the global THREE the first time a script reads it,
// once per engine; dn.addThree turns its meshes (a Mesh, a Group or any Object3D with meshes below it, or a
// BufferGeometry) into Sophicfire mesh objects. The JavaScript side (the THREE getter, dn.addThree) is in code/CodeApi.cpp's
// prelude; the native side here.

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <memory>

class ON_Mesh;

namespace dn::code {

// The ES2016 three.js module: in the source tree (a build run from its sources, the tests), in the app's
// Contents/Resources/render/three, or render/three beside the program. Empty when none is there.
QString threeModulePath();

// Turns off Qt's "used before declared" warnings (qt.qml.usedbeforedeclared), which compiling three.js's module gives
// 155 of; called before the first load.
void quietThreeWarnings();

// One three.js mesh as dn.addThree hands it over: float32 x, y, z per vertex (world matrix already applied), float32
// normals (same count, or empty), uint32 corner indices (or empty: every three vertices a triangle), and whether the
// world matrix mirrored (the triangles are turned back).
struct ThreeMeshData {
    QByteArray positions, normals, index;
    bool flip = false;
};

struct ThreeMeshMade {
    std::unique_ptr<ON_Mesh> mesh;  // null when nothing was left (why says so)
    int triangles = 0;              // kept
    int dropped = 0;                // degenerate (a corner twice, no area, not finite, an index out of range)
    QString why;
};

// The mesh in model coordinates: yUp turns three.js's Y-up into Sophicfire's Z-up ((x, y, z) -> (x, -z, y)), then
// everything is scaled. Vertices with the same position and normal become one; the vertex normals are three.js's.
ThreeMeshMade meshFromThree(const ThreeMeshData& in, bool yUp, double scale);

// describe_script_api name=three: what THREE offers in a script, dn.addThree, the units and axes, the syntax the engine
// takes, and the examples.
QString threeReference();

// The examples (the reference, the guide, the tests): each one a run_code script.
struct ThreeExample {
    const char* name;
    const char* title;
    const char* code;
};
const ThreeExample* threeExamples(int& count);

// ---- Card THREE-JS2 (docs/commands/three_js_scripts_2.md): NURBS, add-ons, fonts, files ----

// The JavaScript of dn.addThree's NURBS side, dn.three.addon and dn.three.font (code/CodeThreeLib.cpp): a function
// (global, H, helpers) evaluated once per engine when first needed.
const char* threeLibJs();

// The add-ons (three.js's examples/jsm) a script may load with dn.three.addon: [{name, about}]. Only these load (the
// script reads no other file).
QJsonArray threeAddonList();
// An add-on's file from its name ('loaders/SVGLoader', 'SVGLoader', 'three/addons/loaders/SVGLoader.js' ...), or empty
// with why (not offered, not installed).
QString threeAddonPath(const QString& name, QString& why);

// A three.js Font's data (typeface JSON without its glyphs) from a font installed on the system (Qt; Helvetica when the
// family is empty): familyName, resolution, boundingBox, underlineThickness, ascender, descender; empty with why when
// there is none (or no window system). threeGlyph: one character's {ha, x_min, x_max, o} (empty: not in the font).
// code/CodeThreeFont.cpp.
QJsonObject threeFontData(const QString& family, int weight, bool italic, QString& why);
QJsonObject threeGlyph(const QString& family, int weight, bool italic, const QString& ch);

// dn.readText / dn.readBytes: at most this many bytes.
constexpr qint64 kThreeReadLimit = 50ll * 1024 * 1024;

}  // namespace dn::code
