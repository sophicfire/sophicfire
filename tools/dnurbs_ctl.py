#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Talk to a DNURBS window through its control channel (docs/commands/control_channel.md).

DNURBS must have Tools > Allow AI Control turned on. Standard library only.

  dnurbs_ctl.py state
  dnurbs_ctl.py screenshot out.png [--view Top]
  dnurbs_ctl.py ui [--menus] [--all] [--json]
  dnurbs_ctl.py click <action id> [--right]     |  click --at x,y [--right]   (window points, as in `ui`)
  dnurbs_ctl.py windows                        DNURBS's other windows (dialogs, Layer States ...) and their controls
  dnurbs_ctl.py press "Save..." [--window "Layer States"] [--double]   a button or list item in one of them
  dnurbs_ctl.py set "Name" "Plan A" [--window ...]  a field, choice, check box or slider (by label or name)
  dnurbs_ctl.py screenshot out.png --window "Layer States"
  dnurbs_ctl.py tab <toolbar tab name>
  dnurbs_ctl.py menu "Curve/Circle/Center, Radius"
  dnurbs_ctl.py type "Circle"
  dnurbs_ctl.py key Enter|Escape|Tab|Backspace|Delete|Up|Down|Left|Right|Space|F1-F12
  dnurbs_ctl.py view Top click 0,0,0           |  view Top drag 0,0,0 10,5,0  |  view Top move s:200,150
                                               (rdrag: a right-button drag, the view turns)
  dnurbs_ctl.py view named "Front door" [--viewport Perspective] [--animate]
                                               put a saved named view on the active (or that) viewport; no name: list them
                                               (with each one's camera and lens); --save: save the view there by that name
  dnurbs_ctl.py camera Perspective [--lens 35] [--angle 60] [--eye x,y,z] [--target x,y,z]
                       [--twopoint on|off] [--roll deg] [--lock on|off]
                                               read a viewport's camera (lens in mm, 35 mm equivalent), or set it
  dnurbs_ctl.py nodes <op> [key=value ...]     the NodeEditor's graph (docs/commands/nodes.md): open, state, kinds
                                               filter=circle, add kind=slider x=0 y=0, set id=1 port=Value value=8,
                                               connect from=1 out=Value to=2 in=Radius, disconnect to=2 in=Radius,
                                               remove id=1, move id=1 x=.. y=.., preview id=1 on=false, select ids=1,2,
                                               group ids=1,2 name=Base, pick id=3, undo, redo, bake [ids=..], save path=..,
                                               load path=.., stop, close; prints the answer as JSON
  Real input (card 39O1): through the window system, as the Mac gives a person's keys and clicks (shortcut map first,
  then the focus widget); each answer says where the focus is, what menus / windows are open, the prompt, the
  selection count and the history's new lines:
  dnurbs_ctl.py key Delete --real              |  type "Circle" --real
  dnurbs_ctl.py click curve.circle --real      |  click --widget layers --item Default [--right|--double]
  dnurbs_ctl.py click --menu-item "Select Objects"          (an item of the open menu)
  dnurbs_ctl.py click --target OK --window "Layer States"   |  click --at x,y --real
  dnurbs_ctl.py view Top click 0,0,0 --real    (any view action: click rclick dclick move drag rdrag wheel)
  dnurbs_ctl.py drag --at 300,200 --to 360,240              (window points; or --widget/--item, --to-widget/--to-item)
  dnurbs_ctl.py hover curve.circle             |  hover --widget layers --item Default   (tooltip after 0.9 s)
  dnurbs_ctl.py focus                          where the keyboard focus is (and the rest of the report), nothing pressed
  dnurbs_ctl.py input --real on|off            real input for every key/type/click/view of this session (default off;
                                               DNURBS_REAL_INPUT=1 in a test instance's environment turns it on)
  dnurbs_ctl.py history [-n 20]
  dnurbs_ctl.py scene
  dnurbs_ctl.py bench [-n 30]                  time a frame while the Perspective view turns (turned back after)

The socket: --socket, else $DNURBS_CONTROL_SOCKET, else ~/Library/Application Support/Sophicfire/control.sock
(Linux: ~/.local/share/Sophicfire/control.sock).
"""
import argparse
import base64
import json
import os
import socket
import sys

DATA = os.environ.get("XDG_DATA_HOME", "")
DEFAULT = (os.path.expanduser("~/Library/Application Support") if sys.platform == "darwin" else
           DATA if DATA.startswith("/") else os.path.expanduser("~/.local/share")) + "/Sophicfire/control.sock"


def ask(path, request, timeout=60):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    try:
        s.connect(path)
    except (FileNotFoundError, ConnectionRefusedError):
        sys.exit("DNURBS is not taking AI control: turn on Tools > Allow AI Control in DNURBS (socket %s)." % path)
    s.sendall((json.dumps(request) + "\n").encode())
    buf = b""
    while not buf.endswith(b"\n"):
        chunk = s.recv(1 << 20)
        if not chunk:
            break
        buf += chunk
    s.close()
    if not buf:
        sys.exit("DNURBS closed the connection without an answer.")
    return json.loads(buf)


def place(text):
    """'s:200,150' a viewport pixel; '1,2,3' or '1,2' a world point."""
    if text.startswith("s:"):
        x, y = (float(v) for v in text[2:].split(","))
        return {"screen": [x, y]}
    return [float(v) for v in text.split(",")]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--socket", default=os.environ.get("DNURBS_CONTROL_SOCKET", DEFAULT))
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("state")
    sp = sub.add_parser("screenshot"); sp.add_argument("out"); sp.add_argument("--view"); sp.add_argument("--window", help="one of DNURBS's other windows (its title)")
    sp = sub.add_parser("windows"); sp.add_argument("--json", action="store_true")
    sp = sub.add_parser("press"); sp.add_argument("target", help="a button's text, a list item's text, or a control's name"); sp.add_argument("--window"); sp.add_argument("--double", action="store_true")
    sp = sub.add_parser("set"); sp.add_argument("target", help="a field's label or name"); sp.add_argument("value"); sp.add_argument("--window")
    sp = sub.add_parser("ui"); sp.add_argument("--menus", action="store_true"); sp.add_argument("--all", action="store_true"); sp.add_argument("--json", action="store_true")
    def where(sp):
        sp.add_argument("--widget", help="real input: a widget by name (command_line, layers, history, a viewport title, an object name)")
        sp.add_argument("--item", help="real input: a row of that widget by its text")
        sp.add_argument("--pos", help="real input: x,y inside that widget")
        sp.add_argument("--menu-item", dest="menu_item", help="real input: an item of the open menu")
        sp.add_argument("--target", help="real input: a control in another window by its text (with --window)")
        sp.add_argument("--window")
        sp.add_argument("--mods", help="keys held, e.g. cmd+shift")
    sp = sub.add_parser("click"); sp.add_argument("id", nargs="?"); sp.add_argument("--right", action="store_true"); sp.add_argument("--at")
    sp.add_argument("--double", action="store_true"); sp.add_argument("--real", action="store_true", help="through the window system (card 39O1)"); where(sp)
    sp = sub.add_parser("hover"); sp.add_argument("id", nargs="?"); sp.add_argument("--at"); where(sp)
    sp = sub.add_parser("drag"); sp.add_argument("id", nargs="?"); sp.add_argument("--at"); sp.add_argument("--to", help="x,y window point")
    sp.add_argument("--to-widget", dest="to_widget"); sp.add_argument("--to-item", dest="to_item"); sp.add_argument("--to-pos", dest="to_pos")
    sp.add_argument("--right", action="store_true"); where(sp)
    sub.add_parser("focus")
    sp = sub.add_parser("input"); sp.add_argument("--real", choices=["on", "off"])
    sp = sub.add_parser("tab"); sp.add_argument("name")
    sp = sub.add_parser("menu"); sp.add_argument("path")
    sp = sub.add_parser("type"); sp.add_argument("text"); sp.add_argument("--real", action="store_true")
    sp = sub.add_parser("key"); sp.add_argument("key"); sp.add_argument("--real", action="store_true")
    sp = sub.add_parser("view"); sp.add_argument("name"); sp.add_argument("action", choices=["click", "rclick", "move", "drag", "rdrag", "dclick", "wheel"]); sp.add_argument("at"); sp.add_argument("to", nargs="?"); sp.add_argument("--mods", help="keys held, e.g. cmd+shift"); sp.add_argument("--steps", type=float, help="wheel: notches (positive away from the user)")
    sp.add_argument("--real", action="store_true", help="through the window system (card 39O1)")
    sp = sub.add_parser("history"); sp.add_argument("-n", type=int, default=20)
    sp = sub.add_parser("nodes"); sp.add_argument("op"); sp.add_argument("fields", nargs="*", help="key=value")
    sub.add_parser("scene")
    sp = sub.add_parser("bench"); sp.add_argument("-n", type=int, default=30)
    sp = sub.add_parser("namedview"); sp.add_argument("name", nargs="?", default=""); sp.add_argument("--viewport"); sp.add_argument("--animate", action="store_true"); sp.add_argument("--save", action="store_true")
    sp = sub.add_parser("camera"); sp.add_argument("name")
    sp.add_argument("--lens", type=float); sp.add_argument("--angle", type=float); sp.add_argument("--eye"); sp.add_argument("--target")
    sp.add_argument("--twopoint", choices=["on", "off"]); sp.add_argument("--roll", type=float); sp.add_argument("--lock", choices=["on", "off"])
    argv = sys.argv[1:]
    # "view named <name>" is the named view request (a viewport is never called "named").
    for i in range(len(argv) - 1):
        if argv[i] == "view" and argv[i + 1] == "named":
            argv = argv[:i] + ["namedview"] + argv[i + 2:]
            break
    a = p.parse_args(argv)

    req = {"cmd": a.cmd}
    if a.cmd == "screenshot" and (a.view or a.window):
        if a.view:
            req["view"] = a.view
        if a.window:
            req["window"] = a.window
    elif a.cmd in ("press", "set"):
        req["target"] = a.target
        if a.window:
            req["window"] = a.window
        if a.cmd == "set":
            req["value"] = a.value
        if a.cmd == "press" and a.double:
            req["double"] = True
    elif a.cmd == "ui":
        req["menus"] = a.menus
    elif a.cmd in ("click", "hover", "drag"):
        def put(into, id_, at, widget, item, pos, menu_item=None, target=None, window=None):
            if at:
                into["at"] = [int(float(v)) for v in at.split(",")]
            elif id_:
                into["id"] = id_
            elif widget:
                into["widget"] = widget
                if item:
                    into["item"] = item
                if pos:
                    into["pos"] = [float(v) for v in pos.split(",")]
            elif menu_item:
                into["menu_item"] = menu_item
            elif target:
                into["target"] = target
                if window:
                    into["window"] = window
            else:
                return False
            return True
        if not put(req, a.id, a.at, a.widget, a.item, a.pos, a.menu_item, a.target, a.window):
            sys.exit("%s needs an action id, --at x,y, --widget, --menu-item or --target" % a.cmd)
        if a.mods:
            req["mods"] = a.mods
        if a.cmd == "click":
            req["right"] = a.right
            if a.double:
                req["double"] = True
            # A widget, menu item or another window's control is only reached by real input.
            if a.real or req.keys() & {"widget", "menu_item", "target"}:
                req["real"] = True
        if a.cmd == "drag":
            req["right"] = a.right
            if a.to:
                req["to"] = [int(float(v)) for v in a.to.split(",")]
            else:
                to = {}
                if not put(to, None, None, a.to_widget, a.to_item, a.to_pos):
                    sys.exit("drag needs --to x,y or --to-widget")
                req["to"] = to
    elif a.cmd == "input":
        if a.real:
            req["real"] = a.real == "on"
    elif a.cmd == "tab":
        req["name"] = a.name
    elif a.cmd == "menu":
        req["path"] = [s.strip() for s in a.path.split("/")]
    elif a.cmd == "type":
        req["text"] = a.text
        if a.real:
            req["real"] = True
    elif a.cmd == "key":
        req["key"] = a.key
        if a.real:
            req["real"] = True
    elif a.cmd == "view":
        req.update(name=a.name, action=a.action, at=place(a.at))
        if a.mods:
            req["mods"] = a.mods
        if a.to:
            req["to"] = place(a.to)
        if a.steps is not None:
            req["steps"] = a.steps
        if a.real:
            req["real"] = True
    elif a.cmd == "history":
        req["lines"] = a.n
    elif a.cmd == "nodes":
        req["op"] = a.op
        for f in a.fields:
            k, _, v = f.partition("=")
            if k == "ids":
                req[k] = [int(x) for x in v.split(",") if x]
            elif k in ("id", "from", "to", "group", "choose"):
                req[k] = int(v)
            elif k in ("x", "y"):
                req[k] = float(v)
            elif k in ("on", "wait"):
                req[k] = v.lower() in ("1", "yes", "true", "on")
            else:
                req[k] = v
    elif a.cmd == "bench":
        req["frames"] = a.n
    elif a.cmd == "namedview":
        req.update(name=a.name, animate=a.animate)
        if a.save:
            req["save"] = True
        if a.viewport:
            req["viewport"] = a.viewport
    elif a.cmd == "camera":
        # The "view" request with action "camera" (docs/commands/camera_views.md).
        req = {"cmd": "view", "name": a.name, "action": "camera"}
        if a.lens is not None:
            req["lens"] = a.lens
        if a.angle is not None:
            req["angle"] = a.angle
        if a.eye:
            req["eye"] = [float(v) for v in a.eye.split(",")]
        if a.target:
            req["target"] = [float(v) for v in a.target.split(",")]
        if a.twopoint:
            req["twopoint"] = a.twopoint == "on"
        if a.roll is not None:
            req["roll"] = a.roll
        if a.lock:
            req["locked"] = a.lock == "on"

    r = ask(a.socket, req)
    if not r.get("ok"):
        sys.exit("DNURBS: " + r.get("error", "refused"))

    if a.cmd == "nodes":
        print(json.dumps(r, ensure_ascii=False, indent=1))
    elif a.cmd == "screenshot":
        with open(a.out, "wb") as f:
            f.write(base64.b64decode(r["png"]))
        w, h = r["size"]
        print("%s  %dx%d px (%.0fx scale)" % (a.out, w, h, r.get("scale", 1)))
    elif a.cmd == "ui" and not a.json:
        print("tabs:", "  ".join(("[%s]" % t["name"]) if t["current"] else t["name"] for t in r["tabs"]))
        for v in r["viewports"]:
            print("viewport %-12s at %s" % (v["name"], v["rect"]))
        for b in r["buttons"]:
            if not a.all and not b["visible"]:
                continue
            line = "%-34s %-28s" % (b["left"], b["label"][:28])
            if b.get("right"):
                line += " right: %s" % b["right"]
            if b.get("flyout"):
                line += " flyout: %s" % b["flyout"]
            if not b["enabled"]:
                line += "  (greyed)"
            if b.get("rect"):
                line += "  %s" % b["rect"]
            print(line)
        if a.menus:
            def walk(items, depth):
                for m in items:
                    mark = "" if m["enabled"] else " (greyed)"
                    if "checked" in m:
                        mark += " [x]" if m["checked"] else " [ ]"
                    print("  " * depth + m["text"] + mark)
                    walk(m.get("items", []), depth + 1)
            walk(r.get("menus", []), 0)
    elif a.cmd == "windows" and not a.json:
        if not r["windows"]:
            print("(no other window open)")
        for w in r["windows"]:
            print("%s%s%s" % (w["title"] or w["name"], "  [modal]" if w["modal"] else "", "  [front]" if w["front"] else ""))
            for c in w.get("controls", []):
                what = c.get("text") or c.get("label") or c.get("name") or ""
                line = "  %-7s %-28s" % (c["kind"], what[:28])
                if "value" in c:
                    line += " = %s" % c["value"]
                if "items" in c:
                    line += "  items: %s" % ", ".join(str(i) for i in c["items"][:12])
                if "checked" in c:
                    line += "  [x]" if c["checked"] else "  [ ]"
                if not c.get("enabled", True):
                    line += "  (greyed)"
                print(line)
    elif a.cmd == "history":
        print("\n".join(r["lines"]))
        print("> " + r["prompt"])
    elif a.cmd == "bench":
        print(r["result"])
    elif a.cmd == "scene":
        for o in r["objects"]:
            flags = " ".join(k for k in ("selected", "hidden", "locked") if o.get(k))
            print("%6d  %-14s %-16s %s %s" % (o["id"], o["kind"], o["layer"], o.get("name", ""), flags))
    else:
        r.pop("ok", None)
        print(json.dumps(r, ensure_ascii=False, indent=1))


if __name__ == "__main__":
    main()
