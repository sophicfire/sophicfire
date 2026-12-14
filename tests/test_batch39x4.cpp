// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39X4 (docs/commands/batch39_plan.md, "39X4 分镜的存档进文件、跟着撤销"): the storyboard's per-frame checkpoints
// are saved in the 3dm file (only what the saved model does not hold), put back the layer table and the named views with
// the objects, and go with undo (undoing "frame N built" takes its checkpoint away).
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>

#include <unistd.h>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/NamedItems.h"
#include "core/Storyboard.h"
#include "testing.h"

namespace {

using namespace dn::board;

dn::ObjectId addLine(dn::Document& doc, double x, int layer = -1)
{
    const ON_LineCurve c(ON_3dPoint(x, 0, 0), ON_3dPoint(x, 10, 0));
    return doc.add(c, layer);
}

// A big object that stays the same through all frames (a reference mesh): it must not be stored again.
dn::ObjectId addGrid(dn::Document& doc, int n)
{
    ON_Mesh m(n * n * 2, (n + 1) * (n + 1), false, false);
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) m.SetVertex(j * (n + 1) + i, ON_3dPoint(i, j, 0.01 * ((i * 7 + j * 13) % 17)));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            m.SetQuad(j * n + i, a, a + 1, a + n + 2, a + n + 1);
        }
    m.ComputeVertexNormals();
    return doc.add(m);
}

std::string tempPath(const char* name)
{
    return (std::filesystem::temp_directory_path() / (std::string("dnurbs_39x4_") + name + "_" + std::to_string(::getpid()) + ".3dm")).string();
}

ON_BoundingBox boxOf(const dn::Object& o)
{
    return o.geometry ? o.geometry->BoundingBox() : ON_BoundingBox();
}

// The model as a set of (lasting id, box) to compare one document with another.
std::map<std::string, std::pair<ON_3dPoint, ON_3dPoint>> shape(const dn::Document& doc)
{
    std::map<std::string, std::pair<ON_3dPoint, ON_3dPoint>> out;
    for (const dn::Object& o : doc.objects()) {
        char b[64] = {};
        ON_UuidToString(o.uuid, b);
        const ON_BoundingBox bb = boxOf(o);
        out[b] = {bb.m_min, bb.m_max};
    }
    return out;
}

dn::NamedView view(const std::string& name, double x)
{
    dn::NamedView v;
    v.name = name;
    v.view.m_vp = ON_Viewport::DefaultPerspectiveViewZUp;
    v.view.m_vp.SetCameraLocation(ON_3dPoint(x, -100, 50));
    v.view.m_vp.SetCameraDirection(ON_3dPoint(0, 0, 0) - ON_3dPoint(x, -100, 50));
    v.view.m_name = ON_wString(ON_String(name.c_str()));
    return v;
}

}  // namespace

// Item 1: built three frames, saved, opened again: the checkpoints are there and put the model back as it was after frame
// 1; the file holds only what the saved model does not (the big mesh that never changed is not stored again).
TEST(batch39x4_checkpoints_saved_in_the_file)
{
    dn::Document doc;
    addGrid(doc, 120);  // ~14,600 points, in the model from before the first frame to the end
    keepCheckpoint(doc, -1);
    // frame 1: two lines
    doc.beginUndo("frame 1");
    const dn::ObjectId a = addLine(doc, 0);
    const dn::ObjectId b = addLine(doc, 5);
    doc.endUndo();
    keepCheckpoint(doc, 0);
    dn::Document afterFrame1;  // what frame 1 left, kept to compare after the file is read
    afterFrame1.restoreFrom(doc);
    const auto shape1 = shape(doc);
    // frame 2: one more, one changed, one deleted
    doc.beginUndo("frame 2");
    addLine(doc, 20);
    const ON_LineCurve moved(ON_3dPoint(0, 0, 4), ON_3dPoint(0, 10, 4));
    CHECK(doc.replace(a, moved));
    doc.remove(b);
    doc.endUndo();
    keepCheckpoint(doc, 1);
    // frame 3: one more
    doc.beginUndo("frame 3");
    addLine(doc, 30);
    doc.endUndo();
    keepCheckpoint(doc, 2);
    CHECK(doc.frameCheckpoints().size() == 4);

    int stored = -1;
    const std::string text = encodeCheckpoints(doc, &stored);
    CHECK(stored == 2);  // line a as it was, line b (deleted): nothing else
    std::printf("  checkpoints: 4 frames, %d objects stored, %zu characters in the file's user string\n", stored, text.size());

    dn::setDocumentText(doc, kStoryboardKey, "{\"state\":\"done\",\"kind\":\"椅子\"}");  // the board itself goes in the file too
    const std::string with = tempPath("with"), without = tempPath("without");
    std::string error;
    CHECK(dn::write3dm(doc, with, &error));
    dn::Document plain;
    plain.restoreFrom(doc);
    plain.putFrameCheckpoints({});
    CHECK(dn::write3dm(plain, without, &error));
    const auto sizeWith = std::filesystem::file_size(with), sizeWithout = std::filesystem::file_size(without);
    std::printf("  file: %llu bytes with the checkpoints, %llu without (+%llu)\n", (unsigned long long)sizeWith, (unsigned long long)sizeWithout,
                (unsigned long long)(sizeWith - sizeWithout));
    CHECK(sizeWith > sizeWithout);
    CHECK(sizeWith - sizeWithout < 8000);           // the mesh (hundreds of KB) is not in it again
    CHECK(sizeWith - sizeWithout < sizeWithout / 20);

    dn::Document read;
    CHECK(dn::read3dm(read, with, &error));
    CHECK(read.frameCheckpoints().size() == 4);
    CHECK(read.frameCheckpoints().count(-1) && read.frameCheckpoints().count(2));
    CHECK(read.objects().size() == 4);  // mesh, a (moved), line 20, line 30
    CHECK(dn::documentTextValue(read, kStoryboardKey) == "{\"state\":\"done\",\"kind\":\"椅子\"}");
    // the checkpoint's own document text is not the user's document text
    bool found = true;
    dn::documentTextValue(read, kCheckpointsKey, &found);
    CHECK(!found);
    // "build again from frame 2": the model goes back to frame 1's, as one undo step
    const auto cp = read.frameCheckpoints().at(0);
    read.beginUndo("Storyboard: build up to frame 2");
    bool layers = true, views = true;
    const int n = rewindModel(read, *cp, &layers, &views);
    read.endUndo();
    CHECK(n == 4);  // line 20 and line 30 gone, a as it was, b back
    CHECK(!layers && !views);
    CHECK(shape(read) == shape1);
    CHECK(read.objects().size() == afterFrame1.objects().size());
    CHECK(rewindModel(read, *cp) == 0);  // already there
    CHECK(read.undo() && read.objects().size() == 4);
    // saved again after that and read once more: the same checkpoints
    const std::string again = tempPath("again");
    CHECK(dn::write3dm(read, again, &error));
    dn::Document read2;
    CHECK(dn::read3dm(read2, again, &error));
    CHECK(read2.frameCheckpoints().size() == 4);
    read2.beginUndo("rewind");
    rewindModel(read2, *read2.frameCheckpoints().at(-1));
    read2.endUndo();
    CHECK(read2.objects().size() == 1);  // before the first frame: the mesh only
    // a file without checkpoints, and damaged text, read as none
    dn::Document none;
    CHECK(dn::read3dm(none, without, &error) && none.frameCheckpoints().empty());
    std::string why;
    CHECK(!decodeCheckpoints(none, "1:AAAA", &why) && !why.empty());
    CHECK(!decodeCheckpoints(none, "something else", &why));
    for (const std::string& p : {with, without, again}) std::filesystem::remove(p);
}

// Item 2: the layer table (names, colours, on, locked, the current layer) and the named views go back with the objects,
// in the same undo step, also after the file was saved and read.
TEST(batch39x4_layers_and_named_views_go_back)
{
    dn::Document doc;
    dn::Layer legs = doc.newLayer();
    legs.name = "Legs";
    legs.color = ON_Color(200, 30, 30);
    const int li = doc.addLayer(legs);
    addLine(doc, 0, li);
    doc.setNamedViews({view("Front three quarter", 100)});
    keepCheckpoint(doc, 0);
    const auto layers1 = doc.layers();
    const int current1 = doc.currentLayer();
    // frame 2 changes the layers and the views
    doc.beginUndo("frame 2");
    dn::Layer l = doc.layers()[size_t(li)];
    l.name = "Legs renamed";
    l.color = ON_Color(10, 200, 10);
    l.locked = true;
    CHECK(doc.setLayer(li, l));
    dn::Layer seat = doc.newLayer();
    seat.name = "Seat";
    const int si = doc.addLayer(seat);
    doc.setCurrentLayer(si);
    addLine(doc, 5, si);
    dn::Layer d = doc.layers()[0];
    d.visible = false;
    CHECK(doc.setLayer(0, d));
    doc.setNamedViews({view("Front three quarter", 250), view("Top detail", 0)});
    doc.endUndo();
    keepCheckpoint(doc, 1);

    const std::string path = tempPath("layers");
    std::string error;
    CHECK(dn::write3dm(doc, path, &error));
    for (int pass = 0; pass < 2; ++pass) {  // in the session, then after the file was read
        dn::Document read;
        dn::Document& m = pass == 0 ? doc : read;
        if (pass == 1) CHECK(dn::read3dm(read, path, &error) && read.frameCheckpoints().size() == 2);
        const size_t steps = m.undoCount();
        m.beginUndo("Storyboard: build up to frame 2");
        bool layers = false, views = false;
        rewindModel(m, *m.frameCheckpoints().at(0), &layers, &views);
        m.endUndo();
        CHECK(layers && views);
        CHECK(m.layers() == layers1);
        CHECK(m.currentLayer() == current1);
        CHECK(m.layers()[size_t(li)].name == "Legs" && !m.layers()[size_t(li)].locked && m.layers()[0].visible);
        CHECK(m.namedViews().size() == 1 && m.namedViews()[0].name == "Front three quarter");
        CHECK(m.namedViews()[0].view.m_vp.CameraLocation().DistanceTo(ON_3dPoint(100, -100, 50)) < 1e-9);
        CHECK(m.objects().size() == 1 && m.objects()[0].layer == li);
        CHECK(m.undoCount() == steps + 1);
        // one undo: frame 2's layers and views again
        CHECK(m.undo());
        CHECK(m.layers().size() == layers1.size() + 1 && m.layers()[size_t(li)].name == "Legs renamed" && m.namedViews().size() == 2);
    }
    std::filesystem::remove(path);
}

// Item 3: undoing "frame N built" takes its checkpoint away (the next frame_done keeps it again); redo puts it back; an
// older checkpoint of the same frame (built before) comes back with the undo.
TEST(batch39x4_undo_frame_done_takes_its_checkpoint)
{
    dn::Document doc;
    const std::string key = kStoryboardKey;
    auto frameDone = [&](int frame, const std::string& state) {
        doc.beginUndo("[AI] Storyboard: frame " + std::to_string(frame + 1) + " built");
        keepCheckpoint(doc, frame);
        doc.changeDocumentText(key, state, "unused: inside the step");
        doc.endUndo();
    };
    doc.beginUndo("frame 1");
    addLine(doc, 0);
    doc.endUndo();
    frameDone(0, "{\"built\":1}");
    CHECK(doc.frameCheckpoints().count(0) && doc.frameCheckpoints().at(0)->objects.size() == 1);
    CHECK(doc.undoName() == "[AI] Storyboard: frame 1 built");
    CHECK(doc.undo());
    CHECK(doc.frameCheckpoints().empty());
    CHECK(dn::documentTextValue(doc, key).empty());
    CHECK(doc.objects().size() == 1);  // the model's own step is the one before
    CHECK(doc.redo() && doc.frameCheckpoints().count(0) == 1);
    // built again after more was made: the new checkpoint; undo brings the older one back
    doc.beginUndo("frame 1 more");
    addLine(doc, 5);
    doc.endUndo();
    frameDone(0, "{\"built\":2}");
    CHECK(doc.frameCheckpoints().at(0)->objects.size() == 2);
    CHECK(doc.undo() && doc.frameCheckpoints().at(0)->objects.size() == 1);
    CHECK(doc.redo() && doc.frameCheckpoints().at(0)->objects.size() == 2);
    // a checkpoint undone is not saved in the file either
    CHECK(doc.undo() && doc.undo() && doc.undo());  // frame 1 built (2nd), the line, frame 1 built (1st)
    CHECK(doc.frameCheckpoints().empty() && encodeCheckpoints(doc).empty());
    // a new document, or one read from a file, starts with none
    doc.reset({{"Default", ON_Color::Black}}, 0);
    CHECK(doc.frameCheckpoints().empty());
}
