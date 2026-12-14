// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "WindowLayouts.h"

#include <QSettings>
#include <QSplitter>
#include <QVariantList>
#include <QVariantMap>
#include <QWidget>

namespace {
const QString kKey = QStringLiteral("windowLayouts/all");

QVariantList all(QSettings& s) { return s.value(kKey).toList(); }

int find(const QVariantList& list, const QString& name)
{
    for (int i = 0; i < list.size(); ++i)
        if (list[i].toMap().value(QStringLiteral("name")).toString().compare(name.trimmed(), Qt::CaseInsensitive) == 0) return i;
    return -1;
}

QVariantMap toMap(const QString& name, const WindowLayoutState& st)
{
    QVariantMap m;
    m[QStringLiteral("name")] = name.trimmed();
    m[QStringLiteral("geometry")] = st.geometry;
    QVariantList sp;
    for (const QList<int>& sizes : st.splitters) {
        QVariantList one;
        for (int v : sizes) one << v;
        sp << QVariant(one);
    }
    m[QStringLiteral("splitters")] = sp;
    m[QStringLiteral("panel")] = st.panel;
    m[QStringLiteral("toolTab")] = st.toolTab;
    return m;
}

WindowLayoutState fromMap(const QVariantMap& m)
{
    WindowLayoutState st;
    st.geometry = m.value(QStringLiteral("geometry")).toByteArray();
    for (const QVariant& one : m.value(QStringLiteral("splitters")).toList()) {
        QList<int> sizes;
        for (const QVariant& v : one.toList()) sizes << v.toInt();
        st.splitters << sizes;
    }
    st.panel = m.value(QStringLiteral("panel"), -1).toInt();
    st.toolTab = m.value(QStringLiteral("toolTab"), -1).toInt();
    return st;
}
}  // namespace

namespace WindowLayouts {

QStringList names(QSettings& s)
{
    QStringList out;
    for (const QVariant& v : all(s)) out << v.toMap().value(QStringLiteral("name")).toString();
    return out;
}

void save(QSettings& s, const QString& name, const WindowLayoutState& state)
{
    QVariantList list = all(s);
    const int i = find(list, name);
    if (i >= 0) list[i] = toMap(name, state);
    else list << toMap(name, state);
    s.setValue(kKey, list);
    s.sync();
}

bool load(QSettings& s, const QString& name, WindowLayoutState& state)
{
    const QVariantList list = all(s);
    const int i = find(list, name);
    if (i < 0) return false;
    state = fromMap(list[i].toMap());
    return true;
}

bool remove(QSettings& s, const QString& name)
{
    QVariantList list = all(s);
    const int i = find(list, name);
    if (i < 0) return false;
    list.removeAt(i);
    s.setValue(kKey, list);
    s.sync();
    return true;
}

WindowLayoutState capture(const QWidget* window, const QList<QSplitter*>& splitters, int panel, int toolTab)
{
    WindowLayoutState st;
    if (window) st.geometry = window->saveGeometry();
    for (const QSplitter* sp : splitters) st.splitters << (sp ? sp->sizes() : QList<int>());
    st.panel = panel;
    st.toolTab = toolTab;
    return st;
}

void apply(const WindowLayoutState& state, QWidget* window, const QList<QSplitter*>& splitters)
{
    if (window && !state.geometry.isEmpty()) window->restoreGeometry(state.geometry);
    for (int i = 0; i < splitters.size() && i < state.splitters.size(); ++i)
        if (splitters[i] && state.splitters[i].size() == splitters[i]->count()) splitters[i]->setSizes(state.splitters[i]);
}

}  // namespace WindowLayouts
