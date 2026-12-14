// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51B: see SchedulePanel.h.
#include "SchedulePanel.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QSettings>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <set>
#include <cmath>

#include "DiagramPaint.h"
#include "Language.h"
#include "core/Document.h"
#include "core/arch/ArchObject.h"

namespace sc = dn::arch::schedule;

namespace {

constexpr qint64 kWashMs = 1400;    // the red wash fades out in this
constexpr qint64 kDeltaMs = 7000;   // the change stays written this long (fading out in its last second)

dn::DiagramColor dc(const QColor& c) { return dn::DiagramColor{(unsigned char)c.red(), (unsigned char)c.green(), (unsigned char)c.blue()}; }

QColor mix(const QColor& a, const QColor& b, double t)
{
    return QColor::fromRgbF(float(a.redF() * (1 - t) + b.redF() * t), float(a.greenF() * (1 - t) + b.greenF() * t), float(a.blueF() * (1 - t) + b.blueF() * t));
}

// The grammar's style in the window's colours: its paper and inks from the palette (dark or light), the programme
// colours and the red as they are.
dn::DiagramStyle panelStyle(const QPalette& pal)
{
    dn::DiagramStyle st = dn::diagramStyle();
    const QColor paper = pal.color(QPalette::Window), ink = pal.color(QPalette::WindowText);
    const bool dark = paper.lightnessF() < 0.5;
    st.colors["paper"] = dc(paper);
    st.colors["ink"] = dc(ink);
    st.colors["ink2"] = dc(mix(ink, paper, dark ? 0.42 : 0.38));
    st.colors["line"] = dc(mix(ink, paper, dark ? 0.78 : 0.82));
    st.colors["side_dark"] = dc(dark ? mix(ink, paper, 0.62) : QColor(0xd3, 0xd6, 0xd2));
    if (dark) st.colors["op"] = dn::DiagramColor{0xF2, 0x5A, 0x3F};  // the red a touch lighter on a dark ground
    return st;
}

bool chinese() { return dn::currentLanguage().startsWith(QStringLiteral("zh")); }

}  // namespace

// ---------------------------------------------------------------- the drawing

class ScheduleView : public QWidget {
public:
    explicit ScheduleView(SchedulePanel* panel) : QWidget(panel), m_panel(panel)
    {
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }
    sc::CardOptions options(int width) const
    {
        sc::CardOptions o;
        o.width = width;
        o.all = m_panel->showingAll();
        o.panel = true;
        o.zh = chinese();
        const qint64 now = m_panel->m_clock.elapsed();
        for (const auto& [k, f] : m_panel->m_flashing) {
            const double t = double(now - f.at);
            sc::Flash fl;
            fl.alpha = t < kWashMs ? std::pow(1 - t / kWashMs, 2) : 0;
            fl.delta = f.delta.toStdString();
            fl.deltaAlpha = t < kDeltaMs - 1000 ? 1 : std::max(0.0, (kDeltaMs - t) / 1000.0);
            o.flash[k] = fl;
        }
        return o;
    }
    sc::CardLayout layout() const { return sc::card(m_panel->m_table, m_style, options(std::max(200, width()))); }
    void relayout()
    {
        m_style = panelStyle(palette());
        const int h = int(std::ceil(layout().height));
        if (h != height()) setFixedHeight(h);
        update();
    }
    void paint(QPainter& p, const sc::CardLayout& c, int w) const
    {
        dn::DiagramSheet sheet;
        sheet.width = w;
        sheet.height = c.height;
        sheet.style = &m_style;
        sheet.tiles.push_back(c.tile);
        paintDiagram(p, sheet);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const auto c = layout();
        paint(p, c, width());
        m_hot = c.hot;
    }
    void resizeEvent(QResizeEvent* e) override
    {
        QWidget::resizeEvent(e);
        QTimer::singleShot(0, this, [this] { relayout(); });
    }
    void mouseMoveEvent(QMouseEvent* e) override { setCursor(hotAt(e->position()).isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor); }
    void mousePressEvent(QMouseEvent* e) override
    {
        const QString h = hotAt(e->position());
        if (h == u"more") {
            m_panel->setShowingAll(!m_panel->showingAll());
        } else if (h == u"site") {
            QMenu menu(this);
            menu.addAction(qtr("Use the selected curve or plate as the site"), this, [this] { m_panel->useSelectedAsSite(); });
            if (!m_panel->m_table.siteAuto && m_panel->m_table.siteId)
                menu.addAction(qtr("Clear the site (find the lot or Site again)"), this, [this] { m_panel->clearSite(); });
            menu.exec(e->globalPosition().toPoint());
        }
    }

private:
    QString hotAt(const QPointF& p) const
    {
        for (const auto& [k, b] : m_hot)
            if (p.x() >= b.m_min.x && p.x() <= b.m_max.x && p.y() >= b.m_min.y && p.y() <= b.m_max.y) return QString::fromStdString(k);
        return {};
    }
    SchedulePanel* m_panel;
    dn::DiagramStyle m_style = dn::diagramStyle();
    mutable std::vector<std::pair<std::string, ON_BoundingBox>> m_hot;
    friend class SchedulePanel;
};

// ---------------------------------------------------------------- the panel

SchedulePanel::SchedulePanel(dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks))
{
    m_clock.start();
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(10, 6, 6, 4);
    bar->setSpacing(2);
    auto* title = new QLabel(qtr("Schedule"), this);
    QFont tf = title->font();
    tf.setBold(true);
    title->setFont(tf);
    bar->addWidget(title);
    bar->addStretch(1);
    auto button = [this, bar](const QString& text, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        b->setPopupMode(QToolButton::InstantPopup);
        b->setStyleSheet(QStringLiteral("QToolButton { border: none; padding: 2px 7px; border-radius: 4px; }"
                                        "QToolButton:hover { background: palette(midlight); }"
                                        "QToolButton::menu-indicator { image: none; width: 0; }"));
        bar->addWidget(b);
        return b;
    };
    QToolButton* site = button(qtr("Site") + QStringLiteral(" \u25BE"), qtr("The site the FAR and coverage are worked on: a closed curve or a flat plate (a 45B lot)"));
    auto* siteMenu = new QMenu(site);
    siteMenu->addAction(qtr("Use the selected curve or plate as the site"), this, [this] { useSelectedAsSite(); });
    siteMenu->addAction(qtr("Clear the site (find the lot or Site again)"), this, [this] { clearSite(); });
    site->setMenu(siteMenu);
    QToolButton* targets = button(qtr("Targets"), qtr("FAR, coverage, GFA, any floor's area, a use's share: kept in the file; a number past its target turns red"));
    connect(targets, &QToolButton::clicked, this, [this] { editTargets(); });
    QToolButton* exp = button(qtr("Export") + QStringLiteral(" \u25BE"), qtr("The schedule as CSV, or its card as PNG or SVG"));
    auto* expMenu = new QMenu(exp);
    expMenu->addAction(qtr("CSV..."), this, [this] { exportCsv(); });
    expMenu->addAction(qtr("Card (PNG or SVG)..."), this, [this] { exportCard(); });
    exp->setMenu(expMenu);
    v->addLayout(bar);

    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view = new ScheduleView(this);
    m_scroll->setWidget(m_view);
    v->addWidget(m_scroll, 1);

    m_later = new QTimer(this);
    m_later->setSingleShot(true);
    m_later->setInterval(120);
    connect(m_later, &QTimer::timeout, this, [this] { recompute(); });
    m_anim = new QTimer(this);
    m_anim->setInterval(33);
    connect(m_anim, &QTimer::timeout, this, [this] { tick(); });
}

void SchedulePanel::say(const QString& s) const
{
    if (m_hooks.say) m_hooks.say(s);
}

bool SchedulePanel::showingAll() const { return QSettings().value(QStringLiteral("schedule/all"), false).toBool(); }

void SchedulePanel::setShowingAll(bool on)
{
    QSettings().setValue(QStringLiteral("schedule/all"), on);
    m_view->relayout();
}

void SchedulePanel::documentChanged(bool now)
{
    m_dirty = true;
    if (!isVisible()) return;
    if (now) recompute();
    else m_later->start();
}

void SchedulePanel::rebase()
{
    m_haveTable = false;
    m_flashing.clear();
    documentChanged(true);
}

void SchedulePanel::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (m_dirty) {
        // Shown again: what changed while it was hidden is not flashed.
        m_haveTable = false;
        recompute();
    }
}

void SchedulePanel::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::LanguageChange) m_view->relayout();
}

void SchedulePanel::recompute()
{
    m_dirty = false;
    sc::Table t = sc::compute(m_doc);
    // A model emptied or begun, or another building altogether (no floor object in common: everything deleted and
    // modelled anew between two looks): nothing to compare.
    bool same = false;
    {
        std::set<dn::ObjectId> before;
        for (const auto& f : m_table.floors) before.insert(f.objects.begin(), f.objects.end());
        for (const auto& f : t.floors)
            for (dn::ObjectId id : f.objects) same = same || before.count(id);
    }
    if (!same) m_flashing.clear();
    if (m_haveTable && same) {
        const qint64 now = m_clock.elapsed();
        for (const auto& c : sc::changes(m_table, t)) m_flashing[c.key] = Flashing{now, QString::fromStdString(c.text)};
        if (!m_flashing.empty() && !m_anim->isActive()) m_anim->start();
    }
    m_table = std::move(t);
    m_haveTable = true;
    m_view->relayout();
}

void SchedulePanel::tick()
{
    const qint64 now = m_clock.elapsed();
    for (auto it = m_flashing.begin(); it != m_flashing.end();)
        it = now - it->second.at > kDeltaMs ? m_flashing.erase(it) : std::next(it);
    bool washing = false;
    for (const auto& [k, f] : m_flashing) washing = washing || now - f.at < kWashMs;
    m_view->update();
    if (m_flashing.empty()) m_anim->stop();
    else m_anim->setInterval(washing ? 33 : 250);
}

QImage SchedulePanel::picture(int width) const
{
    m_view->m_style = panelStyle(palette());
    const auto c = sc::card(m_table, m_view->m_style, m_view->options(width));
    QImage img(width * 2, int(std::ceil(c.height)) * 2, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(2);
    img.fill(palette().color(QPalette::Window));
    QPainter p(&img);
    m_view->paint(p, c, width);
    return img;
}

// ---------------------------------------------------------------- site, targets, exports

bool SchedulePanel::useSelectedAsSite()
{
    const auto sel = m_doc.selected();
    if (sel.size() != 1) {
        say(qtr("Schedule: select one closed curve or flat plate (a 45B lot) as the site, then pick Site again."));
        return false;
    }
    const auto area = sc::siteArea(m_doc, sel.front());
    const dn::Object* o = m_doc.find(sel.front());
    if (!area || !o) {
        say(qtr("Schedule: the site must be a closed curve or a flat plate; the selected object is neither."));
        return false;
    }
    sc::Settings s = sc::settingsOf(m_doc);
    s.site = dn::arch::key(o->uuid);
    sc::setSettings(m_doc, s, "Schedule site");
    say(qtr("Schedule: the site is %1 (%2 m²).", o->name.empty() ? qtr("the selected object") : QString::fromStdString(o->name),
            QString::fromStdString(sc::areaText(*area))));
    documentChanged(true);
    return true;
}

void SchedulePanel::clearSite()
{
    sc::Settings s = sc::settingsOf(m_doc);
    if (s.site.empty()) return;
    s.site.clear();
    sc::setSettings(m_doc, s, "Schedule site");
    documentChanged(true);
}

namespace {
QString boundField(const std::optional<double>& v) { return v ? QString::number(*v, 'g', 8) : QString(); }
bool readField(QLineEdit* e, std::optional<double>& out)
{
    const QString t = e->text().trimmed();
    if (t.isEmpty()) {
        out.reset();
        return true;
    }
    bool ok = false;
    const double v = QLocale::c().toDouble(QString(t).replace(u',', u'.'), &ok);
    if (!ok || !std::isfinite(v) || v < 0) return false;
    out = v;
    return true;
}
}  // namespace

void SchedulePanel::editTargets()
{
    sc::Settings s = sc::settingsOf(m_doc);
    QDialog dlg(this);
    dlg.setWindowTitle(qtr("Schedule targets"));
    auto* v = new QVBoxLayout(&dlg);
    auto* note = new QLabel(qtr("Leave a box empty for no limit. Kept in the file; a number past its target turns red in the panel and in MCP's schedule."), &dlg);
    note->setWordWrap(true);
    v->addWidget(note);
    auto* g = new QGridLayout;
    g->addWidget(new QLabel(qtr("at least"), &dlg), 0, 1);
    g->addWidget(new QLabel(qtr("at most"), &dlg), 0, 2);
    struct Row {
        sc::Bound* bound;
        QLineEdit *lo, *hi;
        QString name;
    };
    std::vector<Row> rows;
    auto add = [&](const QString& label, sc::Bound* b) {
        const int r = g->rowCount();
        auto* lo = new QLineEdit(boundField(b->lo), &dlg);
        auto* hi = new QLineEdit(boundField(b->hi), &dlg);
        lo->setMaximumWidth(90);
        hi->setMaximumWidth(90);
        g->addWidget(new QLabel(label, &dlg), r, 0);
        g->addWidget(lo, r, 1);
        g->addWidget(hi, r, 2);
        rows.push_back({b, lo, hi, label});
    };
    add(qtr("FAR"), &s.targets.far);
    add(qtr("Coverage (%)"), &s.targets.coverage);
    add(qtr("GFA (m²)"), &s.targets.gfa);
    add(qtr("Any floor (m²)"), &s.targets.floor);
    // A share for each use there is, each one with a target, and the programmes.
    std::vector<std::string> keys;
    for (const auto& u : m_table.uses) keys.push_back(u.key);
    for (const auto& [k, b] : s.targets.uses)
        if (std::find(keys.begin(), keys.end(), k) == keys.end()) keys.push_back(k);
    for (const char* k : {"res", "off", "com", "pub"})
        if (std::find(keys.begin(), keys.end(), k) == keys.end()) keys.push_back(k);
    for (const auto& k : keys)
        if (std::none_of(s.targets.uses.begin(), s.targets.uses.end(), [&](const auto& p) { return p.first == k; })) s.targets.uses.push_back({k, {}});
    for (auto& [k, b] : s.targets.uses) add(qtr("%1 share (%)", QString::fromStdString(sc::useLabel(k, chinese()))), &b);
    v->addLayout(g);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    v->addWidget(bb);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(bb, &QDialogButtonBox::accepted, &dlg, [&] {
        for (auto& r : rows) {
            sc::Bound b;
            if (!readField(r.lo, b.lo) || !readField(r.hi, b.hi) || (b.lo && b.hi && *b.lo > *b.hi)) {
                r.lo->setFocus();
                r.lo->selectAll();
                return;
            }
            *r.bound = b;
        }
        dlg.accept();
    });
    if (dlg.exec() != QDialog::Accepted) return;
    s.targets.uses.erase(std::remove_if(s.targets.uses.begin(), s.targets.uses.end(), [](const auto& p) { return !p.second.any(); }), s.targets.uses.end());
    sc::setSettings(m_doc, s, "Schedule targets");
    documentChanged(true);
    say(m_table.failing ? qtr("Schedule: targets kept; %1 missed.", m_table.failing) : qtr("Schedule: targets kept; all met."));
}

bool SchedulePanel::exportCsv(const QString& given)
{
    QString path = given;
    if (path.isEmpty() && m_hooks.askSave) path = m_hooks.askSave(qtr("Export the schedule"), QStringLiteral("schedule.csv"), qtr("CSV (*.csv)"));
    if (path.isEmpty()) return false;
    if (m_dirty) recompute();
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        say(qtr("Schedule: %1 could not be written (%2).", path, f.errorString()));
        return false;
    }
    const std::string text = sc::csv(m_table);
    f.write(text.data(), qint64(text.size()));
    say(qtr("Schedule: written to %1.", path));
    return true;
}

bool SchedulePanel::exportCard(const QString& given)
{
    QString path = given;
    if (path.isEmpty() && m_hooks.askSave)
        path = m_hooks.askSave(qtr("Export the schedule's card"), QStringLiteral("schedule.png"), qtr("PNG picture (*.png);;SVG drawing (*.svg)"));
    if (path.isEmpty()) return false;
    if (m_dirty) recompute();
    sc::CardOptions o;
    o.width = 340;
    o.zh = chinese();
    const dn::DiagramSheet sheet = sc::cardSheet(m_table, dn::diagramStyle(), o);
    QString why;
    if (!writeDiagramFile(sheet, path, &why)) {
        say(qtr("Schedule: %1 could not be written (%2).", path, why));
        return false;
    }
    say(qtr("Schedule: written to %1.", path));
    return true;
}
