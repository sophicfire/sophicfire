// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card I3D (docs/commands/image_to_3d_launcher.md): the Image to 3D window, opened by its icon in the AI row under the
// viewports, Tools > Image to 3D... or ImageTo3D typed. Above, the image-to-3D platforms, one row each (name, one line,
// Open: the system browser, nothing embedded, uploaded or kept); below, Import generated result..., which brings the
// downloaded mesh back through the existing Import with Orient=Yes and the reference state, onto the layer
// "Image to 3D", sized to an optional known height, and shows what it did in one line.
//
// The platforms are read from data/image_to_3d/platforms.json each time the window is shown, so adding or removing one
// needs no rebuild: DNURBS_IMAGE_TO_3D_PLATFORMS=<file> first (tests), then the source tree's data folder, then the copy
// built in (:/image_to_3d/platforms.json) when the program runs without its sources.

#include <QDialog>
#include <QString>
#include <QUrl>
#include <functional>
#include <vector>

class QLabel;
class QLineEdit;
class QVBoxLayout;

struct ImageTo3DPlatform {
    QString id, name, nameZh, url, line, lineZh;
    int order = 0;
};

// The platforms in order; `source` gets the file read, `error` what was wrong (an empty list then).
std::vector<ImageTo3DPlatform> imageTo3DPlatforms(QString* source = nullptr, QString* error = nullptr);

// Opens a platform's page in the system browser; with DNURBS_OPEN_URL_LOG=<file> it appends the address to that file
// instead (tests: no browser opened).
bool imageTo3DOpenUrl(const QUrl& url);

class ImageTo3DDialog : public QDialog {
    Q_OBJECT
public:
    struct Hooks {
        std::function<bool(const QUrl&)> openUrl;                         // default imageTo3DOpenUrl
        std::function<QString(const QString& path, double height)> import;  // the result line, shown in the window
        std::function<QString()> chooseFile;                               // default: a file window
    };
    ImageTo3DDialog(QWidget* parent, Hooks hooks);

    void reload();                         // the platforms read again
    int platformCount() const { return m_count; }
    void setResult(const QString& line);   // the line under the import button
    QString result() const;
    double knownHeight() const;            // 0: empty (not scaled)
    void importFile(const QString& path);  // as the button does after the file is chosen

protected:
    void showEvent(QShowEvent* e) override;

private:
    Hooks m_hooks;
    QVBoxLayout* m_rows = nullptr;
    QLabel* m_source = nullptr;
    QLineEdit* m_height = nullptr;
    QLabel* m_result = nullptr;
    int m_count = 0;
};
