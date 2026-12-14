// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51C (docs/commands/batch51_light_bim.md, "51C 设计选项"): the window's side of design options
// (core/DesignOptions.h): the Design Options panel (a page of the right-hand panels, its strip button and Window >
// Panels > Design Options), the comparison window (side by side as the active viewport draws each option alone; the
// comparison sheet in a diagram style), MCP's design_options (cmd "options"), the Wedge's "save as design options".
#include <QActionGroup>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFontMetrics>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLayout>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QStackedWidget>
#include <QToolBar>

#include "DesignOptionsPanel.h"
#include "DiagramPaint.h"
#include "Language.h"
#include "MainWindow.h"
#include "PlaceholderIcon.h"
#include "ViewportWidget.h"
#include "core/DesignOptions.h"
#include "core/Diagram.h"

namespace op = dn::options;

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonValue toQt(const dn::json::Value& v)
{
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString("[" + dn::json::write(v) + "]"));
    return d.array().isEmpty() ? QJsonValue() : d.array().first();
}

QString pngBase64(const QImage& img)
{
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return QString::fromLatin1(png.toBase64());
}

}  // namespace

void MainWindow::addDesignOptionsPanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    DesignOptionsPanel::Hooks h;
    h.edit = [this](const QString& step, const std::function<void(dn::Document&)>& f) { optionsEdit(step.toStdString(), f); };
    h.say = [this](const QString& s) { say(s); };
    h.compare = [this](const QString& g, int mode) { showOptionsCompare(g, mode); };
    h.ask = [this](const QString& title, const QString& text) {
        return QMessageBox::question(this, title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
    };
    m_optionsPanel = new DesignOptionsPanel(m_doc, h, stack);
    stack->addWidget(m_optionsPanel);
    const QString art = QStringLiteral("panel.design_options");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Design Options"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("Design Options"), false),
                                  qtr("Design Options"));
    a->setToolTip(qtr("Design Options: schemes side by side in one file, the primary one shown and counted"));
    a->setCheckable(true);
    group->addAction(a);
    m_optionsPanelAction = a;
    connect(a, &QAction::triggered, this, [this] { showDesignOptionsPanel(); });
}

void MainWindow::addDesignOptionsMenu()
{
    QMenu* panels = m_menus.value(QStringLiteral("menu.window_panels"));
    if (!panels) return;
    QAction* a = panels->addAction(qtr("Design Options"), this, [this] { showDesignOptionsPanel(); });
    a->setMenuRole(QAction::NoRole);
    a->setToolTip(qtr("Design Options: schemes side by side in one file, the primary one shown and counted"));
}

void MainWindow::showDesignOptionsPanel()
{
    if (!m_panels || !m_optionsPanel) return;
    if (m_balloonPanel && m_panels->currentWidget() == m_balloonPanel) m_balloonPanelPinned = false;
    m_panels->setCurrentWidget(m_optionsPanel);
    if (m_optionsPanelAction) m_optionsPanelAction->setChecked(true);
    m_optionsPanel->refresh();
}

void MainWindow::designOptionsDocChanged()
{
    if (m_optionsPanel && m_panels && m_panels->currentWidget() == m_optionsPanel) m_optionsPanel->refresh();
    if (m_optionsCompare) m_optionsCompare->documentChanged();
}

void MainWindow::optionsEdit(const std::string& step, const std::function<void(dn::Document&)>& f)
{
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    m_doc.beginUndo(step);
    f(m_doc);
    m_doc.endUndo();
    for (auto* v : m_viewports) v->update();
    if (m_optionsPanel) m_optionsPanel->refresh();
}

QImage MainWindow::optionsSideBySide(const QString& group, int tileWidth, QString* why)
{
    ViewportWidget* vp = activeViewport();
    const op::Set s = op::read(m_doc);
    const int g = s.find(group.toStdString());
    if (!vp || g < 0) {
        if (why) *why = g < 0 ? qtr("There is no option group %1.", group) : qtr("No viewport to draw with.");
        return {};
    }
    const op::Group& G = s.groups[size_t(g)];
    const op::Table t = op::compare(m_doc, G.name);
    const int n = int(G.options.size());
    const int perRow = std::min(n, 4), rows = (n + perRow - 1) / perRow;
    const double aspect = std::clamp(double(vp->height()) / std::max(1, vp->width()), 0.5, 1.0);
    const int picH = int(tileWidth * aspect), band = 58, gap = 10;
    const qreal dpr = 2;
    QImage out(QSize((perRow * tileWidth + (perRow + 1) * gap), rows * (picH + band) + (rows + 1) * gap) * dpr, QImage::Format_ARGB32_Premultiplied);
    out.setDevicePixelRatio(dpr);
    out.fill(QColor(250, 250, 248));
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    loadDiagramFonts();
    QFont title(QStringLiteral("IBM Plex Mono"));
    title.setPixelSize(12);
    title.setWeight(QFont::DemiBold);
    title.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    QFont small = title;
    small.setPixelSize(10);
    small.setWeight(QFont::Normal);
    small.setLetterSpacing(QFont::AbsoluteSpacing, 0.2);
    const QColor ink(30, 30, 30), soft(120, 120, 118), line(220, 220, 216), accent(222, 0, 130);
    // Each option drawn alone at twice the tile's size (then the same crop for all of them: the part of the view any
    // option reaches, so every tile keeps one scale and the masses fill the tiles).
    std::vector<QImage> pics;
    QRect used;
    for (int i = 0; i < n; ++i) {
        m_doc.setDrawingLayerOverride(op::drawingOverride(m_doc, G.name, G.options[size_t(i)].name));
        ViewportWidget::CaptureOptions co;
        co.width = tileWidth * 2;
        co.height = picH * 2;
        co.scale = 2;
        co.hideSelection = true;
        QString w;
        QImage pic = vp->capture(co, &w).convertToFormat(QImage::Format_RGB32);
        m_doc.setDrawingLayerOverride(std::nullopt);
        // What differs from the row's background (its left edge's colour).
        int x0 = pic.width(), y0 = pic.height(), x1 = -1, y1 = -1;
        for (int yy = 0; yy < pic.height(); yy += 2) {
            const QRgb* row = reinterpret_cast<const QRgb*>(pic.constScanLine(yy));
            const QRgb bg = row[0];
            for (int xx = 0; xx < pic.width(); xx += 2) {
                const QRgb c = row[xx];
                if (std::abs(qRed(c) - qRed(bg)) + std::abs(qGreen(c) - qGreen(bg)) + std::abs(qBlue(c) - qBlue(bg)) > 24)
                    x0 = std::min(x0, xx), x1 = std::max(x1, xx), y0 = std::min(y0, yy), y1 = std::max(y1, yy);
            }
        }
        if (x1 >= x0) used = used.united(QRect(QPoint(x0, y0), QPoint(x1, y1)));
        pics.push_back(std::move(pic));
    }
    QRect crop = pics.empty() ? QRect() : pics.front().rect();
    if (used.isValid() && !pics.empty()) {
        const double aspectT = double(picH) / tileWidth;
        double w = used.width() * 1.18, h = used.height() * 1.18;
        if (h / w > aspectT) w = h / aspectT;
        else h = w * aspectT;
        w = std::min(w, double(crop.width())), h = std::min(h, double(crop.height()));
        QRectF r(used.center().x() - w / 2, used.center().y() - h / 2, w, h);
        r.moveLeft(std::clamp(r.left(), 0.0, crop.width() - w));
        r.moveTop(std::clamp(r.top(), 0.0, crop.height() - h));
        crop = r.toRect();
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int i = 0; i < n; ++i) {
        const op::Option& o = G.options[size_t(i)];
        const int x = gap + (i % perRow) * (tileWidth + gap), y = gap + (i / perRow) * (picH + band + gap);
        p.fillRect(QRect(x, y, tileWidth, picH + band), Qt::white);
        if (!pics[size_t(i)].isNull()) p.drawImage(QRect(x, y, tileWidth, picH), pics[size_t(i)], crop);
        const bool primary = QString::fromStdString(o.name).compare(q(G.primary), Qt::CaseInsensitive) == 0;
        p.setPen(QPen(primary ? accent : line, primary ? 1.6 : 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(x + 0.5, y + 0.5, tileWidth - 1, picH + band - 1));
        p.setPen(QPen(line, 1));
        p.drawLine(x + 12, y + picH, x + tileWidth - 12, y + picH);
        // The band: a number, the name, the key numbers.
        int tx = x + 14;
        if (primary) {
            p.setPen(Qt::NoPen);
            p.setBrush(accent);
            p.drawEllipse(QRectF(tx, y + picH + 14, 8, 8));
            tx += 14;
        }
        p.setPen(ink);
        p.setFont(title);
        const QString name = o.name.size() <= 2 ? qtr("OPTION %1", q(o.name)) : q(o.name).toUpper();
        p.drawText(QPoint(tx, y + picH + 23), QStringLiteral("%1  %2").arg(i + 1, 2, 10, QLatin1Char('0')).arg(name));
        QStringList parts;
        if (primary) parts << qtr("primary");
        if (i < int(t.columns.size())) {
            const op::Column& c = t.columns[size_t(i)];
            if (c.hasFloors) parts << q(op::numberText(c.floorArea)) + QStringLiteral(" m² GFA") << qtr("%1 floors", c.floors);
            if (c.volume > 0) parts << q(op::numberText(c.volume)) + QStringLiteral(" m³");
            if (c.height > 0) parts << q(op::numberText(c.height)) + QStringLiteral(" m");
            if (parts.size() <= 1) parts << qtr("%1 objects", c.objects);
        }
        p.setPen(soft);
        p.setFont(small);
        // As many of the numbers as fit the tile (the last ones dropped, never cut in the middle).
        const QFontMetrics fm(small);
        while (parts.size() > 1 && fm.horizontalAdvance(parts.join(QStringLiteral("  ·  "))) > tileWidth - 28) parts.removeLast();
        p.drawText(QRect(x + 14, y + picH + 30, tileWidth - 28, 20), Qt::AlignLeft | Qt::AlignVCenter, parts.join(QStringLiteral("  ·  ")));
    }
    p.end();
    return out;
}

dn::DiagramRequest MainWindow::optionsSheetRequest(const QString& group, const QString& style, int view)
{
    dn::DiagramRequest rq = diagramRequestFor(2, view == 2 ? 3 : view == 1 ? 1 : 0, QString(), QString());
    op::SheetOptions so;
    so.style = style.isEmpty() ? nullptr : dn::findDiagramStyle(style.toStdString());
    const dn::DiagramRequest cmp = op::comparisonRequest(m_doc, group.toStdString(), so);
    rq.steps = cmp.steps;
    rq.columns = cmp.columns;
    rq.ground = cmp.ground;
    rq.style = so.style;
    return rq;
}

void MainWindow::showOptionsCompare(const QString& group, int mode, bool show)
{
    if (!m_optionsCompare) {
        DesignOptionsCompare::Hooks h;
        h.sideBySide = [this](const QString& g, int w, QString* why) { return optionsSideBySide(g, w, why); };
        h.sheet = [this](const QString& g, const QString& style, int view, QString* why) {
            const dn::DiagramSheet sh = dn::buildDiagram(optionsSheetRequest(g, style, view));
            if (sh.tiles.empty()) {
                if (why) *why = qtr("Nothing to draw.");
                return QImage();
            }
            loadDiagramFonts();
            // Sharp on a Retina screen: drawn at twice its size, shown at its own.
            const double fit = std::clamp(1100.0 / std::max(1.0, sh.width), 0.6, 1.0);
            QImage img = diagramImage(sh, 2 * fit);
            img.setDevicePixelRatio(2);
            return img;
        };
        h.writeSheet = [this](const QString& g, const QString& style, int view, const QString& path, QString* why) {
            loadDiagramFonts();
            return writeDiagramFile(dn::buildDiagram(optionsSheetRequest(g, style, view)), path, why);
        };
        h.cameraKey = [this] {
            ViewportWidget* vp = activeViewport();
            if (!vp) return QString();
            ON_3dPoint e;
            ON_3dVector f, up;
            double focal = 0;
            vp->cameraFrame(e, f, up, focal);
            return QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8").arg(e.x).arg(e.y).arg(e.z).arg(f.x).arg(f.y).arg(f.z).arg(focal).arg(vp->width());
        };
        h.pick = [this](const QString& g, int i) {
            const op::Set s = op::read(m_doc);
            const int gi = s.find(g.toStdString());
            if (gi < 0 || i < 0 || i >= int(s.groups[size_t(gi)].options.size())) return;
            const std::string o = s.groups[size_t(gi)].options[size_t(i)].name;
            optionsEdit("Switch Option", [&](dn::Document& d) { op::setPrimary(d, g.toStdString(), o); });
            say(qtr("Design options: %1 is primary in %2.", q(o), g));
        };
        h.styles = [] {
            QStringList ids;
            for (const dn::DiagramStyle* s : dn::allDiagramStyles()) ids << q(s->id);
            return ids;
        };
        m_optionsCompare = new DesignOptionsCompare(m_doc, h, this);
    }
    if (show) {
        m_optionsCompare->show();
        m_optionsCompare->raise();
    }
    m_optionsCompare->showGroup(group, mode);
}

// ---- MCP: design_options (cmd "options")
QJsonObject MainWindow::mcpOptionsRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is (for the AI client)
    const QString opName = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    const std::string group = req.value(QStringLiteral("group")).toString().trimmed().toStdString();
    const std::string option = req.value(QStringLiteral("option")).toString().trimmed().toStdString();
    std::vector<dn::ObjectId> ids;
    for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
    auto state = [this](QJsonObject o) {
        o["ok"] = true;
        o["groups"] = toQt(op::setJson(m_doc));
        o["summary"] = q(op::summary(m_doc));
        return o;
    };
    auto needGroup = [&]() -> std::optional<QJsonObject> {
        if (group.empty()) return fail(QStringLiteral("group= names the option group."));
        if (op::read(m_doc).find(group) < 0) return fail(QStringLiteral("There is no option group %1 (op=list lists them).").arg(q(group)));
        return std::nullopt;
    };
    if (opName == u"list") return state({});
    if (opName == u"create") {
        std::vector<std::string> names;
        for (const auto& v : req.value(QStringLiteral("options")).toArray()) names.push_back(v.toString().toStdString());
        if (names.empty()) names = {"A", "B"};
        std::string why;
        bool ok = false;
        optionsEdit("[AI] Design Options", [&](dn::Document& d) { ok = op::createGroup(d, group, names, &why); });
        if (!ok) return fail(q(why));
        say(QStringLiteral("[AI] ") + qtr("Design options: group %1 with %2 options.", q(group), int(names.size())));
        return state({});
    }
    if (opName == u"add") {
        if (group.empty() || option.empty()) return fail(QStringLiteral("add: group= and option= (both made when missing), ids=[...] the objects."));
        if (ids.empty()) return fail(QStringLiteral("add: ids=[...] the objects to put in the option."));
        const bool primary = req.value(QStringLiteral("primary")).toBool(true);
        int n = 0;
        std::string why;
        optionsEdit("[AI] Add To Option", [&](dn::Document& d) {
            n = op::put(d, group, option, ids, &why);
            if (primary) op::setPrimary(d, group, option);
        });
        if (!n && !why.empty()) return fail(q(why));
        say(QStringLiteral("[AI] ") + qtr("Design options: %1 objects into %2 %3.", n, q(group), q(option)));
        QJsonObject o{{"moved", n}};
        return state(o);
    }
    if (opName == u"take_out") {
        if (ids.empty()) return fail(QStringLiteral("take_out: ids=[...] the objects."));
        int n = 0;
        optionsEdit("[AI] Take Out Of Option", [&](dn::Document& d) { n = op::takeOut(d, ids); });
        return state({{"taken_out", n}});
    }
    if (opName == u"switch" || opName == u"work_in") {
        if (auto f = needGroup()) return *f;
        std::string why;
        bool ok = false;
        optionsEdit(opName == u"switch" ? "[AI] Switch Option" : "[AI] Work In Option", [&](dn::Document& d) {
            ok = opName == u"switch" ? op::setPrimary(d, group, option, &why) : op::workIn(d, group, option, &why);
        });
        if (!ok) return fail(q(why));
        say(QStringLiteral("[AI] ") + qtr("Design options: %1 is primary in %2.", q(option), q(group)));
        return state({});
    }
    if (opName == u"new_option") {
        if (auto f = needGroup()) return *f;
        std::string made, why;
        optionsEdit("[AI] New Option", [&](dn::Document& d) { made = op::addOption(d, group, option, &why); });
        if (made.empty()) return fail(q(why));
        return state({{"option", q(made)}});
    }
    if (opName == u"rename") {
        if (auto f = needGroup()) return *f;
        std::string why;
        bool ok = false;
        const std::string to = req.value(QStringLiteral("to")).toString().toStdString();
        optionsEdit("[AI] Rename Option", [&](dn::Document& d) { ok = op::renameOption(d, group, option, to, &why); });
        if (!ok) return fail(q(why));
        return state({});
    }
    if (opName == u"accept" || opName == u"delete_option") {
        if (auto f = needGroup()) return *f;
        const bool acc = opName == u"accept";
        op::AcceptPlan p = acc ? op::planAccept(m_doc, group, option) : op::planDeleteOption(m_doc, group, option);
        if (!p.ok) return fail(q(p.why));
        std::string why;
        optionsEdit(acc ? "[AI] Accept Option" : "[AI] Delete Option", [&](dn::Document& d) {
            if (acc) p = op::accept(d, group, option);
            else op::deleteOption(d, group, option, &why);
        });
        say(QStringLiteral("[AI] ") + (acc ? qtr("Design options: %1 of %2 kept; %3 objects of the other options deleted (Undo takes it back).", q(p.option), q(p.group), p.dropCount())
                                            : qtr("Design options: option %1 of %2 deleted with %3 objects (Undo takes it back).", q(p.option), q(p.group), p.dropCount())));
        return state({{"kept", p.keep}, {"deleted", p.dropCount()}});
    }
    if (opName == u"table") {
        if (auto f = needGroup()) return *f;
        const op::Table t = op::compare(m_doc, group);
        QJsonObject o{{"ok", true}, {"table", toQt(op::tableJson(t))}, {"text", q(op::tableText(t))}};
        if (const QString path = req.value(QStringLiteral("export")).toString().trimmed(); !path.isEmpty()) {
            if (!QFileInfo(path).isAbsolute() || !path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive))
                return fail(QStringLiteral("export: a whole path ending in .csv."));
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return fail(f.errorString());
            f.write(QByteArray::fromStdString(op::tableCsv(t)));
            o["exported"] = path;
        }
        return o;
    }
    if (opName == u"image") {
        if (auto f = needGroup()) return *f;
        const QString kind = req.value(QStringLiteral("kind")).toString(QStringLiteral("diagram"));
        const QString path = req.value(QStringLiteral("export")).toString().trimmed();
        if (!path.isEmpty() && !QFileInfo(path).isAbsolute()) return fail(QStringLiteral("export: give the file's whole path."));
        QJsonObject o{{"ok", true}, {"kind", kind}};
        QImage img;
        if (kind == u"side_by_side") {
            QString why;
            img = optionsSideBySide(q(group), std::clamp(req.value(QStringLiteral("tile_width")).toInt(360), 160, 800), &why);
            if (img.isNull()) return fail(why);
            if (!path.isEmpty()) {
                if (!img.save(path)) return fail(QStringLiteral("Could not write %1 (a .png path).").arg(path));
                o["exported"] = path;
            }
        } else if (kind == u"diagram") {
            const QString viewName = req.value(QStringLiteral("view")).toString(QStringLiteral("axon"));
            const int view = viewName == u"plan" ? 1 : viewName == u"viewport" ? 2 : 0;
            const QString style = req.value(QStringLiteral("style")).toString();
            if (!style.isEmpty() && !dn::findDiagramStyle(style.toStdString())) return fail(QStringLiteral("No diagram style %1.").arg(style));
            const dn::DiagramSheet sh = dn::buildDiagram(optionsSheetRequest(q(group), style, view));
            loadDiagramFonts();
            if (!path.isEmpty()) {
                QString why;
                if (!writeDiagramFile(sh, path, &why)) return fail(why);
                o["exported"] = path;
            }
            img = diagramImage(sh, std::clamp(900.0 / std::max(1.0, sh.width), 0.6, 2.0));
            QJsonArray tiles;
            for (const auto& t : sh.tiles) tiles.append(QJsonObject{{"title", q(t.title)}, {"caption", q(t.caption)}});
            o["tiles"] = tiles;
        } else {
            return fail(QStringLiteral("kind is diagram (the comparison sheet) or side_by_side (the active viewport)."));
        }
        if (req.value(QStringLiteral("image")).toBool(true)) o["png"] = pngBase64(img);
        o["text"] = q(op::tableText(op::compare(m_doc, group)));
        return o;
    }
    return fail(QStringLiteral("op is list, create, add, take_out, switch, work_in, new_option, rename, table, image, accept or delete_option."));
}

// ---- tests and pictures (control socket only): the panel and the comparison window
QJsonObject MainWindow::optionsUiRequest(const QJsonObject& req)
{
    const QString what = req.value(QStringLiteral("what")).toString(QStringLiteral("panel"));
    QJsonObject o{{"ok", true}};
    if (what == u"panel") {
        showDesignOptionsPanel();
        if (req.contains(QStringLiteral("group"))) m_optionsPanel->setGroup(req.value(QStringLiteral("group")).toString());
        m_optionsPanel->refresh();
        QJsonArray rows;
        for (int i = 0; i < m_optionsPanel->options()->count(); ++i) rows.append(m_optionsPanel->options()->item(i)->text());
        o["rows"] = rows;
        if (const QString path = req.value(QStringLiteral("grab")).toString(); !path.isEmpty()) o["saved"] = m_optionsPanel->grab().save(path);
        return o;
    }
    if (what == u"compare") {
        // Drawn without being shown: a window shown during a request answers it early.
        showOptionsCompare(req.value(QStringLiteral("group")).toString(), req.value(QStringLiteral("mode")).toInt(0), false);
        m_optionsCompare->ensurePolished();
        if (QLayout* l = m_optionsCompare->layout()) l->activate();
        m_optionsCompare->refresh();
        if (const QString path = req.value(QStringLiteral("grab")).toString(); !path.isEmpty()) o["saved"] = m_optionsCompare->grab().save(path);
        if (const QString path = req.value(QStringLiteral("picture")).toString(); !path.isEmpty()) o["saved_picture"] = m_optionsCompare->picture().save(path);
        if (req.value(QStringLiteral("close")).toBool()) m_optionsCompare->hide();
        return o;
    }
    return {{"ok", false}, {"error", QStringLiteral("what is panel or compare.")}};
}
