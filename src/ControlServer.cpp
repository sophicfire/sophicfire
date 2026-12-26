// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ControlServer.h"
#include "AppAwake.h"  // card 56B

#include <QPointer>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include "AppPlaces.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>

ControlServer::ControlServer(Handler handler, QObject* parent) : QObject(parent), m_handler(std::move(handler)) {}

ControlServer::~ControlServer() { stop(); }

QString ControlServer::defaultPath()
{
    return dn::defaultControlChannel();
}

bool ControlServer::listening() const { return m_server && m_server->isListening(); }

bool ControlServer::start(const QString& given, QString* why)
{
    stop();
    const QString path = dn::controlChannelName(given);
#ifndef Q_OS_WIN  // a named pipe there: no file, no folder
    const QFileInfo fi(path);
    // A socket file's path is limited (104 bytes on macOS).
    if (QFile::encodeName(fi.absoluteFilePath()).size() > 103) {
        if (why) *why = QStringLiteral("The socket path is too long (at most 103 bytes): %1").arg(fi.absoluteFilePath());
        return false;
    }
    // The folder only this user can enter, the socket only this user can open. Only a folder of our own is narrowed
    // (DNURBS's, or one made here), never one given that holds other things.
    const bool ours = !QFileInfo::exists(fi.absolutePath()) || fi.absolutePath() == QFileInfo(defaultPath()).absolutePath();
    QDir().mkpath(fi.absolutePath());
    if (ours) QFile::setPermissions(fi.absolutePath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#endif
    // Another DNURBS already answering there: leave it.
    {
        QLocalSocket probe;
        probe.connectToServer(path);
        if (probe.waitForConnected(200)) {
            if (why) *why = QStringLiteral("Another Sophicfire window already has AI control on.");
            return false;
        }
    }
    QLocalServer::removeServer(path);  // a socket file left by a DNURBS that quit
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(path)) {
        if (why) *why = m_server->errorString();
        delete m_server;
        m_server = nullptr;
        return false;
    }
    m_path = path;
    connect(m_server, &QLocalServer::newConnection, this, [this, server = m_server] {
        while (QLocalSocket* s = server->nextPendingConnection()) {
            // Deleted once gone, but never while its request is still being handled: a request answered early (its
            // window waits for the user) lets the client hang up while the handler runs on in that window's event
            // loop, and deleting the socket then crashed DNURBS when the handler returned (2026-11-16).
            connect(s, &QLocalSocket::disconnected, s, [s] {
                if (s->property("dnBusy").toBool()) s->setProperty("dnGone", true);
                else s->deleteLater();
            });
            connect(s, &QLocalSocket::readyRead, this, [this, s] {
                // Read when the request being handled is done; batch 31C (docs/commands/ai_native_plan_check.md): or
                // at once when that one was answered already (a file command waiting for the user's answer), so the
                // client can ask get_state meanwhile instead of waiting for the user.
                const bool nested = s->property("dnBusy").toBool();
                if (nested && !s->property("dnAnswered").toBool()) return;
                if (!nested) s->setProperty("dnBusy", true);
                // 修正 2026-11-19: guarded too, since the request may close its own window (Close), which deletes
                // this server and its sockets before the handler returns; touching them then crashed DNURBS and took
                // every other window with it.
                struct Done {
                    QPointer<QLocalSocket> s;
                    bool nested = false;
                    ~Done()
                    {
                        if (!s || nested) return;
                        s->setProperty("dnBusy", false);
                        s->setProperty("dnAnswered", false);
                        if (s->property("dnGone").toBool()) s->deleteLater();
                        // 修正 2026-11-19 (docs/commands/mcp.md): a request that came while this one was handled (a
                        // window's loop ran inside it) is read now; its readyRead had passed and would not come again.
                        else if (s->canReadLine()) {
                            const QPointer<QLocalSocket> again(s);
                            QTimer::singleShot(0, s, [again] {
                                if (again) emit again->readyRead();
                            });
                        }
                    }
                } done{s, nested};
                // The handler may run the event loop (a command's window, a long wait); the client may give up and
                // close meanwhile, deleting the socket: guarded, so the answer is then dropped instead of written to a
                // socket that is gone (a crash seen 2026-11-14).
                const QPointer<QLocalSocket> alive(s);
                while (alive && s->canReadLine()) {
                    const QByteArray line = s->readLine().trimmed();
                    if (line.isEmpty()) continue;
                    QJsonParseError err;
                    const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
                    QJsonObject reply;
                    if (!m_server)  // turned off while this connection stayed open
                        reply = {{"ok", false}, {"error", QStringLiteral("AI control is off in Sophicfire.")}};
                    else if (err.error != QJsonParseError::NoError || !doc.isObject())
                        reply = {{"ok", false}, {"error", QStringLiteral("not a JSON object: %1").arg(err.errorString())}};
                    else {
                        // Requests may nest (a window's event loop runs inside the handler and takes the next one):
                        // the one being handled kept for answerNow, the outer one put back after.
                        const QPointer<QLocalSocket> outer = m_current;
                        const bool outerAnswered = m_answered;
                        const QJsonValue outerSeq = m_seq;
                        const bool outerProgress = m_wantsProgress;
                        m_wantsProgress = doc.object().value(QStringLiteral("want_progress")).toBool();  // 2026-12-24
                        m_current = s;
                        m_answered = false;
                        m_seq = doc.object().value(QStringLiteral("seq"));  // 2026-12-23: given back with the answer
                        const QJsonValue seq = m_seq;
                        s->setProperty("dnAnswered", false);
                        const QPointer<ControlServer> self(this);
                        dn::awake::touch();  // card 56B: no App Nap while an AI client is working (and for a while after)
                        reply = m_handler(doc.object());
                        if (!seq.isUndefined()) reply["seq"] = seq;
                        if (alive && nested) s->setProperty("dnAnswered", true);  // the outer one stays answered
                        if (!self) {
                            // Its window closed (Close) and took this server with it: the answer is still written,
                            // and nothing after it is read.
                            if (alive && s->state() == QLocalSocket::ConnectedState) {
                                s->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + "\n");
                                s->flush();
                            }
                            return;
                        }
                        const bool early = m_answered;
                        m_current = outer;
                        m_answered = outerAnswered;
                        m_seq = outerSeq;
                        m_wantsProgress = outerProgress;
                        if (early) continue;  // answered already, when its window opened
                    }
                    if (!alive || s->state() != QLocalSocket::ConnectedState) return;
                    s->write(QJsonDocument(reply).toJson(QJsonDocument::Compact));
                    s->write("\n");
                    s->flush();
                }
            });
        }
    });
    return true;
}

void ControlServer::serveAnswered()
{
    if (!m_server) return;
    for (QLocalSocket* s : m_server->findChildren<QLocalSocket*>())
        if (s->property("dnBusy").toBool() && s->property("dnAnswered").toBool() && s->canReadLine()) emit s->readyRead();
}

bool ControlServer::answerNow(const QJsonObject& reply)
{
    if (!m_current || m_answered) return false;
    m_answered = true;
    m_current->setProperty("dnAnswered", true);  // batch 31C: its connection's next request is read at once
    if (m_current->state() != QLocalSocket::ConnectedState) return false;
    QJsonObject numbered = reply;
    if (!m_seq.isUndefined()) numbered["seq"] = m_seq;  // 2026-12-23
    m_current->write(QJsonDocument(numbered).toJson(QJsonDocument::Compact));
    m_current->write("\n");
    m_current->flush();
    return true;
}

void ControlServer::progress(const QString& what, double fraction)
{
    if (!m_wantsProgress || !m_current || m_answered || m_current->state() != QLocalSocket::ConnectedState) return;
    if (m_progressSent.isValid() && m_progressSent.elapsed() < 500 && what == m_progressWhat) return;
    m_progressSent.restart();
    m_progressWhat = what;
    QJsonObject line{{"progress", QJsonObject{{"what", what}, {"fraction", fraction}}}};
    if (!m_seq.isUndefined()) line["seq"] = m_seq;
    m_current->write(QJsonDocument(line).toJson(QJsonDocument::Compact));
    m_current->write("\n");
    m_current->flush();
}

void ControlServer::stop()
{
    if (m_server) {
        // Its connections are let go first, each deleted later: one may be in the middle of its own signal (the request
        // that closed this window), and deleting it there with the server crashed DNURBS (修正 2026-11-19).
        for (QLocalSocket* s : m_server->findChildren<QLocalSocket*>(Qt::FindDirectChildrenOnly)) {
            s->setParent(nullptr);
            if (s->property("dnBusy").toBool()) s->setProperty("dnGone", true);  // its request's end deletes it
            else s->deleteLater();
        }
        // Later, not now: this may be called while answering a request on one of its connections (Allow AI Control
        // turned off through the channel), which must still get its answer.
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
    if (!m_path.isEmpty()) QLocalServer::removeServer(m_path);
    m_path.clear();
}
