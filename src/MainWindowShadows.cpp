// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Shadows in the window (docs/commands/shadows.md): the settings remembered between sessions, the viewports drawn again
// when they change, and a small window of their own (ShadowSettings given alone): date, a time slider the shadows follow
// while it is dragged, where on earth, how dark, and whether the ground catches them.
#include "MainWindow.h"
#include "Language.h"

#include <QCheckBox>
#include <QDateEdit>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSettings>
#include <QSlider>

#include "ViewportWidget.h"
#include "core/Shadows.h"

void MainWindow::installShadowHooks()
{
    QSettings st;
    dn::ShadowSettings s;
    const QDate today = QDate::currentDate();
    s.year = today.year(), s.month = today.month(), s.day = today.day();
    s.on = st.value(QStringLiteral("shadows/on"), false).toBool();
    s.hours = st.value(QStringLiteral("shadows/hours"), 14.0).toDouble();
    s.latitude = st.value(QStringLiteral("shadows/latitude"), 30.0).toDouble();
    s.longitude = st.value(QStringLiteral("shadows/longitude"), 120.0).toDouble();
    s.timeZone = st.value(QStringLiteral("shadows/timeZone"), 8.0).toDouble();
    if (!dn::zoneFits(s.longitude, s.timeZone)) dn::setLongitude(s, s.longitude);  // kept by a version that moved the place alone
    s.strength = st.value(QStringLiteral("shadows/strength"), 0.55).toDouble();
    s.ground = st.value(QStringLiteral("shadows/ground"), true).toBool();
    const QDate kept = st.value(QStringLiteral("shadows/date")).toDate();
    if (kept.isValid()) s.year = kept.year(), s.month = kept.month(), s.day = kept.day();
    dn::setShadowSettings(s);
    dn::shadowSettingsChanged() = [this] {
        const dn::ShadowSettings& now = dn::shadowSettings();
        QSettings q;
        q.setValue(QStringLiteral("shadows/on"), now.on);
        q.setValue(QStringLiteral("shadows/hours"), now.hours);
        q.setValue(QStringLiteral("shadows/latitude"), now.latitude);
        q.setValue(QStringLiteral("shadows/longitude"), now.longitude);
        q.setValue(QStringLiteral("shadows/timeZone"), now.timeZone);
        q.setValue(QStringLiteral("shadows/strength"), now.strength);
        q.setValue(QStringLiteral("shadows/ground"), now.ground);
        q.setValue(QStringLiteral("shadows/date"), QDate(now.year, now.month, now.day));
        for (auto* v : m_viewports) v->update();
        if (m_shadowSync) m_shadowSync();
    };
}

void MainWindow::showShadowDialog()
{
    if (m_shadowDialog) {
        m_shadowDialog->show();
        m_shadowDialog->raise();
        return;
    }
    auto* dlg = new QDialog(this, Qt::Tool);
    dlg->setWindowTitle(qtr("Shadow Settings"));
    auto* form = new QFormLayout(dlg);
    auto* on = new QCheckBox(qtr("Show shadows"), dlg);
    auto* time = new QSlider(Qt::Horizontal, dlg);
    time->setRange(4 * 60, 21 * 60);  // 4:00 to 21:00, a minute a step
    time->setMinimumWidth(240);
    auto* timeLabel = new QLabel(dlg);
    auto* timeRow = new QHBoxLayout;
    timeRow->addWidget(time, 1);
    timeRow->addWidget(timeLabel);
    auto* date = new QDateEdit(dlg);
    date->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    date->setCalendarPopup(true);
    auto* lat = new QDoubleSpinBox(dlg);
    lat->setRange(-90, 90);
    lat->setDecimals(2);
    lat->setSuffix(QStringLiteral("° N"));
    auto* lon = new QDoubleSpinBox(dlg);
    lon->setRange(-180, 180);
    lon->setDecimals(2);
    lon->setSuffix(QStringLiteral("° E"));
    lon->setKeyboardTracking(false);  // the time zone follows the longitude typed, not each digit of it
    auto* tz = new QDoubleSpinBox(dlg);
    tz->setRange(-12, 14);
    tz->setDecimals(1);
    tz->setSingleStep(0.5);
    tz->setPrefix(QStringLiteral("UTC "));
    auto* strength = new QSlider(Qt::Horizontal, dlg);
    strength->setRange(0, 100);
    auto* ground = new QCheckBox(qtr("On the ground"), dlg);
    auto* sunLabel = new QLabel(dlg);
    sunLabel->setStyleSheet(QStringLiteral("color: #666;"));
    form->addRow(on);
    form->addRow(qtr("Time"), timeRow);
    form->addRow(qtr("Date"), date);
    form->addRow(qtr("Latitude"), lat);
    form->addRow(qtr("Longitude"), lon);
    form->addRow(qtr("Time zone"), tz);
    form->addRow(qtr("Darkness"), strength);
    form->addRow(ground);
    form->addRow(sunLabel);
    // The window from the settings (also when Shadows or ShadowSettings changes them from the command line).
    m_shadowSync = [=] {
        const dn::ShadowSettings& s = dn::shadowSettings();
        const QSignalBlocker b1(on), b2(time), b3(date), b4(lat), b5(lon), b6(tz), b7(strength), b8(ground);
        on->setChecked(s.on);
        time->setValue(int(std::lround(s.hours * 60)));
        timeLabel->setText(QStringLiteral("%1:%2").arg(int(s.hours)).arg(int(std::lround(s.hours * 60)) % 60, 2, 10, QChar(u'0')));
        date->setDate(QDate(s.year, s.month, s.day));
        lat->setValue(s.latitude);
        lon->setValue(s.longitude);
        tz->setValue(s.timeZone);
        strength->setValue(int(std::lround(s.strength * 100)));
        ground->setChecked(s.ground);
        double az = 0, alt = 0;
        const bool up = dn::sunDirection(s, &az, &alt).has_value();
        sunLabel->setText(up ? qtr("Sun: azimuth %1°, altitude %2°").arg(az, 0, 'f', 0).arg(alt, 0, 'f', 0)
                             : qtr("The sun is below the horizon: no shadows."));
        if (!up && !dn::zoneFits(s.longitude, s.timeZone))
            sunLabel->setText(qtr("No shadows: the time zone does not fit the longitude, so it is night there."));
    };
    auto apply = [=] {
        dn::ShadowSettings s = dn::shadowSettings();
        s.on = on->isChecked();
        s.hours = time->value() / 60.0;
        s.year = date->date().year(), s.month = date->date().month(), s.day = date->date().day();
        s.latitude = lat->value();
        s.timeZone = tz->value();
        if (std::abs(s.longitude - lon->value()) > 0.0051) dn::setLongitude(s, lon->value());  // moved here, not just rounded
        s.strength = strength->value() / 100.0;
        s.ground = ground->isChecked();
        dn::setShadowSettings(s);
    };
    connect(on, &QCheckBox::toggled, dlg, apply);
    connect(time, &QSlider::valueChanged, dlg, apply);
    connect(date, &QDateEdit::dateChanged, dlg, apply);
    connect(lat, &QDoubleSpinBox::valueChanged, dlg, apply);
    connect(lon, &QDoubleSpinBox::valueChanged, dlg, [=, this] {
        apply();
        if (m_shadowSync) m_shadowSync();  // the time zone may have followed
    });
    connect(tz, &QDoubleSpinBox::valueChanged, dlg, apply);
    connect(strength, &QSlider::valueChanged, dlg, apply);
    connect(ground, &QCheckBox::toggled, dlg, apply);
    m_shadowDialog = dlg;
    m_shadowSync();
    dlg->show();
}
