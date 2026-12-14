#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 67A (docs/commands/batch67_vehicles.md, "67A"): writes data/vehicles/*.json, the vehicle categories (kind=vehicle),
and data/vehicles/schema.json, their format, from the tables below. Our own words; the numbers are typical ranges of
public, general engineering knowledge (a middle value of each), never one named model. Run it again after changing a
table; the files are what the program reads (compiled in), this script only keeps them consistent.

    python3 tools/vehicles/make_data.py
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import languages  # noqa: E402  card 67D: the form languages

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, "..", "..", "data", "vehicles"))

NOTE = ("Card 67A (docs/commands/batch67_vehicles.md): a vehicle category, its package at one fixed test size. In our own "
        "words; the numbers are typical values from general engineering knowledge, never one named model; no brands, "
        "badges, grilles or signature models. Lengths in metres, angles in degrees.")

# ---------------------------------------------------------------- the package fields (the format)
# name: (type, what, min, max) ; type "number", "integer", "string", ("enum", [...])
PACKAGE = {
    "form": (("enum", ["sedan", "hatchback", "fastback", "suv", "sports", "pickup", "van", "convertible", "bicycle", "motorcycle",
                       "truck", "bus", "tram", "locomotive", "airliner", "bizjet", "light", "glider", "helicopter", "drone",
                       "sail", "speed", "yacht", "cargo"]),
             "which builder lays the package out (the body envelope's outline)", None, None),
    "length": ("number", "overall length (aircraft: fuselage; boats: length overall)", 0.1, 400),
    "width": ("number", "overall width without mirrors (boats: beam)", 0.1, 60),
    "height": ("number", "overall height off the ground (boats: of the hull's sheer above the waterline is freeboard)", 0.05, 80),
    "wheelbase": ("number", "front axle to rear axle (several rear axles: to their middle)", 0.2, 30),
    "track": ("number", "wheel centre to wheel centre across (rail: the gauge; one-track vehicles 0)", 0, 4),
    "wheel_d": ("number", "the tyre's outer diameter", 0.05, 2),
    "wheel_w": ("number", "the tyre's width (twin tyres: both)", 0.01, 1),
    "front_overhang": ("number", "front axle to the front of the body", 0, 6),
    "rear_overhang": ("number", "rear axle to the back of the body", 0, 8),
    "ground_clearance": ("number", "the body's lowest point between the axles off the ground", 0, 1),
    "front_lip": ("number", "how high the body's front bottom edge sits (sets the approach angle)", 0, 2),
    "rear_lip": ("number", "how high the body's rear bottom edge sits (sets the departure angle)", 0, 2),
    "axles": ("integer", "axles (rail: bogies)", 0, 8),
    "axles_per_bogie": ("integer", "rail: axles in each bogie", 1, 4),
    "bogie_axle": ("number", "rail: axle spacing within a bogie", 0.5, 4),
    "tandem": ("number", "spacing of a rear tandem pair (0: one rear axle)", 0, 3),
    "max_steer": ("number", "the front wheels' largest steering angle (0: does not steer)", 0, 70),
    "arch_gap": ("number", "the radial room round the tyre inside its wheel arch", 0, 0.3),
    "arch_width": ("number", "the wheel arch's width inboard of the tyre's inner face, for the turning tyre", 0, 0.5),
    "rows": ("integer", "rows of seats (or of standing people)", 0, 80),
    "seats": ("array", "people in each row, front first (one number repeats for every row)", None, None),
    "posture": (("enum", ["seated", "upright", "rider", "standing", "reclined", "none"]), "how the people sit", None, None),
    "h_point": ("number", "the first row's hip point (H-point) off the ground (boats: off the waterline)", 0, 60),
    "h30": ("number", "the hip point above the heel point (seat height over the floor)", 0, 0.8),
    "back_angle": ("number", "the torso's lean back from upright (rider: forward)", -60, 70),
    "first_row": ("number", "the first row's hip point behind the front axle (aircraft, boats: behind the nose or bow)", -5, 400),
    "row_pitch": ("number", "hip point to hip point between rows", 0.3, 2),
    "standing": ("integer", "people standing besides the seated (buses, trams)", 0, 300),
    "cowl": ("number", "the windscreen's foot behind the front axle", -10, 12),
    "roof_front": ("number", "the windscreen's top behind the front axle", -10, 12),
    "roof_rear": ("number", "where the roof ends behind the front axle", -10, 40),
    "rear_glass_base": ("number", "where the rear glass (or tailgate glass) meets the body, behind the front axle", -10, 40),
    "belt": ("number", "the belt line (the windows' bottom edge) off the ground", 0, 10),
    "roof": ("number", "the roof's height off the ground (0: no roof, an open top)", 0, 10),
    "nose": ("number", "the body's front top edge off the ground", 0, 6),
    "deck": ("number", "the rear deck or tail top off the ground", 0, 10),
    "tumblehome": ("number", "how far the glass leans in on each side at the roof", 0, 0.4),
    "power_place": (("enum", ["front", "mid", "rear", "floor", "under", "frame", "none", "wing", "tail", "nose", "stern", "hull", "mast"]),
                    "where the power sits (engine, motor, battery)", None, None),
    "power": ("array", "the power volume [length, width, height]", None, None),
    "luggage_place": (("enum", ["front", "rear", "bed", "box", "hold", "deck", "cabin", "none"]), "where the luggage or cargo goes", None, None),
    "luggage": ("array", "the luggage or cargo volume [length, width, height]", None, None),
    "cab": ("number", "trucks, locomotives: the driver's cab length", 0, 6),
    "floor": ("number", "the passenger floor off the ground (buses, trams)", 0, 2),
    # aircraft
    "fuselage_d": ("number", "the fuselage's diameter (aircraft) or the body's height (multirotor)", 0.02, 10),
    "span": ("number", "the wing span", 0, 90),
    "root_chord": ("number", "the wing chord at the fuselage", 0, 20),
    "tip_chord": ("number", "the wing chord at the tip", 0, 10),
    "sweep": ("number", "the wing's leading edge sweep", -10, 70),
    "dihedral": ("number", "the wing's dihedral", -10, 15),
    "wing_x": ("number", "the wing root's leading edge behind the nose, as a share of the length", 0, 1),
    "wing_z": ("number", "where the wing sits on the fuselage: -0.5 low, 0 mid, 0.5 high (a share of its diameter)", -0.6, 0.8),
    "htail_span": ("number", "the horizontal tail's span", 0, 30),
    "htail_root": ("number", "the horizontal tail's root chord", 0, 10),
    "htail_tip": ("number", "the horizontal tail's tip chord", 0, 6),
    "htail_z": ("number", "the horizontal tail's height on the fin, as a share of the fin's height (0: on the fuselage, 1: a T-tail)", 0, 1),
    "vtail_h": ("number", "the fin's height", 0, 15),
    "vtail_root": ("number", "the fin's root chord", 0, 12),
    "vtail_tip": ("number", "the fin's tip chord", 0, 6),
    "tail_sweep": ("number", "the tail surfaces' sweep", -10, 70),
    "engines": ("integer", "engines (or propellers)", 0, 8),
    "engine_d": ("number", "an engine nacelle's diameter", 0, 5),
    "engine_l": ("number", "an engine nacelle's length", 0, 10),
    "gear": ("number", "the fuselage's belly off the ground (landing gear)", 0, 6),
    "rotor_d": ("number", "a rotor's diameter", 0, 30),
    "rotors": ("integer", "lifting rotors", 0, 16),
    "rotor_h": ("number", "the main rotor's hub off the ground (helicopter) or the rotors' plane off the body's bottom (multirotor)", 0, 10),
    "arm": ("number", "multirotor: the motor's distance from the centre", 0, 5),
    "tail_rotor_d": ("number", "helicopter: the tail rotor's diameter", 0, 5),
    "boom": ("number", "helicopter: the cabin's length (the rest of the length is the tail boom)", 0, 30),
    "abreast": ("integer", "aircraft: seats across a row", 0, 12),
    # boats
    "freeboard": ("number", "the hull's sheer (deck edge) above the waterline amidships", 0, 30),
    "draft": ("number", "the hull's depth below the waterline (a sailboat's canoe body)", 0, 30),
    "deadrise": ("number", "the bottom's rise from the keel to the chine, at the transom", 0, 40),
    "bow_share": ("number", "the share of the length over which the bow narrows to its stem", 0.05, 0.8),
    "keel": ("number", "a sailboat's fin keel: its depth below the hull", 0, 6),
    "mast": ("number", "the mast's top above the waterline", 0, 80),
    "decks": ("integer", "superstructure tiers above the deck", 0, 8),
    "house": ("array", "the superstructure [from the stern, length, height a tier]", None, None),
    "screen": ("number", "a speedboat's windscreen height", 0, 2),
    # card 67B: the body surfaces over the package (each category's own defaults are in core/VehicleBody.cpp)
    "body": ("integer", "1: the body surfaces over the package (the default); 0: the package only", 0, 1),
    "shoulder": ("number", "how far the body side's widest point stands out past the shoulder line", 0, 0.3),
    "belt_rise": ("number", "how much the shoulder line rises from the front to the rear", -0.3, 0.3),
    "crown": ("number", "the crown of the roof and the bonnet (boats: the deck's camber)", 0, 2),
    "plan_round": ("number", "the plan's corner radius at the nose", 0, 5),
    "plan_round_rear": ("number", "the plan's corner radius at the tail", 0, 5),
    "corner": ("number", "a soft box's section corner radius (buses, trams, locomotives, a truck's cab)", 0, 1.5),
    "gap_w": ("number", "the panel gaps' width", 0, 0.05),
    "gap_d": ("number", "the panel gaps' depth", 0, 0.05),
    "gap_cut": ("integer", "1: the panel lines cut into the body as grooves (slower); 0: drawn on it", 0, 1),
    # card 67D: the form languages' signature moves change these (each 0 = none: the 67B body as it was)
    "waist": ("number", "a coke-bottle waist: the body pinched in midway between the axles by this much", 0, 0.3),
    "flare_front": ("number", "the front wheel arches flared out past the body's side by this much", 0, 0.3),
    "flare_rear": ("number", "the rear wheel arches (haunches) flared out past the body's side by this much", 0, 0.3),
    "tail_cut": ("number", "a cut-off tail: 0 rounded, 1 a flat vertical end face (a Kamm tail)", 0, 1),
    "tail_taper": ("number", "the plan narrowing to the tail like a teardrop: 0 none, 1 strongly", 0, 1),
    "fin": ("number", "tailfins: their height over the rear wings", 0, 1),
    "strakes": ("integer", "trim lines along each side (chrome lines, speed lines, a character line)", 0, 6),
    "strake_rise": ("number", "how much the trim lines rise from their front end to their rear end", -0.3, 0.5),
    "hood_bulge": ("number", "a power bulge: the bonnet's centre raised by this much", 0, 0.3),
    "facet": ("number", "the sections' character: -1 soft and round, 0 as the category, 1 flat sides with tight creases", -1, 1),
    "glass_wrap": ("number", "a floating roof: 1 the side glass runs on to the rear glass (the pillar blacked out)", 0, 1),
    "spats": ("integer", "1: the rear wheels skirted (their arches closed)", 0, 1),
    "glass_taper": ("number", "the glasshouse narrowing to the rear: the rear of the cabin leans in this much more", 0, 0.4),
    "winglet": ("number", "aircraft: winglets at the wing tips, this tall", 0, 6),
    "nose_blunt": ("number", "aircraft: 0 a drawn-out nose, 1 a blunt round nose (a radial engine's cowl)", 0, 1),
    "stem_rake": ("number", "boats: 0 a plumb (vertical) stem, 1 a long raked bow overhanging the water", 0, 1),
    "sheer_spring": ("number", "boats: the sheer line's rise to the bow, a share of the freeboard (the hull's default 0.15)", -0.1, 1),
    "planks": ("integer", "boats: plank lines along the hull's side", 0, 10),
    # card 67E: the side profiles
    "wedge_line": ("number", "the bonnet, shoulder and deck on one straight line rising from the nose to the tail: 0 none, 1 fully", 0, 1),
    "arc_roof": ("number", "the top one arc from the nose over the cabin to the tail: 0 none, 1 fully", 0, 1),
    "fender_rise_f": ("number", "the shoulder rising over the front wheels by this much (wings above the bonnet)", 0, 0.3),
    "fender_rise_r": ("number", "the shoulder rising over the rear wheels by this much (hips)", 0, 0.3),
    "strake_long": ("integer", "where the trim lines run: 0 between the wheel arches, 1 from behind the front wheel to the tail, 2 the whole length", 0, 2),
    "strake_share": ("number", "one trim line's height up the side, a share of the side (0: the default)", 0, 1),
    # card 67F: the anatomy's hard points (core/VehicleAnatomy.h; the typical ranges are in the anatomy layer)
    "a_pillar": ("number", "the A pillar's width seen from the side (across the pillar)", 0.02, 0.4),
    "b_pillar": ("number", "the B pillar's width seen from the side", 0.02, 0.4),
    "c_pillar": ("number", "the C pillar's width seen from the side (the rear pillar of a car without a quarter glass)", 0.02, 1.2),
    "d_pillar": ("number", "the D pillar's width seen from the side (behind a quarter glass)", 0.02, 1.2),
    "screen_bow": ("number", "how far the windscreen's middle stands ahead of its corners (plan)", 0, 0.4),
    "rail": ("number", "the roof rail: the side glass's top below the roof's edge", 0.02, 0.2),
    "pillar_black": ("integer", "1: the B and rear pillars blacked out (a floating roof)", 0, 1),
}

# Card 67F: each car's anatomy (core/VehicleAnatomy.h): the hard points' values it is built with (package) and the
# typical ranges check vehicle_anatomy holds it to (the anatomy layer). General, public car-design conventions in our
# own words; typical values, never one named model.
#   pillars       the pillars along the side, front to rear
#   screen_rake   the windscreen's lean back from vertical, degrees
#   a/b/c/d_pillar  the pillars' widths seen from the side (across the pillar), metres
#   dlo_share     the side glass's (daylight opening's) height over the overall height
#   cowl_height   the cowl point (the windscreen's foot) over the front axle's centre, metres
#   dash_to_axle  the front axle to the cowl point along the car, metres (a long one: a long bonnet, the engine behind the
#                 axle; a negative one: the cab over the axle)
ANATOMY = {
    "sedan": ({"a_pillar": 0.085, "b_pillar": 0.09, "c_pillar": 0.3, "screen_bow": 0.13, "rail": 0.07},
              {"pillars": "ABC", "screen_rake": [52, 66], "a_pillar": [0.06, 0.13], "b_pillar": [0.06, 0.14], "c_pillar": [0.18, 0.6],
               "dlo_share": [0.2, 0.34], "cowl_height": [0.5, 0.78], "dash_to_axle": [0.3, 0.75]}),
    "hatchback": ({"a_pillar": 0.085, "b_pillar": 0.09, "c_pillar": 0.36, "screen_bow": 0.13, "rail": 0.07},
                  {"pillars": "ABC", "screen_rake": [50, 64], "a_pillar": [0.06, 0.13], "b_pillar": [0.06, 0.14], "c_pillar": [0.2, 0.7],
                   "dlo_share": [0.2, 0.36], "cowl_height": [0.5, 0.8], "dash_to_axle": [0.25, 0.7]}),
    "fastback": ({"a_pillar": 0.085, "b_pillar": 0.09, "c_pillar": 0.34, "screen_bow": 0.13, "rail": 0.07},
                 {"pillars": "ABC", "screen_rake": [56, 70], "a_pillar": [0.06, 0.13], "b_pillar": [0.06, 0.14], "c_pillar": [0.2, 0.9],
                  "dlo_share": [0.18, 0.32], "cowl_height": [0.45, 0.75], "dash_to_axle": [0.3, 0.8]}),
    "suv": ({"a_pillar": 0.09, "b_pillar": 0.09, "c_pillar": 0.1, "d_pillar": 0.16, "screen_bow": 0.13, "rail": 0.07},
            {"pillars": "ABCD", "screen_rake": [45, 60], "a_pillar": [0.06, 0.14], "b_pillar": [0.06, 0.14], "c_pillar": [0.06, 0.18],
             "d_pillar": [0.08, 0.4], "dlo_share": [0.18, 0.32], "cowl_height": [0.6, 0.95], "dash_to_axle": [0.25, 0.7]}),
    "sports-car": ({"a_pillar": 0.075, "b_pillar": 0.08, "c_pillar": 0.3, "screen_bow": 0.17, "rail": 0.055},
                   {"pillars": "ABC", "screen_rake": [58, 72], "a_pillar": [0.05, 0.12], "b_pillar": [0.04, 0.14], "c_pillar": [0.15, 0.8],
                    "dlo_share": [0.15, 0.3], "cowl_height": [0.35, 0.65], "dash_to_axle": [0.7, 1.2]}),
    "pickup": ({"a_pillar": 0.09, "b_pillar": 0.09, "c_pillar": 0.14, "screen_bow": 0.13, "rail": 0.07},
               {"pillars": "ABC", "screen_rake": [45, 62], "a_pillar": [0.06, 0.14], "b_pillar": [0.06, 0.14], "c_pillar": [0.08, 0.3],
                "dlo_share": [0.18, 0.32], "cowl_height": [0.65, 1.0], "dash_to_axle": [0.25, 0.7]}),
    "van": ({"a_pillar": 0.09, "b_pillar": 0.09, "c_pillar": 0.1, "d_pillar": 0.14, "screen_bow": 0.1, "rail": 0.07},
            {"pillars": "ABCD", "screen_rake": [32, 55], "a_pillar": [0.06, 0.14], "b_pillar": [0.06, 0.14], "c_pillar": [0.06, 0.2],
             "d_pillar": [0.08, 0.35], "dlo_share": [0.28, 0.48], "cowl_height": [0.55, 0.95], "dash_to_axle": [-0.6, 0.1]}),
    "convertible": ({"a_pillar": 0.07, "screen_bow": 0.13},
                    {"pillars": "A", "screen_rake": [50, 70], "dash_to_axle": [0.4, 0.9], "cowl_height": [0.4, 0.75]}),
}

RULES = {
    "main": (("enum", ["wheelbase", "length"]), "the dimension a drag changes (Vehicle Main=, the node's Main)", None, None),
    "front_follows": ("number", "the share of a change in the main dimension the front overhang (or the nose) takes", -1, 2),
    "rear_follows": ("number", "the share of a change in the main dimension the rear overhang (or the tail) takes", -1, 2),
    "span_follows": ("number", "aircraft: the span's change per change in length (1: in proportion)", 0, 2),
    "beam_follows": ("number", "boats: the beam's change per change in length (1: in proportion)", 0, 2),
    "glass_follows": ("number", "the share of a wheelbase change the cabin (the glass and the rows behind the first) takes", 0, 1),
    "min_front": ("number", "the front overhang never shorter than this", 0, 10),
    "min_rear": ("number", "the rear overhang never shorter than this", 0, 10),
}

MEASURES = {
    # name: what
    "length": "overall length in metres",
    "wheelbase_ratio": "length over wheelbase",
    "front_overhang_ratio": "front overhang over wheelbase",
    "rear_overhang_ratio": "rear overhang over wheelbase",
    "height_width": "height over width",
    "hood_share": "the body's front to the windscreen's foot, as a share of the length",
    "roof_share": "the roof's length (glass top) as a share of the length",
    "rear_deck_share": "the rear glass's foot to the tail, as a share of the length",
    "rear_glass_slope": "the rear glass (roof end to its foot) from the horizontal, degrees",
    "glass_share": "the glass envelope's height (belt to roof) as a share of the height",
    "ground_clearance": "the lowest point between the axles off the ground, metres",
    "hpoint_height": "the first row's hip point off the ground, metres",
    "wheel_share": "the wheel's diameter over the height",
    "bed_share": "the open bed's length as a share of the length",
    "cab_share": "the driver's cab as a share of the length",
    "cargo_share": "the cargo volume's length as a share of the length",
    "power_share": "the power volume's length as a share of the length",
    "floor_height": "the passenger floor off the ground, metres",
    "rows": "rows of people",
    "people": "people in all",
    "wheels": "wheels on the ground",
    "axles": "axles",
    "bogies": "bogies (rail)",
    "track_width": "track (wheel centre to wheel centre across), metres",
    "has_power": "1 when there is a power volume",
    "aspect_ratio": "the wing's span squared over its area",
    "sweep": "the wing's leading-edge sweep, degrees",
    "fineness": "fuselage length over its diameter",
    "span_length": "span over length",
    "htail_ratio": "horizontal tail area over wing area",
    "vtail_ratio": "fin area over wing area",
    "htail_height": "the horizontal tail's height on the fin (0 on the fuselage, 1 on top)",
    "wing_height": "the wing's place on the fuselage (-0.5 low, 0.5 high)",
    "engines": "engines or propellers",
    "engines_aft": "1 when the engines sit on the rear fuselage",
    "engines_wing": "1 when the engines hang under the wing",
    "engines_nose": "1 when the engine drives a nose propeller",
    "rotors": "lifting rotors",
    "rotor_length": "a lifting rotor's diameter over the length",
    "length_beam": "length over beam",
    "freeboard_ratio": "freeboard over length",
    "deadrise": "the bottom's deadrise at the transom, degrees",
    "mast_length": "the mast's height above the waterline over the length",
    "keel_ratio": "the fin keel's depth over the length",
    "decks": "superstructure tiers",
    "house_aft": "where the superstructure's middle sits, as a share of the length from the stern",
    # card 67D: measured on the body surfaces (the form languages' criteria)
    "wedge_angle": "the body's top rising from the nose to the tail (a twelfth of the length in from each end), degrees",
    "screen_rake": "the windscreen from the horizontal, degrees",
    "waist_pinch": "how much narrower the body is midway between the axles than at its widest, metres",
    "flare_front": "how far the body stands out at the front axle past its side midway between the axles, metres",
    "flare_rear": "how far the body stands out at the rear axle past its side midway between the axles, metres",
    "fin_height": "the tailfins' tops above the body's top beside them, metres (0: none)",
    "strakes": "trim lines along each side (chrome lines, speed lines, a character line, planking)",
    "strake_rise": "how much the trim lines rise from front to rear, metres",
    "tail_face": "the tail's end: the body's height 4 cm in from the tail over its height (a cut-off tail is high)",
    "tail_taper": "the half width a sixteenth of the length in from the tail over the half width",
    "skirted_wheels": "wheels hidden behind the body's side (skirts)",
    "plan_corner": "the nose's plan corners: the half width a 25th of the length in from the nose over the half width (square high, round low)",
    "hood_crown": "the bonnet's centre above it a third of the width out, metres (a power bulge is high)",
    "section_fullness": "the section across the bonnet midway along it, bottom to top: its area over its bounding box's (boxy high, round low)",
    "tumblehome_ratio": "the roof's half width over the body's half width, amidships the cabin",
    "glass_taper": "the roof's half width at the rear of the cabin over at its front",
    "c_pillar": "the body-coloured pillar between the side glass and the rear glass, metres (0: a floating roof)",
    "lamp_gap": "the gap between the two front lamps' inner ends over the half width (a light bar across: near 0)",
    "lamp_aspect": "a front lamp's width over its height (slim high, round low)",
    "grille_open": "1 when the front has an open grille or intake, 0 when it is closed",
    "handle_depth": "how far the door handles stand off the body, metres (flush: near 0)",
    "winglets": "winglets at the wing tips",
    "nose_bluntness": "the fuselage's radius a twentieth of its length behind the nose over its largest radius",
    "stem_rake": "the bow's overhang: the stem's top ahead of its foot at the waterline, over the length",
    "sheer_spring": "the sheer's rise from amidships to the bow over the freeboard",
    "fender_peak": "the wings over the front wheels above the bonnet's centre there, metres",
    "rear_hip": "the rear wings over the rear wheels above the side's top midway between the axles, metres",
    "wheel_spokes": "the wheels' spokes (a covered aero wheel: 0)",
}

# ---------------------------------------------------------------- the categories
# Every length in metres. Positions along a car are "behind the front axle".

def crit(measure, lo=None, hi=None, what="", what_zh=""):
    c = {"measure": measure}
    if lo is not None:
        c["min"] = lo
    if hi is not None:
        c["max"] = hi
    c["what"] = what
    c["what_zh"] = what_zh
    return c


E = []

def entry(id, name, name_zh, family, group, summary, summary_zh, features, features_zh, differs, package, rules, criteria,
          aliases=(), keywords=(), references=(), test="", test_zh=""):
    E.append({"_note": NOTE, "id": id,
              "about": {"name": name, "name_zh": name_zh, "family": family, "group": group, "aliases": list(aliases),
                        "summary": summary, "summary_zh": summary_zh, "features": features, "features_zh": features_zh,
                        "differs_from": differs, "keywords": list(keywords), "references": list(references),
                        "test": test, "test_zh": test_zh},
              "package": package, "rules": rules, "recognition": {"criteria": criteria}})


CAR_RULES = {"main": "wheelbase", "front_follows": 0.1, "rear_follows": 0.2, "glass_follows": 0.7, "min_front": 0.5, "min_rear": 0.4}

# --- cars
entry("sedan", "Sedan", "轿车", "car", "car-rear",
      "A three-box car: a hood, a cabin with its own roof, and a separate boot whose lid sits below the rear glass.",
      "三厢车：发动机舱、座舱、行李厢分开，行李厢盖低于后窗。",
      ["a flat boot deck behind a sloping rear glass", "the roof ends well before the tail", "two rows, five seats", "low and longer than wide by about 2.6"],
      ["后窗之后有一段平的行李厢盖", "车顶在车尾之前就结束", "两排五座", "低矮，长约为宽的 2.6 倍"],
      ["against hatchback: a boot deck of its own; the rear glass is not a door", "against fastback: the rear glass stops at a deck instead of running to the tail"],
      {"form": "sedan", "length": 4.85, "width": 1.84, "height": 1.45, "wheelbase": 2.82, "track": 1.58, "wheel_d": 0.66, "wheel_w": 0.225,
       "front_overhang": 0.95, "rear_overhang": 1.08, "ground_clearance": 0.14, "front_lip": 0.28, "rear_lip": 0.36, "axles": 2,
       "max_steer": 36, "arch_gap": 0.05, "arch_width": 0.19, "rows": 2, "seats": [2, 3], "posture": "seated", "h_point": 0.53, "h30": 0.27,
       "back_angle": 25, "first_row": 1.42, "row_pitch": 0.86, "cowl": 0.42, "roof_front": 1.22, "roof_rear": 2.62, "rear_glass_base": 3.18,
       "belt": 0.95, "roof": 1.45, "nose": 0.70, "deck": 1.02, "tumblehome": 0.11, "power_place": "front", "power": [0.60, 0.70, 0.55],
       "luggage_place": "rear", "luggage": [0.95, 1.10, 0.42]},
      CAR_RULES,
      [crit("rear_deck_share", 0.12, None, "a boot deck behind the rear glass, an eighth of the length or more", "后窗后的行李厢盖 ≥ 车长的 1/8"),
       crit("rear_glass_slope", 22, 45, "the rear glass slopes, neither upright nor flat", "后窗是斜的：不竖也不平"),
       crit("roof_share", 0.24, 0.36, "a cabin roof of a quarter to a third of the length", "车顶长占车长 1/4 到 1/3"),
       crit("rows", 2, 2, "two rows", "两排座"),
       crit("height_width", None, 0.84, "lower than wide", "高小于宽")],
      aliases=["saloon", "three-box", "四门轿车", "三厢车"], keywords=["sedan", "saloon", "three box", "轿车", "三厢"],
      test="wheelbase 2.82 m, length 4.85 m", test_zh="轴距 2.82 米，车长 4.85 米")

entry("hatchback", "Hatchback", "两厢车", "car", "car-rear",
      "A two-box car: the roof runs nearly to the tail and drops in a steep tailgate; short overhangs.",
      "两厢车：车顶几乎通到车尾，接一个陡的尾门；前后悬都短。",
      ["the roof runs almost to the tail", "an upright tailgate", "no boot deck", "short rear overhang"],
      ["车顶几乎通到车尾", "尾门接近竖直", "没有行李厢盖", "后悬短"],
      ["against sedan: no boot deck, the tail is the tailgate", "against fastback: the rear glass stands steep, not a long slope"],
      {"form": "hatchback", "length": 4.20, "width": 1.78, "height": 1.47, "wheelbase": 2.62, "track": 1.54, "wheel_d": 0.63, "wheel_w": 0.205,
       "front_overhang": 0.86, "rear_overhang": 0.72, "ground_clearance": 0.14, "front_lip": 0.28, "rear_lip": 0.40, "axles": 2,
       "max_steer": 37, "arch_gap": 0.05, "arch_width": 0.19, "rows": 2, "seats": [2, 3], "posture": "seated", "h_point": 0.56, "h30": 0.29,
       "back_angle": 24, "first_row": 1.30, "row_pitch": 0.82, "cowl": 0.38, "roof_front": 1.12, "roof_rear": 2.95, "rear_glass_base": 3.28,
       "belt": 0.97, "roof": 1.47, "nose": 0.72, "deck": 1.00, "tumblehome": 0.10, "power_place": "front", "power": [0.58, 0.68, 0.55],
       "luggage_place": "rear", "luggage": [0.70, 1.05, 0.55]},
      dict(CAR_RULES, rear_follows=0.1, glass_follows=0.9),
      [crit("rear_deck_share", None, 0.04, "no boot deck: the glass ends at the tail", "没有行李厢盖，玻璃到车尾"),
       crit("rear_glass_slope", 50, None, "a steep tailgate, 50 degrees or more from level", "尾门陡，≥ 50°"),
       crit("rear_overhang_ratio", None, 0.32, "the rear overhang under a third of the wheelbase", "后悬 < 轴距的 1/3"),
       crit("length", None, 4.45, "short: under 4.45 m", "短：< 4.45 米")],
      aliases=["two-box", "hatch", "两厢", "掀背"], keywords=["hatchback", "hatch", "two box", "两厢"],
      test="wheelbase 2.62 m, length 4.20 m", test_zh="轴距 2.62 米，车长 4.20 米")

entry("fastback", "Fastback", "溜背车", "car", "car-rear",
      "A car whose roof falls in one long, shallow slope from the cabin to a short tail.",
      "车顶从座舱一路缓缓滑到很短的车尾，一个长斜面。",
      ["one long shallow slope from roof to tail", "the slope reaches the tail with only a lip", "a short roof"],
      ["从车顶到车尾一个长而缓的斜面", "斜面直到车尾，只留一个小唇", "车顶短"],
      ["against sedan: no flat deck, the slope runs on to the tail", "against hatchback: the rear glass lies shallow and long"],
      {"form": "fastback", "length": 4.80, "width": 1.86, "height": 1.40, "wheelbase": 2.84, "track": 1.60, "wheel_d": 0.67, "wheel_w": 0.235,
       "front_overhang": 0.92, "rear_overhang": 1.04, "ground_clearance": 0.13, "front_lip": 0.26, "rear_lip": 0.36, "axles": 2,
       "max_steer": 36, "arch_gap": 0.05, "arch_width": 0.19, "rows": 2, "seats": [2, 3], "posture": "seated", "h_point": 0.50, "h30": 0.25,
       "back_angle": 26, "first_row": 1.45, "row_pitch": 0.84, "cowl": 0.45, "roof_front": 1.45, "roof_rear": 2.40, "rear_glass_base": 3.70,
       "belt": 0.92, "roof": 1.40, "nose": 0.68, "deck": 0.98, "tumblehome": 0.12, "power_place": "front", "power": [0.60, 0.70, 0.55],
       "luggage_place": "rear", "luggage": [0.85, 1.10, 0.40]},
      CAR_RULES,
      [crit("rear_glass_slope", None, 22, "the rear glass lies at 22 degrees or flatter", "后窗很缓，≤ 22°"),
       crit("rear_deck_share", None, 0.06, "the slope runs on to the tail", "斜面一直到车尾"),
       crit("roof_share", None, 0.2, "a short roof", "车顶短"),
       crit("height_width", None, 0.8, "low", "低")],
      aliases=["sportback", "liftback", "溜背", "快背"], keywords=["fastback", "sloping roof", "溜背"],
      test="wheelbase 2.84 m, length 4.80 m", test_zh="轴距 2.84 米，车长 4.80 米")

entry("suv", "SUV", "SUV（运动型多用途车）", "car", "car",
      "A tall two-box car on large wheels with high ground clearance and an upright, high seating position.",
      "高的两厢车，大轮子、离地间隙高，坐得高而直。",
      ["high ground clearance", "a high hip point", "tall and nearly as high as wide", "large wheels", "an upright tailgate"],
      ["离地间隙高", "H 点高", "高，高度接近宽度", "轮子大", "尾门直立"],
      ["against hatchback: much taller, higher off the ground, bigger wheels", "against van: a hood in front and shorter"],
      {"form": "suv", "length": 4.75, "width": 1.92, "height": 1.72, "wheelbase": 2.85, "track": 1.64, "wheel_d": 0.76, "wheel_w": 0.245,
       "front_overhang": 0.92, "rear_overhang": 0.98, "ground_clearance": 0.21, "front_lip": 0.46, "rear_lip": 0.50, "axles": 2,
       "max_steer": 35, "arch_gap": 0.06, "arch_width": 0.21, "rows": 2, "seats": [2, 3], "posture": "upright", "h_point": 0.75, "h30": 0.34,
       "back_angle": 21, "first_row": 1.38, "row_pitch": 0.88, "cowl": 0.40, "roof_front": 1.15, "roof_rear": 3.45, "rear_glass_base": 3.70,
       "belt": 1.15, "roof": 1.72, "nose": 0.95, "deck": 1.15, "tumblehome": 0.10, "power_place": "front", "power": [0.62, 0.72, 0.62],
       "luggage_place": "rear", "luggage": [0.90, 1.10, 0.70]},
      CAR_RULES,
      [crit("ground_clearance", 0.19, None, "19 cm or more off the ground", "离地 ≥ 19 厘米"),
       crit("hpoint_height", 0.65, None, "the hip point 65 cm or more off the ground", "H 点离地 ≥ 65 厘米"),
       crit("height_width", 0.85, None, "nearly as tall as wide", "高接近宽"),
       crit("rear_glass_slope", 50, None, "an upright tailgate", "尾门直立"),
       crit("roof_share", 0.4, None, "a long roof that runs to the tailgate", "车顶长，一直到尾门")],
      aliases=["sport utility vehicle", "crossover", "越野车", "运动型多用途车"], keywords=["suv", "4x4", "off-road", "越野"],
      test="wheelbase 2.85 m, length 4.75 m", test_zh="轴距 2.85 米，车长 4.75 米")

entry("sports-car", "Sports car", "跑车", "car", "car",
      "A low two-seat car: the cabin set well back behind a long hood, wide and low, the hip point near the ground.",
      "低矮的双座车：座舱靠后，前面一个长引擎盖，又宽又低，人坐得贴地。",
      ["very low against its width", "one row of two seats", "a long hood, the cabin set back", "the hip point near the ground"],
      ["比宽度低很多", "一排两座", "长引擎盖，座舱靠后", "H 点贴近地面"],
      ["against convertible: a fixed roof, one row only", "against sedan: one row, much lower, longer hood"],
      {"form": "sports", "length": 4.45, "width": 1.92, "height": 1.22, "wheelbase": 2.45, "track": 1.62, "wheel_d": 0.68, "wheel_w": 0.27,
       "front_overhang": 1.00, "rear_overhang": 1.00, "ground_clearance": 0.11, "front_lip": 0.19, "rear_lip": 0.28, "axles": 2,
       "max_steer": 34, "arch_gap": 0.04, "arch_width": 0.18, "rows": 1, "seats": [2], "posture": "reclined", "h_point": 0.38, "h30": 0.17,
       "back_angle": 30, "first_row": 1.72, "row_pitch": 0.8, "cowl": 0.95, "roof_front": 1.70, "roof_rear": 2.35, "rear_glass_base": 2.98,
       "belt": 0.86, "roof": 1.22, "nose": 0.55, "deck": 0.92, "tumblehome": 0.15, "power_place": "front", "power": [0.85, 0.70, 0.36],
       "luggage_place": "rear", "luggage": [0.55, 1.00, 0.32]},
      dict(CAR_RULES, front_follows=0.4, rear_follows=0.1, glass_follows=0.3),
      [crit("height_width", None, 0.68, "very low: under 0.68 of the width", "很低：高 < 宽的 0.68"),
       crit("hpoint_height", None, 0.45, "the hip point under 45 cm", "H 点 < 45 厘米"),
       crit("rows", 1, 1, "one row", "一排座"),
       crit("hood_share", 0.33, None, "the hood a third of the length or more", "引擎盖 ≥ 车长的 1/3"),
       crit("roof_share", 0.08, None, "a fixed roof", "有固定车顶")],
      aliases=["coupe", "GT", "跑车", "双门跑车"], keywords=["sports car", "coupe", "跑车"],
      test="wheelbase 2.45 m, length 4.45 m", test_zh="轴距 2.45 米，车长 4.45 米")

entry("pickup", "Pickup truck", "皮卡", "car", "car",
      "A cab and an open load bed behind it on a tall frame; big wheels, high off the ground.",
      "前面驾驶室，后面一个敞开的货斗，车架高，轮子大。",
      ["an open bed behind the cab", "a long wheelbase", "high ground clearance", "the cab's roof ends at the bed"],
      ["驾驶室后一个敞开货斗", "轴距长", "离地高", "车顶在货斗前结束"],
      ["against SUV: an open bed instead of a closed rear", "against truck: a car's size and a hood in front"],
      {"form": "pickup", "length": 5.35, "width": 1.92, "height": 1.82, "wheelbase": 3.25, "track": 1.62, "wheel_d": 0.80, "wheel_w": 0.255,
       "front_overhang": 0.95, "rear_overhang": 1.15, "ground_clearance": 0.23, "front_lip": 0.45, "rear_lip": 0.60, "axles": 2,
       "max_steer": 36, "arch_gap": 0.07, "arch_width": 0.23, "rows": 2, "seats": [2, 3], "posture": "upright", "h_point": 0.85, "h30": 0.35,
       "back_angle": 20, "first_row": 1.40, "row_pitch": 0.82, "cowl": 0.40, "roof_front": 1.15, "roof_rear": 2.60, "rear_glass_base": 2.62,
       "belt": 1.25, "roof": 1.82, "nose": 1.12, "deck": 1.22, "tumblehome": 0.08, "power_place": "front", "power": [0.70, 0.75, 0.65],
       "luggage_place": "bed", "luggage": [1.70, 1.50, 0.50]},
      dict(CAR_RULES, rear_follows=0.6, glass_follows=0.1),
      [crit("bed_share", 0.28, None, "an open bed of more than a quarter of the length", "货斗 > 车长的 1/4"),
       crit("ground_clearance", 0.2, None, "20 cm or more off the ground", "离地 ≥ 20 厘米"),
       crit("roof_share", None, 0.3, "the cab's roof short", "驾驶室顶短"),
       crit("wheelbase_ratio", None, 1.75, "a long wheelbase", "轴距长")],
      aliases=["pick-up", "ute", "皮卡车", "小货车"], keywords=["pickup", "truck bed", "皮卡"],
      test="wheelbase 3.25 m, length 5.35 m", test_zh="轴距 3.25 米，车长 5.35 米")

entry("van", "Van", "面包车", "car", "car",
      "A one-box car: a short sloping nose, then one tall box to the tail; three rows or a load space.",
      "单厢车：短的斜鼻子，后面一个高箱子直到车尾；三排座或者装货。",
      ["almost no hood", "a tall box as high as it is wide", "the roof runs flat to the tail", "three rows"],
      ["几乎没有引擎盖", "高箱子，高接近宽", "车顶平直到车尾", "三排座"],
      ["against SUV: no hood to speak of, taller, the box starts at the windscreen", "against bus: a car's length"],
      {"form": "van", "length": 5.10, "width": 1.93, "height": 1.98, "wheelbase": 3.20, "track": 1.64, "wheel_d": 0.68, "wheel_w": 0.215,
       "front_overhang": 0.86, "rear_overhang": 1.04, "ground_clearance": 0.17, "front_lip": 0.32, "rear_lip": 0.42, "axles": 2,
       "max_steer": 38, "arch_gap": 0.05, "arch_width": 0.20, "rows": 3, "seats": [2, 2, 3], "posture": "upright", "h_point": 0.80, "h30": 0.36,
       "back_angle": 18, "first_row": 0.80, "row_pitch": 0.95, "cowl": -0.30, "roof_front": 0.55, "roof_rear": 4.18, "rear_glass_base": 4.22,
       "belt": 1.08, "roof": 1.98, "nose": 0.95, "deck": 1.05, "tumblehome": 0.06, "power_place": "front", "power": [0.55, 0.70, 0.50],
       "luggage_place": "rear", "luggage": [0.55, 1.40, 0.90]},
      dict(CAR_RULES, front_follows=0.05, rear_follows=0.15, glass_follows=1.0),
      [crit("hood_share", None, 0.13, "almost no hood", "几乎没有引擎盖"),
       crit("height_width", 0.98, None, "as tall as wide", "高 ≈ 宽"),
       crit("roof_share", 0.6, None, "the roof runs most of the length", "车顶占车长大半"),
       crit("rows", 3, None, "three rows", "三排")],
      aliases=["minivan", "MPV", "people carrier", "面包车", "商务车"], keywords=["van", "minivan", "mpv", "面包车"],
      test="wheelbase 3.20 m, length 5.10 m", test_zh="轴距 3.20 米，车长 5.10 米")

entry("convertible", "Convertible", "敞篷车", "car", "car",
      "A car with no fixed roof: a framed windscreen, the cabin open above the belt, the top folded behind the seats.",
      "没有固定车顶：只有带框的风挡，腰线以上敞开，篷折在座椅后。",
      ["no roof: only a windscreen above the belt", "the people's heads above the body", "a low deck behind the seats"],
      ["没有车顶：腰线以上只有风挡", "人头露在车身上面", "座椅后一个低的后盖"],
      ["against sports car: open above the belt", "against sedan: no roof and no rear glass"],
      {"form": "convertible", "length": 4.55, "width": 1.84, "height": 1.32, "wheelbase": 2.62, "track": 1.58, "wheel_d": 0.66, "wheel_w": 0.235,
       "front_overhang": 0.90, "rear_overhang": 1.03, "ground_clearance": 0.12, "front_lip": 0.22, "rear_lip": 0.34, "axles": 2,
       "max_steer": 35, "arch_gap": 0.05, "arch_width": 0.18, "rows": 2, "seats": [2, 2], "posture": "seated", "h_point": 0.46, "h30": 0.23,
       "back_angle": 26, "first_row": 1.45, "row_pitch": 0.78, "cowl": 0.62, "roof_front": 1.18, "roof_rear": 1.18, "rear_glass_base": 1.18,
       "belt": 0.92, "roof": 0.0, "nose": 0.64, "deck": 0.95, "tumblehome": 0.0, "power_place": "front", "power": [0.62, 0.70, 0.52],
       "luggage_place": "rear", "luggage": [0.70, 1.00, 0.35]},
      CAR_RULES,
      [crit("roof_share", None, 0.02, "no roof", "没有车顶"),
       crit("glass_share", None, 0.33, "only a windscreen above the belt", "腰线以上只有风挡"),
       crit("rows", 1, 2, "one or two rows", "一到两排"),
       crit("height_width", None, 0.76, "low", "低")],
      aliases=["cabriolet", "roadster", "open car", "敞篷", "软顶车"], keywords=["convertible", "cabriolet", "open top", "敞篷"],
      test="wheelbase 2.62 m, length 4.55 m", test_zh="轴距 2.62 米，车长 4.55 米")

# --- two wheels
TWO_RULES = {"main": "wheelbase", "front_follows": 0.3, "rear_follows": 0.3, "glass_follows": 0.5, "min_front": 0.2, "min_rear": 0.2}
entry("bicycle", "Bicycle", "自行车", "two-wheeler", "two-wheel",
      "Two big thin wheels in line, a light frame between them, the rider's hip on a saddle high over the cranks.",
      "两个又大又细的轮子前后一线，中间一个轻车架，人坐在高高的鞍座上，脚在曲柄上。",
      ["two wheels in line", "wheels more than half the height", "no motor", "the rider is the power"],
      ["两轮一线", "轮径超过总高的一半", "没有动力", "人就是动力"],
      ["against motorcycle: no engine, thin tyres, the wheels larger against the whole"],
      {"form": "bicycle", "length": 1.75, "width": 0.60, "height": 1.08, "wheelbase": 1.02, "track": 0.0, "wheel_d": 0.68, "wheel_w": 0.035,
       "front_overhang": 0.36, "rear_overhang": 0.37, "ground_clearance": 0.28, "front_lip": 0.3, "rear_lip": 0.3, "axles": 2,
       "max_steer": 60, "arch_gap": 0.02, "arch_width": 0.03, "rows": 1, "seats": [1], "posture": "rider", "h_point": 0.95, "h30": 0.70,
       "back_angle": 40, "first_row": 0.78, "row_pitch": 0.8, "belt": 0.0, "roof": 0.0, "power_place": "none",
       "luggage_place": "none"},
      TWO_RULES,
      [crit("wheels", 2, 2, "two wheels", "两个轮子"),
       crit("track_width", None, 0.05, "the wheels in line", "两轮一线"),
       crit("has_power", None, 0, "no motor", "没有动力"),
       crit("wheel_share", 0.55, None, "the wheels over half the height", "轮径 > 总高的一半")],
      aliases=["bike", "cycle", "单车", "脚踏车"], keywords=["bicycle", "bike", "自行车"],
      test="wheelbase 1.02 m, wheels 0.68 m", test_zh="轴距 1.02 米，轮径 0.68 米")

entry("motorcycle", "Motorcycle", "摩托车", "two-wheeler", "two-wheel",
      "Two wheels in line with an engine slung low between them, a tank before the rider's seat.",
      "两轮一线，两轮之间低处挂着发动机，座前一个油箱。",
      ["two wheels in line", "an engine between the wheels", "fat tyres", "a seat over the rear wheel's front"],
      ["两轮一线", "两轮之间有发动机", "轮胎宽", "座椅在后轮前上方"],
      ["against bicycle: an engine, wider tyres, a longer wheelbase, smaller wheels against the whole"],
      {"form": "motorcycle", "length": 2.15, "width": 0.80, "height": 1.15, "wheelbase": 1.45, "track": 0.0, "wheel_d": 0.62, "wheel_w": 0.16,
       "front_overhang": 0.38, "rear_overhang": 0.32, "ground_clearance": 0.14, "front_lip": 0.3, "rear_lip": 0.4, "axles": 2,
       "max_steer": 35, "arch_gap": 0.04, "arch_width": 0.05, "rows": 1, "seats": [1], "posture": "rider", "h_point": 0.82, "h30": 0.48,
       "back_angle": 15, "first_row": 0.85, "row_pitch": 0.6, "belt": 0.0, "roof": 0.0, "power_place": "frame", "power": [0.45, 0.40, 0.42],
       "luggage_place": "none"},
      TWO_RULES,
      [crit("wheels", 2, 2, "two wheels", "两个轮子"),
       crit("has_power", 1, None, "an engine", "有发动机"),
       crit("wheel_share", None, 0.58, "the wheels under 0.58 of the height", "轮径 < 总高的 0.58"),
       crit("track_width", None, 0.05, "the wheels in line", "两轮一线")],
      aliases=["motorbike", "摩托", "机车"], keywords=["motorcycle", "motorbike", "摩托车"],
      test="wheelbase 1.45 m, wheels 0.62 m", test_zh="轴距 1.45 米，轮径 0.62 米")

# --- heavy
entry("truck", "Truck", "卡车", "heavy", "heavy",
      "A flat-fronted cab over the engine and a long, tall cargo box behind, on big wheels with twin tyres at the rear.",
      "平头驾驶室坐在发动机上，后面一个又长又高的货箱，大轮子，后轴双胎。",
      ["a cab over the engine, flat front", "a tall cargo box over half the length", "big wheels, twin rear tyres", "tall: 3.5 m or more"],
      ["平头驾驶室在发动机上", "高货箱占车长一半以上", "大轮子，后面双胎", "高：≥ 3.5 米"],
      ["against bus: a short cab and a windowless box", "against pickup: much bigger, no hood"],
      {"form": "truck", "length": 9.40, "width": 2.50, "height": 3.60, "wheelbase": 5.20, "track": 2.00, "wheel_d": 1.04, "wheel_w": 0.30,
       "front_overhang": 1.45, "rear_overhang": 2.75, "ground_clearance": 0.28, "front_lip": 0.45, "rear_lip": 1.0, "axles": 2,
       "max_steer": 45, "arch_gap": 0.08, "arch_width": 0.34, "rows": 1, "seats": [2], "posture": "upright", "h_point": 1.75, "h30": 0.42,
       "back_angle": 15, "first_row": 0.10, "row_pitch": 0.8, "cowl": -1.40, "roof_front": -1.10, "roof_rear": 0.55, "rear_glass_base": 0.55,
       "belt": 1.95, "roof": 3.00, "nose": 1.40, "deck": 1.25, "tumblehome": 0.02, "cab": 2.0, "power_place": "under",
       "power": [1.10, 0.90, 0.90], "luggage_place": "box", "luggage": [7.00, 2.48, 2.40]},
      {"main": "wheelbase", "front_follows": 0.0, "rear_follows": 0.5, "glass_follows": 0.0, "min_front": 1.2, "min_rear": 0.8},
      [crit("cab_share", None, 0.3, "a short cab", "驾驶室短"),
       crit("cargo_share", 0.55, None, "the cargo box over half the length", "货箱 > 车长的一半"),
       crit("hood_share", None, 0.05, "a flat front, no hood", "平头，没有引擎盖"),
       crit("axles", 2, None, "two axles or more", "≥ 2 轴"),
       crit("wheel_share", None, 0.35, "the wheels small against its height", "轮子相对车高小")],
      aliases=["lorry", "box truck", "货车", "厢式货车"], keywords=["truck", "lorry", "卡车", "货车"],
      test="wheelbase 5.20 m, length 9.40 m", test_zh="轴距 5.20 米，车长 9.40 米")

entry("bus", "Bus", "大客车", "heavy", "heavy",
      "A long low-floor box with a band of tall windows from end to end, the front wheels far back, seats and standing room.",
      "长的低地板箱子，从头到尾一条高窗带，前轮很靠后，有座也有站位。",
      ["a long box, 10 m or more", "a low floor", "tall windows the whole length", "many seats and standing room"],
      ["长箱子，≥ 10 米", "低地板", "通长的高窗", "座位多，还有站位"],
      ["against tram: on tyres, two axles, a driver's end only at the front", "against truck: windows the whole length"],
      {"form": "bus", "length": 12.0, "width": 2.55, "height": 3.10, "wheelbase": 5.90, "track": 2.10, "wheel_d": 0.96, "wheel_w": 0.28,
       "front_overhang": 2.70, "rear_overhang": 3.40, "ground_clearance": 0.15, "front_lip": 0.38, "rear_lip": 0.72, "axles": 2,
       "max_steer": 50, "arch_gap": 0.07, "arch_width": 0.33, "rows": 9, "seats": [4], "posture": "upright", "standing": 40, "h_point": 0.80,
       "h30": 0.42, "back_angle": 10, "first_row": -0.6, "row_pitch": 0.80, "cowl": -2.65, "roof_front": -2.40, "roof_rear": 9.20,
       "rear_glass_base": 9.25, "belt": 1.10, "roof": 2.95, "nose": 1.0, "deck": 1.0, "tumblehome": 0.02, "floor": 0.34,
       "power_place": "rear", "power": [1.60, 2.00, 1.10], "luggage_place": "none"},
      {"main": "wheelbase", "front_follows": 0.0, "rear_follows": 0.3, "glass_follows": 1.0, "min_front": 2.0, "min_rear": 2.0},
      [crit("length", 10, None, "10 m long or more", "长 ≥ 10 米"),
       crit("floor_height", None, 0.45, "a low floor", "低地板"),
       crit("glass_share", 0.45, None, "tall windows", "高窗"),
       crit("people", 30, None, "thirty people or more", "≥ 30 人"),
       crit("axles", 2, 3, "on two or three axles", "两到三轴")],
      aliases=["coach", "city bus", "公交车", "巴士", "客车"], keywords=["bus", "coach", "公交", "大巴"],
      test="length 12.0 m, wheelbase 5.90 m", test_zh="车长 12.0 米，轴距 5.90 米")

entry("tram", "Tram", "有轨电车", "heavy", "heavy",
      "Several low-floor cars joined into one long body on bogies on rails, a driver's end at each end, a pantograph on top.",
      "几节低地板车厢连成一长条，坐在轨道上的转向架上，两头都能开，车顶有受电弓。",
      ["very long, 20 m or more", "on three or more bogies", "a low floor", "the same at both ends"],
      ["很长，≥ 20 米", "≥ 3 个转向架", "低地板", "两头一样"],
      ["against bus: on rails and bogies, much longer, a cab at both ends", "against locomotive: low floor, windows, people"],
      {"form": "tram", "length": 30.0, "width": 2.65, "height": 3.40, "wheelbase": 22.0, "track": 1.435, "wheel_d": 0.62, "wheel_w": 0.12,
       "front_overhang": 4.0, "rear_overhang": 4.0, "ground_clearance": 0.08, "front_lip": 0.30, "rear_lip": 0.30, "axles": 3,
       "axles_per_bogie": 2, "bogie_axle": 1.8, "max_steer": 0, "rows": 18, "seats": [4], "posture": "upright", "standing": 120, "h_point": 0.78,
       "h30": 0.44, "back_angle": 8, "first_row": -2.0, "row_pitch": 1.4, "cowl": -3.9, "roof_front": -3.6, "roof_rear": 25.6,
       "rear_glass_base": 25.9, "belt": 0.95, "roof": 2.85, "nose": 0.95, "deck": 0.95, "tumblehome": 0.03, "floor": 0.35,
       "power_place": "under", "power": [3.0, 1.6, 0.25], "luggage_place": "none"},
      {"main": "wheelbase", "front_follows": 0.0, "rear_follows": 0.0, "glass_follows": 1.0, "min_front": 2.0, "min_rear": 2.0},
      [crit("length", 20, None, "20 m long or more", "长 ≥ 20 米"),
       crit("bogies", 3, None, "three bogies or more", "≥ 3 个转向架"),
       crit("floor_height", None, 0.42, "a low floor", "低地板"),
       crit("track_width", 1.38, 1.5, "on standard-gauge rails", "标准轨距")],
      aliases=["streetcar", "light rail", "电车", "轻轨"], keywords=["tram", "streetcar", "有轨电车"],
      test="length 30 m, three bogies", test_zh="车长 30 米，三个转向架")

entry("locomotive", "Locomotive", "火车头（机车）", "heavy", "heavy",
      "A long, heavy hood of machinery on two three-axle bogies, a driver's cab at each end, no passengers.",
      "长而重的机器舱坐在两个三轴转向架上，两头各一个司机室，不载人。",
      ["two bogies of three axles", "big wheels", "the machinery room most of the length", "a short cab at each end"],
      ["两个三轴转向架", "轮子大", "机器间占大半", "两头各一个短司机室"],
      ["against tram: no passengers, high floor, big wheels, a machinery room"],
      {"form": "locomotive", "length": 20.0, "width": 3.00, "height": 4.30, "wheelbase": 13.0, "track": 1.435, "wheel_d": 1.10, "wheel_w": 0.14,
       "front_overhang": 3.5, "rear_overhang": 3.5, "ground_clearance": 0.20, "front_lip": 0.25, "rear_lip": 0.25, "axles": 2,
       "axles_per_bogie": 3, "bogie_axle": 1.9, "max_steer": 0, "rows": 1, "seats": [2], "posture": "upright", "h_point": 2.30,
       "h30": 0.45, "back_angle": 10, "first_row": -2.1, "row_pitch": 1.0, "cowl": -3.2, "roof_front": -2.9, "roof_rear": -1.3,
       "rear_glass_base": -1.3, "belt": 2.75, "roof": 4.10, "nose": 2.2, "deck": 3.8, "tumblehome": 0.05, "cab": 2.6, "floor": 1.65,
       "power_place": "mid", "power": [11.0, 2.4, 2.2], "luggage_place": "none"},
      {"main": "wheelbase", "front_follows": 0.0, "rear_follows": 0.0, "glass_follows": 0.0, "min_front": 2.0, "min_rear": 2.0},
      [crit("bogies", 2, 2, "two bogies", "两个转向架"),
       crit("wheel_share", 0.24, None, "big wheels", "大轮子"),
       crit("power_share", 0.45, None, "machinery over 45 % of the length", "机器间 > 车长 45 %"),
       crit("cab_share", None, 0.18, "short cabs", "司机室短"),
       crit("people", None, 4, "a crew only", "只有司机")],
      aliases=["engine", "loco", "机车", "火车头"], keywords=["locomotive", "train", "机车", "火车"],
      test="length 20 m, two three-axle bogies", test_zh="车长 20 米，两个三轴转向架")

# --- aircraft
AIR_RULES = {"main": "length", "span_follows": 0.6}
entry("airliner", "Airliner", "客机", "aircraft", "jets",
      "A long round fuselage with a moderately swept low wing, two engines slung under it and a conventional tail.",
      "细长的圆机身，中等后掠的下单翼，翼下吊两台发动机，常规尾翼。",
      ["a long slim tube", "a swept low wing", "two engines under the wing", "a tailplane on the fuselage", "six seats abreast, a hundred people and more"],
      ["细长的圆管", "后掠下单翼", "翼下两台发动机", "平尾在机身上", "一排六座，上百人"],
      ["against business jet: engines under the wing, not by the tail; a tailplane low, not a T-tail; far longer"],
      {"form": "airliner", "length": 38.0, "width": 34.0, "height": 11.8, "fuselage_d": 3.95, "span": 34.0, "root_chord": 7.2, "tip_chord": 1.5,
       "sweep": 26, "dihedral": 5, "wing_x": 0.36, "wing_z": -0.38, "htail_span": 13.0, "htail_root": 3.8, "htail_tip": 1.3, "htail_z": 0.0,
       "vtail_h": 6.2, "vtail_root": 5.6, "vtail_tip": 1.9, "tail_sweep": 34, "engines": 2, "engine_d": 2.0, "engine_l": 4.4, "gear": 1.5,
       "rows": 30, "abreast": 6, "seats": [6], "posture": "seated", "first_row": 6.5, "row_pitch": 0.79, "h30": 0.45, "back_angle": 15,
       "power_place": "wing", "luggage_place": "hold", "luggage": [22.0, 2.4, 1.1]},
      AIR_RULES,
      [crit("aspect_ratio", 7.5, 11.5, "a moderately slender wing", "展弦比中等"),
       crit("sweep", 20, None, "a swept wing", "后掠翼"),
       crit("engines_wing", 1, None, "engines under the wing", "发动机挂在翼下"),
       crit("fineness", 8.5, None, "a long slim fuselage", "机身细长"),
       crit("people", 100, None, "a hundred people or more", "≥ 100 人")],
      aliases=["passenger jet", "airliner", "jetliner", "客机", "民航客机", "窄体客机"], keywords=["airliner", "passenger jet", "客机"],
      test="length 38 m, span 34 m", test_zh="机长 38 米，翼展 34 米")

entry("business-jet", "Business jet", "公务机", "aircraft", "jets",
      "A small jet: a slim fuselage, a swept low wing, two engines on the rear fuselage beside a T-tail.",
      "小型喷气机：细机身，后掠下单翼，两台发动机装在后机身两侧，T 形尾翼。",
      ["two engines on the rear fuselage", "a T-tail", "a small cabin, two seats abreast", "under 25 m"],
      ["两台发动机在后机身", "T 形尾", "小客舱，一排两座", "< 25 米"],
      ["against airliner: the engines by the tail, a T-tail, far smaller, a few people"],
      {"form": "bizjet", "length": 20.0, "width": 19.0, "height": 6.0, "fuselage_d": 2.40, "span": 19.0, "root_chord": 3.6, "tip_chord": 1.1,
       "sweep": 28, "dihedral": 3, "wing_x": 0.40, "wing_z": -0.38, "htail_span": 7.0, "htail_root": 2.0, "htail_tip": 0.9, "htail_z": 1.0,
       "vtail_h": 3.4, "vtail_root": 3.4, "vtail_tip": 1.8, "tail_sweep": 40, "engines": 2, "engine_d": 1.1, "engine_l": 3.0, "gear": 0.70,
       "rows": 4, "abreast": 2, "seats": [2], "posture": "seated", "first_row": 5.0, "row_pitch": 1.25, "h30": 0.42, "back_angle": 15,
       "power_place": "tail", "luggage_place": "hold", "luggage": [1.8, 1.2, 1.0]},
      AIR_RULES,
      [crit("engines_aft", 1, None, "engines on the rear fuselage", "发动机在后机身"),
       crit("htail_height", 0.8, None, "a T-tail", "T 形尾"),
       crit("length", None, 25, "under 25 m", "< 25 米"),
       crit("people", None, 19, "nineteen people or fewer", "≤ 19 人")],
      aliases=["bizjet", "private jet", "corporate jet", "公务机", "私人飞机"], keywords=["business jet", "private jet", "公务机"],
      test="length 20 m, span 19 m", test_zh="机长 20 米，翼展 19 米")

entry("light-aircraft", "Light aircraft", "轻型飞机", "aircraft", "aircraft",
      "A small propeller plane: an engine and propeller in the nose, a straight high wing over a four-seat cabin, fixed wheels.",
      "小螺旋桨飞机：机头一台发动机带螺旋桨，直的上单翼在四座舱上面，固定起落架。",
      ["a propeller in the nose", "a straight, unswept wing", "a high wing over the cabin", "four seats"],
      ["机头螺旋桨", "直机翼，不后掠", "上单翼在座舱上", "四座"],
      ["against glider: an engine, a short fat wing", "against airliner: no sweep, a propeller, tiny"],
      {"form": "light", "length": 8.3, "width": 11.0, "height": 2.7, "fuselage_d": 1.6, "span": 11.0, "root_chord": 1.6, "tip_chord": 1.2,
       "sweep": 0, "dihedral": 2, "wing_x": 0.24, "wing_z": 0.55, "htail_span": 3.4, "htail_root": 1.2, "htail_tip": 0.8, "htail_z": 0.0,
       "vtail_h": 1.5, "vtail_root": 1.3, "vtail_tip": 0.7, "tail_sweep": 30, "engines": 1, "engine_d": 1.85, "engine_l": 1.0, "gear": 0.55,
       "rows": 2, "abreast": 2, "seats": [2], "posture": "seated", "first_row": 2.25, "row_pitch": 0.95, "h30": 0.28, "back_angle": 18,
       "power_place": "nose", "power": [1.0, 0.8, 0.7], "luggage_place": "cabin", "luggage": [0.8, 0.9, 0.6]},
      AIR_RULES,
      [crit("engines_nose", 1, None, "a propeller in the nose", "机头螺旋桨"),
       crit("sweep", None, 5, "a straight wing", "直机翼"),
       crit("wing_height", 0.3, None, "a high wing", "上单翼"),
       crit("span_length", 1.15, None, "the span wider than the length", "翼展大于机长")],
      aliases=["light plane", "general aviation", "four-seat plane", "通用飞机", "小飞机"],
      keywords=["light aircraft", "propeller", "轻型飞机"],
      test="length 8.3 m, span 11 m", test_zh="机长 8.3 米，翼展 11 米")

entry("glider", "Glider", "滑翔机", "aircraft", "aircraft",
      "A slender pod-and-boom fuselage under a very long, narrow wing, a T-tail, no engine, the pilot reclined.",
      "细长的机身，上面一副又长又窄的机翼，T 形尾，没有发动机，飞行员半躺。",
      ["a very long, narrow wing", "no engine", "a T-tail", "one reclined seat"],
      ["机翼又长又窄", "没有发动机", "T 形尾", "一个半躺的座位"],
      ["against light aircraft: no engine, the wing twice as slender, the span over twice the length"],
      {"form": "glider", "length": 6.8, "width": 15.0, "height": 1.4, "fuselage_d": 0.85, "span": 15.0, "root_chord": 0.95, "tip_chord": 0.38,
       "sweep": 1, "dihedral": 3, "wing_x": 0.33, "wing_z": 0.25, "htail_span": 2.6, "htail_root": 0.62, "htail_tip": 0.34, "htail_z": 1.0,
       "vtail_h": 1.1, "vtail_root": 1.05, "vtail_tip": 0.5, "tail_sweep": 25, "engines": 0, "gear": 0.15,
       "rows": 1, "abreast": 1, "seats": [1], "posture": "reclined", "first_row": 1.45, "row_pitch": 0.9, "h30": 0.10, "back_angle": 58,
       "power_place": "none", "luggage_place": "none"},
      dict(AIR_RULES, span_follows=0.8),
      [crit("aspect_ratio", 18, None, "a very slender wing", "机翼极细长"),
       crit("engines", None, 0, "no engine", "没有发动机"),
       crit("span_length", 1.9, None, "the span about twice the length or more", "翼展 ≥ 机长约两倍"),
       crit("htail_height", 0.8, None, "a T-tail", "T 形尾")],
      aliases=["sailplane", "滑翔机"], keywords=["glider", "sailplane", "滑翔机"],
      test="length 6.8 m, span 15 m", test_zh="机长 6.8 米，翼展 15 米")

entry("helicopter", "Helicopter", "直升机", "aircraft", "aircraft",
      "A rounded cabin under one big rotor on a mast, a long tail boom with a small tail rotor, on skids.",
      "圆圆的座舱，头顶桅杆上一个大旋翼，长尾梁末端一个小尾桨，落在滑橇上。",
      ["one main rotor as long as the whole", "a slim tail boom", "a tail rotor", "no wing", "skids"],
      ["一个主旋翼，直径和机长相当", "细尾梁", "尾桨", "没有机翼", "滑橇"],
      ["against multirotor: one big rotor and a tail rotor, a cabin with people"],
      {"form": "helicopter", "length": 10.0, "width": 2.2, "height": 3.4, "fuselage_d": 1.8, "span": 0, "rotor_d": 10.2, "rotors": 1,
       "rotor_h": 3.2, "tail_rotor_d": 1.8, "boom": 4.2, "gear": 0.45, "engines": 1, "engine_d": 0.6, "engine_l": 1.4,
       "rows": 2, "abreast": 2, "seats": [2, 2], "posture": "seated", "first_row": 1.3, "row_pitch": 1.0, "h30": 0.35, "back_angle": 15,
       "power_place": "mast", "power": [1.4, 0.8, 0.6], "luggage_place": "none"},
      {"main": "length", "span_follows": 0.0},
      [crit("rotors", 1, 1, "one main rotor", "一个主旋翼"),
       crit("rotor_length", 0.85, None, "the rotor about as long as the whole", "旋翼直径接近机长"),
       crit("aspect_ratio", None, 0, "no wing", "没有机翼"),
       crit("people", 1, None, "people on board", "有人乘坐")],
      aliases=["chopper", "rotorcraft", "直升飞机"], keywords=["helicopter", "rotor", "直升机"],
      test="length 10 m, rotor 10.2 m", test_zh="机长 10 米，旋翼 10.2 米")

entry("drone", "Multirotor drone", "多旋翼无人机", "aircraft", "aircraft",
      "A small flat body with four arms, a motor and propeller at each end, no people.",
      "小扁机身伸出四根臂，每根末端一个电机和螺旋桨，不载人。",
      ["four or more rotors on arms", "a small flat body", "no people", "under a metre across"],
      ["四个或更多旋翼在臂上", "机身小而扁", "不载人", "宽 < 1 米"],
      ["against helicopter: many small rotors, no tail rotor, no cabin"],
      {"form": "drone", "length": 0.48, "width": 0.48, "height": 0.16, "fuselage_d": 0.07, "span": 0, "rotor_d": 0.24, "rotors": 4,
       "rotor_h": 0.09, "arm": 0.225, "gear": 0.06, "engines": 4, "rows": 0, "seats": [0], "posture": "none",
       "power_place": "floor", "power": [0.14, 0.07, 0.04], "luggage_place": "none"},
      {"main": "length", "span_follows": 0.0},
      [crit("rotors", 4, None, "four rotors or more", "≥ 4 个旋翼"),
       crit("people", None, 0, "no people", "不载人"),
       crit("length", None, 1.0, "under a metre", "< 1 米"),
       crit("rotor_length", 0.35, 0.7, "each rotor a third to two thirds of the whole", "每个旋翼为整体的 1/3 到 2/3")],
      aliases=["quadcopter", "quadrotor", "UAV", "无人机", "四旋翼"], keywords=["drone", "quadcopter", "无人机"],
      test="motor to motor 0.45 m, 0.24 m propellers", test_zh="对角电机距 0.45 米，螺旋桨 0.24 米")

# --- boats
BOAT_RULES = {"main": "length", "beam_follows": 0.7}
entry("sailboat", "Sailboat", "帆船", "boat", "boats",
      "A slim hull with a deep fin keel, a tall mast amidships carrying a mainsail and a headsail, a low cabin and an aft cockpit.",
      "细长船体加深的鳍龙骨，船中一根高桅杆挂主帆和前帆，低矮船舱，船尾驾驶舱。",
      ["a mast taller than the hull is long", "a deep fin keel", "sails", "a slim hull, three times as long as wide"],
      ["桅杆比船长还高", "深鳍龙骨", "有帆", "船体细长，长约宽的三倍"],
      ["against speedboat: a mast and sails, a deep keel, a slim round-bottomed hull"],
      {"form": "sail", "length": 10.0, "width": 3.4, "height": 1.1, "freeboard": 1.1, "draft": 0.55, "deadrise": 14, "bow_share": 0.42,
       "keel": 1.35, "mast": 14.0, "decks": 1, "house": [3.6, 3.2, 0.55], "rows": 2, "seats": [2], "posture": "seated", "first_row": 7.4,
       "row_pitch": 1.0, "h30": 0.40, "back_angle": 10, "h_point": 0.75, "power_place": "hull", "power": [0.8, 0.6, 0.5],
       "luggage_place": "cabin", "luggage": [2.5, 1.8, 1.0]},
      BOAT_RULES,
      [crit("mast_length", 1.0, None, "the mast as tall as the hull is long or more", "桅杆高 ≥ 船长"),
       crit("keel_ratio", 0.1, None, "a deep fin keel", "深龙骨"),
       crit("length_beam", 2.6, None, "slim: 2.6 times as long as wide or more", "细长：长 ≥ 宽的 2.6 倍"),
       crit("deadrise", None, 18, "a round, gentle bottom", "船底平缓")],
      aliases=["sailing boat", "sloop", "yacht (sailing)", "帆船", "帆艇"], keywords=["sailboat", "sloop", "帆船"],
      test="length 10 m, beam 3.4 m", test_zh="船长 10 米，船宽 3.4 米")

entry("speedboat", "Speedboat", "快艇", "boat", "boats",
      "A short, wide planing hull with a deep V bottom, a low windscreen, seats in the open and an engine at the stern.",
      "短而宽的滑行船体，深 V 船底，矮风挡，人坐在露天，发动机在船尾。",
      ["a deep V bottom", "no mast", "low freeboard against its length", "an engine at the stern", "a windscreen"],
      ["深 V 船底", "没有桅杆", "干舷低", "发动机在船尾", "有风挡"],
      ["against sailboat: no mast or keel, a deep V, wider and shorter"],
      {"form": "speed", "length": 7.0, "width": 2.5, "height": 0.95, "freeboard": 0.95, "draft": 0.45, "deadrise": 21, "bow_share": 0.38,
       "keel": 0.0, "mast": 0.0, "decks": 0, "screen": 0.42, "rows": 2, "seats": [2, 3], "posture": "seated", "first_row": 2.6,
       "row_pitch": 1.1, "h30": 0.40, "back_angle": 12, "h_point": 0.55, "power_place": "stern", "power": [0.7, 0.75, 0.85],
       "luggage_place": "none"},
      BOAT_RULES,
      [crit("deadrise", 18, None, "a deep V bottom", "深 V 船底"),
       crit("mast_length", None, 0, "no mast", "没有桅杆"),
       crit("length", None, 10, "under 10 m", "< 10 米"),
       crit("freeboard_ratio", None, 0.16, "low sides", "船舷低")],
      aliases=["motorboat", "runabout", "powerboat", "快艇", "摩托艇"], keywords=["speedboat", "motorboat", "快艇"],
      test="length 7 m, beam 2.5 m", test_zh="船长 7 米，船宽 2.5 米")

entry("yacht", "Motor yacht", "游艇", "boat", "boats-big",
      "A large motor boat with a high hull and two tiers of superstructure stepping back, a flybridge on top.",
      "大型机动游艇，船体高，上面两层逐层后退的上层建筑，顶上飞桥。",
      ["two or more tiers of superstructure", "a high hull", "no mast or sails", "15-40 m"],
      ["两层以上上层建筑", "船体高", "没有桅杆和帆", "15–40 米"],
      ["against speedboat: much bigger, tiers of cabins", "against cargo ship: the house amidships, no cargo"],
      {"form": "yacht", "length": 22.0, "width": 5.6, "height": 2.4, "freeboard": 2.4, "draft": 1.5, "deadrise": 14, "bow_share": 0.35,
       "keel": 0.0, "mast": 0.0, "decks": 2, "house": [3.0, 13.0, 2.3], "rows": 3, "seats": [3], "posture": "seated", "first_row": 9.0,
       "row_pitch": 2.0, "h30": 0.42, "back_angle": 10, "h_point": 2.9, "power_place": "hull", "power": [4.0, 3.6, 1.4],
       "luggage_place": "none"},
      BOAT_RULES,
      [crit("decks", 2, None, "two tiers of superstructure or more", "≥ 2 层上层建筑"),
       crit("mast_length", None, 0, "no mast", "没有桅杆"),
       crit("length", 15, 40, "15 to 40 m", "15–40 米"),
       crit("house_aft", 0.3, 0.7, "the house amidships", "上层建筑在船中")],
      aliases=["motor yacht", "superyacht", "游艇", "豪华游艇"], keywords=["yacht", "motor yacht", "游艇"],
      test="length 22 m, beam 5.6 m", test_zh="船长 22 米，船宽 5.6 米")

entry("cargo-ship", "Cargo ship", "货船", "boat", "boats-big",
      "A long, full, box-like hull with its tall deckhouse at the stern and cargo stacked over most of the deck.",
      "长而丰满、近乎方的船体，高高的驾驶楼在船尾，甲板大半堆着货。",
      ["a long, full hull", "the deckhouse at the stern", "cargo over most of the deck", "80 m or more"],
      ["长而丰满的船体", "驾驶楼在船尾", "甲板大半是货", "≥ 80 米"],
      ["against yacht: the house at the stern, cargo, far longer and fuller"],
      {"form": "cargo", "length": 140.0, "width": 22.0, "height": 6.0, "freeboard": 6.0, "draft": 8.0, "deadrise": 2, "bow_share": 0.18,
       "keel": 0.0, "mast": 0.0, "decks": 5, "house": [8.0, 14.0, 2.8], "rows": 1, "seats": [2], "posture": "upright", "first_row": 128.0,
       "row_pitch": 1.0, "h30": 0.45, "back_angle": 10, "h_point": 20.4, "power_place": "hull", "power": [18.0, 14.0, 8.0],
       "luggage_place": "deck", "luggage": [100.0, 20.0, 7.8]},
      BOAT_RULES,
      [crit("length", 80, None, "80 m or more", "≥ 80 米"),
       crit("length_beam", 5.5, None, "six times as long as wide", "长约宽的六倍"),
       crit("house_aft", None, 0.15, "the deckhouse at the stern", "驾驶楼在船尾"),
       crit("cargo_share", 0.5, None, "cargo over half the length", "货占船长一半以上")],
      aliases=["freighter", "container ship", "货轮", "集装箱船"], keywords=["cargo ship", "freighter", "货船"],
      test="length 140 m, beam 22 m", test_zh="船长 140 米，船宽 22 米")


def field_schema(spec):
    t, what, lo, hi = spec
    if isinstance(t, tuple):
        return {"type": "enum", "values": t[1], "what": what}
    if t == "array":
        return {"type": "array", "items": {"type": "number"}, "what": what}
    if t == "integer":
        d = {"type": "number", "what": what + " (a whole number)"}
    else:
        d = {"type": t, "what": what}
    if lo is not None:
        d["min"] = lo
    if hi is not None:
        d["max"] = hi
    return d


def schema():
    s = {"_note": ("Card 67A (docs/commands/batch67_vehicles.md): the format of a vehicle category (kind=vehicle), the same layered "
                   "writing as the architectural styles, form languages and jewelry (core/FormStyle.h's Library). One file per "
                   "category in data/vehicles/ (this file is the format). about: names, family, the blind-test group, how it "
                   "differs from its near relatives; package: the package at the fixed test size (wheels or wings or hull, "
                   "people at their hip points, power, luggage, the glass envelope; metres and degrees); rules: how the "
                   "package follows when its main dimension is dragged; recognition: 3-5 criteria the shared check measures "
                   "(check style_fit kind=vehicle, check vehicle_package). Written by tools/vehicles/make_data.py."),
         "version": 1,
         "top": {"id": {"type": "string", "what": "the category's key: lower case words with - (\"sports-car\")"},
                 "parent": {"type": "string", "what": "the category this one inherits; only the differences are written"},
                 "about": {"type": "layer"}, "package": {"type": "layer"}, "rules": {"type": "layer"}, "recognition": {"type": "layer"},
                 "language": {"type": "layer"}, "anatomy": {"type": "layer"}},
         "layers": {}}
    about = {"_zh": "说明",
             "name": {"type": "string", "what": "English name"}, "name_zh": {"type": "string", "what": "Chinese name"},
             "aliases": {"type": "array", "items": {"type": "string"}, "what": "other names, both languages"},
             "family": {"type": "enum", "values": ["car", "two-wheeler", "heavy", "aircraft", "boat", "language"],
                        "what": "the family (language: a form language, card 67D)"},
             "group": {"type": "string", "what": "its close relatives for the blind test (car-rear, jets, boats ...)"},
             "summary": {"type": "string", "what": "one sentence: what it looks like"}, "summary_zh": {"type": "string"},
             "features": {"type": "array", "items": {"type": "string"}, "what": "3-5 features without which it is not itself"},
             "features_zh": {"type": "array", "items": {"type": "string"}},
             "differs_from": {"type": "array", "items": {"type": "string"}, "what": "how it differs from its near relatives (\"against X: ...\")"},
             "keywords": {"type": "array", "items": {"type": "string"}, "what": "words find_styles kind=vehicle matches"},
             "references": {"type": "array", "items": {"type": "string"}, "what": "designers or sources, references only"},
             "test": {"type": "string", "what": "the fixed test size in words (a language: its test categories)"}, "test_zh": {"type": "string"},
             # card 67D: a form language's
             "period": {"type": "string", "what": "a form language's period (\"1970s\")"},
             "region": {"type": "string", "what": "a form language's region"},
             "principles": {"type": "array", "items": {"type": "string"}, "what": "a form language's principles in our own words"},
             "principles_zh": {"type": "array", "items": {"type": "string"}},
             "differs_from_zh": {"type": "array", "items": {"type": "string"}, "what": "differs_from in Chinese, line for line"}}
    s["layers"]["about"] = about
    pk = {"_zh": "尺寸包和骨架"}
    for k, v in PACKAGE.items():
        pk[k] = field_schema(v)
    s["layers"]["package"] = pk
    ru = {"_zh": "跟随规则"}
    for k, v in RULES.items():
        ru[k] = field_schema(v)
    s["layers"]["rules"] = ru
    s["layers"]["recognition"] = {"_zh": "判据", "criteria": {"type": "array", "items": {"type": "object", "fields": {
        "measure": {"type": "enum", "values": list(MEASURES.keys()), "what": "what is measured on the package (describe_style kind=vehicle name=criteria lists each)"},
        "min": {"type": "number", "what": "at least"}, "max": {"type": "number", "what": "at most"},
        "what": {"type": "string", "what": "the trait in our words"}, "what_zh": {"type": "string"}}},
        "what": "3-5 traits one sees at a glance, each checkable on the package"}}
    s["layers"]["language"] = {"_zh": "造型语言",
        "applies": {"type": "array", "items": {"type": "string"}, "what": "the categories it can shape"},
        "test": {"type": "array", "items": {"type": "string"}, "what": "the categories its criteria are measured on (one or two)"},
        "signature": {"type": "enum", "values": list(languages.MOVES.keys()), "what": "the one move it is known by"},
        "moves": {"type": "array", "items": {"type": "object", "fields": {
            "move": {"type": "enum", "values": list(languages.MOVES.keys()), "what": "a signature move (Vehicle Language=moves lists each)"},
            "amount": {"type": "number", "what": "how strongly: 1 as written, 0.5 half, -0.5 the other way", "min": -2, "max": 2},
            "count": {"type": "number", "what": "how many (trim lines)", "min": 0, "max": 6},
            "what": {"type": "string"}}},
            "what": "the signature moves in order: run by the shared move executor on the package's numbers and parts before the body is built"}}
    rng = lambda what, unit: {"type": "array", "items": {"type": "number"}, "what": what + " [from, to] (" + unit + ")"}
    s["layers"]["anatomy"] = {"_zh": "车身构造（67F）",
        "pillars": {"type": "string", "what": "the pillars along the side, front to rear (\"ABC\", \"ABCD\"; a convertible: \"A\")"},
        "screen_rake": rng("the windscreen's lean back from vertical", "degrees"),
        "a_pillar": rng("the A pillar's width seen from the side", "metres"),
        "b_pillar": rng("the B pillar's width seen from the side", "metres"),
        "c_pillar": rng("the C pillar's width seen from the side", "metres"),
        "d_pillar": rng("the D pillar's width seen from the side", "metres"),
        "dlo_share": rng("the side glass's (daylight opening's) height over the overall height", "share"),
        "cowl_height": rng("the cowl point (the windscreen's foot) over the front axle's centre", "metres"),
        "dash_to_axle": rng("the front axle to the cowl point along the car", "metres")}
    s["measures"] = MEASURES
    s["moves"] = languages.MOVES
    return s


def main():
    os.makedirs(OUT, exist_ok=True)
    for e in E:
        if e["id"] in ANATOMY:
            extra, layer = ANATOMY[e["id"]]
            e["package"].update(extra)
            e["anatomy"] = layer
    for e in E:
        for k in e["package"]:
            if k not in PACKAGE:
                sys.exit("unknown package field %s in %s" % (k, e["id"]))
        for c in e["recognition"]["criteria"]:
            if c["measure"] not in MEASURES:
                sys.exit("unknown measure %s in %s" % (c["measure"], e["id"]))
        n = len(e["recognition"]["criteria"])
        if not 3 <= n <= 5:
            sys.exit("%s has %d criteria" % (e["id"], n))
        with open(os.path.join(OUT, e["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump(e, f, ensure_ascii=False, indent=1)
            f.write("\n")
    with open(os.path.join(OUT, "schema.json"), "w", encoding="utf-8") as f:
        json.dump(schema(), f, ensure_ascii=False, indent=1)
        f.write("\n")
    lout = os.path.join(OUT, "languages")
    os.makedirs(lout, exist_ok=True)
    for e in languages.L:
        for c in e["recognition"]["criteria"]:
            if c["measure"] not in MEASURES:
                sys.exit("unknown measure %s in %s" % (c["measure"], e["id"]))
        n = len(e["recognition"]["criteria"])
        if not 3 <= n <= 5:
            sys.exit("%s has %d criteria" % (e["id"], n))
        if len(e["about"]["differs_from"]) != len(e["about"]["differs_from_zh"]):
            sys.exit("%s: differs_from and differs_from_zh differ in length" % e["id"])
        with open(os.path.join(lout, e["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump(e, f, ensure_ascii=False, indent=1)
            f.write("\n")
    print("%d categories, %d form languages and the schema written to %s" % (len(E), len(languages.L), OUT))


if __name__ == "__main__":
    main()
