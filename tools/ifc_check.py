#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""What another program makes of the IFC files Sophicfire writes.

Reads each .ifc in a folder with IfcOpenShell (an open-source IFC library, not part of Sophicfire: install it in an
environment of its own, `pip install ifcopenshell`) and reports
  - whether the file follows the schema (attribute types, counts, and the schema's own WHERE rules),
  - how many elements of each class it finds, and the assemblies with their parts,
  - the bodies it builds from the file: how many it could build, the closed ones' volume and their box.
Beside a file there may be a .json with what Sophicfire's export said it wrote (the IFC tests write both when
DNURBS_KEEP_IFC names a folder): the numbers are then compared.

    DNURBS_KEEP_IFC=/some/folder build/dnurbs_tests ifc_
    python tools/ifc_check.py /some/folder

Exit code: 0 when every file follows the schema and every number agrees, 1 otherwise.
"""
import json
import multiprocessing
import os
import sys
import time

import ifcopenshell
import ifcopenshell.geom
import ifcopenshell.util.shape
import ifcopenshell.validate
import numpy


def solid(element):
    """Whether every body of the element is closed. A pane of glass drawn as one surface holds no volume: Sophicfire
    counts none for it, and a volume worked out from an open surface means nothing."""
    items = [i for r in element.Representation.Representations for i in r.Items]
    while any(i.is_a("IfcMappedItem") for i in items):
        items = [k for i in items for k in (i.MappingSource.MappedRepresentation.Items if i.is_a("IfcMappedItem") else [i])]
    return all(i.is_a("IfcSolidModel") or (i.is_a("IfcTessellatedFaceSet") and i.Closed) for i in items)


def bodies(model):
    """Every body IfcOpenShell builds, in world coordinates and the file's own unit."""
    settings = ifcopenshell.geom.settings()
    settings.set("use-world-coords", True)
    settings.set("convert-back-units", True)
    built, volume, low, high, where = 0, 0.0, None, None, {}
    it = ifcopenshell.geom.iterator(settings, model, max(1, multiprocessing.cpu_count() // 2))
    if it.initialize():
        while True:
            shape = it.get()
            verts = numpy.array(shape.geometry.verts, dtype=float).reshape(-1, 3)
            if len(verts):
                built += 1
                if solid(model.by_guid(shape.guid)):
                    volume += abs(ifcopenshell.util.shape.get_volume(shape.geometry))
                low = verts.min(axis=0) if low is None else numpy.minimum(low, verts.min(axis=0))
                high = verts.max(axis=0) if high is None else numpy.maximum(high, verts.max(axis=0))
                where[shape.guid] = [float(v) for v in verts.min(axis=0)] + [float(v) for v in verts.max(axis=0)]
            if not it.next():
                break
    return built, volume, low, high, where


def check(path, rules=True):
    out = {"file": os.path.basename(path), "problems": []}
    started = time.time()
    model = ifcopenshell.open(path)
    out["schema"] = model.schema
    logger = ifcopenshell.validate.json_logger()
    ifcopenshell.validate.validate(model, logger, express_rules=rules)
    out["schema_messages"] = [s.get("message", str(s)) if isinstance(s, dict) else str(s) for s in logger.statements]
    products = [p for p in model.by_type("IfcElement")] + [p for p in model.by_type("IfcSpace")]
    out["elements"] = len(products)
    classes = {}
    for p in products:
        classes[p.is_a()] = classes.get(p.is_a(), 0) + 1
    out["classes"] = classes
    wholes = model.by_type("IfcElementAssembly")
    out["assemblies"] = len(wholes)
    # Parts as Sophicfire counts them: the elements in an assembly that are not assemblies themselves.
    out["parts"] = sum(1 for a in wholes for rel in a.IsDecomposedBy for o in rel.RelatedObjects if not o.is_a("IfcElementAssembly"))
    out["with_body"] = sum(1 for p in products if p.Representation)
    out["shared_bodies"] = len(model.by_type("IfcRepresentationMap"))
    # An element is in a storey or in an assembly, not both and not neither.
    for p in products:
        inside = len(getattr(p, "ContainedInStructure", []) or [])
        of = len(getattr(p, "Decomposes", []) or [])
        if inside + of != 1:
            out["problems"].append("%s #%d is in %d storeys and %d wholes" % (p.is_a(), p.id(), inside, of))
    ids = [p.GlobalId for p in model.by_type("IfcRoot")]
    if len(ids) != len(set(ids)):
        out["problems"].append("%d ids are used twice" % (len(ids) - len(set(ids))))
    built, volume, low, high, where = bodies(model)
    out["built"], out["volume"] = built, volume
    out["box"] = [float(v) for v in low] + [float(v) for v in high] if low is not None else None
    if built != out["with_body"]:
        out["problems"].append("%d of %d bodies could not be built" % (out["with_body"] - built, out["with_body"]))
    if out["schema_messages"]:
        out["problems"].append("%d schema messages" % len(out["schema_messages"]))
    side = path + ".json"
    if os.path.exists(side):
        said = json.load(open(side, encoding="utf-8"))
        out["said"] = said
        if said["elements"] != out["elements"]:
            out["problems"].append("elements: Sophicfire %d, IfcOpenShell %d" % (said["elements"], out["elements"]))
        if said["classes"] != classes:
            out["problems"].append("classes: Sophicfire %s, IfcOpenShell %s" % (said["classes"], classes))
        if said["assemblies"] != out["assemblies"] or said["parts"] != out["parts"]:
            out["problems"].append("assemblies/parts: Sophicfire %d/%d, IfcOpenShell %d/%d" % (said["assemblies"], said["parts"], out["assemblies"], out["parts"]))
        if abs(said["volume"] - volume) > 1e-6 * max(1.0, abs(said["volume"])):
            out["problems"].append("volume: Sophicfire %.9g, IfcOpenShell %.9g" % (said["volume"], volume))
        if out["box"]:
            size = max(1e-9, max(abs(v) for v in said["box"]))
            worst = max(abs(a - b) for a, b in zip(said["box"], out["box"]))
            if worst > 1e-6 * size:
                out["problems"].append("box: Sophicfire %s, IfcOpenShell %s" % (said["box"], out["box"]))
        # Each element where Sophicfire's own reader finds it.
        if "where" in said:
            size = max(1e-9, max(abs(v) for v in said["box"]))
            apart = [g for g, box in said["where"].items() if g not in where or max(abs(a - b) for a, b in zip(box, where[g])) > 1e-6 * size]
            out["placed"] = len(said["where"]) - len(apart)
            if apart or len(where) != len(said["where"]):
                out["problems"].append("%d of %d elements are not where Sophicfire reads them (IfcOpenShell built %d), the first: %s" % (
                    len(apart), len(said["where"]), len(where), apart[:1] and (apart[0], said["where"][apart[0]], where.get(apart[0]))))
    out["seconds"] = time.time() - started
    return out


def main():
    folder = sys.argv[1]
    rules = "--no-rules" not in sys.argv
    bad = 0
    for name in sorted(os.listdir(folder)):
        if not name.lower().endswith(".ifc"):
            continue
        r = check(os.path.join(folder, name), rules)
        print("%s  %s  %d elements (%d assemblies, %d parts), %d of %d bodies built, %s in the same place, volume %.9g, %.1f s: %s" % (
            r["file"], r["schema"], r["elements"], r["assemblies"], r["parts"], r["built"], r["with_body"], r.get("placed", "?"), r["volume"], r["seconds"],
            "agrees" if not r["problems"] else "PROBLEMS"))
        for p in r["problems"]:
            print("    " + p)
        seen = {}
        for m in r["schema_messages"]:
            key = " ".join(m.split()).split(" Violated by")[0][:300]  # the rule, not each instance of it
            seen[key] = seen.get(key, 0) + 1
        for key, n in list(seen.items())[:8]:
            print("    schema (%d): %s" % (n, key))
        bad += bool(r["problems"])
    print("%d files with problems" % bad)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
