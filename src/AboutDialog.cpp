// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Help > About Sophicfire (card PROV): see AboutDialog.h.
#include "AboutDialog.h"

#include <algorithm>

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFile>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>
#include <QTabWidget>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "Language.h"
#include "core/Provenance.h"

namespace {

QString resourceText(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QLabel* textLine(QWidget* parent, const QString& name, const QString& text)
{
    auto* l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("about.") + name);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    return l;
}

QPixmap appIcon(int px, qreal dpr)
{
    QPixmap pm(QSize(px, px) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QSvgRenderer svg(QStringLiteral(":/legal/app-icon.svg"));
    if (svg.isValid()) {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        svg.render(&p, QRectF(0, 0, px, px));
    }
    return pm;
}

}  // namespace

QString AboutDialog::thirdPartyText()
{
    // NOTICE's list first, then each licence in full, under its component's name.
    QString text = resourceText(QStringLiteral(":/legal/NOTICE"));
    const struct {
        const char* title;
        const char* file;
    } licences[] = {
        {"openNURBS (with zlib)", ":/legal/opennurbs-LICENSE.txt"},
        {"Noto Sans SC", ":/legal/OFL-NotoSansSC.txt"},
        {"IBM Plex Mono", ":/legal/OFL-IBMPlexMono.txt"},
        {"three.js (MIT)", ":/legal/three-LICENSE.txt"},  // card THREE-RENDER: the render window
        {"OpenSKP (MIT)", ":/legal/openskp-LICENSE.txt"},  // docs/commands/skp.md: SketchUp files
        {"miniz (MIT)", ":/legal/miniz-LICENSE.txt"},
        {"esbuild (MIT)", ":/legal/esbuild-LICENSE.txt"},  // card THREE-JS, item 1: newer JavaScript in scripts
        {"Rapier (Apache-2.0)", ":/legal/rapier-LICENSE.txt"},  // card THREE-PHYS: the render window's physics
    };
    for (const auto& l : licences) {
        const QString body = resourceText(QString::fromLatin1(l.file));
        if (body.isEmpty()) continue;
        text += QStringLiteral("\n\n==================== %1 ====================\n\n").arg(QString::fromLatin1(l.title)) + body;
    }
    text += QStringLiteral("\n\n==================== Qt 6, Open CASCADE Technology, oneTBB ====================\n\n"
                           "GNU LGPL 3.0: https://www.gnu.org/licenses/lgpl-3.0.html\n"
                           "GNU LGPL 2.1: https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html\n"
                           "Open CASCADE exception: https://dev.opencascade.org/resources/licensing\n"
                           "Apache License 2.0: https://www.apache.org/licenses/LICENSE-2.0\n");
    return text;
}

AboutDialog::AboutDialog(QWidget* parent)
    : QDialog(parent)
{
    namespace pv = dn::provenance;
    setObjectName(QStringLiteral("aboutSophicfire"));
    setWindowTitle(qtr("About Sophicfire"));
    auto* v = new QVBoxLayout(this);
    v->setSpacing(6);

    auto* head = new QHBoxLayout;
    auto* icon = new QLabel(this);
    icon->setObjectName(QStringLiteral("about.icon"));
    icon->setPixmap(appIcon(72, devicePixelRatioF()));
    icon->setFixedSize(76, 76);
    head->addWidget(icon, 0, Qt::AlignTop);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    QLabel* name = textLine(this, QStringLiteral("name"), QString::fromUtf8(pv::appName()));
    QFont big = name->font();
    big.setPointSizeF(big.pointSizeF() * 1.6);
    big.setBold(true);
    name->setFont(big);
    titles->addWidget(name);
    titles->addWidget(textLine(this, QStringLiteral("version"), qtr("Version %1", QString::fromUtf8(pv::version()))));
    QLabel* build = textLine(this, QStringLiteral("build"), qtr("Build %1", QString::fromUtf8(pv::buildId())));
    build->setToolTip(QString::fromUtf8(pv::record()));
    titles->addWidget(build);
    titles->addWidget(textLine(this, QStringLiteral("copyright"), QString::fromUtf8(pv::copyright())));
    head->addLayout(titles, 1);
    v->addLayout(head);

    QLabel* licence = textLine(this, QStringLiteral("licence"),
                               qtr("Free and open-source software under the Mozilla Public License 2.0 (MPL-2.0). "
                                   "<a href=\"#licence\">Full text</a> · <a href=\"%1\">mozilla.org/MPL/2.0</a>",
                                   QString::fromUtf8(pv::licenceUrl())));
    licence->setTextFormat(Qt::RichText);
    licence->setOpenExternalLinks(false);
    connect(licence, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link == u"#licence") showLicence();
        else QDesktopServices::openUrl(QUrl(link));  // only when the user clicks it
    });
    v->addWidget(licence);
    v->addWidget(textLine(this, QStringLiteral("trademark"),
                          qtr("\"Sophicfire\" and its logo are trademarks of %1. The MPL-2.0 grants no trademark rights "
                              "(section 2.3): a fork must use another name and logo.",
                              QString::fromUtf8(pv::author()))));

    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("about.tabs"));
    m_thirdParty = new QTextBrowser(m_tabs);
    m_thirdParty->setObjectName(QStringLiteral("about.thirdParty"));
    m_thirdParty->setPlainText(thirdPartyText());
    m_thirdParty->setLineWrapMode(QTextEdit::WidgetWidth);
    m_tabs->addTab(m_thirdParty, qtr("Third-party licences"));
    m_licence = new QTextBrowser(m_tabs);
    m_licence->setObjectName(QStringLiteral("about.licenceText"));
    m_licence->setPlainText(resourceText(QStringLiteral(":/legal/LICENSE")));
    m_tabs->addTab(m_licence, qtr("Licence (MPL-2.0)"));
    QFont mono = m_thirdParty->font();
    mono.setStyleHint(QFont::Monospace);
    mono.setFamilies({QStringLiteral("Menlo"), QStringLiteral("Consolas")});
    mono.setPointSizeF(std::max(9.0, mono.pointSizeF() - 1));
    m_thirdParty->setFont(mono);
    m_licence->setFont(mono);
    v->addWidget(m_tabs, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    resize(640, 560);
}

QString AboutDialog::line(const QString& which) const
{
    const auto* l = findChild<QLabel*>(QStringLiteral("about.") + which);
    return l ? l->text() : QString();
}

void AboutDialog::showLicence()
{
    m_tabs->setCurrentWidget(m_licence);
}
