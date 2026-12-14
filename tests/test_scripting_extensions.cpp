// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md, section 5 rows 8 and 9): Hyperlink, the
// model's side. The panels and windows (rows 1-7, 10, 11) are in tests/panel/test_scripting_panels.cpp.
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Hyperlink.h"
#include "testing.h"

namespace {
std::string scratch(const char* name)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_scripting_extensions";
    std::filesystem::create_directories(dir);
    return (dir / name).string();
}

dn::ObjectId addCircle(dn::Document& doc, double r)
{
    ON_ArcCurve c(ON_Circle(ON_Plane::World_xy, r));
    return doc.add(c);
}
}  // namespace

TEST(scripting_extensions_hyperlink_text)
{
    CHECK(dn::hyperlinkOf("www.example.com") == "https://www.example.com");
    CHECK(dn::hyperlinkOf("  example.com/spec.pdf ") == "https://example.com/spec.pdf");
    CHECK(dn::hyperlinkOf("http://example.com") == "http://example.com");
    CHECK(dn::hyperlinkOf("HTTPS://Example.com/a?b=c") == "HTTPS://Example.com/a?b=c");
    CHECK(dn::hyperlinkOf("someone@example.com") == "mailto:someone@example.com");
    CHECK(dn::hyperlinkOf("mailto:someone@example.com") == "mailto:someone@example.com");
    std::string why;
    CHECK(dn::hyperlinkOf("file:///bin/ls", &why).empty() && why.find("http") != std::string::npos);
    CHECK(dn::hyperlinkOf("javascript:alert(1)").empty());
    CHECK(dn::hyperlinkOf("ssh://host").empty());
    CHECK(dn::hyperlinkOf("hello").empty());
    CHECK(dn::hyperlinkOf("two words.com").empty());
    CHECK(dn::hyperlinkOf("").empty());
    CHECK(dn::hyperlinkOf("http://").empty());
    CHECK(dn::hyperlinkOpens("https://a.b") && dn::hyperlinkOpens("mailto:x@y.z"));
    CHECK(!dn::hyperlinkOpens("file:///etc/hosts") && !dn::hyperlinkOpens("https:") && !dn::hyperlinkOpens("x-app://a"));
}

// Row 8: kept on the selected objects, one undo step, written to and read from the file.
TEST(scripting_extensions_hyperlink_attach_save_undo)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const dn::ObjectId a = addCircle(doc, 5), b = addCircle(doc, 3);
    doc.select(a);
    doc.select(b);
    run.start("Hyperlink");
    CHECK(run.active());
    run.typed("Description=\"Spec sheet\" www.example.com");
    CHECK(!run.active());
    CHECK(doc.find(a)->url == "https://www.example.com" && doc.find(a)->urlTag == "Spec sheet");
    CHECK(doc.find(b)->url == "https://www.example.com");
    const std::string path = scratch("hyperlink.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    int linked = 0;
    for (const dn::Object& o : again.objects())
        if (o.url == "https://www.example.com" && o.urlTag == "Spec sheet") ++linked;
    CHECK(linked == 2);
    // One undo step takes both off.
    CHECK(doc.undo());
    CHECK(doc.find(a)->url.empty() && doc.find(b)->url.empty());
    CHECK(doc.redo());
    CHECK(doc.find(a)->url == "https://www.example.com");
}

// Row 9 and the options: refused schemes, Open through the window's hook, Remove.
TEST(scripting_extensions_hyperlink_open_remove)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> opened;
    run.setOpenUrl([&opened](const std::string& u) {
        opened.push_back(u);
        return true;
    });
    const dn::ObjectId a = addCircle(doc, 5);
    // Nothing selected: the objects first, then the link.
    run.start("Hyperlink");
    CHECK(run.active() && run.prompt().selectObjects);
    doc.select(a);
    run.input(dn::Input::enter());
    CHECK(run.active() && !run.prompt().selectObjects);
    run.typed("file:///bin/ls");
    CHECK(run.active() && doc.find(a)->url.empty());  // refused, still asking
    run.typed("https://example.com/a");
    CHECK(!run.active() && doc.find(a)->url == "https://example.com/a");
    // Open: the window opens it, the model does not change.
    const size_t steps = doc.undoCount();
    run.start("Hyperlink", "Open Hyperlink");
    CHECK(!run.active() && opened.size() == 1 && opened[0] == "https://example.com/a");
    CHECK(doc.undoCount() == steps);
    // The description alone (Enter after it): kept with the link.
    run.start("Hyperlink");
    run.typed("Description");
    run.typed("Drawing 12");
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.find(a)->urlTag == "Drawing 12" && doc.find(a)->url == "https://example.com/a");
    // Detach (the menu's "Detach Hyperlink").
    run.start("Hyperlink", "Detach Hyperlink");
    CHECK(!run.active() && doc.find(a)->url.empty() && doc.find(a)->urlTag.empty());
    // Open with no link: says so, opens nothing.
    run.start("Hyperlink", "Open Hyperlink");
    CHECK(opened.size() == 1);
}

// The menu's other forms: Attach Hyperlink with nothing selected, View Hyperlinks, Select Objects by Hyperlink.
TEST(scripting_extensions_hyperlink_menu_forms)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string shown;
    run.setTextWindow([&shown](const std::string&, const std::string& text) { shown = text; });
    const dn::ObjectId a = addCircle(doc, 5), b = addCircle(doc, 3), c = addCircle(doc, 1);
    run.start("Hyperlink", "Attach Hyperlink");
    CHECK(run.active() && run.prompt().selectObjects);
    doc.select(a);
    run.input(dn::Input::enter());
    run.typed("https://example.com/door");
    CHECK(!run.active() && doc.find(a)->url == "https://example.com/door");
    doc.clearSelection();
    doc.select(b);
    // Typed word by word, as a macro's player gives them: the menu's words pass, the link is taken.
    run.start("Hyperlink");
    run.typed("Attach");
    run.typed("Hyperlink");
    CHECK(run.active());
    run.typed("mailto:shop@example.com");
    CHECK(!run.active() && doc.find(b)->url == "mailto:shop@example.com");
    run.start("Hyperlink", "Attach Hyperlink mailto:shop@example.com");
    CHECK(!run.active() && doc.find(b)->url == "mailto:shop@example.com");
    doc.clearSelection();
    // View: every link (nothing selected), in the window.
    run.start("Hyperlink", "View Hyperlinks");
    CHECK(!run.active() && shown.find("example.com/door") != std::string::npos && shown.find("shop@") != std::string::npos);
    // Select by a word of the link; then every linked object.
    run.start("Hyperlink", "Select Objects by Hyperlink");
    CHECK(run.active());
    run.typed("door");
    CHECK(!run.active() && doc.isSelected(a) && !doc.isSelected(b) && !doc.isSelected(c));
    doc.clearSelection();
    run.start("Hyperlink", "Select Objects by Hyperlink");
    run.input(dn::Input::enter());
    CHECK(doc.isSelected(a) && doc.isSelected(b) && !doc.isSelected(c));
}
