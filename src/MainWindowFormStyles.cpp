// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61D (docs/commands/batch61_form_styles.md "61D"): form languages for an AI and for the user, the window's side.
//   - the user's own form languages: <settings folder>/form_styles (DNURBS_SETTINGS_DIR, else the application's data
//     folder), read at start; the document's own handed to the lookups whenever the document changes;
//   - control requests (MCP): style_write kind=form (write_style: a language written, or one said in words, kept in the
//     document or the user's folder, checked and tried on a test box first), style_sheet kind=form (compare_styles: the
//     comparison sheet as a PNG), form_image (reference_image op=form_style: a picture read back into a language);
//   - the Form language window (FormStyleWindow.h): FormStyle typed alone opens it, as the tool window's card does;
//     FormStyle Sheet=a,b,c [Shape=box|cylinder|blob|tube|selected] [Export=path] draws the sheet (Export= writes it).
#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QPainter>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <opennurbs.h>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>

#include "DiagramPaint.h"
#include "FormStyleWindow.h"
#include "Language.h"
#include "MainWindow.h"
#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/FormPreviews.h"
#include "core/FormReverse.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/FormStyleOwn.h"
#include "core/FormStylePhrase.h"
#include "core/StyleFit.h"

namespace fo = dn::form::own;

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }
QString q(const std::string& s) { return QString::fromStdString(s); }

QString formFolder()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("form_styles"));
}

// Card FORMUSE: 5 and 6 the SectionCage test bases (core/FormBase.h).
const char* const kShapeNames[] = {"selected", "box", "cylinder", "blob", "tube", "shell", "vessel"};
constexpr int kLastShape = 6;

QString shapeLabel(int i)
{
    switch (i) {
    case 1: return qtr("box");
    case 2: return qtr("cylinder");
    case 3: return qtr("blob");
    case 4: return qtr("tube");
    case 5: return qtr("hand-held shell (a SubD base)");
    case 6: return qtr("vessel (a SubD base)");
    default: return qtr("selected object");
    }
}

// Card 61E: the ready-made pictures built in (data/form_styles/previews): a language's, when it is fresh for its JSON.
// Card FORMUSE: `shape` another base of the preview set (tube, blob, shell: <id>@<shape>.png).
bool freshPreview(const std::string& id, QImage& img, dn::form::previews::Meta& meta, const QString& shape = QString())
{
    if (dn::style::forms().originOf(id) != dn::style::Origin::Library) return false;
    const QString base = QStringLiteral(":/form_styles/previews/") + q(id) + (shape.isEmpty() || shape == u"box" ? QString() : u'@' + shape);
    QFile f(base + QStringLiteral(".json"));
    std::string why;
    if (!f.open(QIODevice::ReadOnly) || !dn::form::previews::readMeta(f.readAll().toStdString(), meta, why)) return false;
    if (!meta.made || meta.hash != dn::form::previews::languageHash(id)) return false;
    img = QImage(base + QStringLiteral(".png"));
    return !img.isNull();
}

QString sizeText(const ON_Geometry& g)
{
    ON_BoundingBox b;
    g.GetBoundingBox(b, false);
    const ON_3dVector d = b.Diagonal();
    return QStringLiteral("%1 x %2 x %3").arg(d.x, 0, 'g', 4).arg(d.y, 0, 'g', 4).arg(d.z, 0, 'g', 4);
}

}  // namespace

void MainWindow::formStylesStartup()
{
    fo::setUserFolder(formFolder().toStdString());
    for (const std::string& w : fo::loadUserStyles(formFolder().toStdString())) say(qtr("A saved form language was not read: %1", q(w)));
    fo::syncDocument(m_doc);
}

void MainWindow::formStylesDocChanged() { fo::syncDocument(m_doc); }

// The shape the sheet and the window use: ids=, else the selected solid, else (or shape=) a test shape. `tol` and a line
// saying what it is.
std::shared_ptr<const ON_Geometry> MainWindow::formShapeOf(const QJsonObject& req, int shapeIndex, double& tol, QString& what)
{
    tol = m_doc.absoluteTolerance();
    std::vector<dn::ObjectId> ids;
    for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
    if (ids.empty() && shapeIndex == 0) ids = m_doc.selected();
    for (dn::ObjectId id : ids) {
        const dn::Object* o = m_doc.find(id);
        const ON_Geometry* g = o ? o->geometry.get() : nullptr;
        if (ON_Brep::Cast(g) || ON_Extrusion::Cast(g)) {
            what = qtr("Object %1 from the model (%2)", qint64(id), sizeText(*g));
            return o->geometry;
        }
    }
    const QString name = QString::fromLatin1(kShapeNames[std::clamp(shapeIndex == 0 ? 1 : shapeIndex, 1, kLastShape)]);
    tol = 0.001;  // the test shapes are in millimetres whatever the model's units
    const auto g = dn::form::testShape(name.toStdString());
    if (g) {
        what = (shapeIndex == 0 ? qtr("Nothing selected: ") : QString()) + qtr("The test %1, %2 (millimetres)", shapeLabel(std::clamp(shapeIndex == 0 ? 1 : shapeIndex, 1, kLastShape)), sizeText(*g));
    }
    return g;
}

QJsonObject MainWindow::formWriteRequest(const QJsonObject& req)
{
    const QString to = req.value(QStringLiteral("to")).toString(QStringLiteral("document")).toLower();
    if (to != u"document" && to != u"user") return fail(QStringLiteral("to is document (default) or user."));
    const std::string folder = formFolder().toStdString();
    fo::syncDocument(m_doc);
    if (req.value(QStringLiteral("list")).toBool()) {
        const std::string l = fo::ownList();
        return {{"ok", true}, {"text", l.empty() ? QStringLiteral("No form languages of your own yet: this document has none, and none are saved (%1).").arg(formFolder())
                                                 : QStringLiteral("This document's and your saved form languages (%1):\n").arg(formFolder()) + q(l)}};
    }
    std::string why;
    if (const QString rm = req.value(QStringLiteral("remove")).toString().trimmed(); !rm.isEmpty()) {
        const bool ok = to == u"user" ? fo::removeUserStyle(folder, rm.toStdString(), why) : fo::removeFromDocument(m_doc, rm.toStdString(), why);
        if (!ok) return fail(q(why));
        return {{"ok", true}, {"text", to == u"user" ? QStringLiteral("Removed %1 from your saved form languages.").arg(rm) : QStringLiteral("Removed %1 from this document (one undo step).").arg(rm)}};
    }
    if (const QString save = req.value(QStringLiteral("save")).toString().trimmed(); !save.isEmpty()) {
        std::string path;
        if (!fo::saveToUser(save.toStdString(), path, why)) return fail(q(why));
        return {{"ok", true}, {"text", QStringLiteral("Saved %1 to your form languages: %2. Every document finds it now (the Form language window lists it under My form languages).").arg(save, q(path))}};
    }
    dn::json::Value style;
    const QString id = req.value(QStringLiteral("id")).toString().trimmed();
    QString head;
    if (const QString phrase = req.value(QStringLiteral("phrase")).toString().trimmed(); !phrase.isEmpty()) {
        const dn::form::say::Reading r = dn::form::say::read(phrase.toStdString());
        if (!dn::form::say::languageOf(r, style, why, id.toStdString(), phrase.toStdString()))
            return fail(q(why) + QStringLiteral(" (find_styles kind=form query=... shows how the words read)."));
        head = q(dn::form::say::readingText(r, phrase.toStdString()));
        // A mix as said is a whole language of its own (its layers spelled out): no parent, the notes kept.
        style.set("parent", dn::json::Value::string(r.parts.front().id));
        for (const char* k : {"name", "name_zh"}) {
            const QString n = req.value(QLatin1String(k)).toString().trimmed();
            if (n.isEmpty()) continue;
            dn::json::Value about = *style.get("about");
            about.set(k, dn::json::Value::string(n.toStdString()));
            style.set("about", about);
        }
        // _chain and _mixed are a resolved language's notes, not written ones.
        dn::json::Value clean = dn::json::Value::object();
        for (const auto& [k, v] : style.fields)
            if (k != "_chain" && k != "_mixed") clean.set(k, v);
        style = clean;
    } else {
        const QJsonValue sv = req.value(QStringLiteral("style"));
        const std::string text = sv.isObject() ? QJsonDocument(sv.toObject()).toJson(QJsonDocument::Compact).toStdString() : sv.toString().toStdString();
        if (text.empty())
            return fail(QStringLiteral("write_style kind=form needs style={...} (a form language in the format: describe_style kind=form name=schema), phrase=\"...\", remove=, save= or list=true."));
        std::string err;
        const auto v = dn::json::parse(text, &err);
        if (!v) return fail(QStringLiteral("style is not JSON: %1").arg(q(err)));
        style = *v;
        if (!id.isEmpty()) style.set("id", dn::json::Value::string(id.toStdString()));
    }
    dn::json::Value clean;
    if (!fo::checkOwn(style, clean, why)) return fail(q(why));
    const std::string sid = clean.str("id");
    const bool replaced = dn::style::forms().originOf(sid) == dn::style::Origin::Document;
    // Tried on the test box before it is kept: it must run (gaps are said, not refused).
    dn::json::Value whole;
    if (!dn::style::forms().resolve(dn::json::write(clean), whole, why)) return fail(q(why));
    const auto box = dn::form::testShape("box");
    dn::form::LanguageRun trial;
    if (box) trial = dn::form::runLanguage(*box, dn::json::write(clean), 0.001, 10, 25);
    if (box && !trial.ok) return fail(QStringLiteral("it checks, but does not run on the test box: %1. Nothing was kept.").arg(q(trial.why)));
    if (!fo::putInDocument(m_doc, clean, why, "Write form language " + sid)) return fail(q(why));
    QString saved;
    if (to == u"user") {
        std::string path;
        if (!fo::saveUserStyle(folder, clean, path, why)) return fail(QStringLiteral("kept in the document, but not saved to your form languages: %1").arg(q(why)));
        saved = QStringLiteral(" Saved to your form languages too: %1 (every document finds it).").arg(q(path));
    }
    dn::style::forms().resolve(sid, whole, why);
    QString out = head.isEmpty() ? QString() : head + QStringLiteral("\n");
    out += QStringLiteral("%1 form language %2 in this document (one undo step; saved with the file).%3\n").arg(replaced ? QStringLiteral("Replaced the") : QStringLiteral("Wrote the"), q(sid), saved);
    if (box)
        out += (trial.done < trial.steps ? QStringLiteral("WARNING: not every step runs on the test box (an order a kernel refuses? fillets before taper and bend work better): ") : QString()) + QStringLiteral("Tried on the test box: %1 of %2 steps done%3; %4").arg(trial.done).arg(trial.steps)
                   .arg(trial.gaps.empty() ? QString() : QStringLiteral(", %1 gap(s): %2").arg(int(trial.gaps.size())).arg(q(trial.gaps.front())))
                   .arg(q(trial.fit.text()));
    for (const std::string& a : fo::adviceOn(clean)) out += QStringLiteral("advice: ") + q(a) + QLatin1Char('\n');
    out += QStringLiteral("Use it: intent op=form_style id=<solid> style=%1 (or FormStyle Style=%1 on a selected solid); compare it: compare_styles kind=form "
                          "styles=[\"%1\", ...]; keep it for every document: write_style kind=form save=%1.\n\n")
               .arg(q(sid));
    out += q(dn::style::describeForm(whole));
    say(qtr("Form language %1 written into this document.", q(sid)));
    if (m_formStyleWindow) QTimer::singleShot(0, this, [this] { if (m_formStyleWindow) m_formStyleWindow->showLanguages({}); });
    return {{"ok", true}, {"text", out}, {"id", q(sid)}};
}

QJsonObject MainWindow::formSheetRequest(const QJsonObject& req)
{
    fo::syncDocument(m_doc);
    const QString shapeName = req.value(QStringLiteral("shape")).toString(QStringLiteral("selected")).toLower();
    int shapeIndex = 0;
    for (int i = 0; i <= kLastShape; ++i)
        if (shapeName == QLatin1String(kShapeNames[i])) shapeIndex = i;
    double tol = 0;
    QString what;
    const auto shape = formShapeOf(req, shapeIndex, tol, what);
    if (!shape) return fail(QStringLiteral("no shape: give ids=[a solid], select one, or shape=box|cylinder|blob|tube|shell|vessel."));
    std::vector<std::string> tokens;
    for (const auto& v : req.value(QStringLiteral("styles")).toArray()) tokens.push_back(v.toString().toStdString());
    if (tokens.empty()) tokens = dn::form::defaultSheetLanguages();
    const QString exportPath = req.value(QStringLiteral("export")).toString().trimmed();
    // Card 61E: on the test box, with nothing to export, the library languages' ready-made pictures answer when each is
    // fresh for its language's JSON (the same tile the window shows; nothing is run). Said so; live=true runs them now.
    // Card FORMUSE: the tube, the blob and the shell have ready-made pictures too (the preview set).
    QString setShape;
    for (const char* n : {"box", "tube", "blob", "shell"})
        if (shape == dn::form::testShape(n)) setShape = QString::fromLatin1(n);
    if (!setShape.isEmpty() && exportPath.isEmpty() && !req.value(QStringLiteral("live")).toBool() && tokens.size() <= 8) {
        std::vector<QImage> pics;
        std::vector<dn::form::previews::Meta> metas;
        for (const std::string& tok : tokens) {
            dn::json::Value st;
            std::string w;
            QImage img;
            dn::form::previews::Meta meta;
            // A plain library language only (a mix or JSON text is a language of its own: made now).
            const bool plain = !tok.empty() && tok.front() != '{' && tok.find('+') == std::string::npos;
            if (!plain || !dn::form::languageOfToken(tok, st, w) || !freshPreview(st.str("id", tok), img, meta, setShape)) {
                pics.clear();
                break;
            }
            pics.push_back(img);
            metas.push_back(meta);
        }
        if (!pics.empty()) {
            QStringList t;
            t << QStringLiteral("Form language comparison: %1 tiles from the ready-made pictures (data/form_styles/previews: each language made on the test %3 "
                                "when the pictures were made, each still fresh for its language's JSON; nothing was run now: live=true runs them now). Shape: %2")
                     .arg(pics.size())
                     .arg(what, setShape);
            for (size_t i = 0; i < metas.size(); ++i) {
                const auto& m = metas[i];
                QString line = QStringLiteral("%1. %2 (%3): %4 of %5 steps").arg(i + 1).arg(q(m.id), q(m.name)).arg(m.done).arg(m.steps);
                line += m.total ? QStringLiteral(", style_fit %1 of %2 %3").arg(m.passed).arg(m.total).arg(m.passed == m.total ? QStringLiteral("(pass)") : QStringLiteral("(fail)"))
                                : QStringLiteral(", no criteria");
                if (!m.gaps.empty()) line += QStringLiteral("; gaps: ") + q(m.gaps.front()) + (m.gaps.size() > 1 ? QStringLiteral(" (+%1 more)").arg(m.gaps.size() - 1) : QString());
                t << line;
                for (const auto& miss : m.misses) t << QStringLiteral("     misses %1").arg(q(miss));
            }
            t << QStringLiteral("Make the one chosen: intent op=form_style id=<solid> style=<id> (or FormStyle Style=<id> on a selected solid).");
            QJsonObject out{{"ok", true}, {"source", QStringLiteral("previews")}};
            if (req.value(QStringLiteral("image")).toBool(true)) {
                // Side by side, four a row, at the sheet's own size (a tile 310 x 300).
                const int cols = std::min<int>(4, int(pics.size())), rows = int((pics.size() + size_t(cols) - 1) / size_t(cols));
                const double k = std::clamp(1400.0 / (cols * 310.0), 0.5, 2.0);
                const int w = int(310 * k), h = int(300 * k);
                QImage sheetImg(cols * w, rows * h, QImage::Format_RGB32);
                sheetImg.fill(Qt::white);
                QPainter p(&sheetImg);
                p.setRenderHint(QPainter::SmoothPixmapTransform);
                for (size_t i = 0; i < pics.size(); ++i) p.drawImage(QRect(int(i % size_t(cols)) * w, int(i / size_t(cols)) * h, w, h), pics[i]);
                p.end();
                QByteArray png;
                QBuffer buf(&png);
                buf.open(QIODevice::WriteOnly);
                sheetImg.save(&buf, "PNG");
                out["png"] = QString::fromLatin1(png.toBase64());
            }
            out["text"] = t.join(QLatin1Char('\n'));
            if (req.value(QStringLiteral("window")).toBool(true) && !headless()) {
                std::vector<std::string> ids;
                for (const auto& m : metas) ids.push_back(m.id);
                QTimer::singleShot(0, this, [this, ids] { showFormStyleWindow(ids); });
            }
            return out;
        }
    }
    dn::form::FormSheetResult sr;
    std::string why;
    QElapsedTimer made;
    made.start();
    if (!dn::form::formSheet(*shape, tokens, tol, sr, why)) return fail(q(why));
    dn::DiagramRequest rq;
    rq.steps = sr.steps;
    rq.style = &dn::form::formSheetStyle();
    rq.metersPerUnit = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    const dn::DiagramSheet sheet = dn::buildDiagram(rq);
    QStringList t;
    t << QStringLiteral("Form language comparison: %1 tiles, the same shape in each language, made now in %3 s (not added to the model). Shape: %2")
             .arg(sr.steps.size())
             .arg(what)
             .arg(made.elapsed() / 1000.0, 0, 'f', 1);
    int i = 0;
    for (const auto& r : sr.runs) {
        if (!r.ok) {
            t << QStringLiteral("- %1: not made: %2").arg(q(r.token), q(r.why));
            continue;
        }
        QString line = QStringLiteral("%1. %2 (%3): %4 of %5 steps").arg(++i).arg(q(r.id), q(r.name)).arg(r.done).arg(r.steps);
        line += r.fit.total() ? QStringLiteral(", style_fit %1 of %2 %3").arg(r.fit.passed).arg(r.fit.total()).arg(r.fit.passed == r.fit.total() ? QStringLiteral("(pass)") : QStringLiteral("(fail)"))
                              : QStringLiteral(", no criteria");
        if (!r.gaps.empty()) line += QStringLiteral("; gaps: ") + q(r.gaps.front()) + (r.gaps.size() > 1 ? QStringLiteral(" (+%1 more)").arg(r.gaps.size() - 1) : QString());
        t << line;
        for (const auto& row : r.fit.rows)
            if (!row.pass) t << QStringLiteral("     misses %1: %2").arg(q(row.measure), q(row.miss));
    }
    for (const auto& n : sr.notes) t << QStringLiteral("note: ") + q(n);
    if (const auto overl = dn::form::labelOverlaps(sheet); !overl.empty()) t << QStringLiteral("note: labels overlap: ") + q(overl.front());
    t << QStringLiteral("Make the one chosen: intent op=form_style id=<solid> style=<id> (or FormStyle Style=<id> on a selected solid).");
    QJsonObject out{{"ok", true}, {"source", QStringLiteral("live")}};
    const QString path = exportPath;
    if (!path.isEmpty()) {
        QString w;
        if (!QFileInfo(path).isAbsolute()) return fail(QStringLiteral("export: give the file's whole path (/folder/forms.png)."));
        if (!writeDiagramFile(sheet, path, &w)) return fail(QStringLiteral("export: %1 was not written: %2").arg(path, w));
        t << QStringLiteral("Written to %1.").arg(path);
        out["exported"] = path;
    }
    if (req.value(QStringLiteral("image")).toBool(true)) {
        const QImage img = diagramImage(sheet, std::clamp(1400.0 / std::max(1.0, sheet.width), 0.5, 2.0));
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        out["png"] = QString::fromLatin1(png.toBase64());
    }
    out["text"] = t.join(QLatin1Char('\n'));
    // The user sees it too: the Form language window with these ticked, after the answer (its own runs are cached apart).
    if (req.value(QStringLiteral("window")).toBool(true) && !headless()) {  // headless: nobody to show it to
        std::vector<std::string> ids;
        for (const auto& r : sr.runs)
            if (r.ok && !r.id.empty()) ids.push_back(r.id);
        QTimer::singleShot(0, this, [this, ids] { showFormStyleWindow(ids); });
    }
    return out;
}

QJsonObject MainWindow::formImageRequest(const QJsonObject& req)
{
    namespace rv = dn::form::reverse;
    auto load = [](const QString& path, rv::Raster& ra, QString& why) {
        QImage img(path);
        if (img.isNull()) return why = QStringLiteral("could not read the image %1.").arg(path), false;
        img = img.convertToFormat(QImage::Format_RGB888);
        ra.w = img.width(), ra.h = img.height();
        ra.rgb.resize(size_t(ra.w) * size_t(ra.h) * 3);
        for (int y = 0; y < ra.h; ++y) std::copy_n(img.constScanLine(y), size_t(ra.w) * 3, ra.rgb.data() + size_t(y) * size_t(ra.w) * 3);
        return true;
    };
    const QString path = req.value(QStringLiteral("path")).toString().trimmed();
    if (path.isEmpty()) return fail(QStringLiteral("op=form_style needs path= (the picture of a product or sculpture on a plain background: a whole path)."));
    rv::Raster ra;
    QString w;
    if (!load(path, ra, w)) return fail(w);
    rv::Options o;
    o.file = QFileInfo(path).fileName().toStdString();
    const QJsonArray box = req.value(QStringLiteral("box")).toArray();
    if (box.size() == 4)
        for (int i = 0; i < 4; ++i) o.box[i] = box.at(i).toInt(-1);
    if (const QString side = req.value(QStringLiteral("side")).toString().trimmed(); !side.isEmpty() && !load(side, o.side, w)) return fail(w);
    o.depth = req.value(QStringLiteral("depth")).toDouble(0);
    o.view = req.value(QStringLiteral("view")).toString(QStringLiteral("front")).toStdString();
    o.id = req.value(QStringLiteral("id")).toString().toStdString();
    o.name = req.value(QStringLiteral("name")).toString().toStdString();
    if (req.value(QStringLiteral("read")).isObject())
        if (const auto v = dn::json::parse(QJsonDocument(req.value(QStringLiteral("read")).toObject()).toJson(QJsonDocument::Compact).toStdString())) o.read = *v;
    const rv::Read r = rv::readImage(ra, o);
    rv::Result res;
    std::string why;
    if (!rv::languageFromRead(r, o, res, why)) return fail(q(why));
    QString t = q(res.text);
    t += QStringLiteral("\nThe language (its parent the nearest; change parent= to another of the nearest if it fits better, and fix what the picture could not say):\n");
    t += q(dn::json::write(res.style, 1));
    const std::string sid = res.style.str("id");
    if (req.value(QStringLiteral("keep")).toBool()) {
        dn::json::Value clean;
        if (!fo::checkOwn(res.style, clean, why) || !fo::putInDocument(m_doc, clean, why, "Write form language " + sid))
            return fail(QStringLiteral("read, but not kept: %1").arg(q(why)));
        t += QStringLiteral("\n\nKept in this document as %1 (one undo step). ").arg(q(sid));
        say(qtr("Form language %1 written into this document.", q(sid)));
    } else {
        t += QStringLiteral("\n\nKeep it: write_style kind=form style=<this JSON> (edited), or this call again with keep=true. ");
    }
    t += QStringLiteral("Then, in the modeling-logic order: make the body (a Box or Ellipsoid at the proportion, or a reference mesh's fitted primitive: "
                        "reference_mesh), intent op=form_style id=<the body> style=%1, look (screenshot), check ids=[...] checks=[\"style_fit\"] style=%1.")
             .arg(q(sid));
    if (req.value(QStringLiteral("storyboard")).toBool()) {
        QJsonObject sb{{"op", "write"}, {"show", req.value(QStringLiteral("show")).toBool(false)},
                       {"board", QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(res.board))).object()}};
        const QJsonObject sr = mcpStoryboardRequest(sb);
        t += sr.value(QStringLiteral("ok")).toBool(true) && !sr.contains(QStringLiteral("error"))
                 ? QStringLiteral("\nStoryboard drafted (four frames: relations, masses, details, commands; the outline, holes and split lines drawn on the picture): "
                                  "storyboard op=wait for the user's word before building.")
                 : QStringLiteral("\nThe storyboard was not written: %1").arg(sr.value(QStringLiteral("error")).toString());
    } else {
        t += QStringLiteral("\nA storyboard draft of the same order (storyboard op=write board=...; or this call with storyboard=true):\n") + q(dn::json::write(res.board));
    }
    return {{"ok", true},
            {"text", t},
            {"style", QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(res.style))).object()},
            {"board", QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(res.board))).object()}};
}

void MainWindow::showFormStyleWindow(const std::vector<std::string>& ids, int shape)
{
    fo::syncDocument(m_doc);
    if (!m_formStyleWindow) {
        FormStyleWindow::Hooks h;
        // Card 61E: what Preview on my object and Build make the language on (taken on the UI thread; the run is not).
        h.target = [this](int shapeIndex) {
            FormStyleWindow::Target t;
            std::vector<dn::ObjectId> solids;
            if (shapeIndex == 0)
                for (dn::ObjectId sid : m_doc.selected())
                    if (const dn::Object* o = m_doc.find(sid); o && (ON_Brep::Cast(o->geometry.get()) || ON_Extrusion::Cast(o->geometry.get()) || ON_SubD::Cast(o->geometry.get())))
                        solids.push_back(sid);  // card FORMUSE: a SubD base too
            t.tol = m_doc.absoluteTolerance();
            if (!solids.empty()) {
                std::string why;
                t.shape = dn::form::shapeToRun(m_doc, solids.front(), why);
                t.why = q(why);
                t.source = solids.front();
                t.what = t.shape ? qtr("object %1 (%2)", qint64(solids.front()), sizeText(*t.shape)) : QString();
                // Card FORMUSE: a SectionCage base's named loops (of the shape the run is on: a result's recorded source).
                dn::form::RunRecord rec;
                const dn::Object* src = dn::form::runRecordOf(m_doc, solids.front(), rec) ? m_doc.findUuid(rec.source) : m_doc.find(solids.front());
                if (src) {
                    t.loops = dn::form::baseLoopsOf(m_doc, src->id);
                    for (const auto& [k, v] : src->userStrings)
                        if (k == "SectionCage") t.cageSpec = v;
                }
                return t;
            }
            // The test shape at its size in millimetres, in the model's units.
            const int k = std::clamp(shapeIndex == 0 ? 1 : shapeIndex, 1, kLastShape);
            t.shape = dn::form::testShape(kShapeNames[k], ON::UnitScale(ON::LengthUnitSystem::Millimeters, m_doc.units()));
            if (k >= 5 && std::fabs(ON::UnitScale(ON::LengthUnitSystem::Millimeters, m_doc.units()) - 1) < 1e-9)
                t.loops = dn::form::testShapeLoops(kShapeNames[k]), t.cageSpec = dn::form::testShapeSpec(kShapeNames[k]);
            t.what = (shapeIndex == 0 ? qtr("nothing selected: ") : QString()) + qtr("the test %1", shapeLabel(k));
            if (!t.shape) t.why = qtr("The test shape could not be made.");
            return t;
        };
        // Build: the run made off the UI thread put into the model as FormStyle puts it (one undo step an operation).
        h.apply = [this](const std::string& id, int shapeIndex, const FormStyleWindow::Target& t, const dn::form::LanguageRun& run) -> QString {
            if (m_runner.active()) return qtr("%1 is still running: finish it first, then Build again.", QString::fromStdString(m_runner.runningName()));
            if (!run.moves) return qtr("Nothing to build.");
            // The source: the solid it was made on, when it is still as it was; else (a test shape) that shape added now.
            dn::ObjectId source = dn::ObjectId(t.source);
            bool added = false;
            if (source) {
                std::string why;
                const auto g = m_doc.find(source) ? dn::form::shapeToRun(m_doc, source, why) : nullptr;
                if (!g || g != t.shape) return qtr("The object it was made on changed or went while it was made: nothing was built. Build again.");
            } else {
                (void)shapeIndex;
                m_doc.beginUndo("Form language test shape");
                source = m_doc.add(*t.shape, m_doc.currentLayer());
                m_doc.endUndo();
                added = true;
            }
            dn::json::Value style;
            std::string why;
            if (!dn::form::languageOfToken(id, style, why)) return q(why);
            dn::form::ApplyOptions o;
            o.styleText = id;
            o.precomputed = run.moves.get();
            o.run.tol = t.tol;
            o.run.units = m_doc.units();
            const dn::form::ApplyResult r = dn::form::applyToDocument(m_doc, source, style, o);
            if (!r.why.empty()) return qtr("%1 was not built: %2", q(id), q(r.why));
            runZoom(QStringLiteral("view.zoom.zoom_extents_all"));
            say(qtr("FormStyle %1: built from the Form language window, %2 of %3 steps (each operation its own undo step).", q(id), run.done, run.steps));
            return qtr("Built in the model%1: %2 of %3 steps, each operation its own undo step (Undo takes them back one by one).",
                       added ? qtr(" on the test shape added for it") : QString(), run.done, run.steps);
        };
        m_formStyleWindow = new FormStyleWindow(this, std::move(h));
    }
    if (shape >= 0) m_formStyleWindow->setShape(shape);
    m_formStyleWindow->show();
    m_formStyleWindow->raise();
    m_formStyleWindow->activateWindow();
    m_formStyleWindow->showLanguages(ids);
}

bool MainWindow::runFormStyleCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty() || words.first().compare(QStringLiteral("FormStyle"), Qt::CaseInsensitive) != 0) return false;
    // FormStyle alone: the window (as the tool window's card); with Sheet=: the comparison sheet; else the command.
    if (words.size() == 1) {
        showFormStyleWindow({});
        say(qtr("FormStyle: the Form language window. Tick languages on the left (up to 8) to compare them on the selected solid or a test shape, then Build."));
        return true;
    }
    bool sheet = false;
    QJsonObject req;
    QJsonArray styles;
    for (int i = 1; i < words.size(); ++i) {
        const QString key = words[i].section(u'=', 0, 0), value = words[i].section(u'=', 1);
        if (key.compare(QStringLiteral("Sheet"), Qt::CaseInsensitive) == 0) {
            sheet = true;
            for (const QString& s : value.split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts)) styles.append(s.trimmed());
        } else if (key.compare(QStringLiteral("Shape"), Qt::CaseInsensitive) == 0 && sheet) {
            req["shape"] = value.toLower();
        } else if (key.compare(QStringLiteral("Export"), Qt::CaseInsensitive) == 0 && sheet) {
            req["export"] = words.mid(i).join(u' ').section(u'=', 1);
            break;
        } else if (sheet) {
            say(qtr("FormStyle Sheet=: unknown input %1 (Sheet=a,b,c Shape=selected|box|cylinder|blob|tube Export=path).", words[i]));
            return true;
        }
    }
    if (!sheet) return false;  // the command's own options (Style=, Steps=, List ...)
    if (!req.contains(QStringLiteral("export"))) {
        std::vector<std::string> ids;
        for (const auto& v : styles) ids.push_back(v.toString().toStdString());
        int shape = 0;
        for (int i = 0; i < 5; ++i)
            if (req.value(QStringLiteral("shape")).toString() == QLatin1String(kShapeNames[i])) shape = i;
        showFormStyleWindow(ids, req.contains(QStringLiteral("shape")) ? shape : -1);
        say(qtr("FormStyle: the Form language window with these ticked; Export=path writes the sheet."));
        return true;
    }
    if (!styles.isEmpty()) req["styles"] = styles;
    req["image"] = false;
    req["window"] = false;
    const QJsonObject r = formSheetRequest(req);
    say(r.value(QStringLiteral("ok")).toBool() ? r.value(QStringLiteral("text")).toString() : qtr("FormStyle Sheet=: %1", r.value(QStringLiteral("error")).toString()));
    return true;
}
