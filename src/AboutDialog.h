// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Help > About Sophicfire (card PROV, docs/legal/provenance.md): the name, version and build id, the copyright line, the
// licence with a link to its full text, the trademark note, and the third-party licences in a scrolling page. The
// texts come from the program's resources (:/legal/: NOTICE, LICENSE and the third-party licence files) and from
// core/Provenance.h. One window, shown again when asked a second time.

#include <QDialog>

class QTabWidget;
class QTextBrowser;

class AboutDialog : public QDialog {
    Q_OBJECT
public:
    explicit AboutDialog(QWidget* parent = nullptr);

    // The window's lines, as shown (for the tests): name, version, build, copyright, licence, trademark.
    QString line(const QString& which) const;
    QTextBrowser* thirdParty() const { return m_thirdParty; }
    QTextBrowser* licenceText() const { return m_licence; }
    void showLicence();  // the licence's full text in front (the link in the licence line)

    // The third-party page's text: NOTICE's list and each licence file in full.
    static QString thirdPartyText();

private:
    QTabWidget* m_tabs = nullptr;
    QTextBrowser* m_thirdParty = nullptr;
    QTextBrowser* m_licence = nullptr;
};
