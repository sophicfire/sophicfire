// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Annotation styles and drafting odds and ends (docs/commands/annotation_styles.md, section 5; the panel itself is in
// test_layers_panel.cpp).
#include <filesystem>
#include <string>
#include <vector>

#include "core/Annotation.h"
#include "core/AnnotationStyles.h"
#include "core/CommandRunner.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Hatch.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    ON_BoundingBox zoomed;
    std::string op;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setZoomTo([this](const ON_BoundingBox& b) { zoomed = b; });
        run.setViewActions([this](const std::string& o, double) {
            op = o;
            return true;
        });
    }
};

std::shared_ptr<const ON_DimStyle> named(const dn::Document& doc, const char* name) { return dn::annotationStyleNamed(doc, name); }

}  // namespace

TEST(annotation_styles_defaults_current_and_live_update)
{
    Session s;
    // A new document: millimetres decimal (DNURBS's own), whole, inches fractional; the first is current.
    CHECK(s.doc.dimStyles().size() == 3);
    CHECK(named(s.doc, "Millimeters Decimal") && named(s.doc, "Millimeters Decimal")->Id() == dn::defaultDimStyle().Id());
    CHECK(named(s.doc, "Millimeters Whole") && named(s.doc, "Inches Fractional"));
    CHECK(s.doc.currentDimStyleId() == dn::defaultDimStyle().Id());
    // Inches in fractions from a millimetre model: 31.75 mm is 1 1/4".
    CHECK(dn::formatDimensionLength(31.75, *named(s.doc, "Inches Fractional")).find("1 1/4") != std::string::npos);
    CHECK(dn::formatDimensionLength(20, *named(s.doc, "Millimeters Whole")) == "20");

    // Row 1: a new style, text 5 high, one decimal place, made current; a linear dimension takes it.
    s.run.start("DupAnnotationStyle");
    s.run.input(dn::Input::enter());
    const auto copy = named(s.doc, "Millimeters Decimal 2");
    CHECK(copy != nullptr);
    ON_DimStyle edited(*copy);
    edited.SetTextHeight(5);
    edited.SetLengthResolution(1);
    s.doc.beginUndo("edit");
    dn::putAnnotationStyle(s.doc, edited);
    s.doc.endUndo();
    s.run.start("SetCurrentAnnotationStyle", "Millimeters_Decimal_2");
    CHECK(s.doc.currentDimStyleId() == copy->Id());
    auto dim = dn::makeLinearDimension(dn::DimKind::Horizontal, ON_xy_plane, ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(10, 5, 0));
    const dn::ObjectId id = s.doc.add(*dim);
    const auto* d = ON_DimLinear::Cast(s.doc.find(id)->geometry.get());
    CHECK(d->DimensionStyleId() == copy->Id());
    dn::DimDrawing dr = dn::anyDimensionDrawing(*d, s.doc.effectiveDimStyle(*d));
    CHECK(std::abs(dr.textHeight - 5) < 1e-12 && dr.text == "20.0");

    // Row 2: arrows of the style made dots: the dimension follows; one undo puts it back.
    ON_DimStyle dots(*named(s.doc, "Millimeters Decimal 2"));
    dots.SetArrowType1(ON_Arrowhead::arrow_type::Dot);
    dots.SetArrowType2(ON_Arrowhead::arrow_type::Dot);
    s.doc.beginUndo("EditAnnotationStyles");
    dn::putAnnotationStyle(s.doc, dots);
    s.doc.endUndo();
    dr = dn::anyDimensionDrawing(*d, s.doc.effectiveDimStyle(*d));
    CHECK(dr.arrowKinds.size() == 2 && dr.arrowKinds[0] == int(ON_Arrowhead::arrow_type::Dot));
    CHECK(s.doc.undo());
    dr = dn::anyDimensionDrawing(*d, s.doc.effectiveDimStyle(*d));
    CHECK(dr.arrowKinds.size() == 2 && dr.arrowKinds[0] == int(ON_Arrowhead::arrow_type::SolidTriangle));

    // SelAnnotationStyle: the dimension using it.
    s.run.start("SelAnnotationStyle", "Millimeters Decimal 2");
    CHECK(s.doc.selected().size() == 1 && s.doc.selected()[0] == id);
    // SelFontUse: the font of its style.
    s.doc.setSelection({});
    s.run.start("SelFontUse", dn::annotationFontFamily(s.doc, *s.doc.find(id)));
    CHECK(s.doc.selected().size() == 1);

    // Arrowhead: the dimension's own arrows (over its style's), reset by clearing its own settings.
    s.doc.setSelection({id});
    s.run.start("Arrowhead");
    s.run.typed("Tick");
    d = ON_DimLinear::Cast(s.doc.find(id)->geometry.get());
    CHECK(d->HasDimensionStyleOverrides() && s.doc.effectiveDimStyle(*d).ArrowType1() == ON_Arrowhead::arrow_type::Tick);
    CHECK(d->DimensionStyleId() == copy->Id());

    // Row 4: ScaleTextHeight 2 doubles it.
    s.doc.setSelection({id});
    s.run.start("ScaleTextHeight");
    s.run.typed("2");
    d = ON_DimLinear::Cast(s.doc.find(id)->geometry.get());
    CHECK(std::abs(s.doc.effectiveDimStyle(*d).TextHeight() - 10) < 1e-9);

    // SetDimensionLayer: new annotations go on it; None: the current layer again.
    s.run.start("SetDimensionLayer", "Layer 03");
    CHECK(s.doc.dimensionLayer() == 3);
    const dn::ObjectId onLayer = s.doc.add(*dn::makeText("note", ON_xy_plane));
    CHECK(s.doc.find(onLayer)->layer == 3);
    s.run.start("SetDimensionLayer", "None");
    CHECK(s.doc.dimensionLayer() == -1);
}

TEST(annotation_styles_import_and_file)
{
    // Row 3: styles from another file, chosen, then usable; Row 6 (our side): styles and the current one kept.
    const auto dir = std::filesystem::temp_directory_path();
    const std::string other = (dir / "dnurbs_test_styles_other.3dm").string();
    {
        dn::Document src;
        ON_DimStyle arch(dn::defaultDimStyle());
        arch.SetId(ON_CreateId());
        arch.SetName(L"Architectural");
        arch.SetTextHeight(7);
        src.changeDimStyles({std::make_shared<ON_DimStyle>(arch)});
        src.setCurrentDimStyle(arch.Id());
        CHECK(dn::write3dm(src, other));
        dn::Document back;
        CHECK(dn::read3dm(back, other));
        CHECK(back.currentDimStyleId() == arch.Id());
    }
    Session s;
    s.run.start("ImportAnnotationStyles", other);
    CHECK(s.run.active() && s.run.promptLine().find("Architectural=Yes") != std::string::npos);
    s.run.typed("None");
    s.run.typed("Architectural");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const auto arch = named(s.doc, "Architectural");
    CHECK(arch && std::abs(arch->TextHeight() - 7) < 1e-12);
    s.run.start("SetCurrentAnnotationStyle", "Architectural");
    CHECK(s.doc.currentDimStyleId() == arch->Id());
    std::filesystem::remove(other);
    // Edited DNURBS style and the current one in the file.
    ON_DimStyle own(*named(s.doc, "Millimeters Decimal"));
    own.SetTextHeight(3.5);
    dn::putAnnotationStyle(s.doc, own);
    const std::string mine = (dir / "dnurbs_test_styles_mine.3dm").string();
    CHECK(dn::write3dm(s.doc, mine));
    dn::Document back;
    CHECK(dn::read3dm(back, mine));
    CHECK(named(back, "Architectural") && back.currentDimStyleId() == arch->Id());
    CHECK(std::abs(back.dimStyle(dn::defaultDimStyle().Id()).TextHeight() - 3.5) < 1e-12);
    std::filesystem::remove(mine);
}

TEST(annotation_find_text_dim_volume_hatch_dots_order)
{
    Session s;
    const dn::ObjectId a = s.doc.add(*dn::makeText("Door 1", ON_Plane(ON_3dPoint(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis)));
    const dn::ObjectId b = s.doc.add(*dn::makeText("window", ON_Plane(ON_3dPoint(50, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis)));
    const dn::ObjectId c = s.doc.add(*dn::makeDot(ON_3dPoint(100, 0, 0), "door 2"));
    // Row 5: FindText selects (any case) and zooms there.
    s.run.start("FindText", "door");
    CHECK(s.doc.selected().size() == 2 && s.zoomed.IsValid());
    // Replace.
    s.run.start("FindText", "Replace");
    s.run.typed("door");
    s.run.typed("Gate");
    CHECK(dn::annotationText(*s.doc.find(a)->geometry) == "Gate 1" && dn::annotationText(*s.doc.find(c)->geometry) == "Gate 2");
    CHECK(dn::annotationText(*s.doc.find(b)->geometry) == "window");

    // ConvertDots: the dot becomes text, and back.
    s.doc.setSelection({c});
    s.run.start("ConvertDots");
    CHECK(s.doc.selected().size() == 1 && ON_Text::Cast(s.doc.find(s.doc.selected()[0])->geometry.get()));
    s.run.start("ConvertDots", "Dot");
    CHECK(s.doc.selected().size() == 1 && ON_TextDot::Cast(s.doc.find(s.doc.selected()[0])->geometry.get()));

    // DimVolume: a 10 x 10 x 10 box's volume, kept live as the box changes.
    ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0),
                             ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    const dn::ObjectId boxId = s.doc.add(*box);
    s.doc.setSelection({boxId});
    s.run.start("DimVolume");
    s.run.input(dn::Input::picked(ON_3dPoint(10, 10, 10)));
    s.run.input(dn::Input::picked(ON_3dPoint(20, 20, 10)));
    CHECK(!s.run.active());
    const dn::Object& leader = s.doc.objects().back();
    CHECK(ON_Leader::Cast(leader.geometry.get()));
    CHECK(dn::expandTextFields(s.doc, dn::annotationText(*leader.geometry)) == "1000.00 mm\xC2\xB3");
    ON_Xform twice = ON_Xform::DiagonalTransformation(2.0);
    std::unique_ptr<ON_Brep> big(box->Duplicate());
    big->Transform(twice);
    s.doc.replace(boxId, *big);
    CHECK(dn::expandTextFields(s.doc, dn::annotationText(*leader.geometry)) == "8000.00 mm\xC2\xB3");

    // HatchScale and HatchBase.
    ON_Polyline outline;
    for (const ON_3dPoint& q : {ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(20, 20, 0), ON_3dPoint(0, 20, 0), ON_3dPoint(0, 0, 0)}) outline.Append(q);
    ON_PolylineCurve square(outline);
    auto hatches = dn::makeHatches({&square}, ON_xy_plane, 1, 0, 1, 0.001);
    CHECK(!hatches.empty());
    const dn::ObjectId h = s.doc.add(*hatches.front());
    s.doc.setSelection({h});
    s.run.start("HatchScale", "3");
    CHECK(std::abs(ON_Hatch::Cast(s.doc.find(h)->geometry.get())->PatternScale() - 3) < 1e-12);
    s.doc.setSelection({h});
    s.run.start("HatchBase");
    s.run.input(dn::Input::picked(ON_3dPoint(4, 5, 0)));
    CHECK(ON_Hatch::Cast(s.doc.find(h)->geometry.get())->BasePoint().DistanceTo(ON_3dPoint(4, 5, 0)) < 1e-9);
    s.run.start("Togglehatchscaling");
    CHECK(s.doc.hatchScaledByView());
    s.run.start("Togglehatchscaling");
    CHECK(!s.doc.hatchScaledByView());

    // DrawOrder: the option first, then the objects.
    s.doc.setSelection({});
    s.run.start("DrawOrder");
    s.run.typed("SendToBack");
    s.doc.setSelection({h});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.find(h)->drawOrder < 0 || s.said.find("sent to the back") != std::string::npos);

    // Annotationstyles asks the window for the panel.
    s.run.start("EditAnnotationStyles");
    CHECK(s.op == "panel:annotationstyles");
}

TEST(annotation_dim_volume_of_a_box_made_by_box)
{
    Session s;
    s.run.start("Box");
    s.run.typed("10,10,0");
    s.run.typed("30,30,0");
    s.run.typed("20");
    CHECK(s.doc.objects().size() == 1);
    const dn::Object& box = s.doc.objects().front();
    double v = 0;
    CHECK(dn::objectVolume(*box.geometry, v));
    s.doc.setSelection({box.id});
    s.said.clear();
    s.run.start("DimVolume");
    s.run.input(dn::Input::picked(ON_3dPoint(30, 30, 20)));
    s.run.input(dn::Input::picked(ON_3dPoint(40, 40, 0)));
    CHECK(s.said.find("Volume shown: 8000.00 mm\xC2\xB3.") != std::string::npos);
}
