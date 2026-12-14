// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include "Language.h"
#include "ProgramOptions.h"
#include "core/Snap.h"
#include "core/SolidKernel.h"

namespace {
// The Alerts page's names for the messages (dn::options::alerts()).
QString alertName(const QString& id)
{
    if (id == u"closeUnsaved") return qtr("Closing a model with unsaved changes");
    if (id == u"overwriteFile") return qtr("Saving over an existing file");
    if (id == u"saveFailed") return qtr("A model could not be saved");
    if (id == u"autosaveFailed") return qtr("The automatic save could not be written");
    if (id == u"openFailed") return qtr("A file could not be opened");
    if (id == u"openProblems") return qtr("Objects skipped or not valid in a file opened");
    if (id == u"optionsImport") return qtr("Settings skipped by OptionsImport");
    return id;
}
}  // namespace

SettingsDialog::SettingsDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle(qtr("Settings"));
    setObjectName(QStringLiteral("settings"));
    m_tabs = new QTabWidget;
    m_tabs->setObjectName(QStringLiteral("pages"));
    namespace opt = dn::options;

    // General: the interface's language, used from the next start; what opens when DNURBS starts.
    auto* general = new QWidget;
    general->setObjectName(QStringLiteral("General"));
    auto* form = new QFormLayout(general);
    m_language = new QComboBox;
    m_language->setObjectName(QStringLiteral("language"));
    for (const char* code : {"zh_CN", "en"})
        m_language->addItem(dn::languageName(QString::fromLatin1(code)), QString::fromLatin1(code));
    m_language->setCurrentIndex(m_language->findData(dn::chosenLanguage()));
    form->addRow(qtr("Language"), m_language);
    m_restart = new QLabel;
    m_restart->setWordWrap(true);
    m_restart->setObjectName(QStringLiteral("restart"));
    form->addRow(QString(), m_restart);
    connect(m_language, &QComboBox::currentIndexChanged, this, [this] { languageChosen(); });
    m_openAtStart = new QComboBox;
    m_openAtStart->setObjectName(QStringLiteral("openAtStart"));
    m_openAtStart->addItem(qtr("An empty model"), int(opt::OpenAtStart::Nothing));
    m_openAtStart->addItem(qtr("The last model opened or saved"), int(opt::OpenAtStart::LastFile));
    m_openAtStart->setCurrentIndex(m_openAtStart->findData(int(opt::openAtStart())));
    connect(m_openAtStart, &QComboBox::currentIndexChanged, this,
            [this] { opt::setOpenAtStart(opt::OpenAtStart(m_openAtStart->currentData().toInt())); });
    form->addRow(qtr("At start"), m_openAtStart);
    // Card UNDO1: the undo history's memory cap; the oldest steps go when a new one takes it over (0: no limit).
    auto* undoLimit = new QSpinBox;
    undoLimit->setObjectName(QStringLiteral("undoMemoryLimit"));
    undoLimit->setRange(0, 65536);
    undoLimit->setSingleStep(100);
    undoLimit->setSuffix(QStringLiteral(" MB"));
    undoLimit->setSpecialValueText(qtr("No limit"));
    undoLimit->setValue(opt::undoMemoryLimitMb());
    connect(undoLimit, &QSpinBox::valueChanged, this, [](int mb) { opt::setUndoMemoryLimitMb(mb); });
    form->addRow(qtr("Undo memory limit (MB)"), undoLimit);
    auto* undoNote = new QLabel(qtr("When undo keeps more than this of deleted or changed geometry, the oldest steps are dropped "
                                    "(the newest always stays). 0: no limit."));
    undoNote->setWordWrap(true);
    form->addRow(QString(), undoNote);
    m_tabs->addTab(general, qtr("General"));

    // Files: autosave (on, every 5 minutes, into the program's data folder: decision 4) and the first folders of Open,
    // Save As and templates.
    auto* files = new QWidget;
    files->setObjectName(QStringLiteral("Files"));
    auto* fform = new QFormLayout(files);
    m_autosave = new QCheckBox(qtr("Save a copy of each changed model automatically"));
    m_autosave->setObjectName(QStringLiteral("autosave"));
    m_autosave->setChecked(opt::autosaveOn());
    fform->addRow(qtr("Autosave"), m_autosave);
    m_autosaveMinutes = new QSpinBox;
    m_autosaveMinutes->setObjectName(QStringLiteral("autosaveMinutes"));
    m_autosaveMinutes->setRange(1, 120);
    m_autosaveMinutes->setSuffix(qtr(" min"));
    m_autosaveMinutes->setValue(opt::autosaveMinutes());
    fform->addRow(qtr("Every"), m_autosaveMinutes);
    m_autosaveFolder = new QLineEdit(opt::autosaveFolder());
    m_autosaveFolder->setObjectName(QStringLiteral("autosaveFolder"));
    fform->addRow(qtr("Autosave folder"), folderRow(m_autosaveFolder, qtr("Autosave folder")));
    auto* autosaveNote = new QLabel(qtr("The copies never replace the model's own file. After Sophicfire ends without closing, "
                                        "the next start offers them back."));
    autosaveNote->setWordWrap(true);
    fform->addRow(QString(), autosaveNote);
    m_openFolder = new QLineEdit(opt::openFolder());
    m_openFolder->setObjectName(QStringLiteral("openFolder"));
    m_openFolder->setPlaceholderText(qtr("The model's own folder"));
    fform->addRow(qtr("Open from"), folderRow(m_openFolder, qtr("Open from")));
    m_saveFolder = new QLineEdit(opt::saveFolder());
    m_saveFolder->setObjectName(QStringLiteral("saveFolder"));
    m_saveFolder->setPlaceholderText(qtr("The model's own folder"));
    fform->addRow(qtr("Save new models in"), folderRow(m_saveFolder, qtr("Save new models in")));
    m_templateFolder = new QLineEdit(opt::templateFolder());
    m_templateFolder->setObjectName(QStringLiteral("templateFolder"));
    fform->addRow(qtr("Templates"), folderRow(m_templateFolder, qtr("Templates")));
    connect(m_autosave, &QCheckBox::toggled, this, [this] { filesChanged(); });
    connect(m_autosaveMinutes, &QSpinBox::valueChanged, this, [this] { filesChanged(); });
    for (QLineEdit* e : {m_autosaveFolder, m_openFolder, m_saveFolder, m_templateFolder})
        connect(e, &QLineEdit::editingFinished, this, [this] { filesChanged(); });
    // Card DWG-A (docs/commands/dwg_import.md): the ODA File Converter the user installed, for opening DWG files.
    auto* oda = new QLineEdit(opt::odaConverterPath());
    oda->setObjectName(QStringLiteral("odaConverter"));
    oda->setPlaceholderText(qtr("Looked for in /Applications"));
    connect(oda, &QLineEdit::editingFinished, this, [oda] { opt::setOdaConverterPath(oda->text().trimmed()); });
    auto* odaRow = new QWidget;
    auto* odaH = new QHBoxLayout(odaRow);
    odaH->setContentsMargins(0, 0, 0, 0);
    odaH->addWidget(oda, 1);
    auto* odaPick = new QPushButton(qtr("Choose..."));
    connect(odaPick, &QPushButton::clicked, this, [this, oda] {
        const QString f = QFileDialog::getOpenFileName(this, qtr("ODA File Converter"),
#ifdef Q_OS_WIN
                                                       qEnvironmentVariable("ProgramFiles"));
#else
                                                       QStringLiteral("/Applications"));
#endif
        if (f.isEmpty()) return;
        oda->setText(f);
        opt::setOdaConverterPath(f);
    });
    odaH->addWidget(odaPick);
    fform->addRow(qtr("ODA File Converter"), odaRow);
    auto* odaNote = new QLabel(qtr("Opening a DWG runs a converter you installed: the ODA File Converter (accept its licence "
                                   "when you install it) or LibreDWG's dwg2dxf (found on the PATH). Sophicfire includes "
                                   "neither. DXF files need no converter."));
    odaNote->setWordWrap(true);
    fform->addRow(QString(), odaNote);
    m_tabs->addTab(files, qtr("Files"));

    // View: how dragging and the wheel move the view (the arrow keys' turn is SetRotateIncrement, on the grid card).
    auto* view = new QWidget;
    view->setObjectName(QStringLiteral("View"));
    auto* vform = new QFormLayout(view);
    const dn::ViewOptions vo = opt::savedViewOptions();
    m_rotateSpeed = new QDoubleSpinBox;
    m_rotateSpeed->setObjectName(QStringLiteral("rotateSpeed"));
    m_rotateSpeed->setRange(0.1, 10);
    m_rotateSpeed->setSingleStep(0.1);
    m_rotateSpeed->setSuffix(QStringLiteral(" ×"));
    m_rotateSpeed->setValue(vo.rotateSpeed);
    vform->addRow(qtr("Rotate speed"), m_rotateSpeed);
    m_zoomSpeed = new QDoubleSpinBox;
    m_zoomSpeed->setObjectName(QStringLiteral("zoomSpeed"));
    m_zoomSpeed->setRange(0.1, 10);
    m_zoomSpeed->setSingleStep(0.1);
    m_zoomSpeed->setSuffix(QStringLiteral(" ×"));
    m_zoomSpeed->setValue(vo.zoomSpeed);
    vform->addRow(qtr("Wheel zoom speed"), m_zoomSpeed);
    m_reverseWheel = new QCheckBox(qtr("Reverse the wheel's zoom"));
    m_reverseWheel->setObjectName(QStringLiteral("reverseWheel"));
    m_reverseWheel->setChecked(vo.reverseWheel);
    vform->addRow(QString(), m_reverseWheel);
    m_reversePan = new QCheckBox(qtr("Pan moves the view, not the model"));
    m_reversePan->setObjectName(QStringLiteral("reversePan"));
    m_reversePan->setChecked(vo.reversePan);
    vform->addRow(QString(), m_reversePan);
    connect(m_rotateSpeed, &QDoubleSpinBox::valueChanged, this, [this] { viewChanged(); });
    connect(m_zoomSpeed, &QDoubleSpinBox::valueChanged, this, [this] { viewChanged(); });
    connect(m_reverseWheel, &QCheckBox::toggled, this, [this] { viewChanged(); });
    connect(m_reversePan, &QCheckBox::toggled, this, [this] { viewChanged(); });
    m_tabs->addTab(view, qtr("View"));

    // Modeling: the kernel that rounds and chamfers edges (FilletEdge, ChamferEdge; docs/commands/fillet_drag.md). Auto:
    // OCCT first, the current algorithm when OCCT fails or its result does not pass the checks.
    auto* modeling = new QWidget;
    modeling->setObjectName(QStringLiteral("Modeling"));
    auto* mform = new QFormLayout(modeling);
    m_kernel = new QComboBox;
    m_kernel->setObjectName(QStringLiteral("kernel"));
    for (dn::SolidKernel k : {dn::SolidKernel::Auto, dn::SolidKernel::DNURBS, dn::SolidKernel::OCCT})
        m_kernel->addItem(QString::fromLatin1(dn::kernelName(k)), int(k));
    m_kernel->setCurrentIndex(m_kernel->findData(int(dn::solidKernel())));
    mform->addRow(qtr("Kernel"), m_kernel);
    auto* kernelNote = new QLabel(dn::occtAvailable() ? qtr("Auto: OCCT first; when it fails, the Sophicfire algorithm. Used by FilletEdge and ChamferEdge.")
                                                      : qtr("OCCT is not in this build: FilletEdge and ChamferEdge use the Sophicfire algorithm."));
    kernelNote->setWordWrap(true);
    mform->addRow(QString(), kernelNote);
    connect(m_kernel, &QComboBox::currentIndexChanged, this, [this] {
        const auto k = dn::SolidKernel(m_kernel->currentData().toInt());
        dn::setSolidKernel(k);
        QSettings().setValue(QStringLiteral("modeling/kernel"), QString::fromLatin1(dn::kernelName(k)));
    });
    m_tabs->addTab(modeling, qtr("Modeling"));

    // Modeling Aids (card B-A, docs/commands/buttons_finish.md): universal or standard construction planes, and SmartTrack
    // (the CPlanes toolbar's Options buttons and Object Snap's SmartTrack Options open this page).
    auto* aids = new QWidget;
    aids->setObjectName(QStringLiteral("Modeling Aids"));
    auto* aform = new QFormLayout(aids);
    m_universalCPlanes = new QCheckBox(qtr("Universal construction planes: one plane for every viewport"));
    m_universalCPlanes->setObjectName(QStringLiteral("universalCPlanes"));
    m_universalCPlanes->setChecked(universalCPlanesOn());
    aform->addRow(qtr("Construction planes"), m_universalCPlanes);
    auto* cplaneNote = new QLabel(qtr("Off (standard): each viewport has its own construction plane, which follows its view. On: "
                                      "setting the construction plane in one viewport sets it in all, and changing a view keeps it."));
    cplaneNote->setWordWrap(true);
    aform->addRow(QString(), cplaneNote);
    m_smartTrack = new QCheckBox(qtr("SmartTrack: guide lines from points the cursor rested on"));
    m_smartTrack->setObjectName(QStringLiteral("smartTrack"));
    m_smartTrack->setChecked(dn::snapModes().smartTrack);
    aform->addRow(qtr("SmartTrack"), m_smartTrack);
    connect(m_universalCPlanes, &QCheckBox::toggled, this, [](bool on) {
        if (universalCPlanesChanged()) universalCPlanesChanged()(on);
    });
    connect(m_smartTrack, &QCheckBox::toggled, this, [](bool on) {
        std::string said;
        dn::runSnapToggle("SmartTrack", on ? "On" : "Off", said);
    });
    m_tabs->addTab(aids, qtr("Modeling Aids"));

    // Alerts (AlerterSettings): which messages pop up; every one is written on the command line too (decision 6: only
    // those that can lose work pop up by default; the two questions always ask).
    auto* alertsPage = new QWidget;
    alertsPage->setObjectName(QStringLiteral("Alerts"));
    auto* aBox = new QVBoxLayout(alertsPage);
    auto* aNote = new QLabel(qtr("Ticked messages pop up in a window; the others are only written on the command line."));
    aNote->setWordWrap(true);
    aBox->addWidget(aNote);
    for (const opt::Alert& a : opt::alerts()) {
        const QString id = QString::fromLatin1(a.id);
        auto* c = new QCheckBox(alertName(id));
        c->setObjectName(QStringLiteral("alert_") + id);
        c->setChecked(opt::alertPopsUp(id));
        c->setEnabled(!a.fixed);
        if (a.fixed) c->setToolTip(qtr("A question that always asks"));
        connect(c, &QCheckBox::toggled, this, [id](bool on) { opt::setAlertPopsUp(id, on); });
        aBox->addWidget(c, 0, Qt::AlignLeft);
    }
    aBox->addStretch();
    m_tabs->addTab(alertsPage, qtr("Alerts"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* box = new QVBoxLayout(this);
    box->addWidget(m_tabs);
    box->addWidget(buttons);
    languageChosen();
    resize(520, 340);
}

std::function<void(bool)>& SettingsDialog::universalCPlanesChanged()
{
    static std::function<void(bool)> f;
    return f;
}

std::function<bool()>& SettingsDialog::universalCPlanesNow()
{
    static std::function<bool()> f;
    return f;
}

bool SettingsDialog::universalCPlanesOn() { return universalCPlanesNow() && universalCPlanesNow()(); }

bool SettingsDialog::showPage(const QString& name)
{
    // Modeling Aids' boxes as they are now (the toolbar buttons change them with the window open).
    if (m_universalCPlanes && m_universalCPlanes->isChecked() != universalCPlanesOn()) {
        const QSignalBlocker block(m_universalCPlanes);
        m_universalCPlanes->setChecked(universalCPlanesOn());
    }
    if (m_smartTrack && m_smartTrack->isChecked() != dn::snapModes().smartTrack) {
        const QSignalBlocker block(m_smartTrack);
        m_smartTrack->setChecked(dn::snapModes().smartTrack);
    }
    for (int i = 0; i < m_tabs->count(); ++i)
        if (m_tabs->widget(i)->objectName().compare(name, Qt::CaseInsensitive) == 0) {
            m_tabs->setCurrentIndex(i);
            return true;
        }
    return false;
}

QString SettingsDialog::currentPage() const { return m_tabs->currentWidget() ? m_tabs->currentWidget()->objectName() : QString(); }

QWidget* SettingsDialog::folderRow(QLineEdit* edit, const QString& title)
{
    auto* row = new QWidget;
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->addWidget(edit, 1);
    auto* pick = new QPushButton(qtr("Choose..."));
    connect(pick, &QPushButton::clicked, this, [this, edit, title] {
        const QString dir = QFileDialog::getExistingDirectory(this, title, edit->text());
        if (dir.isEmpty()) return;
        edit->setText(dir);
        filesChanged();
    });
    h->addWidget(pick);
    return row;
}

void SettingsDialog::filesChanged()
{
    namespace opt = dn::options;
    opt::setAutosave(m_autosave->isChecked(), m_autosaveMinutes->value(), m_autosaveFolder->text().trimmed());
    if (m_autosaveFolder->text().trimmed().isEmpty()) m_autosaveFolder->setText(opt::autosaveFolder());
    opt::setFolders(m_openFolder->text().trimmed(), m_saveFolder->text().trimmed(), m_templateFolder->text().trimmed());
    m_autosaveMinutes->setEnabled(m_autosave->isChecked());
}

void SettingsDialog::viewChanged()
{
    dn::ViewOptions o;
    o.rotateSpeed = m_rotateSpeed->value();
    o.zoomSpeed = m_zoomSpeed->value();
    o.reverseWheel = m_reverseWheel->isChecked();
    o.reversePan = m_reversePan->isChecked();
    dn::options::saveViewOptions(o);
}

void SettingsDialog::languageChosen()
{
    const QString code = m_language->currentData().toString();
    dn::chooseLanguage(code);
    m_restart->setText(code == dn::currentLanguage() ? QString()
                                                     : qtr("Restart Sophicfire to switch the interface to %1.", dn::languageName(code)));
}
