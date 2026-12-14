// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E: the Vehicle window (VehicleWindow.h).
#include "VehicleWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "FloatAboveMain.h"
#include "JewelrySheetPaint.h"
#include "Language.h"
#include "core/Vehicle.h"
#include "core/VehicleLanguage.h"
#include "core/VehicleSheet.h"

namespace vh = dn::vehicle;

namespace {

constexpr int kMaxCompared = 4;
constexpr int kSteps = 200;

bool zh() { return dn::currentLanguage() == u"zh_CN"; }

QString q(const std::string& s) { return QString::fromStdString(s); }

QString nameOf(const std::string& id)
{
    if (id.empty()) return qtr("plain (no language)");
    const dn::json::Value* w = vh::library().written(id);
    const dn::json::Value* a = w ? w->get("about") : nullptr;
    if (!a) return q(id);
    const QString en = q(a->str("name")), cn = q(a->str("name_zh"));
    if (cn.isEmpty()) return en;
    return zh() ? cn + QStringLiteral("  ") + en : en + QStringLiteral("  ") + cn;
}

QString familyTitle(const std::string& f)
{
    if (f == "car") return qtr("Cars");
    if (f == "two-wheeler") return qtr("Two wheels");
    if (f == "heavy") return qtr("Heavy vehicles");
    if (f == "aircraft") return qtr("Aircraft");
    if (f == "boat") return qtr("Boats");
    return q(f);
}

QString fieldTitle(const std::string& f)
{
    if (f == "wheelbase") return qtr("Wheelbase");
    if (f == "wheel_d") return qtr("Wheel diameter");
    if (f == "glass") return qtr("Glass height");
    if (f == "roof") return qtr("Roof height");
    if (f == "front_overhang") return qtr("Front overhang");
    if (f == "rear_overhang") return qtr("Rear overhang");
    if (f == "width") return qtr("Width");
    if (f == "length") return qtr("Length");
    if (f == "span") return qtr("Span");
    if (f == "sweep") return qtr("Sweep");
    if (f == "freeboard") return qtr("Freeboard");
    return q(f);
}

std::string familyOf(const std::string& id)
{
    const dn::json::Value* w = vh::library().written(id);
    const dn::json::Value* a = w ? w->get("about") : nullptr;
    return a ? a->str("family") : std::string();
}

std::vector<std::string> fieldsFor(const std::string& family, const std::map<std::string, double>& num)
{
    if (family == "car") return {"wheelbase", "wheel_d", "glass", "roof", "front_overhang", "rear_overhang", "width"};
    if (family == "two-wheeler") return {"wheelbase", "wheel_d"};
    if (family == "heavy") return {num.count("wheelbase") && num.at("wheelbase") > 0 ? "wheelbase" : "length", "width", "roof"};
    if (family == "aircraft") return {"length", "span", "sweep"};
    if (family == "boat") return {"length", "width", "freeboard"};
    return {"length"};
}

std::string fmt(double v, int d)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    return b;
}

std::string camel(const std::string& k)
{
    std::string key;
    bool up = true;
    for (char ch : k) {
        if (ch == '_') {
            up = true;
            continue;
        }
        key += up ? char(std::toupper(static_cast<unsigned char>(ch))) : ch;
        up = false;
    }
    return key;
}

}  // namespace

VehicleWindow::VehicleWindow(QWidget* parent, Hooks hooks) : QWidget(parent, kFloatAboveMain), m_hooks(std::move(hooks))
{
    floatAboveMain(this);
    setObjectName(QStringLiteral("VehicleWindow"));
    setWindowTitle(qtr("Vehicle Design"));
    resize(1280, 820);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);
    auto* how = new QLabel(qtr("1  Pick the category and its form language    2  Drag the main proportions; tick languages to compare them on the same "
                               "vehicle    3  Read the package and reflection checks    4  Build in the model"),
                           this);
    how->setWordWrap(true);
    how->setStyleSheet(QStringLiteral("color: palette(mid); padding: 2px 0 4px 0;"));
    root->addWidget(how);
    auto* split = new QSplitter(Qt::Horizontal, this);
    root->addWidget(split, 1);

    auto* left = new QWidget(split);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 6, 0);
    lv->setSpacing(6);
    auto* form = new QFormLayout;
    m_categoryBox = new QComboBox(left);
    m_categoryBox->setObjectName(QStringLiteral("vehicleCategory"));
    form->addRow(qtr("Category:"), m_categoryBox);
    m_languageBox = new QComboBox(left);
    m_languageBox->setObjectName(QStringLiteral("vehicleLanguage"));
    form->addRow(qtr("Form language:"), m_languageBox);
    lv->addLayout(form);
    m_sliderBox = new QWidget(left);
    m_sliderForm = new QFormLayout(m_sliderBox);
    m_sliderForm->setContentsMargins(0, 4, 0, 4);
    lv->addWidget(m_sliderBox);
    auto* reset = new QPushButton(qtr("The category's own proportions"), left);
    lv->addWidget(reset);
    lv->addWidget(new QLabel(qtr("Compare (up to 4, side by side):"), left));
    m_compare = new QListWidget(left);
    m_compare->setObjectName(QStringLiteral("vehicleCompare"));
    lv->addWidget(m_compare, 1);
    m_line = new QLabel(left);
    m_line->setObjectName(QStringLiteral("vehicleLine"));
    m_line->setWordWrap(true);
    m_line->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_line->setStyleSheet(QStringLiteral("color: palette(mid); font-family: monospace;"));
    lv->addWidget(m_line);
    m_buildButton = new QPushButton(qtr("Build in the model"), left);
    m_buildButton->setObjectName(QStringLiteral("vehicleBuild"));
    lv->addWidget(m_buildButton);

    auto* right = new QWidget(split);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(6, 0, 0, 0);
    m_scroll = new QScrollArea(right);
    m_scroll->setWidgetResizable(false);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_picture = new QLabel(m_scroll);
    m_picture->setObjectName(QStringLiteral("vehicleBoard"));
    m_scroll->setWidget(m_picture);
    rv->addWidget(m_scroll, 3);
    auto* infoScroll = new QScrollArea(right);
    infoScroll->setWidgetResizable(true);
    infoScroll->setFrameShape(QFrame::NoFrame);
    auto* infoBox = new QWidget(infoScroll);
    auto* iv = new QHBoxLayout(infoBox);
    iv->setContentsMargins(0, 0, 0, 0);
    m_info = new QLabel(infoBox);
    m_info->setObjectName(QStringLiteral("vehicleInfo"));
    m_info->setWordWrap(true);
    m_info->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_info->setStyleSheet(QStringLiteral("QLabel { background: palette(base); border-radius: 6px; padding: 8px; }"));
    m_checks = new QLabel(infoBox);
    m_checks->setObjectName(QStringLiteral("vehicleChecks"));
    m_checks->setWordWrap(true);
    m_checks->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_checks->setStyleSheet(QStringLiteral("QLabel { background: palette(base); border-radius: 6px; padding: 8px; }"));
    iv->addWidget(m_info, 1);
    iv->addWidget(m_checks, 1);
    infoScroll->setWidget(infoBox);
    rv->addWidget(infoScroll, 2);
    m_status = new QLabel(right);
    m_status->setObjectName(QStringLiteral("vehicleStatus"));
    m_status->setStyleSheet(QStringLiteral("color: palette(mid);"));
    rv->addWidget(m_status);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({360, 900});

    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(350);
    connect(m_timer, &QTimer::timeout, this, &VehicleWindow::startBuild);
    fillCategories();
    connect(m_categoryBox, &QComboBox::currentIndexChanged, this, [this] {
        if (m_filling) return;
        m_category = m_categoryBox->currentData().toString().toStdString();
        categoryChanged();
    });
    connect(m_languageBox, &QComboBox::currentIndexChanged, this, [this] {
        if (m_filling) return;
        setLanguage(m_languageBox->currentData().toString().toStdString());
    });
    connect(m_compare, &QListWidget::itemChanged, this, &VehicleWindow::compareChanged);
    connect(reset, &QPushButton::clicked, this, [this] {
        m_set.clear();
        fillSliders();
        schedule();
    });
    connect(m_buildButton, &QPushButton::clicked, this, &VehicleWindow::buildCurrent);
    categoryChanged();
}

VehicleWindow::~VehicleWindow()
{
    if (m_cancel) *m_cancel = true;
    if (m_thread.joinable()) m_thread.join();
}

void VehicleWindow::fillCategories()
{
    m_filling = true;
    m_categoryBox->clear();
    for (const std::string& f : vh::families()) {
        if (m_categoryBox->count()) m_categoryBox->insertSeparator(m_categoryBox->count());
        for (const std::string& id : vh::idsOfFamily(f)) m_categoryBox->addItem(familyTitle(f) + QStringLiteral(": ") + nameOf(id), q(id));
    }
    m_categoryBox->setCurrentIndex(m_categoryBox->findData(q(m_category)));
    m_filling = false;
}

void VehicleWindow::categoryChanged()
{
    m_set.clear();
    m_results.clear();
    m_base.clear();
    dn::json::Value e;
    std::string why;
    if (vh::library().resolve(m_category, e, why)) {
        vh::Params p;
        p.category = m_category;
        std::vector<std::string> notes;
        vh::resolveNumbers(e, p, m_base, notes, why);
    }
    const auto ap = [&](const std::string& lang) {
        const auto a = vh::languageApplies(lang);
        return std::find(a.begin(), a.end(), m_category) != a.end();
    };
    if (!m_language.empty() && !ap(m_language)) m_language.clear();
    m_compared = {m_language};
    // A sensible first comparison: the plain category next to the picked language.
    if (!m_language.empty()) m_compared.insert(m_compared.begin(), std::string());
    fillLanguages();
    fillSliders();
    schedule();
}

void VehicleWindow::fillLanguages()
{
    m_filling = true;
    m_languageBox->clear();
    m_languageBox->addItem(nameOf(""), QString());
    m_compare->clear();
    std::vector<std::string> langs = {""};
    for (const std::string& l : vh::languageIds()) {
        const auto a = vh::languageApplies(l);
        if (std::find(a.begin(), a.end(), m_category) == a.end()) continue;
        m_languageBox->addItem(nameOf(l), q(l));
        langs.push_back(l);
    }
    m_languageBox->setCurrentIndex(std::max(0, m_languageBox->findData(q(m_language))));
    for (const std::string& l : langs) {
        auto* it = new QListWidgetItem(nameOf(l), m_compare);
        it->setData(Qt::UserRole, q(l));
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(std::find(m_compared.begin(), m_compared.end(), l) != m_compared.end() ? Qt::Checked : Qt::Unchecked);
    }
    m_filling = false;
}

void VehicleWindow::fillSliders()
{
    m_filling = true;
    while (m_sliderForm->rowCount()) m_sliderForm->removeRow(0);
    m_sliders.clear();
    for (const std::string& f : fieldsFor(familyOf(m_category), m_base)) {
        double base = 0;
        if (f == "glass") base = m_base.count("roof") && m_base.count("belt") ? m_base.at("roof") - m_base.at("belt") : 0;
        else if (m_base.count(f)) base = m_base.at(f);
        if (f == "length" && base <= 0) base = m_base["wheelbase"] + m_base["front_overhang"] + m_base["rear_overhang"];
        if (!(base > 0) && f != "sweep") continue;
        Slider s;
        s.field = f;
        s.base = base;
        if (f == "sweep") s.lo = 0, s.hi = 45;
        else s.lo = base * 0.75, s.hi = base * 1.3;
        auto* row = new QWidget(m_sliderBox);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        s.slider = new QSlider(Qt::Horizontal, row);
        s.slider->setObjectName(QStringLiteral("vehicleSlider_") + q(f));
        s.slider->setRange(0, kSteps);
        const double v = m_set.count(f) ? m_set.at(f) : base;
        s.slider->setValue(int(std::lround((v - s.lo) / (s.hi - s.lo) * kSteps)));
        s.value = new QLabel(row);
        s.value->setMinimumWidth(64);
        s.value->setText(q(fmt(v, f == "sweep" ? 0 : 2)) + (f == "sweep" ? QStringLiteral(" °") : QStringLiteral(" m")));
        h->addWidget(s.slider, 1);
        h->addWidget(s.value);
        m_sliderForm->addRow(fieldTitle(f), row);
        connect(s.slider, &QSlider::valueChanged, this, &VehicleWindow::sliderMoved);
        m_sliders.push_back(s);
    }
    m_filling = false;
}

void VehicleWindow::sliderMoved()
{
    if (m_filling) return;
    for (Slider& s : m_sliders) {
        const double v = s.lo + (s.hi - s.lo) * s.slider->value() / double(kSteps);
        if (std::fabs(v - s.base) < 1e-6 * std::max(1.0, s.base)) m_set.erase(s.field);
        else if (std::fabs(v - (m_set.count(s.field) ? m_set.at(s.field) : s.base)) > 1e-9) m_set[s.field] = v;
        s.value->setText(q(fmt(v, s.field == "sweep" ? 0 : 2)) + (s.field == "sweep" ? QStringLiteral(" °") : QStringLiteral(" m")));
    }
    schedule();
}

bool VehicleWindow::setValue(const std::string& field, double metres)
{
    for (Slider& s : m_sliders)
        if (s.field == field) {
            m_set[field] = metres;
            m_filling = true;
            s.slider->setValue(int(std::lround((metres - s.lo) / (s.hi - s.lo) * kSteps)));
            s.value->setText(q(fmt(metres, field == "sweep" ? 0 : 2)) + (field == "sweep" ? QStringLiteral(" °") : QStringLiteral(" m")));
            m_filling = false;
            schedule();
            return true;
        }
    return false;
}

std::vector<std::string> VehicleWindow::sliderFields() const
{
    std::vector<std::string> out;
    for (const Slider& s : m_sliders) out.push_back(s.field);
    return out;
}

bool VehicleWindow::setCategory(const std::string& id)
{
    const std::string c = vh::idOf(id);
    if (c.empty()) return false;
    m_category = c;
    m_filling = true;
    m_categoryBox->setCurrentIndex(m_categoryBox->findData(q(c)));
    m_filling = false;
    categoryChanged();
    return true;
}

bool VehicleWindow::setLanguage(const std::string& id)
{
    std::string l = id == "none" ? std::string() : id.empty() ? std::string() : vh::languageOf(id);
    if (!id.empty() && id != "none" && l.empty()) return false;
    if (!l.empty()) {
        const auto a = vh::languageApplies(l);
        if (std::find(a.begin(), a.end(), m_category) == a.end()) return false;
    }
    m_language = l;
    if (std::find(m_compared.begin(), m_compared.end(), l) == m_compared.end()) {
        m_compared.push_back(l);
        while (int(m_compared.size()) > kMaxCompared) m_compared.erase(m_compared.begin());
    }
    fillLanguages();
    schedule();
    return true;
}

void VehicleWindow::setCompared(const std::vector<std::string>& languages)
{
    m_compared.clear();
    for (const std::string& l : languages) {
        const std::string id = l.empty() || l == "none" ? std::string() : vh::languageOf(l);
        if (!l.empty() && l != "none" && id.empty()) continue;
        if (std::find(m_compared.begin(), m_compared.end(), id) == m_compared.end() && int(m_compared.size()) < kMaxCompared) m_compared.push_back(id);
    }
    fillLanguages();
    schedule();
}

std::vector<std::string> VehicleWindow::compared() const { return m_compared; }

void VehicleWindow::compareChanged(QListWidgetItem* item)
{
    if (m_filling || !item) return;
    const std::string l = item->data(Qt::UserRole).toString().toStdString();
    auto it = std::find(m_compared.begin(), m_compared.end(), l);
    if (item->checkState() == Qt::Checked && it == m_compared.end()) {
        m_compared.push_back(l);
        if (int(m_compared.size()) > kMaxCompared) {
            m_compared.erase(m_compared.begin());
            fillLanguages();
        }
    } else if (item->checkState() != Qt::Checked && it != m_compared.end()) {
        m_compared.erase(it);
    }
    schedule();
}

std::map<std::string, double> VehicleWindow::valuesNow() const
{
    std::map<std::string, double> v;
    for (const auto& [f, x] : m_set) {
        if (f == "glass") continue;
        v[f] = x;
    }
    // The glass height is the roof less the belt.
    if (m_set.count("glass")) {
        const double roof = m_set.count("roof") ? m_set.at("roof") : (m_base.count("roof") ? m_base.at("roof") : 0);
        if (roof > 0) v["belt"] = roof - m_set.at("glass");
    }
    return v;
}

std::string VehicleWindow::keyOf(const std::string& language) const
{
    vh::Params p;
    p.category = m_category;
    p.language = language;
    p.values = valuesNow();
    return vh::paramsText(p);
}

QString VehicleWindow::commandLine() const
{
    const double upm = m_hooks.unitsPerMetre ? m_hooks.unitsPerMetre() : 1.0;
    QString line = QStringLiteral("Vehicle Type=") + q(m_category);
    if (!m_language.empty()) line += QStringLiteral(" Language=") + q(m_language);
    for (const auto& [k, v] : valuesNow()) line += QStringLiteral(" %1=%2").arg(q(camel(k))).arg(vh::isLength(k) ? v * upm : v, 0, 'g', 6);
    return line;
}

void VehicleWindow::buildCurrent()
{
    if (!m_hooks.build) return;
    m_status->setText(m_hooks.build(commandLine()));
}

void VehicleWindow::schedule()
{
    if (m_line) m_line->setText(commandLine());
    refreshBoard();
    if (isVisible()) m_timer->start();
    else startBuild();
}

void VehicleWindow::startBuild()
{
    // What is missing: the picked one first, then the compared ones.
    std::vector<std::string> want;
    auto add = [&](const std::string& l) {
        if (std::find(want.begin(), want.end(), l) == want.end() && !m_results.count(keyOf(l))) want.push_back(l);
    };
    add(m_language);
    for (const auto& l : m_compared) add(l);
    if (want.empty()) {
        refreshBoard();
        return;
    }
    if (m_cancel) *m_cancel = true;
    if (m_thread.joinable()) m_thread.join();
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    const int generation = ++m_generation;
    m_running = true;
    m_status->setText(qtr("Building %1 ...", int(want.size())));
    std::vector<std::pair<std::string, vh::Params>> jobs;
    for (const auto& l : want) {
        vh::Params p;
        p.category = m_category;
        p.language = l;
        p.values = valuesNow();
        jobs.emplace_back(keyOf(l), p);
    }
    QPointer<VehicleWindow> self(this);
    auto cancel = m_cancel;
    const bool picked = true;
    const std::string pickedKey = keyOf(m_language);
    (void)picked;
    m_thread = std::thread([self, cancel, jobs, generation, pickedKey] {
        for (const auto& [key, p] : jobs) {
            if (*cancel) return;
            Result r;
            vh::Package pk;
            std::string why;
            if (!vh::build(p, pk, why)) {
                r.why = q(why);
            } else {
                r.side = vh::vehicleSheet(pk, vh::kSideView, true);
                r.threeQuarter = vh::vehicleSheet(pk, vh::kThreeQuarterView, true);
                const auto fc = vh::fitId(pk, p.category);
                QString fit = QStringLiteral("%1: %2/%3").arg(q(p.category)).arg(fc.passed).arg(fc.total());
                if (!p.language.empty()) {
                    const auto fl = vh::fitId(pk, p.language);
                    fit += QStringLiteral("   %1: %2/%3").arg(q(p.language)).arg(fl.passed).arg(fl.total());
                }
                r.fit = fit;
                if (key == pickedKey) {
                    // The checks of the picked one: the package, then the reflections.
                    QString t;
                    const auto items = vh::check(pk);
                    int fails = 0;
                    for (const auto& it : items) fails += it.level == "fail";
                    t += qtr("check vehicle_package: %1 of %2 items fail", fails, int(items.size())) + QLatin1Char('\n');
                    for (const auto& it : items)
                        if (it.level != "info") t += QStringLiteral("  [%1] %2: %3\n").arg(q(it.level), q(it.item), q(it.text));
                    if (*cancel) return;
                    const auto surf = vh::checkSurface(pk);
                    int sf = 0;
                    for (const auto& it : surf) sf += it.level == "fail";
                    t += QLatin1Char('\n') + qtr("check vehicle_surface: %1 of %2 items fail", sf, int(surf.size())) + QLatin1Char('\n');
                    for (const auto& it : surf) t += QStringLiteral("  [%1] %2: %3\n").arg(q(it.level), q(it.item), q(it.text));
                    t += QLatin1Char('\n') + q(fc.text());
                    if (!p.language.empty()) t += QLatin1Char('\n') + q(vh::fitId(pk, p.language).text());
                    r.checks = t;
                }
            }
            r.done = true;
            if (*cancel) return;
            QMetaObject::invokeMethod(
                qApp, [self, generation, key = key, r] {
                    if (self) self->finished(generation, key, r);
                },
                Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(
            qApp, [self, generation] {
                if (self && self->m_generation == generation) {
                    self->m_running = false;
                    self->m_status->setText(qtr("Ready."));
                    self->refreshBoard();
                }
            },
            Qt::QueuedConnection);
    });
}

void VehicleWindow::finished(int generation, std::string key, Result r)
{
    (void)generation;
    m_results[key] = std::move(r);
    refreshBoard();
}

int VehicleWindow::picturesShown() const
{
    int n = 0;
    for (const auto& l : m_compared)
        if (auto it = m_results.find(keyOf(l)); it != m_results.end() && it->second.done && it->second.why.isEmpty()) n += 2;
    return n;
}

QString VehicleWindow::checksText() const
{
    auto it = m_results.find(keyOf(m_language));
    return it == m_results.end() ? QString() : it->second.checks;
}

void VehicleWindow::refreshBoard()
{
    if (!m_picture) return;
    const int t = std::clamp((m_scroll->viewport()->width() - 20) / 2, 200, 420), label = 24;
    std::vector<std::string> rows = m_compared;
    if (rows.empty()) rows = {m_language};
    QImage img(2 * t, int(rows.size()) * (t * 2 / 3 + label), QImage::Format_RGB32);
    img.fill(QColor(233, 233, 229));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QFont f;
    f.setPixelSize(14);
    p.setFont(f);
    for (size_t i = 0; i < rows.size(); ++i) {
        const int y = int(i) * (t * 2 / 3 + label);
        auto it = m_results.find(keyOf(rows[i]));
        QString caption = nameOf(rows[i]);
        if (rows[i] == m_language) caption = QStringLiteral("▶ ") + caption;
        if (it != m_results.end() && it->second.done) {
            if (!it->second.why.isEmpty()) {
                p.setPen(QColor(150, 60, 60));
                p.drawText(QRect(8, y + label, 2 * t - 16, t / 2), Qt::AlignLeft | Qt::TextWordWrap, it->second.why);
            } else {
                const QImage a = jewelryTileImage(it->second.side, t), b = jewelryTileImage(it->second.threeQuarter, t);
                p.drawImage(QPoint(0, y + label - t / 6), a, QRect(0, t / 6, t, t * 2 / 3));
                p.drawImage(QPoint(t, y + label - t / 6), b, QRect(0, t / 6, t, t * 2 / 3));
                caption += QStringLiteral("    ") + it->second.fit;
            }
        } else {
            caption += QStringLiteral("    ") + qtr("building ...");
        }
        p.setPen(QColor(70, 70, 70));
        p.drawText(QRect(8, y + 2, 2 * t - 16, label - 4), Qt::AlignLeft | Qt::AlignVCenter, caption);
    }
    p.end();
    m_boardImage = img;
    m_picture->setPixmap(QPixmap::fromImage(img));
    m_picture->resize(img.size());
    // The picked one's words and checks.
    m_info->setText(q(vh::describeText(m_language.empty() ? m_category : m_language)));
    const QString checks = checksText();
    m_checks->setText(checks.isEmpty() ? qtr("The checks show when the picked one is built.") : checks);
}

void VehicleWindow::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    refreshBoard();
}

void VehicleWindow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    refreshBoard();
}
