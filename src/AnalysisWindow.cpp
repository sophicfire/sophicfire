// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41F: the Analysis window (AnalysisWindow.h).
#include "FloatAboveMain.h"
#include "AnalysisWindow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QSettings>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QRegularExpression>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

#include "DiagramPaint.h"
#include "Language.h"

// ---------------------------------------------------------------- the job

AnalysisJob::~AnalysisJob()
{
    cancel = true;
    if (thread.joinable()) thread.join();
}

void AnalysisJob::start()
{
    thread = std::thread([this] {
        QElapsedTimer t;
        t.start();
        std::string w;
        const bool good = dn::runAnalysisGraph(graph, ag, &cancel, [this](double f, const std::string& s) {
            progress = f;
            std::lock_guard<std::mutex> l(m);
            what = s;
        }, &w);
        {
            std::lock_guard<std::mutex> l(m);
            why = w;
            ok = good;
            seconds = double(t.elapsed()) / 1000.0;
        }
        done = true;
    });
}

std::string AnalysisJob::doing()
{
    std::lock_guard<std::mutex> l(m);
    return what;
}

// ---------------------------------------------------------------- the window

// The sheets fitted to the picture's width (all of them in view; it scrolls down when the window is short).
void AnalysisWindow::fitPicture()
{
    if (m_image.isNull() || !m_scroll) return;
    const qreal dpr = devicePixelRatioF();
    const int w = std::max(200, m_scroll->viewport()->width() - 4);
    QPixmap p = QPixmap::fromImage(m_image.scaledToWidth(std::min(m_image.width(), int(w * dpr)), Qt::SmoothTransformation));
    p.setDevicePixelRatio(dpr);
    m_picture->setPixmap(p);
}

void AnalysisWindow::resizeEvent(QResizeEvent* e)
{
    QDialog::resizeEvent(e);
    fitPicture();
}

AnalysisWindow::AnalysisWindow(QWidget* parent, const QStringList& layers, const dn::AnalysisSetup& init, std::vector<dn::ObjectId> buildings,
                               Hooks hooks)
    : QDialog(parent, kFloatAboveMain), m_hooks(std::move(hooks)), m_buildings(std::move(buildings))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("analysisWindow"));
    setWindowTitle(qtr("Analysis"));
    auto* outer = new QHBoxLayout(this);
    // Card 42A: the settings scroll when the window is short (three more analyses and their numbers).
    auto* leftPane = new QWidget;
    auto* left = new QVBoxLayout(leftPane);
    left->setContentsMargins(0, 0, 0, 0);
    auto* leftScroll = new QScrollArea(this);
    leftScroll->setObjectName(QStringLiteral("analysisSettingsScroll"));
    leftScroll->setWidget(leftPane);
    leftScroll->setWidgetResizable(true);
    leftScroll->setFrameShape(QFrame::NoFrame);
    leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(leftScroll, 0);

    // What: buildings and surroundings.
    auto* whatBox = new QGroupBox(qtr("Buildings"), this);
    auto* whatForm = new QFormLayout(whatBox);
    m_buildingsLabel = new QLabel(whatBox);
    m_buildingsLabel->setObjectName(QStringLiteral("analysisBuildings"));
    auto* useSel = new QPushButton(qtr("Use Selected"), whatBox);
    useSel->setObjectName(QStringLiteral("analysisUseSelected"));
    useSel->setToolTip(qtr("The selected buildings (polysurfaces, extrusions, meshes, SubDs) are analysed and drawn as masses."));
    auto* bRow = new QHBoxLayout;
    bRow->addWidget(m_buildingsLabel, 1);
    bRow->addWidget(useSel);
    whatForm->addRow(qtr("Analysed"), bRow);
    m_context = new QComboBox(whatBox);
    m_context->setObjectName(QStringLiteral("analysisContext"));
    m_context->addItem(qtr("Nothing"));
    m_context->addItem(qtr("Every other mass shown"));
    for (const QString& l : layers) m_context->addItem(qtr("Layer %1", l));
    m_context->setCurrentIndex(1);
    m_context->setToolTip(qtr("What stands round the buildings: it casts shadows and blocks wind and views, and is drawn as white wire blocks."));
    whatForm->addRow(qtr("Surroundings"), m_context);
    // Card 46B: the ground the analyses stand on (kept in the settings the setup reads).
    {
        auto* ground = new QComboBox(whatBox);
        ground->setObjectName(QStringLiteral("analysisGround"));
        ground->addItem(qtr("Terrain under the buildings (auto)"), QStringLiteral("auto"));
        ground->addItem(qtr("Flat ground"), QStringLiteral("none"));
        ground->setCurrentIndex(QSettings().value(QStringLiteral("analysis/ground"), QStringLiteral("auto")).toString() == u"none" ? 1 : 0);
        ground->setToolTip(qtr("Sun hours, radiation and wind on the largest terrain (or open mesh) under the buildings, its contours drawn; Flat ground: on a plane at the buildings' foot."));
        connect(ground, &QComboBox::currentIndexChanged, this, [ground](int) { QSettings().setValue(QStringLiteral("analysis/ground"), ground->currentData().toString()); });
        whatForm->addRow(qtr("Ground"), ground);
    }
    left->addWidget(whatBox);
    connect(useSel, &QPushButton::clicked, this, [this] {
        if (m_hooks.selection) m_buildings = m_hooks.selection();
        countBuildings();
    });

    // Which analyses.
    auto* kindBox = new QGroupBox(qtr("Analyses"), this);
    auto* kindForm = new QFormLayout(kindBox);
    m_sun = new QCheckBox(qtr("Sun and shadows"), kindBox);
    m_sun->setObjectName(QStringLiteral("analysisSun"));
    m_sun->setChecked(init.sun);
    m_field = new QCheckBox(kindBox);
    m_field->setObjectName(QStringLiteral("analysisField"));
    m_field->setChecked(init.field);
    m_fieldKind = new QComboBox(kindBox);
    m_fieldKind->setObjectName(QStringLiteral("analysisFieldKind"));
    m_fieldKind->addItems({qtr("Sun hours on the day"), qtr("Radiation over a year")});
    m_fieldKind->setCurrentIndex(init.radiation ? 1 : 0);
    auto* fRow = new QHBoxLayout;
    fRow->addWidget(m_field);
    fRow->addWidget(m_fieldKind, 1);
    m_wind = new QCheckBox(qtr("Wind at pedestrian height"), kindBox);
    m_wind->setObjectName(QStringLiteral("analysisWind"));
    m_wind->setChecked(init.wind);
    m_sight = new QCheckBox(qtr("Sight lines"), kindBox);
    m_sight->setObjectName(QStringLiteral("analysisSight"));
    m_sight->setChecked(init.sight);
    kindForm->addRow(m_sun);
    kindForm->addRow(fRow);
    kindForm->addRow(m_wind);
    kindForm->addRow(m_sight);
    // Card 42A.
    m_code = new QCheckBox(qtr("Sunlight to the code (residential)"), kindBox);
    m_code->setObjectName(QStringLiteral("analysisSunlightCode"));
    m_code->setChecked(init.sunlightCode);
    m_code->setToolTip(qtr("Hours of sun at each floor's window sill on the standard day, counted in the effective period (true solar time); white dots pass, red ones do not. After the public residential sunlight rules (GB 50180-2018)."));
    m_facade = new QCheckBox(qtr("Radiation on the buildings"), kindBox);
    m_facade->setObjectName(QStringLiteral("analysisFacadeRadiation"));
    m_facade->setChecked(init.facadeRadiation);
    m_facade->setToolTip(qtr("A year's sun on the roofs and facades, in the ground's bands: for solar panels and shading."));
    m_annual = new QCheckBox(qtr("Wind over a year"), kindBox);
    m_annual->setObjectName(QStringLiteral("analysisAnnualWind"));
    m_annual->setChecked(init.annualWind);
    m_annual->setToolTip(qtr("The wind from 8 or 16 directions, weighted by how often each blows; comfort by the speed exceeded 5% of the time (Lawson)."));
    kindForm->addRow(m_code);
    kindForm->addRow(m_facade);
    kindForm->addRow(m_annual);
    left->addWidget(kindBox);

    auto* codeBox = new QGroupBox(qtr("Sunlight to the code"), this);
    auto* codeForm = new QFormLayout(codeBox);
    m_codeDay = new QComboBox(codeBox);
    m_codeDay->setObjectName(QStringLiteral("analysisSunlightDay"));
    m_codeDay->addItem(qtr("大寒日 (8–16 h)"), QStringLiteral("dahan"));
    m_codeDay->addItem(qtr("冬至日 (9–15 h)"), QStringLiteral("dongzhi"));
    m_codeDay->addItem(qtr("The day above (8–16 h)"), QStringLiteral("custom"));
    m_codeDay->setCurrentIndex(std::max(0, m_codeDay->findData(QString::fromStdString(init.sunlightDay))));
    auto codeSpin = [&](double lo, double hi, double v, int dec, const QString& suffix, const char* name) {
        auto* s = new QDoubleSpinBox(codeBox);
        s->setRange(lo, hi), s->setDecimals(dec), s->setValue(v), s->setSuffix(suffix);
        s->setObjectName(QString::fromLatin1(name));
        return s;
    };
    m_codeHours = codeSpin(0, 12, init.sunlightHours, 1, QStringLiteral(" h"), "analysisSunlightHours");
    m_codeHours->setToolTip(qtr("Hours a floor needs: 2 or 3 on 大寒日, 1 on 冬至日, by climate zone and city size (GB 50180-2018)."));
    auto* dayRow = new QHBoxLayout;
    dayRow->addWidget(m_codeDay, 1), dayRow->addWidget(m_codeHours);
    codeForm->addRow(qtr("Day, hours needed"), dayRow);
    m_sill = codeSpin(0, 3, init.sill, 2, QStringLiteral(" m"), "analysisSill");
    m_floorH = codeSpin(2, 10, init.floorHeight, 2, QStringLiteral(" m"), "analysisFloorHeight");
    m_spacing = codeSpin(0.5, 30, init.sampleSpacing, 1, QStringLiteral(" m"), "analysisSpacing");
    auto* geoRow = new QHBoxLayout;
    geoRow->addWidget(m_sill), geoRow->addWidget(m_floorH), geoRow->addWidget(m_spacing);
    codeForm->addRow(qtr("Sill, floor, spacing"), geoRow);
    left->addWidget(codeBox);

    // Where, when, wind.
    auto* parBox = new QGroupBox(qtr("Where, when, wind"), this);
    auto* parForm = new QFormLayout(parBox);
    auto spin = [&](double lo, double hi, double v, int dec, const QString& suffix, const char* name) {
        auto* s = new QDoubleSpinBox(parBox);
        s->setRange(lo, hi), s->setDecimals(dec), s->setValue(v), s->setSuffix(suffix);
        s->setObjectName(QString::fromLatin1(name));
        return s;
    };
    m_lat = spin(-89.9, 89.9, init.latitude, 2, QStringLiteral("°"), "analysisLatitude");
    m_lon = spin(-180, 180, init.longitude, 2, QStringLiteral("°"), "analysisLongitude");
    m_tz = spin(-12, 14, init.timeZone, 1, QStringLiteral(" h"), "analysisTimeZone");
    auto* locRow = new QHBoxLayout;
    locRow->addWidget(m_lat), locRow->addWidget(m_lon), locRow->addWidget(m_tz);
    parForm->addRow(qtr("Latitude, longitude, UTC"), locRow);
    m_month = new QSpinBox(parBox);
    m_month->setRange(1, 12), m_month->setValue(init.month), m_month->setObjectName(QStringLiteral("analysisMonth"));
    m_day = new QSpinBox(parBox);
    m_day->setRange(1, 31), m_day->setValue(init.day), m_day->setObjectName(QStringLiteral("analysisDay"));
    m_hour = spin(0, 24, init.hour, 2, QString(), "analysisHour");
    m_hour->setSingleStep(0.5);
    auto* dateRow = new QHBoxLayout;
    dateRow->addWidget(m_month), dateRow->addWidget(m_day), dateRow->addWidget(m_hour);
    parForm->addRow(qtr("Month, day, hour"), dateRow);
    m_windDir = spin(0, 360, init.windDirection, 0, QStringLiteral("°"), "analysisWindDirection");
    m_windSpeed = spin(0.5, 40, init.windSpeed, 1, QStringLiteral(" m/s"), "analysisWindSpeed");
    auto* windRow = new QHBoxLayout;
    windRow->addWidget(m_windDir), windRow->addWidget(m_windSpeed);
    parForm->addRow(qtr("Wind from, speed at 10 m"), windRow);
    // Card 42A: the year's wind.
    m_windDirs = new QComboBox(parBox);
    m_windDirs->setObjectName(QStringLiteral("analysisWindDirections"));
    m_windDirs->addItem(QStringLiteral("8"), 8), m_windDirs->addItem(QStringLiteral("16"), 16);
    m_windDirs->setCurrentIndex(init.windDirections >= 12 ? 1 : 0);
    m_windFreq = new QLineEdit(parBox);
    m_windFreq->setObjectName(QStringLiteral("analysisWindFrequencies"));
    m_windFreq->setPlaceholderText(qtr("even (or the EPW file's)"));
    m_windFreq->setToolTip(qtr("How often each direction blows, from north clockwise, comma-separated (any scale); empty: the EPW file's, else even. The year's wind takes the speed above as the mean."));
    {
        QStringList f;
        for (double x : init.windFrequencies) f << QString::number(x);
        m_windFreq->setText(f.join(QStringLiteral(", ")));
    }
    m_seed = new QSpinBox(parBox);
    m_seed->setObjectName(QStringLiteral("analysisWindSeed"));
    m_seed->setRange(0, 999999), m_seed->setValue(init.windSeed);
    m_seed->setToolTip(qtr("The seed of the wind's random gusts: the same seed and inputs give the same result."));
    auto* yearRow = new QHBoxLayout;
    yearRow->addWidget(m_windDirs), yearRow->addWidget(m_windFreq, 1), yearRow->addWidget(m_seed);
    parForm->addRow(qtr("Year: directions, how often, seed"), yearRow);
    m_quality = new QComboBox(parBox);
    m_quality->setObjectName(QStringLiteral("analysisQuality"));
    m_quality->addItems({qtr("Fast"), qtr("Normal"), qtr("Fine")});
    m_quality->setCurrentIndex(std::clamp(init.quality, 1, 3) - 1);
    parForm->addRow(qtr("Quality"), m_quality);
    // The user, 2026-11-26: the plain heat maps too. Switching redraws the last results (no new computing).
    m_look = new QComboBox(parBox);
    m_look->setObjectName(QStringLiteral("analysisLook"));
    m_look->addItems({qtr("Diagram"), qtr("Heat map")});
    m_look->setCurrentIndex(init.heatMap ? 1 : 0);
    parForm->addRow(qtr("Drawn as"), m_look);
    connect(m_look, &QComboBox::currentIndexChanged, this, [this] {
        if (m_request && !m_job) draw();
    });
    m_sightLabel = new QLabel(parBox);
    m_sightLabel->setObjectName(QStringLiteral("analysisSightPoints"));
    auto* eyesBtn = new QPushButton(qtr("Viewpoints"), parBox);
    auto* targetsBtn = new QPushButton(qtr("Targets"), parBox);
    eyesBtn->setObjectName(QStringLiteral("analysisEyes"));
    targetsBtn->setObjectName(QStringLiteral("analysisTargets"));
    eyesBtn->setToolTip(qtr("Select point objects in the model, then press this: they become the viewpoints (press with nothing selected for automatic)."));
    targetsBtn->setToolTip(qtr("Select point objects (or objects: their top middle) in the model, then press this: they become the targets."));
    auto* sightRow = new QHBoxLayout;
    sightRow->addWidget(m_sightLabel, 1), sightRow->addWidget(eyesBtn), sightRow->addWidget(targetsBtn);
    parForm->addRow(qtr("Sight"), sightRow);
    // Card 44G: or pick them in the model's views (clicks, snaps apply; Enter when done).
    auto* eyesPick = new QPushButton(qtr("Pick viewpoints..."), parBox);
    auto* targetsPick = new QPushButton(qtr("Pick targets..."), parBox);
    eyesPick->setObjectName(QStringLiteral("analysisEyesPick"));
    targetsPick->setObjectName(QStringLiteral("analysisTargetsPick"));
    eyesPick->setToolTip(qtr("Click the viewpoints in a view of the model (snaps apply), then press Enter; Esc keeps the ones you had."));
    targetsPick->setToolTip(qtr("Click the targets in a view of the model (snaps apply), then press Enter; Esc keeps the ones you had."));
    eyesPick->setEnabled(bool(m_hooks.pickPoints)), targetsPick->setEnabled(bool(m_hooks.pickPoints));
    auto* pickRow = new QHBoxLayout;
    pickRow->addStretch(1), pickRow->addWidget(eyesPick), pickRow->addWidget(targetsPick);
    parForm->addRow(QString(), pickRow);
    auto pickInto = [this](std::vector<ON_3dPoint> AnalysisWindow::*into, const QString& what) {
        if (!m_hooks.pickPoints) return;
        QPointer<AnalysisWindow> self(this);
        m_hooks.pickPoints(what, [self, into](const std::vector<ON_3dPoint>& pts, bool ok) {
            if (!self) return;
            if (ok && !pts.empty()) self->*into = pts;
            self->showSight();
            self->show(), self->raise();
        });
    };
    connect(eyesPick, &QPushButton::clicked, this, [pickInto] { pickInto(&AnalysisWindow::m_eyes, qtr("viewpoints")); });
    connect(targetsPick, &QPushButton::clicked, this, [pickInto] { pickInto(&AnalysisWindow::m_targets, qtr("targets")); });
    connect(eyesBtn, &QPushButton::clicked, this, [this] {
        m_eyes = m_hooks.selectedPoints ? m_hooks.selectedPoints() : std::vector<ON_3dPoint>{};
        showSight();
    });
    connect(targetsBtn, &QPushButton::clicked, this, [this] {
        m_targets = m_hooks.selectedPoints ? m_hooks.selectedPoints() : std::vector<ON_3dPoint>{};
        showSight();
    });
    left->addWidget(parBox);

    // Run, Stop, progress.
    auto* runRow = new QHBoxLayout;
    m_runBtn = new QPushButton(qtr("Run"), this);
    m_runBtn->setObjectName(QStringLiteral("analysisRun"));
    m_runBtn->setDefault(true);
    m_stopBtn = new QPushButton(qtr("Stop"), this);
    m_stopBtn->setObjectName(QStringLiteral("analysisStop"));
    m_stopBtn->setEnabled(false);
    runRow->addWidget(m_runBtn), runRow->addWidget(m_stopBtn);
    left->addLayout(runRow);
    m_bar = new QProgressBar(this);
    m_bar->setObjectName(QStringLiteral("analysisProgress"));
    m_bar->setRange(0, 1000);
    m_bar->setValue(0);
    m_bar->setTextVisible(false);
    left->addWidget(m_bar);
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("analysisStatus"));
    m_status->setWordWrap(true);
    m_status->setMinimumWidth(320);
    left->addWidget(m_status);
    left->addStretch(1);

    // The result.
    auto* right = new QVBoxLayout;
    outer->addLayout(right, 1);
    auto* scroll = new QScrollArea(this);
    m_scroll = scroll;
    m_picture = new QLabel;
    m_picture->setObjectName(QStringLiteral("analysisPicture"));
    m_picture->setAlignment(Qt::AlignCenter);
    m_picture->setText(qtr("Pick the buildings, tick what to analyse, then Run."));
    m_picture->setStyleSheet(QStringLiteral("background: white; color: #777;"));
    scroll->setWidget(m_picture);
    scroll->setWidgetResizable(true);
    right->addWidget(scroll, 1);
    // Card 42A: the sheets' words, and the sunlight table.
    auto* textRow = new QHBoxLayout;
    m_sheetPick = new QComboBox(this);
    m_sheetPick->setObjectName(QStringLiteral("analysisSheetPick"));
    m_sheetPick->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_titleEdit = new QLineEdit(this);
    m_titleEdit->setObjectName(QStringLiteral("analysisSheetTitle"));
    m_titleEdit->setPlaceholderText(qtr("Title"));
    m_captionEdit = new QLineEdit(this);
    m_captionEdit->setObjectName(QStringLiteral("analysisSheetCaption"));
    m_captionEdit->setPlaceholderText(qtr("Caption"));
    auto* textBtn = new QPushButton(qtr("Set Text"), this);
    textBtn->setObjectName(QStringLiteral("analysisSheetSetText"));
    textBtn->setToolTip(qtr("Give the sheet this title and caption (empty: the default); kept for the next run."));
    textRow->addWidget(new QLabel(qtr("Sheet"), this)), textRow->addWidget(m_sheetPick), textRow->addWidget(m_titleEdit, 2), textRow->addWidget(m_captionEdit, 3),
        textRow->addWidget(textBtn);
    right->addLayout(textRow);
    connect(m_sheetPick, &QComboBox::currentIndexChanged, this, [this] { pickSheet(); });
    connect(textBtn, &QPushButton::clicked, this, [this] {
        const QString kind = m_sheetPick->currentData().toString();
        if (!kind.isEmpty()) setSheetText(kind.toStdString(), m_titleEdit->text().trimmed().toStdString(), m_captionEdit->text().trimmed().toStdString());
    });
    m_table = new QTableWidget(this);
    m_table->setObjectName(QStringLiteral("analysisSunlightTable"));
    m_table->setColumnCount(5);
    m_table->setHorizontalHeaderLabels({qtr("Building"), qtr("Floor"), qtr("Fewest hours"), qtr("Points short"), qtr("Passes")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setMaximumHeight(170);
    m_table->hide();
    right->addWidget(m_table);
    auto* outRow = new QHBoxLayout;
    for (const char* ext : {"SVG", "PDF", "PNG"}) {
        auto* b = new QPushButton(qtr("Export %1", QString::fromLatin1(ext)), this);
        b->setObjectName(QStringLiteral("analysisExport") + QString::fromLatin1(ext));
        b->setEnabled(false);
        const QString e = QString::fromLatin1(ext).toLower();
        connect(b, &QPushButton::clicked, this, [this, e] {
            if (m_sheet.tiles.empty()) return;
            const QString path = QFileDialog::getSaveFileName(this, qtr("Export"), QStringLiteral("analysis.") + e, QStringLiteral("*.") + e);
            if (path.isEmpty()) return;
            QString why;
            m_status->setText(writeDiagramFile(m_sheet, path, &why) ? qtr("Written to %1", path) : why);
        });
        outRow->addWidget(b);
        m_exports.push_back(b);
    }
    outRow->addStretch(1);
    auto* openBtn = new QPushButton(qtr("Open in Node Editor"), this);
    openBtn->setObjectName(QStringLiteral("analysisOpenNodes"));
    openBtn->setToolTip(qtr("Put this analysis's node graph in the node editor (Pick from Model nodes for the buildings) to tune it there."));
    outRow->addWidget(openBtn);
    right->addLayout(outRow);
    connect(openBtn, &QPushButton::clicked, this, [this] {
        if (!countBuildings()) {
            m_status->setText(qtr("Select the buildings first, then Use Selected."));
            return;
        }
        if (m_hooks.openInNodeEditor) m_hooks.openInNodeEditor(setupNow(nullptr));
    });

    m_timer = new QTimer(this);
    m_timer->setInterval(100);
    connect(m_timer, &QTimer::timeout, this, [this] { tick(); });
    connect(m_runBtn, &QPushButton::clicked, this, [this] { run(); });
    connect(m_stopBtn, &QPushButton::clicked, this, [this] { stop(); });
    countBuildings();
    showSight();
    // The settings as narrow as they read well; the sheets get the rest.
    leftScroll->setMinimumWidth(leftPane->minimumSizeHint().width() + 18);  // every field whole, no sideways scrolling
    leftScroll->setMaximumWidth(leftPane->minimumSizeHint().width() + 60);
    resize(1320, 900);
}

AnalysisWindow::~AnalysisWindow()
{
    if (m_job) m_job->cancel = true;
    m_job.reset();  // waits for the worker
}

int AnalysisWindow::countBuildings()
{
    const int n = m_hooks.countBuildings ? m_hooks.countBuildings(m_buildings) : int(m_buildings.size());
    m_buildingsLabel->setText(n ? qtr("%1 buildings", n) : qtr("none: select buildings, then Use Selected"));
    return n;
}

void AnalysisWindow::showSight()
{
    m_sightLabel->setText(qtr("%1 viewpoints, %2 targets", m_eyes.empty() ? qtr("auto") : QString::number(m_eyes.size()),
                              m_targets.empty() ? qtr("auto") : QString::number(m_targets.size())));
}

QString AnalysisWindow::status() const { return m_status->text(); }

dn::AnalysisSetup AnalysisWindow::setupNow(std::vector<dn::DiagramObject>* masses) const
{
    dn::AnalysisSetup s = m_hooks.setupFor ? m_hooks.setupFor(m_buildings, m_context->currentIndex(), masses) : dn::AnalysisSetup{};
    s.sun = m_sun->isChecked(), s.field = m_field->isChecked(), s.wind = m_wind->isChecked(), s.sight = m_sight->isChecked();
    s.radiation = m_fieldKind->currentIndex() == 1;
    s.latitude = m_lat->value(), s.longitude = m_lon->value(), s.timeZone = m_tz->value();
    s.month = m_month->value(), s.day = m_day->value(), s.hour = m_hour->value();
    s.windDirection = m_windDir->value(), s.windSpeed = m_windSpeed->value();
    s.quality = m_quality->currentIndex() + 1;
    s.heatMap = m_look->currentIndex() == 1;
    s.eyes = m_eyes, s.targets = m_targets;
    // Card 42A.
    s.sunlightCode = m_code->isChecked(), s.facadeRadiation = m_facade->isChecked(), s.annualWind = m_annual->isChecked();
    s.sunlightDay = m_codeDay->currentData().toString().toStdString();
    s.sunlightHours = m_codeHours->value(), s.sill = m_sill->value(), s.floorHeight = m_floorH->value(), s.sampleSpacing = m_spacing->value();
    s.windDirections = m_windDirs->currentData().toInt();
    s.windFrequencies.clear();
    for (const QString& f : m_windFreq->text().split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts)) s.windFrequencies.push_back(f.toDouble());
    s.windSeed = m_seed->value();
    s.titles = m_titles, s.captions = m_captions;
    return s;
}

void AnalysisWindow::run()
{
    if (m_job) return;
    if (!countBuildings()) {
        m_status->setText(qtr("Select the buildings first, then Use Selected."));
        return;
    }
    auto job = std::make_shared<AnalysisJob>();
    job->setup = setupNow(&job->masses);
    if (m_hooks.keep) m_hooks.keep(job->setup);
    job->ag = dn::buildAnalysisGraph(job->setup, job->graph);
    if (!job->ag.ok) {
        m_status->setText(QString::fromStdString(job->ag.error));
        return;
    }
    m_job = job;
    m_runBtn->setEnabled(false), m_stopBtn->setEnabled(true);
    m_bar->setValue(1);
    m_status->setText(qtr("Computing…"));
    job->start();
    m_timer->start();
}

void AnalysisWindow::stop()
{
    if (m_job) m_job->cancel = true;
}

void AnalysisWindow::tick()
{
    if (!m_job) return;
    const double f = m_job->progress.load();
    m_bar->setValue(std::max(1, int(1000 * f)));
    m_status->setText(qtr("Computing… %1% %2", int(100 * f), QString::fromStdString(m_job->doing())));
    if (m_job->done) finish();
}

// The last results drawn as the window says (the diagram grammar or the plain heat maps).
void AnalysisWindow::draw()
{
    if (!m_request) return;
    const bool heat = m_look->currentIndex() == 1;
    for (auto& s : m_request->sheets) s.heatMap = heat;
    m_sheet = dn::buildAnalysisDiagram(*m_request);
    m_picture->setStyleSheet(QStringLiteral("background: white;"));
    m_image = diagramImage(m_sheet, 2);
    fitPicture();
    for (auto* b : m_exports) b->setEnabled(true);
    {
        // Card 42A: the sheets whose words can be set.
        const QString was = m_sheetPick->currentData().toString();
        QSignalBlocker block(m_sheetPick);
        m_sheetPick->clear();
        for (size_t i = 0; i < m_request->sheets.size() && i < m_sheet.tiles.size(); ++i)
            m_sheetPick->addItem(QStringLiteral("%1 %2").arg(QString::fromStdString(m_sheet.tiles[i].number), QString::fromStdString(m_request->sheets[i].kind)),
                                 QString::fromStdString(m_request->sheets[i].kind));
        m_sheetPick->setCurrentIndex(std::max(0, m_sheetPick->findData(was)));
    }
    pickSheet();
    QString text;
    if (heat) text = qtr("%1 heat maps in %2 s", int(m_sheet.tiles.size()), QString::number(m_seconds, 'f', 1));
    else {
        const dn::DiagramCheck c = dn::checkAnalysisDiagram(m_sheet, *m_request);
        text = qtr("%1 sheets in %2 s; checks: %3", int(m_sheet.tiles.size()), QString::number(m_seconds, 'f', 1),
                   c.ok() ? qtr("all good") : QString::fromStdString(c.problems.front()));
    }
    if (!m_why.empty()) text += u'\n' + QString::fromStdString(m_why);
    m_status->setText(text);
}

void AnalysisWindow::finish()
{
    m_timer->stop();
    m_runBtn->setEnabled(true), m_stopBtn->setEnabled(false);
    std::shared_ptr<AnalysisJob> job = std::move(m_job);
    m_job.reset();
    if (!job) return;
    if (!job->ok) {
        m_bar->setValue(0);
        m_status->setText(job->why == "stopped" ? qtr("Stopped.") : qtr("Analysis failed: %1", QString::fromStdString(job->why)));
        return;
    }
    auto rq = std::make_shared<dn::AnalysisRequest>(dn::analysisRequestFor(job->setup, job->graph, job->ag, job->masses));
    if (rq->sheets.empty()) {
        m_status->setText(qtr("Nothing came out of the graph: %1", QString::fromStdString(job->why)));
        return;
    }
    m_request = std::move(rq);
    m_extras = job->ag.extras;
    fillTable();
    m_seconds = job->seconds;
    m_why = job->why;
    m_bar->setValue(1000);
    draw();
    if (m_hooks.say) m_hooks.say(qtr("Analysis: %1 sheets in %2 s.", int(m_sheet.tiles.size()), QString::number(job->seconds, 'f', 1)));
}

// ---------------------------------------------------------------- card 42A

void AnalysisWindow::pickSheet()
{
    const int i = m_sheetPick->currentIndex();
    if (i < 0 || size_t(i) >= m_sheet.tiles.size()) {
        m_titleEdit->clear(), m_captionEdit->clear();
        return;
    }
    m_titleEdit->setText(QString::fromStdString(m_sheet.tiles[size_t(i)].title));
    m_captionEdit->setText(QString::fromStdString(m_sheet.tiles[size_t(i)].caption));
}

void AnalysisWindow::setSheetText(const std::string& kind, const std::string& title, const std::string& caption)
{
    if (title.empty()) m_titles.erase(kind);
    else m_titles[kind] = title;
    if (caption.empty()) m_captions.erase(kind);
    else m_captions[kind] = caption;
    if (!m_request || m_job) return;
    for (auto& s : m_request->sheets)
        if (s.kind == kind) s.title = title, s.caption = caption;
    draw();
}

void AnalysisWindow::fillTable()
{
    m_table->setRowCount(0);
    if (!m_extras || !m_extras->sunlightDone || m_extras->sunlight.rows.empty()) {
        m_table->hide();
        return;
    }
    const dn::SunlightResult& r = m_extras->sunlight;
    m_table->setRowCount(int(r.rows.size()));
    for (int i = 0; i < int(r.rows.size()); ++i) {
        const dn::SunlightRow& row = r.rows[size_t(i)];
        const QString name = row.building < int(r.names.size()) ? QString::fromStdString(r.names[size_t(row.building)]) : QString::number(row.building + 1);
        const QStringList cells = {name, QStringLiteral("%1F").arg(row.floor), QString::number(row.minHours, 'f', 2),
                                   QStringLiteral("%1 / %2").arg(row.failing).arg(row.samples), row.pass ? qtr("Yes") : qtr("No")};
        for (int c = 0; c < cells.size(); ++c) {
            auto* it = new QTableWidgetItem(cells[c]);
            if (!row.pass) it->setForeground(QColor(0xE8, 0x47, 0x2B));
            m_table->setItem(i, c, it);
        }
    }
    // Card 46B: a last row saying which facades got no window points (party walls, blank walls).
    if (r.partyFacades || r.blankFacades) {
        const int i = m_table->rowCount();
        m_table->setRowCount(i + 1);
        auto* it = new QTableWidgetItem(qtr("Skipped: %1 party walls, %2 blank walls", r.partyFacades, r.blankFacades));
        it->setForeground(QColor(0x80, 0x80, 0x80));
        m_table->setItem(i, 0, it);
        m_table->setSpan(i, 0, 1, m_table->columnCount());
    }
    m_table->setToolTip(QString::fromStdString(r.params.label));
    m_table->show();
}
