// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Grab (NodePhysicsUi.h; docs/commands/physics_nodes.md): while a Live Solver plays, a left drag that starts on one of
// its particles in a viewport pulls that particle along a plane facing the view; letting go lets it go. Everywhere else
// the viewport does what it always does.
#include <QApplication>
#include <QMouseEvent>
#include <QPointer>

#include "Language.h"
#include "NodeEditor.h"
#include "NodePhysicsUi.h"
#include "ViewportWidget.h"
#include "core/nodes/Physics.h"

namespace ph = dn::nodes::physics;

namespace {

class GrabFilter : public QObject {
public:
    explicit GrabFilter(NodeEditorWindow* editor) : QObject(editor), m_editor(editor) { setObjectName(QStringLiteral("physicsGrab")); }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        const QEvent::Type t = e->type();
        if (t != QEvent::MouseButtonPress && t != QEvent::MouseMove && t != QEvent::MouseButtonRelease) return false;
        auto* vp = qobject_cast<ViewportWidget*>(o);
        if (!vp || !m_editor || !m_editor->previewShown()) return false;
        auto* me = static_cast<QMouseEvent*>(e);
        const QPointF at = me->position();
        if (t == QEvent::MouseButtonPress) {
            if (me->button() != Qt::LeftButton || me->modifiers() != Qt::NoModifier) return false;
            return start(vp, at);
        }
        ph::Live* live = held();
        if (!live) return false;
        if (t == QEvent::MouseMove) {
            // Card 72D: the drag plane and target are the solver's shared helpers (batch 63's cloth drags the same way).
            ON_3dPoint target;
            if (ph::dragTarget(vp->viewRay(at), m_plane, target)) live->solver.hold(m_particle, target);
            nudge();
            return true;
        }
        if (me->button() == Qt::LeftButton) {
            live->solver.release();
            m_key = 0;
            nudge();
            return true;
        }
        return false;
    }

private:
    // The playing live solver's particle under the mouse (within 8 pixels), held where it is.
    bool start(ViewportWidget* vp, const QPointF& at)
    {
        double best = 8.0;
        std::uint64_t key = 0;
        int particle = -1;
        for (auto& [k, live] : ph::lives()) {
            if (!live.playing || !m_editor->graph().node(k / 64)) continue;
            const auto& pos = live.solver.positions();
            for (size_t i = 0; i < pos.size(); ++i) {
                const QPointF s = vp->worldToScreen(pos[i]);
                const double d = std::hypot(s.x() - at.x(), s.y() - at.y());
                if (d < best) best = d, key = k, particle = int(i);
            }
        }
        if (particle < 0) return false;
        ph::Live& live = ph::lives()[key];
        const ON_3dPoint p = live.solver.positions()[particle];
        m_plane = ph::dragPlane(vp->viewRay(at), p);
        m_key = key;
        m_particle = particle;
        live.solver.hold(particle, p);
        m_editor->say(qtr("Dragging particle %1 of the Live Solver.", particle));
        nudge();
        return true;
    }
    ph::Live* held()
    {
        if (!m_key) return nullptr;
        ph::Live* l = nullptr;
        if (auto it = ph::lives().find(m_key); it != ph::lives().end()) l = &it->second;
        if (!l || l->solver.held() != m_particle) {
            m_key = 0;
            return nullptr;
        }
        return l;
    }
    // Keeps the frames coming (the solver is no longer at rest).
    void nudge()
    {
        if (m_editor) physicsAfterCompute(m_editor);
    }
    QPointer<NodeEditorWindow> m_editor;
    std::uint64_t m_key = 0;
    int m_particle = -1;
    ON_Plane m_plane;
};

}  // namespace

void installPhysicsGrab(NodeEditorWindow* editor)
{
    if (!editor || editor->findChild<QObject*>(QStringLiteral("physicsGrab"))) return;
    qApp->installEventFilter(new GrabFilter(editor));
}
