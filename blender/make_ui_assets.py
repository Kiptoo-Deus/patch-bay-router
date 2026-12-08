"""Renders the Patch Bay Router plug-in UI from the Blender rack (patch_rack.blend, built by build_patch_rack.py).

    Blender -b patch_rack.blend -P ui/make_ui_assets.py [-- --only bg,lit,knobs,toggles,plugs] [--quick]

Writes ui/_src/: background.png (no cables, no plugs, every LED dark), lit.png (every LED and meter segment on),
knobs_<band>_<k>.png (all knobs turned to frame k, only the knob bands rendered), toggles_alt.png (both toggles
flipped), plug_<colour>.png (one plug on a transparent background with its shadow) and meta.json with where every
jack, LED, knob and toggle lands in the image. slice_ui_assets.py turns these into the plug-in's resources.

The camera looks square-on at the panel through a long lens, so the plug-in can draw cables over it in 2-D.
"""
import bpy
import json
import math
import os
import sys
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "_src")
os.makedirs(SRC, exist_ok=True)
ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
ONLY = set(ARGS[ARGS.index("--only") + 1].split(",")) if "--only" in ARGS else {"bg", "lit", "knobs", "toggles", "plugs"}
QUICK = "--quick" in ARGS

MM = 0.001
PLUG_TAIL = 31.0          # mm in front of the panel where the cable leaves the plug (build_patch_rack.py)
CASE_T = 18.0
KNOB_FRAMES = 64
W_PX = 2800               # images are 2.5x the window size in points (1120 wide)
FRAME_W = 0.56            # metres across the image at the panel
LENS = 200.0
MODULES = ["Filter", "Saturator", "Delay", "Pitch", "Gate", "Reverb"]
JACKS = ["IN", "OUT", "MOD"] + [f"M{r}{c}" for r in range(3) for c in range(3)]
COLOURS = ["red", "yellow", "white", "orange", "blue", "green"]

sc = bpy.context.scene
D = bpy.data

# GPU: the preference is not stored in the .blend, so switch Metal on here
try:
    prefs = bpy.context.preferences.addons["cycles"].preferences
    prefs.compute_device_type = "METAL"
    prefs.get_devices()
    for d in prefs.devices:
        d.use = True
    sc.cycles.device = "GPU"
except Exception as e:
    print("GPU not available:", e)

# ---------------------------------------------------------------- camera
case = [o for o in sc.objects if o.name.startswith("Case_") and o.type == "MESH" and "Foot" not in o.name]
pts = [o.matrix_world @ Vector(c) for o in case for c in o.bound_box]
cx = (min(p.x for p in pts) + max(p.x for p in pts)) / 2
cz = (min(p.z for p in pts) + max(p.z for p in pts)) / 2
case_front = min(p.y for p in pts)
case_h = max(p.z for p in pts) - min(p.z for p in pts)
H_PX = int(round(W_PX * (case_h + 0.04) / FRAME_W / 2)) * 2
dist = FRAME_W * LENS / 36.0
cd = D.cameras.new("Camera_UI")
cd.lens, cd.sensor_width, cd.sensor_fit = LENS, 36, "HORIZONTAL"
cd.clip_end = 60
cd.dof.use_dof = False
cam = D.objects.new("Camera_UI", cd)
sc.collection.objects.link(cam)
cam.location = (cx, case_front - dist, cz)
cam.rotation_euler = (math.pi / 2, 0, 0)
sc.camera = cam

r = sc.render
r.resolution_x, r.resolution_y, r.resolution_percentage = W_PX, H_PX, 100
r.image_settings.file_format = "PNG"
r.image_settings.color_mode = "RGBA"
r.use_persistent_data = True
sc.cycles.use_denoising = True
try:
    sc.cycles.denoiser = "OPENIMAGEDENOISE"
except Exception:
    pass
bpy.context.view_layer.update()


def px(co):
    """world point -> image pixel (x right, y down)"""
    v = world_to_camera_view(sc, cam, Vector(co))
    return [v.x * W_PX, (1.0 - v.y) * H_PX]


def box_of(objs, pad=0.0):
    ps = [px(o.matrix_world @ Vector(c)) for o in objs for c in o.bound_box]
    xs, ys = [p[0] for p in ps], [p[1] for p in ps]
    return [min(xs) - pad, min(ys) - pad, max(xs) + pad, max(ys) + pad]


# ---------------------------------------------------------------- what moves
cables = [o for o in sc.objects if o.name.startswith("Cable_")]
plugs = [o for o in sc.objects if o.name.startswith("Plug_")]
leds = [o for o in sc.objects if "level" in o.keys() and o.type == "MESH"
        and ("_LED_" in o.name or o.name.startswith(("LED_Bypass", "Strip_LED_", "Meter_L_", "Meter_R_")))]
knob_names = [f"Knob_{m}_{i}" for m in MODULES for i in (1, 2)] + ["Knob_Master_Gain"]
knobs = {n: [D.objects[n], D.objects[n + "_pointer_cap"], D.objects[n + "_pointer_skirt"]] for n in knob_names}
bats = {"Normalled": D.objects["Strip_Toggle_Normalled_Bat"], "Break": D.objects["Strip_Toggle_Break_Bat"]}
foot = D.objects["Bypass_Footswitch"]

for o in cables + plugs:
    o.hide_render = True


def set_leds(level):
    for o in leds:
        o["level"] = level
        o.update_tag()


def set_knobs(v):
    a = math.radians(-135 + 270 * v)
    for parts in knobs.values():
        for o in parts:
            o.rotation_euler.y = a


def border(b=None):
    if b is None:
        r.use_border = False
        return
    x0, y0, x1, y1 = b
    r.use_border, r.use_crop_to_border = True, False
    r.border_min_x, r.border_max_x = max(0, x0 / W_PX), min(1, x1 / W_PX)
    r.border_min_y, r.border_max_y = max(0, 1 - y1 / H_PX), min(1, 1 - y0 / H_PX)


def render(name, samples):
    sc.cycles.samples = 16 if QUICK else samples
    r.filepath = os.path.join(SRC, name)
    bpy.ops.render.render(write_still=True)
    print("rendered", name, flush=True)


# ---------------------------------------------------------------- layout
meta = {"width": W_PX, "height": H_PX, "knob_frames": KNOB_FRAMES, "jacks": {}, "leds": {}, "knobs": {}, "toggles": {}}
meta["px_per_mm"] = W_PX / (FRAME_W * 1000)
meta["scale"] = W_PX / 1120.0
for m in MODULES:
    for j in JACKS:
        o = D.objects[f"{m}_Jack_{j}"]
        c = o.matrix_world.translation
        s = o.scale.x
        meta["jacks"][f"{m}_{j}"] = {"centre": px(c), "tail": px(c + Vector((0, -PLUG_TAIL * s * MM, 0))), "scale": s}
for o in leds:
    meta["leds"][o.name] = box_of([o], pad=7)
for n, parts in knobs.items():
    o = parts[0]
    meta["knobs"][n] = {"box": box_of([o], pad=5), "centre": px(o.matrix_world.translation)}
for n, o in bats.items():
    meta["toggles"][n] = {"box": box_of([o, D.objects[f"Strip_Toggle_{n}"]], pad=4),
                          "centre": px(D.objects[f"Strip_Toggle_{n}"].matrix_world.translation)}
meta["footswitch"] = {"box": box_of([foot], pad=4), "centre": px(foot.matrix_world.translation)}
# cables come to rest on the bottom board of the case
meta["rest_y"] = px((cx, case_front, CASE_T * MM + 0.002))[1]
meta["panel_box"] = box_of([o for o in sc.objects if o.name.startswith("Case_") and "Foot" not in o.name and o.type == "MESH"])
# the knob bands rendered for the film strips
mod_knobs = [knobs[n][0] for n in knob_names[:-1]]
meta["bands"] = {"modules": box_of(mod_knobs, pad=10), "master": box_of([knobs["Knob_Master_Gain"][0]], pad=10)}
with open(os.path.join(SRC, "meta.json"), "w") as f:
    json.dump(meta, f, indent=1)
print("meta.json written", W_PX, "x", H_PX, flush=True)

# ---------------------------------------------------------------- renders
set_knobs(0.0)
if "bg" in ONLY:
    set_leds(0.0)
    border()
    render("background.png", 320)
LIT_LEVEL = float(ARGS[ARGS.index("--lit-level") + 1]) if "--lit-level" in ARGS else 1.0
if "lit" in ONLY:
    set_leds(LIT_LEVEL)
    border()
    render("lit.png", 320)
    set_leds(0.0)
if "toggles" in ONLY:
    set_leds(0.0)
    for n, o in bats.items():
        o.rotation_euler.x = -o.rotation_euler.x          # flip both bats
    tb = [meta["toggles"][n]["box"] for n in bats]
    border([min(b[0] for b in tb), min(b[1] for b in tb), max(b[2] for b in tb), max(b[3] for b in tb)])
    render("toggles_alt.png", 256)
    for n, o in bats.items():
        o.rotation_euler.x = -o.rotation_euler.x
if "knobs" in ONLY:
    set_leds(0.0)
    for k in range(KNOB_FRAMES):
        set_knobs(k / (KNOB_FRAMES - 1))
        for band, b in meta["bands"].items():
            if os.path.exists(os.path.join(SRC, f"knobs_{band}_{k:02d}.png")) and "--redo" not in ARGS:
                continue
            border(b)
            render(f"knobs_{band}_{k:02d}.png", 96)
    set_knobs(0.0)
if "plugs" in ONLY:
    # one plug of each colour, alone on the panel (shadow catcher) at the Pitch MOD jack, transparent elsewhere
    by_colour = {}
    for cab in cables:
        idx, col = cab.name.split("_")[1], cab.name.split("_")[2]
        p = next((p for p in plugs if p.name.startswith(f"Plug_{idx}")), None)
        if p and col not in by_colour:
            by_colour[col] = p
    jack = D.objects["Pitch_Jack_MOD"]
    keep_lights = {o for o in sc.objects if o.type == "LIGHT"}
    panelish = [o for o in sc.objects if o.type == "MESH" and any(c.name == "Chassis" for c in o.users_collection)]
    hidden = []
    for o in sc.objects:
        if o.type == "MESH" or o.type == "CURVE" or o.type == "FONT":
            if o not in panelish and not o.hide_render:
                o.hide_render = True
                hidden.append(o)
    for o in panelish:
        o.is_shadow_catcher = True
    r.film_transparent = True
    pb = None
    for col in [COLOURS[0]] + COLOURS:     # the first render after unhiding can miss the plug: do it twice
        p = by_colour.get(col)
        if not p:
            continue
        loc, rot, scl = p.location.copy(), p.rotation_euler.copy(), p.scale.copy()
        p.location = jack.matrix_world.translation
        p.rotation_euler.y = 0.0
        p.scale = (1, 1, 1)
        p.hide_render = False
        bpy.context.view_layer.update()
        pb = box_of([p], pad=14)
        meta["plug_box"] = pb
        meta["plug_centre"] = px(jack.matrix_world.translation)
        meta["plug_tail"] = px(jack.matrix_world.translation + Vector((0, -PLUG_TAIL * MM, 0)))
        border(pb)
        render(f"plug_{col}.png", 192)
        p.hide_render = True
        p.location, p.rotation_euler, p.scale = loc, rot, scl
    r.film_transparent = False
    for o in panelish:
        o.is_shadow_catcher = False
    for o in hidden:
        o.hide_render = False
    with open(os.path.join(SRC, "meta.json"), "w") as f:
        json.dump(meta, f, indent=1)
print("done", flush=True)
