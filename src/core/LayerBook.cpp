// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// LayerBook (docs/commands/blocks_layers_more.md).
#include "core/LayerBook.h"

#include <algorithm>

#include "core/Annotation.h"
#include "core/LayerNames.h"
#include "core/Layouts.h"

namespace dn {

namespace {

bool within(const Document& doc, int layer, int top)
{
    for (int i = layer, guard = 0; i >= 0 && guard < 64; i = doc.layers()[size_t(i)].parent, ++guard)
        if (i == top) return true;
    return false;
}

bool modelObject(const Object& o) { return o.geometry && ON_UuidIsNil(o.space) && !isDetail(*o.geometry); }

}  // namespace

std::vector<int> layerBookLayers(const Document& doc, bool topLevel)
{
    std::vector<int> out;
    const int n = int(doc.layers().size());
    for (int i = 0; i < n; ++i) {
        if (topLevel && doc.layers()[size_t(i)].parent >= 0) continue;
        if (!doc.layerShown(i)) continue;
        bool any = false;
        for (const Object& o : doc.objects()) {
            if (!modelObject(o)) continue;
            if (topLevel ? within(doc, o.layer, i) && doc.layerShown(o.layer) : o.layer == i) any = true;
            if (any) break;
        }
        if (any) out.push_back(i);
    }
    return out;
}

std::vector<ON_UUID> layerBookPages(const Document& doc)
{
    std::vector<ON_UUID> out;
    for (const Page& p : doc.pages())
        if (p.name.rfind(kLayerBookPrefix, 0) == 0) out.push_back(p.id);
    return out;
}

std::vector<ON_UUID> makeLayerBook(Document& doc, const LayerBookOptions& options)
{
    for (const ON_UUID& id : layerBookPages(doc)) deletePage(doc, id);
    std::vector<ON_UUID> made;
    const auto layers = layerBookLayers(doc, options.topLevel);
    if (layers.empty()) return made;
    const PaperSize* paper = findPaperSize(options.paper);
    double w = paper ? paper->width : 210, h = paper ? paper->height : 297;
    if (options.landscape != (w > h)) std::swap(w, h);
    const double margin = 10, title = 6;
    const ON_2dPoint a(margin, margin), b(w - margin, h - margin - title - 4);
    // One view and scale for every page: the whole model's.
    const ON_BoundingBox frame = modelFrame(doc);
    const double scale = detailScale(makeDetail(a, b, options.view, frame, doc.units()));
    const int n = int(doc.layers().size());
    for (size_t k = 0; k < layers.size(); ++k) {
        const int L = layers[k];
        Page page;
        page.name = std::string(kLayerBookPrefix) + std::to_string(k + 1) + " " + layerFullName(doc, L);
        page.width = w, page.height = h;
        page.left = page.right = page.top = page.bottom = margin;
        const ON_UUID id = addPage(doc, page);
        // In this page's detail: the other layers hidden. A page for a sublayer keeps its parents on (hiding them hides
        // it) and hides the objects on them one by one.
        std::vector<std::string> hiddenLayers;
        std::vector<ON_UUID> hiddenObjects;
        for (int i = 0; i < n; ++i) {
            const bool shown = options.topLevel ? within(doc, i, L) : i == L;
            if (shown) continue;
            if (!options.topLevel && within(doc, L, i)) {
                for (const Object& o : doc.objects())
                    if (o.layer == i && modelObject(o)) hiddenObjects.push_back(o.uuid);
                continue;
            }
            if (options.topLevel && doc.layers()[size_t(i)].parent >= 0) continue;  // hidden with its top-level layer
            hiddenLayers.push_back(layerFullName(doc, i));
        }
        ON_DetailView d = makeDetail(a, b, options.view, frame, doc.units(), scale);
        d = detailWithHidden(d, hiddenObjects, hiddenLayers);
        if (const ObjectId det = doc.add(d)) doc.setObjectSpace(det, id);
        ON_Plane at = ON_Plane::World_xy;
        at.origin = ON_3dPoint(margin, h - margin - title, 0);
        at.UpdateEquation();
        if (auto t = makeText(layerFullName(doc, L), at, title))
            if (const ObjectId tid = doc.add(*t)) doc.setObjectSpace(tid, id);
        made.push_back(id);
    }
    return made;
}

}  // namespace dn
