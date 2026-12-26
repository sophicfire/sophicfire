// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "code/CodeTranspile.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStringList>

#include <list>
#include <mutex>
#include <utility>

namespace dn::code {

QString esbuildPath()
{
#if defined(Q_OS_WIN)
    static const QString file = QStringLiteral("esbuild.exe");
    static const QString platform = QStringLiteral("win32-x64");
#elif defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
    static const QString file = QStringLiteral("esbuild");
    static const QString platform = QStringLiteral("darwin-arm64");
#elif defined(Q_OS_MACOS)
    static const QString file = QStringLiteral("esbuild");
    static const QString platform = QStringLiteral("darwin-x64");
#else
    static const QString file = QStringLiteral("esbuild");
    static const QString platform = QStringLiteral("linux-x64");
#endif
    QStringList candidates;
    if (const QByteArray env = qgetenv("DNURBS_ESBUILD"); !env.isEmpty()) candidates << QString::fromLocal8Bit(env);  // tests: "none" = not installed
#ifdef DNURBS_SOURCE_DIR
    candidates << QStringLiteral(DNURBS_SOURCE_DIR "/third_party/esbuild/") + platform + u'/' + file;
#endif
    if (QCoreApplication::instance()) {
        const QString app = QCoreApplication::applicationDirPath();
        candidates << app + QStringLiteral("/../Resources/esbuild/") + file << app + QStringLiteral("/esbuild/") + file;
    }
    for (const QString& c : candidates) {
        if (c == u"none") return {};
        const QFileInfo f(QDir::cleanPath(c));
        if (f.isFile() && f.isExecutable()) return f.absoluteFilePath();
    }
    return {};
}

namespace {

// The source map's "mappings" (base64 VLQ): for each line of the output, the source line (from 1) of its first piece.
std::vector<int> linesOf(const QByteArray& mappings)
{
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int digit[256];
    for (int& d : digit) d = -1;
    for (int i = 0; i < 64; ++i) digit[static_cast<unsigned char>(alphabet[i])] = i;
    std::vector<int> lines(1, 0);
    long long srcLine = 0;
    int field = 0;       // which number of the piece comes next
    long long value = 0;
    int shift = 0;
    for (const char ch : mappings) {
        if (ch == ';' || ch == ',') {
            field = 0;
            if (ch == ';') lines.push_back(0);
            continue;
        }
        const int d = digit[static_cast<unsigned char>(ch)];
        if (d < 0) continue;
        value |= static_cast<long long>(d & 31) << shift;
        if (d & 32) {
            shift += 5;
            continue;
        }
        const long long n = (value & 1) ? -(value >> 1) : (value >> 1);
        value = 0;
        shift = 0;
        if (field == 2) {  // 0 column, 1 source file, 2 source line, 3 source column, 4 name
            srcLine += n;
            if (lines.back() == 0) lines.back() = static_cast<int>(srcLine) + 1;
        }
        ++field;
    }
    return lines;
}

Transpiled runEsbuild(const QString& body)
{
    Transpiled t;
    const QString program = esbuildPath();
    if (program.isEmpty()) {
        t.missing = true;
        t.error = QStringLiteral("esbuild is not installed with this Sophicfire (third_party/esbuild), so only ES2016 syntax runs");
        return t;
    }
    QElapsedTimer timer;
    timer.start();
    QProcess p;
    p.start(program, {QStringLiteral("--target=es2016"), QStringLiteral("--loader=js"), QStringLiteral("--sourcemap=inline"),
                      QStringLiteral("--sourcefile=dnurbs-script"), QStringLiteral("--log-level=error"), QStringLiteral("--color=false")});
    if (!p.waitForStarted(5000)) {
        t.error = QStringLiteral("esbuild did not start (%1)").arg(p.errorString());
        return t;
    }
    p.write(body.toUtf8());
    p.closeWriteChannel();
    if (!p.waitForFinished(20000)) {
        p.kill();
        p.waitForFinished(2000);
        t.error = QStringLiteral("esbuild did not finish in 20 s");
        return t;
    }
    const QByteArray out = p.readAllStandardOutput();
    const QString err = QString::fromUtf8(p.readAllStandardError());
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        // "✘ [ERROR] Expected ";" but found "x"\n\n    dnurbs-script:3:5:\n ..."
        static const QRegularExpression msg(QStringLiteral("\\[ERROR\\]\\s*([^\\n]+)"));
        static const QRegularExpression at(QStringLiteral("dnurbs-script:(\\d+):(\\d+)"));
        const auto m = msg.match(err);
        const auto a = at.match(err);
        t.error = m.hasMatch() ? m.captured(1).trimmed() : err.trimmed().left(300);
        if (t.error.isEmpty()) t.error = QStringLiteral("esbuild failed (exit %1)").arg(p.exitCode());
        if (a.hasMatch()) t.errorLine = a.captured(1).toInt();
        return t;
    }
    static const QByteArray marker = QByteArrayLiteral("//# sourceMappingURL=data:application/json;base64,");
    const qsizetype cut = out.lastIndexOf(marker);
    if (cut < 0) {
        t.error = QStringLiteral("esbuild gave no source map");
        return t;
    }
    const QJsonObject map = QJsonDocument::fromJson(QByteArray::fromBase64(out.mid(cut + marker.size()).trimmed())).object();
    t.lines = linesOf(map.value(QStringLiteral("mappings")).toString().toLatin1());
    t.code = QString::fromUtf8(out.left(cut));
    t.ok = true;
    t.ms = double(timer.nsecsElapsed()) / 1e6;
    return t;
}

}  // namespace

Transpiled transpileScript(const QString& body)
{
    static std::mutex mu;
    static std::list<std::pair<QByteArray, Transpiled>> cache;  // newest first
    const QByteArray key = QCryptographicHash::hash(body.toUtf8(), QCryptographicHash::Sha256);
    {
        std::lock_guard<std::mutex> lock(mu);
        for (auto it = cache.begin(); it != cache.end(); ++it) {
            if (it->first != key) continue;
            Transpiled t = it->second;
            t.ms = 0;
            cache.splice(cache.begin(), cache, it);
            return t;
        }
    }
    Transpiled t = runEsbuild(body);
    if (t.ok || t.errorLine > 0) {  // a failure to run esbuild at all is tried again next time
        std::lock_guard<std::mutex> lock(mu);
        cache.emplace_front(key, t);
        if (cache.size() > 64) cache.pop_back();
    }
    return t;
}

int writtenLine(const Transpiled& t, int line)
{
    for (std::size_t i = line > 0 ? std::size_t(line - 1) : 0; i < t.lines.size(); ++i)
        if (t.lines[i] > 0) return t.lines[i];
    return 0;
}

const char* scriptPolyfills()
{
    return R"JS((function () {
  'use strict';
  var G = Function('return this')();
  function add(target, name, fn) {
    if (typeof target[name] === 'function') return;
    Object.defineProperty(target, name, { value: fn, writable: true, configurable: true, enumerable: false });
  }
  if (typeof G.globalThis === 'undefined') Object.defineProperty(G, 'globalThis', { value: G, writable: true, configurable: true, enumerable: false });
  function index(n, len) { n = Math.trunc(Number(n)) || 0; return n < 0 ? n + len : n; }
  function flatten(out, arr, depth) {
    for (var i = 0; i < arr.length; i++) {
      if (!(i in arr)) continue;
      var v = arr[i];
      if (depth > 0 && Array.isArray(v)) flatten(out, v, depth - 1); else out.push(v);
    }
    return out;
  }
  add(Array.prototype, 'flat', function (depth) { return flatten([], this, depth === undefined ? 1 : Math.trunc(Number(depth)) || 0); });
  add(Array.prototype, 'flatMap', function (fn, self) {
    var out = [];
    for (var i = 0; i < this.length; i++) {
      if (!(i in this)) continue;
      var v = fn.call(self, this[i], i, this);
      if (Array.isArray(v)) for (var k = 0; k < v.length; k++) out.push(v[k]); else out.push(v);
    }
    return out;
  });
  add(Array.prototype, 'at', function (n) { var i = index(n, this.length); return i >= 0 && i < this.length ? this[i] : undefined; });
  add(Array.prototype, 'findLastIndex', function (fn, self) {
    for (var i = this.length - 1; i >= 0; i--) if (fn.call(self, this[i], i, this)) return i;
    return -1;
  });
  add(Array.prototype, 'findLast', function (fn, self) {
    for (var i = this.length - 1; i >= 0; i--) if (fn.call(self, this[i], i, this)) return this[i];
    return undefined;
  });
  add(Object, 'fromEntries', function (entries) {
    var out = {};
    for (var e of entries) out[e[0]] = e[1];
    return out;
  });
  add(Object, 'hasOwn', function (o, key) { return Object.prototype.hasOwnProperty.call(Object(o), key); });
  add(String.prototype, 'at', function (n) { var s = String(this), i = index(n, s.length); return i >= 0 && i < s.length ? s.charAt(i) : undefined; });
  add(String.prototype, 'trimStart', function () { return String(this).replace(/^\s+/, ''); });
  add(String.prototype, 'trimEnd', function () { return String(this).replace(/\s+$/, ''); });
  add(String.prototype, 'replaceAll', function (what, by) {
    var s = String(this);
    if (what instanceof RegExp) {
      if (what.flags.indexOf('g') < 0) throw new TypeError('replaceAll must be called with a global RegExp');
      return s.replace(what, by);
    }
    what = String(what);
    var out = '', from = 0, step = Math.max(1, what.length), at = s.indexOf(what, 0);
    while (at >= 0) {
      out += s.slice(from, at) + (typeof by === 'function' ? String(by(what, at, s)) : String(by).replace(/\$\$/g, '$'));
      from = at + what.length;
      at = s.indexOf(what, at + step);
    }
    return out + s.slice(from);
  });
})();)JS";
}

}  // namespace dn::code
