// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The local control channel (docs/commands/control_channel.md): a socket file only this user can open, through which
// an AI client (tools/dnurbs_ctl.py, later an MCP server) sees and works DNURBS's window. One JSON object per line in,
// one per line out. Off unless the user turns it on (Tools > Allow AI Control).

#include <functional>

#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>
#include <QObject>
#include <QString>

class QLocalServer;

class ControlServer : public QObject {
    Q_OBJECT
public:
    using Handler = std::function<QJsonObject(const QJsonObject&)>;
    ControlServer(Handler handler, QObject* parent = nullptr);
    ~ControlServer() override;

    // The socket file: ~/Library/Application Support/Sophicfire/control.sock, or another path (for a test instance).
    static QString defaultPath();
    // Listens at `path` (its folder made only this user's). False with `why` (e.g. another DNURBS has it).
    bool start(const QString& path, QString* why = nullptr);
    void stop();
    bool listening() const;
    QString path() const { return m_path; }
    // While a request is being answered: answers it now (a window it opened waits for the user, so the client is not
    // left waiting; the handler's own answer later is dropped). False when there is none or it was answered already.
    bool answerNow(const QJsonObject& reply);
    bool answering() const { return !m_current.isNull() && !m_answered; }
    // Batch 31C (docs/commands/ai_native_plan_check.md): while a handler waits in its own loop (a file command waiting
    // for the user) after its request was answered, the same client's next requests are read and answered (Qt does not
    // tell a socket's readyRead again while its slot is still running).
    void serveAnswered();
    // The connection whose request is being handled (nullptr outside a request).
    QLocalSocket* current() const { return m_current; }

private:
    QPointer<QLocalSocket> m_current;  // the connection whose request is being handled (gone if the client left)
    bool m_answered = false;
    Handler m_handler;
    QLocalServer* m_server = nullptr;
    QString m_path;
};
