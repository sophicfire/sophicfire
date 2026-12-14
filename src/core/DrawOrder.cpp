// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/DrawOrder.h"

#include <algorithm>
#include <set>

namespace dn {

namespace {

bool before(const Object& a, const Object& b)
{
    return a.drawOrder != b.drawOrder ? a.drawOrder < b.drawOrder : a.id < b.id;
}

// The rectangle an object covers seen along the plane's normal, in the plane's x and y.
struct Extent {
    double x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    bool overlaps(const Extent& o, double tol) const
    {
        return x0 <= o.x1 + tol && o.x0 <= x1 + tol && y0 <= o.y1 + tol && o.y0 <= y1 + tol;
    }
};

Extent extentOf(const Object& o, const ON_Plane& plane)
{
    Extent e;
    const ON_BoundingBox box = o.geometry->BoundingBox();
    if (!box.IsValid()) return e;
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    e = {1e300, 1e300, -1e300, -1e300};
    for (const ON_3dPoint& c : corners) {
        const ON_3dVector v = c - plane.origin;
        const double x = v * plane.xaxis, y = v * plane.yaxis;
        e.x0 = std::min(e.x0, x), e.x1 = std::max(e.x1, x);
        e.y0 = std::min(e.y0, y), e.y1 = std::max(e.y1, y);
    }
    return e;
}

using Key = std::pair<int, ObjectId>;  // (draw order, id): the list is drawn in increasing keys

// Mends the keys from `from` up so each is above the one before it, raising numbers; returns how many it changed.
int mendUp(std::vector<Key>& keys, size_t from)
{
    int changed = 0;
    for (size_t i = from; i < keys.size(); ++i) {
        if (keys[i] > keys[i - 1]) {
            if (i > from) break;  // in order, and so is everything after it
            continue;
        }
        keys[i].first = keys[i].second > keys[i - 1].second ? keys[i - 1].first : keys[i - 1].first + 1;
        ++changed;
    }
    return changed;
}

// The same from `from` down, lowering numbers.
int mendDown(std::vector<Key>& keys, long from)
{
    int changed = 0;
    for (long i = from; i >= 0; --i) {
        const size_t k = size_t(i);
        if (keys[k] < keys[k + 1]) {
            if (i < from) break;
            continue;
        }
        keys[k].first = keys[k].second < keys[k + 1].second ? keys[k + 1].first : keys[k + 1].first - 1;
        ++changed;
    }
    return changed;
}

// Moves one object in the draw list next to `next`, above it (`up`) or below it. The list is then mended by raising
// numbers above the gap or lowering them below it, whichever renumbers fewer objects (on a tie, the moved one's side).
void moveNextTo(Document& doc, ObjectId moving, ObjectId next, bool up)
{
    std::vector<ObjectId> list = drawOrderIds(doc);
    list.erase(std::find(list.begin(), list.end(), moving));
    const long pos = (std::find(list.begin(), list.end(), next) - list.begin()) + (up ? 1 : 0);
    list.insert(list.begin() + pos, moving);
    std::vector<Key> keys;
    for (ObjectId id : list) keys.emplace_back(doc.find(id)->drawOrder, id);
    std::vector<Key> raised = keys, lowered = keys;
    // Up: the moved one (at pos) and what is above it raised, or `next` (pos - 1) and what is below lowered.
    // Down: the moved one and what is below lowered, or `next` (pos + 1) and what is above raised.
    const int r = mendUp(raised, size_t(up ? pos : pos + 1));
    const int l = mendDown(lowered, up ? pos - 1 : pos);
    const bool raise = up ? r <= l : r < l;
    const std::vector<Key>& done = raise ? raised : lowered;
    for (size_t i = 0; i < keys.size(); ++i)
        if (done[i].first != keys[i].first) doc.setObjectDrawOrder(list[i], done[i].first);
}

int step(Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane, bool up)
{
    const std::set<ObjectId> moving(ids.begin(), ids.end());
    // The one nearest the way it moves goes first, so they do not pass each other.
    std::vector<ObjectId> order;
    for (ObjectId id : drawOrderIds(doc))
        if (moving.count(id)) order.push_back(id);
    if (up) std::reverse(order.begin(), order.end());
    const double tol = doc.absoluteTolerance();
    int moved = 0;
    for (ObjectId id : order) {
        const std::vector<ObjectId> list = drawOrderIds(doc);
        const long here = std::find(list.begin(), list.end(), id) - list.begin();
        const Extent mine = extentOf(*doc.find(id), plane);
        ObjectId next = 0;
        for (long i = here + (up ? 1 : -1); i >= 0 && i < long(list.size()); i += up ? 1 : -1) {
            const Object* o = doc.find(list[size_t(i)]);
            if (moving.count(o->id) || !doc.isVisible(*o)) continue;
            if (mine.overlaps(extentOf(*o, plane), tol)) {
                next = o->id;
                break;
            }
        }
        if (!next) continue;
        moveNextTo(doc, id, next, up);
        ++moved;
    }
    return moved;
}

// The given objects that exist, in draw order.
std::vector<ObjectId> existing(const Document& doc, const std::vector<ObjectId>& ids)
{
    const std::set<ObjectId> want(ids.begin(), ids.end());
    std::vector<ObjectId> out;
    for (ObjectId id : drawOrderIds(doc))
        if (want.count(id)) out.push_back(id);
    return out;
}

}  // namespace

std::vector<std::reference_wrapper<const Object>> inDrawOrder(const Document& doc)
{
    std::vector<std::reference_wrapper<const Object>> list(doc.objects().begin(), doc.objects().end());
    // Usually already so (nothing given a number, nothing undone): no sort then, as this runs every frame.
    if (!std::is_sorted(list.begin(), list.end(), [](const Object& a, const Object& b) { return before(a, b); }))
        std::sort(list.begin(), list.end(), [](const Object& a, const Object& b) { return before(a, b); });
    return list;
}

std::vector<ObjectId> drawOrderIds(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (const Object& o : inDrawOrder(doc)) ids.push_back(o.id);
    return ids;
}

int bringToFront(Document& doc, const std::vector<ObjectId>& ids)
{
    int top = 0;
    for (const Object& o : doc.objects()) top = std::max(top, o.drawOrder);
    const auto list = existing(doc, ids);
    for (ObjectId id : list) doc.setObjectDrawOrder(id, ++top);
    return int(list.size());
}

int sendToBack(Document& doc, const std::vector<ObjectId>& ids)
{
    int bottom = 0;
    for (const Object& o : doc.objects()) bottom = std::min(bottom, o.drawOrder);
    const auto list = existing(doc, ids);
    for (auto it = list.rbegin(); it != list.rend(); ++it) doc.setObjectDrawOrder(*it, --bottom);
    return int(list.size());
}

int bringForward(Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane) { return step(doc, ids, plane, true); }
int sendBackward(Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane) { return step(doc, ids, plane, false); }

int clearDrawOrder(Document& doc, const std::vector<ObjectId>& ids)
{
    int n = 0;
    for (ObjectId id : existing(doc, ids)) n += doc.setObjectDrawOrder(id, 0) ? 1 : 0;
    return n;
}

}  // namespace dn
