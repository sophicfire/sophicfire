// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// docs/commands/ai_render.md: the AI render templates (data/ai_render/templates.json) read, every prompt filled in both
// languages, own words used, and the user's own templates saved and read back. Called from the panel tests' main
// (tests/test_layers_panel.cpp).
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <cstdio>

#include "AiRender.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_ai_render.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void aiRenderChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/data/ai_render/templates.json"));
    CHECK(f.open(QIODevice::ReadOnly));
    airender::Library lib;
    QString why;
    CHECK(airender::load(f.readAll(), lib, &why));
    CHECK(lib.templates.size() == 32 && lib.fields.size() == 7);
    // Every template: a name and category in both languages, a known display mode and background, and prompts with every
    // blank filled (no "{" left), in both languages.
    static const QRegularExpression left(QStringLiteral("[{}\\[\\]]"));
    int good = 0;
    QStringList categories;
    for (const airender::Template& t : lib.templates) {
        const QString zh = airender::fill(t, lib, {}, true), en = airender::fill(t, lib, {}, false);
        const bool ok = !t.name.zh.isEmpty() && !t.name.en.isEmpty() && !zh.contains(left) && !en.contains(left) && zh.size() > 20 &&
                        en.size() > 40 && QStringList({"view", "Shaded", "Rendered", "Wireframe", "Technical"}).contains(t.mode) &&
                        QStringList({"white", "black", "transparent", "view"}).contains(t.background) &&
                        QStringList({"view", "1:1", "4:3", "3:2", "16:9", "21:9", "4:5", "3:4", "2:3", "9:16"}).contains(t.ratio) &&
                        !t.avoid.zh.isEmpty() && !t.avoid.en.isEmpty() && en.contains(QStringLiteral("\n\nAvoid: ")) &&
                        zh.contains(QStringLiteral("\n\n避免：")) && en.contains(QStringLiteral("reference"));  // every prompt keeps to the reference picture
        if (!ok) std::printf("  template %s: %s | %s\n", qPrintable(t.id), qPrintable(zh), qPrintable(en));
        good += ok;
        if (!categories.contains(t.category.en)) categories << t.category.en;
    }
    CHECK(good == 32);
    CHECK(categories.size() == 8);
    // The General templates come first and name no kind of thing (they suit any model).
    CHECK(lib.templates.front().category.en == u"General" && lib.templates.front().values.value(QStringLiteral("subject")).en == u"the model");
    // A blank left empty is not said: its whole part goes, in every template and both languages.
    QMap<QString, airender::Words> none;
    for (const char* k : {"material", "light", "environment", "mood", "framing"}) none[QString::fromLatin1(k)] = {};
    if (const airender::Template* real = lib.find(QStringLiteral("general.real")); real) {
        const QString full = airender::fill(*real, lib, {}, false), zh = airender::fill(*real, lib, none, true), en = airender::fill(*real, lib, none, false);
        CHECK(full.contains(QStringLiteral("Materials: ")) && full.contains(QStringLiteral("Camera: ")));
        for (const char* w : {"Materials", "Light:", "Setting", "Mood", "Camera"}) CHECK(!en.contains(QLatin1String(w)));
        CHECK(!zh.contains(QStringLiteral("材质：")) && !zh.contains(QStringLiteral("氛围")) && !zh.contains(QStringLiteral("相机")));
    } else {
        CHECK(false);
    }
    for (const airender::Template& t : lib.templates) {
        const QString zh = airender::fill(t, lib, none, true), en = airender::fill(t, lib, none, false);
        const bool ok = !zh.contains(left) && !en.contains(left) && !en.contains(QStringLiteral(" ,")) && !en.contains(QStringLiteral(" .")) &&
                        !en.contains(QStringLiteral(",,")) && !zh.contains(QStringLiteral("，，")) && !zh.contains(QStringLiteral("，。"));
        if (!ok) std::printf("  template %s with empty blanks: %s | %s\n", qPrintable(t.id), qPrintable(zh), qPrintable(en));
        CHECK(ok);
    }
    // Own words for the subject, used in both prompts; a choice keeps each language's words.
    const airender::Template* dusk = lib.find(QStringLiteral("arch.dusk"));
    CHECK(dusk != nullptr);
    if (dusk) {
        QMap<QString, airender::Words> v;
        v[QStringLiteral("subject")] = {QStringLiteral("海边的小屋"), QStringLiteral("海边的小屋")};
        const QString zh = airender::fill(*dusk, lib, v, true), en = airender::fill(*dusk, lib, v, false);
        CHECK(zh.contains(QStringLiteral("海边的小屋")) && en.contains(QStringLiteral("海边的小屋")));
        CHECK(zh.contains(QStringLiteral("黄昏暖光")) && en.contains(QStringLiteral("golden-hour")));
    }
    // Saved as the user's own and read back: its prompts, values and picture settings as saved.
    QTemporaryDir dir;
    if (dusk) {
        airender::Template mine = *dusk;
        mine.name = {QStringLiteral("我的黄昏"), QStringLiteral("我的黄昏")};
        mine.prompt = {QStringLiteral("改过的中文"), QStringLiteral("edited English")};
        mine.background = QStringLiteral("black");
        mine.ratio = QStringLiteral("9:16");
        mine.avoid = {};
        const QString file = airender::saveMine(dir.path(), mine, &why);
        CHECK(!file.isEmpty());
        airender::Library again = lib;
        CHECK(airender::loadMine(dir.path(), again) == 1 && again.templates.size() == 33);
        const airender::Template* back = again.find(QStringLiteral("mine.我的黄昏"));
        CHECK(back && back->ratio == u"9:16" && airender::fill(*back, again, {}, false) == u"Edited English");  // no second Avoid (the first letter made a capital)
        CHECK(back && back->mine && back->prompt.en == u"edited English" && back->background == u"black" &&
              back->values.value(QStringLiteral("light")).en == dusk->values.value(QStringLiteral("light")).en);
        // Saved again under the same name: still one.
        CHECK(!airender::saveMine(dir.path(), mine).isEmpty() && airender::loadMine(dir.path(), again) == 1 && again.templates.size() == 33);
    }
}
