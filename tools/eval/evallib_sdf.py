# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 37C (docs/commands/batch37_plan.md, docs/commands/sdf.md): SDF checks for the judge.

In an object requirement:

- `sdf_deviation` (a range): how far the object (a NURBS, SubD or mesh made from an SDF object) lies from the model's SDF
  objects: the control channel's `check deviation` (the MCP check tool's measure, which measures with the field itself)
  against each SDF object, the smallest max kept as o["sdf_deviation"] (and its mean as o["sdf_deviation_mean"]). Measured
  when the model is read, only for tasks that ask, and kept in the snapshot.
- `sdf_parts` (a count range): an SDF object's visible parts (get_object's sdf_field.parts).

Used from evallib.py through two hooks (sdf_measure in measure, sdf_object_fails in object_fails).
"""
import evallib as ev

SDF_REQ_KEYS = {"sdf_deviation", "sdf_parts"}


def _reqs(exp):
    for r in exp.get("objects", []):
        yield r
    for e in exp.get("each", []):
        yield e.get("of", {})
        yield e.get("must", {})


def _is_sdf(o):
    return (o.get("kind") or "").lower() == "sdf" or "sdf_field" in o


def sdf_measure(sock, snap, task):
    """o["sdf_deviation"] for the objects a requirement with sdf_deviation picks (by its other keys)."""
    reqs = [r for r in _reqs(task.get("expect", {})) if "sdf_deviation" in r]
    if not reqs:
        return
    sdfs = [o for o in snap["objects"] if _is_sdf(o) and not o.get("hidden")]
    for req in reqs:
        base = {k: v for k, v in req.items() if k not in SDF_REQ_KEYS and k not in ("count", "count_all", "label")}
        for o in snap["objects"]:
            if _is_sdf(o) or "sdf_deviation" in o or o.get("hidden") or ev.object_fails(o, base):
                continue
            best = None
            for s in sdfs:
                try:
                    r = ev.ask(sock, {"cmd": "check", "ids": [o["id"]], "against": [s["id"]], "checks": ["deviation"]}, timeout=300)
                except OSError:
                    continue
                for res in r.get("results", []) if r.get("ok") else []:
                    if res.get("check") == "deviation" and ev._num(res.get("max")):
                        # From the object to the field (a_to_b) is what says how well it follows the SDF.
                        m = res.get("a_to_b_max", res["max"])
                        if best is None or m < best[0]:
                            best = (m, res.get("mean"))
            if best is not None:
                o["sdf_deviation"], o["sdf_deviation_mean"] = best


def sdf_object_fails(o, req):
    why = []
    if "sdf_deviation" in req:
        d = o.get("sdf_deviation")
        if not ev.in_range(d if ev._num(d) else None, req["sdf_deviation"]):
            why.append("deviation from the SDF %s, not %s" % (ev.fmt_num(d) if ev._num(d) else "not measured (no SDF object left?)",
                                                              ev.show_range(req["sdf_deviation"])))
    if "sdf_parts" in req:
        n = (o.get("sdf_field") or {}).get("parts")
        if not ev.in_range(n if ev._num(n) else None, ev.count_range(req["sdf_parts"])):
            why.append("%s SDF parts, not %s" % (n if n is not None else "no", ev.show_range(req["sdf_parts"])))
    return why
