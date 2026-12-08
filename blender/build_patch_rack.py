"""Six-module 3U patch rack (Filter / Saturator / Delay / Pitch / Gate / Reverb).

Rebuilds patch_rack.blend from scratch.

    Blender -b -P build_patch_rack.py               # build + save
    Blender -b -P build_patch_rack.py -- --preview  # also render quick previews
    Blender -b -P build_patch_rack.py -- --render   # also render full-quality stills

Units: every coordinate in this file is in millimetres; helpers convert to metres.
Axes: X = across the rack, Z = up, the front panel faces -Y. The floor is z = 0 and
the panel's bottom edge rests on it.

Reference use (see reference/):
  hero.webp        mood, colour, cable look (not proportions)
  front.webp       layout; one master module (Filter) is modelled and arrayed x6
  cable_macro.webp plug: chrome collar, black body, coloured boot, braided cable
  side_unused.png  ignored (bad dimensions, wrong rear connectors)
"""
import bpy, bmesh, math, os, random, sys
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
UI_BUILD = "--ui" in sys.argv     # plug-in UI artwork: every MOD target label beside its jack (any jack can be patched)
BLEND = os.path.join(HERE, "patch_rack_ui.blend" if UI_BUILD else "patch_rack.blend")
# The UI build is read on a screen, not in a photo: small print is larger, and the colours follow the reference
# (reference/studio_wood_case.webp): near-black ebony case, brushed-metal knob caps, saturated LEDs.
TXT = 1.27 if UI_BUILD else 1.0       # small panel lettering
LED_K = 0.4 if UI_BUILD else 1.0      # LED brightness (AgX washes bright emitters out to pastel)
ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
MM = 0.001
RNG = random.Random(7)
# Panel finish: "bronze" = Savannah DSP bronze #C8894B panel lettering; "black" = white
# lettering. Knobs are the same in both (silver insert, white index line).
FINISH = ARGS[ARGS.index("--finish") + 1] if "--finish" in ARGS else "bronze"
BRONZE = (0.578, 0.250, 0.070)          # #C8894B in linear sRGB

# ---------------------------------------------------------------- dimensions
# Layout follows reference/studio_wood_case.webp: a 4U panel in a dark wood case,
# I/O strip on the left, six modules, and a master section (meter, gain, bypass).
CASE_T = 18.0                             # wood case board thickness
PANEL_W, PANEL_H = 482.6, 177.8           # 19" 4U
SILVER_T = 2.0                            # silver base plate (ears) y 0..2
INSET_W, INSET_H, INSET_T = 446.0, 173.4, 1.0   # black anodised plate y -1..0
F = -INSET_T                              # front face of the black plate
FS = F - 0.03                             # silkscreen layer
Z0 = PANEL_H / 2 + CASE_T                 # panel centre height above the desk
HOLE_X = 465.1 / 2                        # mounting-hole centres
HOLE_Z = (82.55, 25.4, -25.4, -82.55)
DEPTH = 180.0                             # chassis depth
CASE_FRONT = F - 12.0                     # wood case front edge, proud of the panel
CH_H = 172.0                              # chassis height

STRIP_X, STRIP_W = -204.0, 30.0           # left strip (normalling switches, clip/signal LEDs)
MOD_X0, MOD_X1 = -186.0, 136.0
MOD_PITCH = (MOD_X1 - MOD_X0) / 6
MOD_W = MOD_PITCH - 2.4
MASTER_X0, MASTER_X1 = 139.0, 219.0       # master section
MASTER_X = (MASTER_X0 + MASTER_X1) / 2
BOX_TOP, BOX_BOT = 82.0, -82.0
NAMES = ["FILTER", "SATURATOR", "DELAY", "PITCH", "GATE", "REVERB"]
KNOB_VALUES = [(0.35, 0.62), (0.55, 0.70), (0.45, 0.80), (0.70, 0.66),
               (0.62, 0.74), (0.70, 0.85)]

# master-module layout, relative to module centre
JX = 12.6
TITLE_Z, RULE_Z = 73.5, 67.0
KNOB_Z, KNOB_LBL_Z = 50.0, 33.0
ROW_IO, ROW_MOD = 10.0, -16.0
DIVIDER_Z = -33.0
PB_X = (-16.0, 0.0, 16.0)
PB_Z = (-44.0, -58.0, -72.0)
PB_S = 0.85                               # patch-bay jack/plug scale
# Patch Bay Router: every module has IN, OUT, MOD and two knobs; the 3x3 grid is three
# passive mults (each row of three jacks is joined).
JACKS = {"IN": (-JX, ROW_IO), "OUT": (JX, ROW_IO), "MOD": (0.0, ROW_MOD)}
KNOB_LABELS = [("CUTOFF", "RESONANCE"), ("DRIVE", "TONE"), ("TIME", "FEEDBACK"),
               ("SHIFT", "MIX"), ("THRESHOLD", "RELEASE"), ("SIZE", "MIX")]
MOD_TARGETS = ["CUTOFF", "DRIVE", "TIME", "SHIFT", "SIDECHAIN", "MIX"]

FONT_DIR = "/System/Library/Fonts/Supplemental"


def mod_x(i):
    return MOD_X0 + MOD_PITCH * (i + 0.5)


def W(x, y, z):
    """mm (z relative to panel centre) -> world metres."""
    return Vector((x * MM, y * MM, (z + Z0) * MM))


# ---------------------------------------------------------------- scene reset
def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.unit_settings.system = "METRIC"
    sc.render.engine = "CYCLES"
    try:
        prefs = bpy.context.preferences.addons["cycles"].preferences
        prefs.compute_device_type = "METAL"
        prefs.get_devices()
        for d in prefs.devices:
            d.use = True
        sc.cycles.device = "GPU"
    except Exception as e:  # CPU fallback
        print("GPU setup failed:", e)
    view = ARGS[ARGS.index("--view") + 1] if "--view" in ARGS else "AgX"
    sc.view_settings.view_transform = view
    sc.view_settings.look = "AgX - Medium High Contrast" if view == "AgX" else "None"
    sc.view_settings.gamma = 1.0 if view == "AgX" else 0.9
    sc.cycles.use_light_tree = True
    sc.cycles.max_bounces = 10
    sc.cycles.glossy_bounces = 6
    sc.cycles.use_denoising = True
    sc.cycles.samples = 256
    sc.cycles.adaptive_threshold = 0.004
    sc.render.resolution_x, sc.render.resolution_y = 2560, 1440
    return sc


def coll(name, parent=None):
    c = bpy.data.collections.new(name)
    (parent or bpy.context.scene.collection).children.link(c)
    return c


def obj(name, data, c, loc=(0, 0, 0)):
    o = bpy.data.objects.new(name, data)
    c.objects.link(o)
    o.location = loc
    return o


# ---------------------------------------------------------------- materials
def nodes_mat(name):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    return m, nt, bsdf


def simple(name, color, metal=0.0, rough=0.5, **kw):
    m, nt, b = nodes_mat(name)
    b.inputs["Base Color"].default_value = (*color, 1)
    b.inputs["Metallic"].default_value = metal
    b.inputs["Roughness"].default_value = rough
    for k, v in kw.items():
        b.inputs[k].default_value = v
    return m


def tex_coord(nt, scale=(1, 1, 1), loc=(0, 0, 0)):
    tc = nt.nodes.new("ShaderNodeTexCoord")
    mp = nt.nodes.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = scale
    mp.inputs["Location"].default_value = loc
    nt.links.new(tc.outputs["Object"], mp.inputs["Vector"])
    return mp.outputs["Vector"]


def noise(nt, vec, scale, detail=6, rough=0.6):
    n = nt.nodes.new("ShaderNodeTexNoise")
    n.inputs["Scale"].default_value = scale
    n.inputs["Detail"].default_value = detail
    n.inputs["Roughness"].default_value = rough
    nt.links.new(vec, n.inputs["Vector"])
    return n.outputs["Fac"]


def ramp(nt, fac, stops):
    r = nt.nodes.new("ShaderNodeValToRGB")
    els = r.color_ramp.elements
    for i, (p, c) in enumerate(stops):
        e = els[i] if i < 2 else els.new(p)
        e.position = p
        e.color = (*c, 1) if len(c) == 3 else c
    nt.links.new(fac, r.inputs["Fac"])
    return r.outputs["Color"]


def bump(nt, height, strength, dist=0.0003):
    b = nt.nodes.new("ShaderNodeBump")
    b.inputs["Strength"].default_value = strength
    b.inputs["Distance"].default_value = dist
    nt.links.new(height, b.inputs["Height"])
    return b.outputs["Normal"]


def mat_black_panel():
    """Black anodised aluminium that has lived in a studio: satin brushed finish,
    worn edges showing bare aluminium, fine scratches, smudges, dust in the corners."""
    m, nt, b = nodes_mat("Panel_BlackAnodised")
    N, L = nt.nodes, nt.links
    obj_v = tex_coord(nt)
    brushed = noise(nt, tex_coord(nt, (2.0, 2.0, 1400.0)), 1.0, 3, 0.5)
    smudge = noise(nt, tex_coord(nt, (1, 1, 1), (11, 0, 0)), 9.0, 4, 0.55)
    mottle = noise(nt, tex_coord(nt, (1, 1, 1)), 30.0, 8, 0.65)

    def scratch_layer(angle, seed):
        rot = N.new("ShaderNodeVectorRotate"); rot.rotation_type = "Y_AXIS"
        rot.inputs["Angle"].default_value = angle
        L.new(obj_v, rot.inputs["Vector"])
        mp = N.new("ShaderNodeMapping"); mp.inputs["Scale"].default_value = (2500.0, 1.0, 9.0)
        mp.inputs["Location"].default_value = (seed, seed, seed)
        L.new(rot.outputs[0], mp.inputs["Vector"])
        n = N.new("ShaderNodeTexNoise"); n.inputs["Scale"].default_value = 1.0
        n.inputs["Detail"].default_value = 2
        L.new(mp.outputs[0], n.inputs["Vector"])
        mask = noise(nt, tex_coord(nt, (1, 1, 1), (seed * 3, 0, 0)), 14.0, 2, 0.5)
        line = ramp(nt, n.outputs["Fac"], [(0.735, (0, 0, 0)), (0.76, (1, 1, 1))])
        mk = ramp(nt, mask, [(0.52, (0, 0, 0)), (0.62, (1, 1, 1))])
        mul = N.new("ShaderNodeMix"); mul.data_type = "RGBA"; mul.blend_type = "MULTIPLY"
        mul.inputs["Factor"].default_value = 1.0
        L.new(line, mul.inputs[6]); L.new(mk, mul.inputs[7])
        return mul.outputs[2]
    scr = None
    for ang, seed in ((0.35, 1.3), (-0.6, 4.7), (1.2, 8.1), (0.05, 2.9)):
        layer = scratch_layer(ang, seed)
        if scr is None:
            scr = layer
        else:
            mx = N.new("ShaderNodeMix"); mx.data_type = "RGBA"; mx.blend_type = "LIGHTEN"
            mx.inputs["Factor"].default_value = 1.0
            L.new(scr, mx.inputs[6]); L.new(layer, mx.inputs[7]); scr = mx.outputs[2]

    # worn edges: where the bevel-smoothed normal leaves the true normal
    bev = N.new("ShaderNodeBevel"); bev.inputs["Radius"].default_value = 0.7 * MM; bev.samples = 8
    geo = N.new("ShaderNodeNewGeometry")
    dot = N.new("ShaderNodeVectorMath"); dot.operation = "DOT_PRODUCT"
    L.new(bev.outputs[0], dot.inputs[0]); L.new(geo.outputs["Normal"], dot.inputs[1])
    edge_n = noise(nt, tex_coord(nt, (1, 1, 1), (5, 5, 5)), 180.0, 6, 0.7)
    edge_fac = N.new("ShaderNodeMath"); edge_fac.operation = "SUBTRACT"
    edge_fac.inputs[0].default_value = 1.0; L.new(dot.outputs["Value"], edge_fac.inputs[1])
    edge_mul = N.new("ShaderNodeMath"); edge_mul.operation = "MULTIPLY"
    L.new(edge_fac.outputs[0], edge_mul.inputs[0]); L.new(edge_n, edge_mul.inputs[1])
    edge = ramp(nt, edge_mul.outputs[0], [(0.02, (0, 0, 0)), (0.06, (1, 1, 1))])

    # dust settles where the panel meets the hardware
    ao = N.new("ShaderNodeAmbientOcclusion"); ao.inputs["Distance"].default_value = 4 * MM
    ao.only_local = False; ao.samples = 8
    specks_v = N.new("ShaderNodeTexVoronoi"); specks_v.inputs["Scale"].default_value = 1400.0
    L.new(obj_v, specks_v.inputs["Vector"])
    specks = ramp(nt, specks_v.outputs["Distance"], [(0.02, (1, 1, 1)), (0.045, (0, 0, 0))])
    dust_ao = ramp(nt, ao.outputs["AO"], [(0.55, (1, 1, 1)), (0.95, (0, 0, 0))])
    dust = N.new("ShaderNodeMix"); dust.data_type = "RGBA"; dust.blend_type = "LIGHTEN"
    dust.inputs["Factor"].default_value = 1.0
    L.new(dust_ao, dust.inputs[6]); L.new(specks, dust.inputs[7])
    dust = dust.outputs[2]

    base = ramp(nt, mottle, [(0.3, (0.007, 0.007, 0.0075)), (0.8, (0.013, 0.013, 0.014))])

    def mix(fac, a_col, b_col, fac_scale=1.0):
        mx = N.new("ShaderNodeMix"); mx.data_type = "RGBA"
        if fac_scale != 1.0:
            sc = N.new("ShaderNodeMath"); sc.operation = "MULTIPLY"; sc.inputs[1].default_value = fac_scale
            L.new(fac, sc.inputs[0]); fac = sc.outputs[0]
        L.new(fac, mx.inputs["Factor"])
        for slot, v in ((6, a_col), (7, b_col)):
            if isinstance(v, tuple):
                mx.inputs[slot].default_value = (*v, 1)
            else:
                L.new(v, mx.inputs[slot])
        return mx.outputs[2]
    col = mix(scr, base, (0.05, 0.05, 0.05), 0.10)       # a few faint handling marks only
    col = mix(dust, col, (0.10, 0.095, 0.09), 0.04)
    col = mix(edge, col, (0.45, 0.45, 0.44), 0.6)
    L.new(col, b.inputs["Base Color"])
    L.new(edge, b.inputs["Metallic"])

    rough = N.new("ShaderNodeMapRange")
    rough.inputs["To Min"].default_value = 0.46; rough.inputs["To Max"].default_value = 0.56
    L.new(smudge, rough.inputs["Value"])
    r2 = mix(scr, rough.outputs[0], (0.32, 0.32, 0.32), 0.25)
    r3 = mix(dust, r2, (0.8, 0.8, 0.8), 0.1)
    L.new(r3, b.inputs["Roughness"])
    b.inputs["Specular IOR Level"].default_value = 0.3
    # fine powder-coat orange peel, like the Mwangwi enclosure
    powder = noise(nt, tex_coord(nt, (1000, 1000, 1000)), 1.0, 4, 0.5)
    h0 = N.new("ShaderNodeMath"); h0.operation = "MULTIPLY_ADD"
    L.new(brushed, h0.inputs[0]); h0.inputs[1].default_value = 0.25; L.new(powder, h0.inputs[2])
    h = N.new("ShaderNodeMath"); h.operation = "ADD"
    L.new(h0.outputs[0], h.inputs[0])
    sc_bw = N.new("ShaderNodeRGBToBW"); L.new(scr, sc_bw.inputs[0])
    neg = N.new("ShaderNodeMath"); neg.operation = "MULTIPLY"; neg.inputs[1].default_value = -0.6
    L.new(sc_bw.outputs[0], neg.inputs[0]); L.new(neg.outputs[0], h.inputs[1])
    nrm = bump(nt, h.outputs[0], 0.5, 0.00018)
    bev2 = N.new("ShaderNodeBevel"); bev2.inputs["Radius"].default_value = 0.25 * MM
    L.new(nrm, bev2.inputs["Normal"])
    L.new(bev2.outputs[0], b.inputs["Normal"])
    return m


def mat_silk(white=False):
    """Screen-printed ink: slightly raised, matte, rubbed thin in places."""
    bronze = FINISH == "bronze" and not white
    m, nt, b = nodes_mat("Silkscreen_Bronze" if bronze else "Silkscreen_White")
    N, L = nt.nodes, nt.links
    wear = noise(nt, tex_coord(nt, (1, 1, 1), (2, 2, 2)), 220.0, 8, 0.7)
    a = ramp(nt, wear, [(0.30, (0.88, 0.88, 0.88)), (0.42, (1, 1, 1))])  # crisp, legible letters
    bw = N.new("ShaderNodeRGBToBW"); L.new(a, bw.inputs[0])
    L.new(bw.outputs[0], b.inputs["Alpha"])
    if bronze:
        # metallic-flake bronze ink: a soft sheen when the light catches it
        col = ramp(nt, wear, [(0.3, tuple(c * 0.78 for c in BRONZE)), (0.7, BRONZE)])
        b.inputs["Metallic"].default_value = 0.35
        b.inputs["Roughness"].default_value = 0.45
    else:
        col = ramp(nt, wear, [(0.3, (0.66, 0.64, 0.60)), (0.7, (0.84, 0.82, 0.77))])
        b.inputs["Roughness"].default_value = 0.7
    L.new(col, b.inputs["Base Color"])
    return m


def mat_thread(name, color, rough):
    """Nickel-plated threaded bushing: rings along the jack axis via object coords."""
    m, nt, b = nodes_mat(name)
    N, L = nt.nodes, nt.links
    b.inputs["Base Color"].default_value = (*color, 1)
    b.inputs["Metallic"].default_value = 1.0
    b.inputs["Roughness"].default_value = rough
    w = N.new("ShaderNodeTexWave"); w.wave_type = "BANDS"; w.bands_direction = "Y"
    w.inputs["Scale"].default_value = 450.0
    L.new(tex_coord(nt), w.inputs["Vector"])
    L.new(bump(nt, w.outputs["Fac"], 0.6, 0.0002), b.inputs["Normal"])
    return m


def mat_worn_metal(name, color, rough, var=0.12, scale=600.0):
    """Plated metal with fingerprint-scale roughness variation and slight tarnish."""
    m, nt, b = nodes_mat(name)
    n = noise(nt, tex_coord(nt), scale, 6, 0.6)
    r = nt.nodes.new("ShaderNodeMapRange")
    r.inputs["To Min"].default_value = rough - var / 2; r.inputs["To Max"].default_value = rough + var
    nt.links.new(n, r.inputs["Value"]); nt.links.new(r.outputs[0], b.inputs["Roughness"])
    c = ramp(nt, n, [(0.3, tuple(x * 0.82 for x in color)), (0.7, color)])
    nt.links.new(c, b.inputs["Base Color"])
    b.inputs["Metallic"].default_value = 1.0
    return m


def mat_knob_cap():
    """Turned aluminium insert: fine concentric lathe rings + radial anisotropy."""
    m, nt, b = nodes_mat("Knob_AluminiumCap")
    N, L = nt.nodes, nt.links
    b.inputs["Base Color"].default_value = (0.62, 0.62, 0.61, 1) if UI_BUILD else (0.80, 0.80, 0.79, 1)
    b.inputs["Metallic"].default_value = 1.0
    b.inputs["Roughness"].default_value = 0.12 if UI_BUILD else 0.20
    b.inputs["Anisotropic"].default_value = 0.9
    t = N.new("ShaderNodeTangent"); t.direction_type = "RADIAL"; t.axis = "Y"
    L.new(t.outputs[0], b.inputs["Tangent"])
    rings = N.new("ShaderNodeTexWave"); rings.wave_type = "RINGS"
    rings.inputs["Scale"].default_value = 2100.0
    rings.inputs["Distortion"].default_value = 0.3
    L.new(tex_coord(nt, (1.0, 0.0, 1.0)), rings.inputs["Vector"])
    L.new(bump(nt, rings.outputs["Fac"], 0.12, 0.0001), b.inputs["Normal"])
    return m


def mat_knob_plastic():
    """Soft-touch black: matte, a faint sheen on the flute crests, no plastic gloss."""
    m, nt, b = nodes_mat("Knob_SoftTouch")
    b.inputs["Base Color"].default_value = (0.007, 0.007, 0.0075, 1)
    b.inputs["Sheen Weight"].default_value = 0.25
    b.inputs["Sheen Roughness"].default_value = 0.4
    b.inputs["Specular IOR Level"].default_value = 0.4
    n = noise(nt, tex_coord(nt), 700.0, 4, 0.6)
    r = nt.nodes.new("ShaderNodeMapRange")
    r.inputs["To Min"].default_value = 0.46; r.inputs["To Max"].default_value = 0.58
    nt.links.new(n, r.inputs["Value"]); nt.links.new(r.outputs[0], b.inputs["Roughness"])
    nt.links.new(bump(nt, noise(nt, tex_coord(nt), 9000.0, 2, 0.5), 0.04, 0.00008), b.inputs["Normal"])
    return m


def mat_silver_ear():
    """Raw aluminium rack ears: mottled, stained, a little oxidised."""
    m, nt, b = nodes_mat("Ear_RawAluminium")
    L = nt.links
    mottle = noise(nt, tex_coord(nt, (1, 1, 1)), 22.0, 10, 0.7)
    stain = noise(nt, tex_coord(nt, (1, 1, 1), (7, 0, 0)), 55.0, 6, 0.6)
    brushed = noise(nt, tex_coord(nt, (1.0, 1.0, 500.0)), 1.0, 4, 0.5)
    col = ramp(nt, mottle, [(0.3, (0.66, 0.66, 0.65)), (0.7, (0.76, 0.76, 0.75))])
    st = ramp(nt, stain, [(0.6, (1, 1, 1)), (0.8, (0.9, 0.89, 0.87))])
    mix = nt.nodes.new("ShaderNodeMix"); mix.data_type = "RGBA"; mix.blend_type = "MULTIPLY"
    mix.inputs["Factor"].default_value = 1.0
    L.new(col, mix.inputs[6]); L.new(st, mix.inputs[7])
    L.new(mix.outputs[2], b.inputs["Base Color"])
    r = ramp(nt, mottle, [(0.3, (0.2, 0.2, 0.2)), (0.75, (0.3, 0.3, 0.3))])
    L.new(r, b.inputs["Roughness"])
    b.inputs["Metallic"].default_value = 1.0
    b.inputs["Anisotropic"].default_value = 0.6
    tg = nt.nodes.new("ShaderNodeTangent"); tg.direction_type = "RADIAL"; tg.axis = "X"   # brushed along the rail length
    L.new(tg.outputs[0], b.inputs["Tangent"])
    L.new(bump(nt, brushed, 0.06), b.inputs["Normal"])
    return m


def mat_powder():
    m, nt, b = nodes_mat("Chassis_BlackPowderCoat")
    b.inputs["Base Color"].default_value = (0.008, 0.008, 0.0085, 1)
    b.inputs["Roughness"].default_value = 0.5
    fine = noise(nt, tex_coord(nt), 2500.0, 2, 0.5)
    nt.links.new(bump(nt, fine, 0.15), b.inputs["Normal"])
    return m


def mat_braid(name, color):
    """Braided cable sleeve: two diagonal wave bands give a woven bump."""
    m, nt, b = nodes_mat(name)
    L = nt.links
    b.inputs["Base Color"].default_value = (*color, 1)
    b.inputs["Roughness"].default_value = 0.62
    b.inputs["Sheen Weight"].default_value = 0.6
    b.inputs["Sheen Tint"].default_value = (*color, 1)
    vec = tex_coord(nt)
    waves = []
    for d in ("X", "Y"):
        w = nt.nodes.new("ShaderNodeTexWave")
        w.wave_type = "BANDS"; w.bands_direction = "DIAGONAL"
        w.inputs["Scale"].default_value = 900.0 if d == "X" else 870.0
        w.inputs["Distortion"].default_value = 1.5
        if d == "Y":
            rot = nt.nodes.new("ShaderNodeVectorRotate")
            rot.rotation_type = "Z_AXIS"; rot.inputs["Angle"].default_value = math.pi / 2
            L.new(vec, rot.inputs["Vector"]); L.new(rot.outputs[0], w.inputs["Vector"])
        else:
            L.new(vec, w.inputs["Vector"])
        waves.append(w.outputs["Fac"])
    mx = nt.nodes.new("ShaderNodeMath"); mx.operation = "MAXIMUM"
    L.new(waves[0], mx.inputs[0]); L.new(waves[1], mx.inputs[1])
    dark = ramp(nt, mx.outputs[0], [(0.2, tuple(c * 0.55 for c in color)), (0.9, color)])
    L.new(dark, b.inputs["Base Color"])
    L.new(bump(nt, mx.outputs[0], 0.5, 0.0002), b.inputs["Normal"])
    return m


def mat_led(name="LED_Amber", emit=(1.0, 0.30, 0.015), lens=(0.30, 0.12, 0.03), strength=7.0):
    """Signal LED. Brightness = the object's custom property "level" (0..1),
    so each LED can show how much audio flows through its jack (0 = dark lens)."""
    m = simple(name, lens, rough=0.12)
    nt = m.node_tree; b = nt.nodes["Principled BSDF"]
    b.inputs["Emission Color"].default_value = (*emit, 1)
    b.inputs["Transmission Weight"].default_value = 0.4
    at = nt.nodes.new("ShaderNodeAttribute"); at.attribute_type = "OBJECT"; at.attribute_name = "level"
    mul = nt.nodes.new("ShaderNodeMath"); mul.operation = "MULTIPLY"; mul.inputs[1].default_value = strength * LED_K * (0.4 if UI_BUILD and strength > 5 else 1.0)
    nt.links.new(at.outputs["Fac"], mul.inputs[0]); nt.links.new(mul.outputs[0], b.inputs["Emission Strength"])
    return m


def mat_wood(name, grain_axis):
    """Walnut with satin lacquer, the same recipe as the Mwangwi table.
    grain_axis: 'X' or 'Z' = the direction the grain runs (object coords in metres)."""
    m, nt, b = nodes_mat(name)
    N, L = nt.nodes, nt.links
    tc = N.new("ShaderNodeTexCoord")
    long_ = {"X": (0.5, 16, 16), "Z": (16, 16, 0.5)}[grain_axis]
    fine_ = {"X": (1.5, 160, 160), "Z": (160, 160, 1.5)}[grain_axis]
    mp = N.new("ShaderNodeMapping"); mp.inputs["Scale"].default_value = long_
    L.new(tc.outputs["Object"], mp.inputs[0])
    n1 = N.new("ShaderNodeTexNoise")
    n1.inputs["Scale"].default_value = 5; n1.inputs["Detail"].default_value = 9
    n1.inputs["Roughness"].default_value = 0.62; n1.inputs["Distortion"].default_value = 1.6
    L.new(mp.outputs[0], n1.inputs["Vector"])
    mp2 = N.new("ShaderNodeMapping"); mp2.inputs["Scale"].default_value = fine_
    L.new(tc.outputs["Object"], mp2.inputs[0])
    n2 = N.new("ShaderNodeTexNoise"); n2.inputs["Scale"].default_value = 6; n2.inputs["Detail"].default_value = 4
    L.new(mp2.outputs[0], n2.inputs["Vector"])
    r1 = N.new("ShaderNodeValToRGB"); e = r1.color_ramp.elements
    if UI_BUILD and name.startswith("Case_"):     # ebony, as in the reference
        e[0].position = 0.3; e[0].color = (0.010, 0.0065, 0.0045, 1)
        e[1].position = 0.72; e[1].color = (0.052, 0.030, 0.019, 1)
        r1.color_ramp.elements.new(0.52).color = (0.022, 0.0135, 0.009, 1)
    else:
        e[0].position = 0.3; e[0].color = (0.035, 0.014, 0.007, 1)
        e[1].position = 0.72; e[1].color = (0.15, 0.058, 0.024, 1)
        r1.color_ramp.elements.new(0.52).color = (0.075, 0.03, 0.013, 1)
    L.new(n1.outputs[0], r1.inputs[0])
    r2 = N.new("ShaderNodeValToRGB")
    r2.color_ramp.elements[0].position = 0.35; r2.color_ramp.elements[0].color = (0.45, 0.45, 0.45, 1)
    r2.color_ramp.elements[1].position = 0.65
    L.new(n2.outputs[0], r2.inputs[0])
    mx = N.new("ShaderNodeMix"); mx.data_type = "RGBA"; mx.blend_type = "MULTIPLY"
    mx.inputs["Factor"].default_value = 0.55
    L.new(r1.outputs[0], mx.inputs[6]); L.new(r2.outputs[0], mx.inputs[7])
    L.new(mx.outputs[2], b.inputs["Base Color"])
    rr = N.new("ShaderNodeMapRange")
    rr.inputs["To Min"].default_value = 0.5; rr.inputs["To Max"].default_value = 0.36
    L.new(n1.outputs[0], rr.inputs["Value"]); L.new(rr.outputs[0], b.inputs["Roughness"])
    bp = N.new("ShaderNodeBump"); bp.inputs["Strength"].default_value = 0.12
    bp.inputs["Distance"].default_value = 0.0005
    L.new(n2.outputs[0], bp.inputs["Height"]); L.new(bp.outputs[0], b.inputs["Normal"])
    b.inputs["Coat Weight"].default_value = 0.3 if UI_BUILD and name.startswith("Case_") else 0.08
    b.inputs["Coat Roughness"].default_value = 0.2
    return m


MATS = {}


def build_materials():
    MATS.update(
        panel=mat_black_panel(), ear=mat_silver_ear(), chassis=mat_powder(),
        silk=mat_silk(), silk_white=mat_silk(white=True),
        chrome=mat_worn_metal("Chrome", (0.86, 0.86, 0.85), 0.10, 0.08),
        nut=mat_worn_metal("Nickel_Nut", (0.74, 0.73, 0.70), 0.24, 0.16),
        thread=mat_thread("Nickel_Thread", (0.60, 0.59, 0.56), 0.30),
        washer=simple("Washer_BlackFibre", (0.015, 0.015, 0.015), rough=0.7),
        hole=simple("Jack_Hole", (0.003, 0.003, 0.003), rough=0.9),
        knob=mat_knob_plastic(),
        knob_cap=mat_knob_cap(),
        plug=simple("Plug_BlackBody", (0.014, 0.014, 0.015), rough=0.33),
        screw=simple("Screw_BlackOxide", (0.03, 0.03, 0.03), 0.9, 0.35),
        led=mat_led(),
        led_red=mat_led("LED_Red", (1.0, 0.02, 0.01), (0.25, 0.01, 0.01), 7.0),
        seg_red=mat_led("Meter_Red", (1.0, 0.03, 0.02), (0.12, 0.01, 0.01), 3.0),
        seg_orange=mat_led("Meter_Orange", (1.0, 0.22, 0.01), (0.12, 0.04, 0.01), 3.0),
        seg_yellow=mat_led("Meter_Yellow", (1.0, 0.62, 0.02), (0.12, 0.09, 0.01), 2.6),
        seg_green=mat_led("Meter_Green", (0.10, 1.0, 0.08), (0.02, 0.10, 0.02), 2.4),
        meter_bezel=simple("Meter_Bezel_GlossBlack", (0.004, 0.004, 0.004), rough=0.08),
        wood_x=mat_wood("Case_Walnut_GrainX", "X"), wood_z=mat_wood("Case_Walnut_GrainZ", "Z"),
        led_off=simple("LED_Lens", (0.35, 0.18, 0.04), rough=0.1, **{"Transmission Weight": 0.6}),
        floor=simple("Studio_Sweep_Black", (0.010, 0.010, 0.010), rough=0.36),
    )


CABLE_COLORS = {
    "red": (0.36, 0.022, 0.018), "yellow": (0.62, 0.42, 0.035), "white": (0.62, 0.62, 0.60),
    "blue": (0.02, 0.07, 0.36), "green": (0.025, 0.20, 0.05), "orange": (0.62, 0.15, 0.015),
}


def cable_mats(name):
    key = "cable_" + name
    if key not in MATS:
        c = CABLE_COLORS[name]
        MATS[key] = mat_braid("Cable_Braid_" + name, c)
        if name == "red":   # the macro's red plug has a clear boot
            MATS["boot_" + name] = simple("Boot_Clear", (0.95, 0.85, 0.85), rough=0.12,
                                          **{"Transmission Weight": 1.0, "IOR": 1.45})
        else:
            MATS["boot_" + name] = simple("Boot_" + name, c, rough=0.35)
    return MATS[key], MATS["boot_" + name]


# ---------------------------------------------------------------- mesh helpers
def finish(bm, name, sharp_deg=35.0, smooth=True):
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-7)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    for f in bm.faces:
        f.smooth = smooth
    for e in bm.edges:
        if len(e.link_faces) == 2 and e.calc_face_angle(0) > math.radians(sharp_deg):
            e.smooth = False
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    return me


def lathe(name, prof, segs, mats, rot0=0.0, flute=None, sharp_deg=35.0):
    """Revolve a closed (r, z) profile (mm) around an axis pointing out of the panel.

    Local axis +Z of the profile maps to world -Y; local x->X, y->Z.
    mats: list of material indices, one per profile segment.
    flute(seg_index, k) -> radius multiplier (for knurling).
    """
    bm = bmesh.new()
    rings = []
    for j, (r, z) in enumerate(prof):
        if r == 0:
            v = bm.verts.new((0, -z * MM, 0))
            rings.append([v] * segs)
            continue
        ring = []
        for k in range(segs):
            a = rot0 + 2 * math.pi * k / segs
            rr = r * (flute(j, k) if flute else 1.0)
            ring.append(bm.verts.new((rr * math.cos(a) * MM, -z * MM, rr * math.sin(a) * MM)))
        rings.append(ring)
    for j in range(len(prof) - 1):
        A, B = rings[j], rings[j + 1]
        for k in range(segs):
            k2 = (k + 1) % segs
            vs = [A[k], A[k2], B[k2], B[k]]
            uniq = []
            for v in vs:
                if v not in uniq:
                    uniq.append(v)
            if len(uniq) < 3:
                continue
            try:
                f = bm.faces.new(uniq)
                f.material_index = mats[j] if j < len(mats) else mats[-1]
            except ValueError:
                pass
    return finish(bm, name, sharp_deg)


def rounded_rect(cx, cz, w, h, r, n=6):
    pts = []
    corners = [(cx + w / 2 - r, cz + h / 2 - r, 0), (cx - w / 2 + r, cz + h / 2 - r, 90),
               (cx - w / 2 + r, cz - h / 2 + r, 180), (cx + w / 2 - r, cz - h / 2 + r, 270)]
    for x, z, a0 in corners:
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            pts.append((x + r * math.cos(a), z + r * math.sin(a)))
    return pts


def prism(name, pts, y0, y1, zoff=Z0):
    """Extrude a 2D outline in the XZ plane (mm) from y0 to y1 (mm)."""
    bm = bmesh.new()
    fr = [bm.verts.new((x * MM, y0 * MM, (z + zoff) * MM)) for x, z in pts]
    bk = [bm.verts.new((x * MM, y1 * MM, (z + zoff) * MM)) for x, z in pts]
    bm.faces.new(fr)
    bm.faces.new(list(reversed(bk)))
    n = len(pts)
    for i in range(n):
        bm.faces.new([fr[i], fr[(i + 1) % n], bk[(i + 1) % n], bk[i]])
    return finish(bm, name, 30.0)


class Silk:
    """Flat silkscreen geometry (lines, outlines, arrows, ticks) on the panel face."""

    def __init__(self):
        self.bm = bmesh.new()

    def _v(self, x, z):
        return self.bm.verts.new((x * MM, FS * MM, (z + Z0) * MM))

    def poly(self, pts):
        self.bm.faces.new([self._v(x, z) for x, z in pts])

    def line(self, x0, z0, x1, z1, w=0.42):
        dx, dz = x1 - x0, z1 - z0
        L = math.hypot(dx, dz) or 1
        nx, nz = -dz / L * w / 2, dx / L * w / 2
        self.poly([(x0 - nx, z0 - nz), (x1 - nx, z1 - nz), (x1 + nx, z1 + nz), (x0 + nx, z0 + nz)])

    def outline(self, cx, cz, w, h, r, lw=0.45):
        o = rounded_rect(cx, cz, w + lw, h + lw, r + lw / 2)
        i = rounded_rect(cx, cz, w - lw, h - lw, max(r - lw / 2, 0.01))
        vo = [self._v(*p) for p in o]
        vi = [self._v(*p) for p in i]
        n = len(o)
        for k in range(n):
            self.bm.faces.new([vo[k], vo[(k + 1) % n], vi[(k + 1) % n], vi[k]])

    def head(self, x, z, ang, size=1.7):
        ca, sa = math.cos(ang), math.sin(ang)
        tip = (x, z)
        b1 = (x - size * ca - size * 0.5 * sa, z - size * sa + size * 0.5 * ca)
        b2 = (x - size * ca + size * 0.5 * sa, z - size * sa - size * 0.5 * ca)
        self.poly([tip, b1, b2])

    def arrow(self, x0, z0, x1, z1, both=False):
        ang = math.atan2(z1 - z0, x1 - x0)
        ca, sa = math.cos(ang), math.sin(ang)
        self.line(x0 + (1.2 * ca if both else 0), z0 + (1.2 * sa if both else 0),
                  x1 - 1.2 * ca, z1 - 1.2 * sa)
        self.head(x1, z1, ang)
        if both:
            self.head(x0, z0, ang + math.pi)

    def ticks(self, cx, cz, n=21, r0=11.0, r1=11.9, rl=12.6):
        for i in range(n):
            a = math.radians(-135 + 270 * i / (n - 1))
            long = i in (0, n // 2, n - 1)
            re = rl if long else r1
            s, c = math.sin(a), math.cos(a)
            self.line(cx + r0 * s, cz + r0 * c, cx + re * s, cz + re * c, 0.32)

    def mesh(self, name):
        return finish(self.bm, name, 80.0, smooth=False)


FONTS = {}


def font(key):
    files = {"bold": "Arial Bold.ttf", "narrow": "Arial Narrow Bold.ttf"}
    if key not in FONTS:
        FONTS[key] = bpy.data.fonts.load(os.path.join(FONT_DIR, files[key]))
    return FONTS[key]


def label(name, body, x, z, cap_h, c, key="bold", spacing=1.0, align="CENTER", y=None):
    cu = bpy.data.curves.new(name, "FONT")
    cu.body = body
    cu.font = font(key)
    cu.size = cap_h / 0.716 * MM
    cu.align_x, cu.align_y = align, "CENTER"
    cu.space_character = spacing
    cu.extrude = 0.004 * MM
    cu.materials.append(MATS["silk"])
    o = obj(name, cu, c, W(x, FS - 0.01 if y is None else y, z))
    o.rotation_euler = (math.pi / 2, 0, 0)
    return o


# ---------------------------------------------------------------- part meshes
PARTS = {}


def build_parts():
    # Jack: black fibre washer, hex nut, threaded bushing, dark hole.
    jack = lathe("Jack_6.35", [
        (0, 0.0), (6.4, 0.0), (6.4, 0.5),                    # washer
        (5.2, 0.5), (5.2, 2.6), (4.9, 2.9),                  # hex nut (6 sides)
        (4.0, 2.9), (4.0, 4.3), (3.75, 4.55),                # bushing
        (3.2, 4.55), (3.2, 1.0), (0, 1.0)], 6,
        [0, 0, 1, 1, 1, 1, 2, 2, 2, 3, 3], rot0=math.radians(30))
    # The 6-segment lathe makes the nut hexagonal; rebuild washer/bushing round:
    jack_round = lathe("Jack_round", [
        (0, 0.0), (6.4, 0.0), (6.4, 0.5), (4.6, 0.5), (4.6, 2.9),
        (4.0, 2.9), (4.0, 4.3), (3.75, 4.55), (3.2, 4.55), (3.2, 1.0), (0, 1.0)], 40,
        [0, 0, 0, 0, 2, 2, 2, 2, 3, 3])
    bm = bmesh.new()
    for src in (jack_round,):
        bm.from_mesh(src)
    # keep only the hex nut faces (material 1) from the 6-sided version
    nut = bmesh.new(); nut.from_mesh(jack)
    for f in [f for f in nut.faces if f.material_index != 1]:
        nut.faces.remove(f)
    nut_me = bpy.data.meshes.new("tmp"); nut.to_mesh(nut_me); nut.free()
    bm.from_mesh(nut_me)
    bpy.data.meshes.remove(nut_me); bpy.data.meshes.remove(jack); bpy.data.meshes.remove(jack_round)
    me = finish(bm, "Jack_6.35", 35.0)
    for m in ("washer", "nut", "thread", "hole"):
        me.materials.append(MATS[m])
    PARTS["jack"] = me

    # Knob (premium 20 mm): flanged skirt with a printed index, 30 rounded flutes
    # that run out at both ends, filleted shoulder, recessed turned-aluminium insert.
    def arc(rc, zc, R, a0, a1, n=5):
        return [(rc + R * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
                 zc + R * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]
    prof = [(0, 0.0), (9.6, 0.0)]
    prof += arc(9.6, 0.4, 0.4, -90, 0)[1:]
    prof += arc(9.6, 1.0, 0.4, 0, 90)
    prof += [(8.95, 2.1), (8.75, 2.32)]
    body0 = len(prof)
    for zz in (2.6, 3.4, 4.4, 5.4, 6.4, 7.4, 8.4, 9.4, 10.2, 10.6):
        prof.append((8.6, zz))
    body1 = len(prof) - 1
    prof += arc(7.9, 10.6, 0.7, 0, 90)[1:]
    prof += [(6.7, 11.3), (6.5, 11.12), (6.3, 11.12)]
    cap0 = len(prof)
    prof += [(6.2, 11.2), (6.2, 11.8)]
    prof += arc(5.9, 11.8, 0.3, 0, 90)[1:]
    prof += [(4.5, 12.04), (3.0, 11.99), (1.5, 11.965), (0, 11.96)]
    mats = [1 if j >= cap0 else 0 for j in range(len(prof) - 1)]
    FLUTES, FDEPTH = 30, 0.5

    def flute(j, k):
        if not (body0 <= j <= body1):
            return 1.0
        depth = FDEPTH * (0.45 if j in (body0, body1) else 1.0)
        th = 2 * math.pi * k / 360
        g = (0.5 + 0.5 * math.cos(FLUTES * th)) ** 2.5
        return 1.0 - depth * g / 8.6
    knob = lathe("Knob_20mm", prof, 360, mats, flute=flute, sharp_deg=70)
    knob.materials.append(MATS["knob"]); knob.materials.append(MATS["knob_cap"])
    PARTS["knob"] = knob
    # engraved pointer line across the dished insert
    bm = bmesh.new()
    pts = [(-0.28, 1.4, 11.985), (0.28, 1.4, 11.985), (0.28, 5.5, 12.10), (-0.28, 5.5, 12.10)]
    bm.faces.new([bm.verts.new((px * MM, -(pz + 0.02) * MM, pr * MM)) for px, pr, pz in pts])
    PARTS["pointer_cap"] = finish(bm, "Knob_Pointer_Cap", 80, False)
    PARTS["pointer_cap"].materials.append(MATS["hole"])
    # printed index line on the skirt chamfer
    bm = bmesh.new()
    def zc(r):
        return 1.4 + (9.6 - r) / 0.65 * 0.7
    pts = [(-0.35, 9.0), (0.35, 9.0), (0.35, 9.5), (-0.35, 9.5)]
    bm.faces.new([bm.verts.new((px * MM, -(zc(pr) + 0.04) * MM, pr * MM)) for px, pr in pts])
    PARTS["pointer_skirt"] = finish(bm, "Knob_Pointer_Skirt", 80, False)
    PARTS["pointer_skirt"].materials.append(MATS["silk_white"])   # knob's own print stays white

    # Toggle: hex nut + bushing; bat lever separate so it can tilt.
    t_hex = lathe("tmp_hex", [(0, 0), (4.3, 0), (4.3, 1.8), (4.0, 2.0), (0, 2.0)], 6,
                  [0], rot0=math.radians(30))
    t_round = lathe("tmp_tb", [(0, 0), (5.6, 0), (5.6, 0.4), (0, 0.4), ], 36, [0])
    t_bush = lathe("tmp_bush", [(0, 1.9), (3.0, 1.9), (3.0, 4.6), (2.8, 4.8), (0, 4.8)], 32, [0])
    bm = bmesh.new()
    for src, mi in ((t_round, 0), (t_hex, 1), (t_bush, 2)):
        tmp = bmesh.new(); tmp.from_mesh(src)
        for f in tmp.faces:
            f.material_index = mi
        tme = bpy.data.meshes.new("t"); tmp.to_mesh(tme); tmp.free()
        bm.from_mesh(tme); bpy.data.meshes.remove(tme); bpy.data.meshes.remove(src)
    PARTS["toggle"] = finish(bm, "Toggle_Body", 35)
    for m in ("washer", "nut", "thread"):
        PARTS["toggle"].materials.append(MATS[m])
    PARTS["lever"] = lathe("Toggle_Bat", [
        (0, 0.0), (1.4, 0.0), (1.2, 1.0), (1.1, 7.5), (1.55, 9.0), (1.6, 9.8),
        (1.3, 10.6), (0, 10.9)], 24, [0])
    PARTS["lever"].materials.append(MATS["chrome"])

    # Footswitch (BYPASS): big hex nut, threaded bushing, chrome cap with a knurled band.
    f_hex = lathe("tmp_fhex", [(0, 0), (7.4, 0), (7.4, 3.0), (6.9, 3.4), (0, 3.4)], 6, [0],
                  rot0=math.radians(30))
    f_bush = lathe("tmp_fbush", [(0, 3.3), (6.0, 3.3), (6.0, 6.5), (5.8, 6.8), (0, 6.8)], 48, [0])
    def knurl(j, k):
        return 0.97 if (j in (5, 6) and k % 2) else 1.0
    f_cap = lathe("tmp_fcap", [(0, 6.7), (4.2, 6.7), (4.2, 8.5), (6.2, 9.0), (6.5, 9.5),
                               (6.5, 11.2), (6.5, 12.4), (6.1, 13.2), (4.2, 13.7), (0, 13.85)], 72,
                  [0], flute=knurl)
    bm = bmesh.new()
    for src, mi in ((f_hex, 0), (f_bush, 1), (f_cap, 2)):
        tmp = bmesh.new(); tmp.from_mesh(src)
        for f in tmp.faces:
            f.material_index = mi
        tme = bpy.data.meshes.new("t"); tmp.to_mesh(tme); tmp.free()
        bm.from_mesh(tme); bpy.data.meshes.remove(tme); bpy.data.meshes.remove(src)
    PARTS["footswitch"] = finish(bm, "Footswitch", 35)
    for m in ("nut", "thread", "chrome"):
        PARTS["footswitch"].materials.append(MATS[m])

    # LED: 3 mm dome.
    PARTS["led"] = lathe("LED_3mm", [(0, 0), (1.75, 0), (1.75, 0.3), (1.5, 0.35), (1.5, 0.8),
                                      (1.2, 1.4), (0.6, 1.7), (0, 1.75)], 24, [0])
    PARTS["led"].materials.append(MATS["led"])

    # Panel screw: black pan head with a cross recess.
    PARTS["screw"] = lathe("Screw_M3", [(0, 0), (2.6, 0), (2.6, 0.5), (2.2, 1.2), (1.2, 1.5),
                                        (0, 1.55)], 32, [0])
    PARTS["screw"].materials.append(MATS["screw"])
    bm = bmesh.new()
    for (w, h) in ((2.6, 0.5), (0.5, 2.6)):
        pts = [(-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2)]
        bm.faces.new([bm.verts.new((x * MM, -1.57 * MM, z * MM)) for x, z in pts])
    PARTS["screw_x"] = finish(bm, "Screw_Recess", 80, False)
    PARTS["screw_x"].materials.append(MATS["hole"])

    # Plug (from the macro): chrome collar, black body, boot, open tail.
    PARTS["plug"] = lathe("Plug_6.35", [
        (0, 3.2), (3.1, 3.2), (3.1, 5.0),                        # chrome collar
        (4.0, 5.0), (4.25, 5.5), (4.25, 16.0), (4.05, 16.5),     # black body
        (4.55, 16.6), (4.65, 18.0), (4.55, 21.0), (4.0, 27.5),   # boot
        (3.2, 30.6), (2.9, 31.0), (0, 31.0)], 40,
        [0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2], sharp_deg=40)
    PARTS["plug"].materials.append(MATS["chrome"])
    PARTS["plug"].materials.append(MATS["plug"])
    PARTS["plug"].materials.append(MATS["plug"])   # slot 2 = boot, overridden per object


PLUG_BODY_END, PLUG_TAIL = 16.6, 31.0


def place(part, name, c, x, z, y=F, scale=1.0, rot_y=0.0, parent=None):
    o = obj(name, PARTS[part], c, W(x, y, z))
    o.scale = (scale,) * 3
    o.rotation_euler = (0, rot_y, 0)
    if parent:
        o.parent = parent
        o.location = W(x, y, z) - parent.location if parent.parent is None else o.location
    return o


def toggle(name, c, x, z, tilt_deg):
    body = place("toggle", name, c, x, z)
    lev = obj(name + "_Bat", PARTS["lever"], c, W(x, F - 4.6, z))
    lev.rotation_euler = (math.radians(-tilt_deg), 0, 0)
    return body, lev


# ---------------------------------------------------------------- build
def build_chassis(c):
    # silver base plate with ear slots
    plate = obj("Panel_SilverPlate", prism("Panel_SilverPlate",
                rounded_rect(0, 0, PANEL_W, PANEL_H, 1.2), 0.0, SILVER_T), c)
    plate.data.materials.append(MATS["ear"])
    cut_c = coll("Ear_Slot_Cutters", c)
    for sx in (-1, 1):
        for hz in HOLE_Z:
            pts = [(sx * HOLE_X + p[0], hz + p[1]) for p in rounded_rect(0, 0, 10.0, 6.5, 3.2, 8)]
            cu = obj(f"Slot_{'L' if sx < 0 else 'R'}_{hz:+.0f}", prism("slot", pts, -5, 8), cut_c)
            cu.display_type = "WIRE"; cu.hide_render = True
    mod = plate.modifiers.new("Ear slots", "BOOLEAN")
    mod.operation = "DIFFERENCE"; mod.operand_type = "COLLECTION"; mod.collection = cut_c
    bv = plate.modifiers.new("Bevel", "BEVEL"); bv.width = 0.35 * MM; bv.segments = 2
    bv.limit_method = "ANGLE"

    inset = obj("Panel_BlackInset", prism("Panel_BlackInset",
                rounded_rect(0, 0, INSET_W, INSET_H, 2.0), F, 0.0), c)
    inset.data.materials.append(MATS["panel"])
    bv = inset.modifiers.new("Bevel", "BEVEL"); bv.width = 0.25 * MM; bv.segments = 2
    bv.limit_method = "ANGLE"

    # chassis box (shallow 19" 3U, 180 mm deep)
    ch_h = CH_H
    box = obj("Chassis", prism("Chassis", rounded_rect(0, 0, 430.0, ch_h, 1.5), SILVER_T, SILVER_T + DEPTH), c)
    box.data.materials.append(MATS["chassis"])
    bv = box.modifiers.new("Bevel", "BEVEL"); bv.width = 1.0 * MM; bv.segments = 3
    bv.limit_method = "ANGLE"
    # top cover: rows of vent slots and the cover screws
    top_z = ch_h / 2
    vc = coll("Vent_Cutters", c)
    for row in range(3):
        for col in range(9):
            vx = -168.0 + col * 42.0
            vy = 70.0 + row * 14.0
            bm = bmesh.new()
            pts = rounded_rect(vx, vy, 34.0, 5.0, 2.4, 6)
            lo = [bm.verts.new((px * MM, py * MM, (top_z - 8 + Z0) * MM)) for px, py in pts]
            hi = [bm.verts.new((px * MM, py * MM, (top_z + 5 + Z0) * MM)) for px, py in pts]
            bm.faces.new(lo); bm.faces.new(list(reversed(hi)))
            for k in range(len(pts)):
                bm.faces.new([lo[k], lo[(k + 1) % len(pts)], hi[(k + 1) % len(pts)], hi[k]])
            vo = obj(f"Vent_{row}_{col}", finish(bm, "vent", 30), vc)
            vo.display_type = "WIRE"; vo.hide_render = True
    vm = box.modifiers.new("Vents", "BOOLEAN")
    vm.operation = "DIFFERENCE"; vm.operand_type = "COLLECTION"; vm.collection = vc
    box.modifiers.move(len(box.modifiers) - 1, 0)
    for sx in (-200.0, -100.0, 0.0, 100.0, 200.0):
        for sy in (SILVER_T + 9.0, SILVER_T + DEPTH - 9.0):
            sc_ = obj(f"Cover_Screw_{sx:+.0f}_{sy:.0f}", PARTS["screw"], c, W(sx, sy, top_z))
            sc_.rotation_euler = (-math.pi / 2, 0, RNG.uniform(0, 6.28))
            sc_.scale = (0.8,) * 3
    # silver side flanges (the ear brackets' return, bolted to the chassis sides)
    for sx in (-1, 1):
        x0, x1 = sx * 215.0, sx * 217.0
        pts = [(min(x0, x1), -75.0), (max(x0, x1), -75.0), (max(x0, x1), 75.0), (min(x0, x1), 75.0)]
        fl = obj(f"Ear_Flange_{'L' if sx < 0 else 'R'}", prism("flange", pts, SILVER_T, SILVER_T + 38.0), c)
        fl.data.materials.append(MATS["ear"])
        for zz in (-50.0, 50.0):
            s = obj(f"Flange_Screw_{sx}_{zz:+.0f}", PARTS["screw"], c, W(sx * 217.0, SILVER_T + 24.0, zz))
            s.rotation_euler = (0, 0, -sx * math.pi / 2)


def build_master(c):
    """One module (IN, OUT, MOD, two knobs, a 3-row mult), modelled once and copied
    six times. Per-module text (title, knob names, MOD target) is added in build_modules."""
    hw = MOD_W / 2
    silk = Silk()
    silk.outline(0, (BOX_TOP + BOX_BOT) / 2, MOD_W, BOX_TOP - BOX_BOT, 2.2)
    silk.line(-hw + 3.0, RULE_Z, hw - 3.0, RULE_Z)             # title underline
    silk.line(-hw + 0.2, DIVIDER_Z, hw - 0.2, DIVIDER_Z)       # mult divider
    for kx in (-JX, JX):
        silk.ticks(kx, KNOB_Z)
    silk.arrow(-7.0, ROW_IO, 7.0, ROW_IO)                      # IN -> module -> OUT
    # mults: each row of three jacks is one bus, with its signal LED at the end
    for zz in PB_Z:
        for cidx in range(2):
            silk.line(PB_X[cidx] + 4.9, zz, PB_X[cidx + 1] - 4.9, zz)
    so = obj("Silk_Master", silk.mesh("Silk_Master"), c)
    so.data.materials.append(MATS["silk"])

    label("Lbl_IN", "IN", -JX - 2.2, ROW_IO + 8.5, 3.1 * TXT, c)
    label("Lbl_OUT", "OUT", JX - 2.6 - 0.9 * (TXT - 1) / 0.27, ROW_IO + 8.5, 3.1 * TXT, c)
    label("Lbl_MOD", "MOD", -2.4 - 1.3 * (TXT - 1) / 0.27, ROW_MOD + 8.0, 3.1 * TXT, c)
    for k, (x, z) in JACKS.items():
        place("jack", f"Jack_{k}", c, x, z)
    place("led", "LED_IN", c, -JX + 3.8, ROW_IO + 8.5)
    place("led", "LED_OUT", c, JX + 5.0, ROW_IO + 8.5)
    place("led", "LED_MOD", c, 5.0, ROW_MOD + 8.0)
    for r, zz in enumerate(PB_Z):
        for ci, xx in enumerate(PB_X):
            place("jack", f"Jack_M{r}{ci}", c, xx, zz, scale=PB_S)
        place("led", f"LED_M{r}", c, 22.4, zz, scale=0.75)


def build_strip(c):
    """Left strip, as in the reference: NORMALLED / BREAK switches, clip and signal LEDs."""
    x = STRIP_X
    silk = Silk()
    silk.outline(x, (BOX_TOP + BOX_BOT) / 2, STRIP_W, BOX_TOP - BOX_BOT, 2.2)
    silk.line(x - 11.0, 12.0, x + 11.0, 12.0)
    so = obj("Silk_Strip", silk.mesh("Silk_Strip"), c)
    so.data.materials.append(MATS["silk"])
    label("Strip_NORMALLED", "NORMALLED", x, 62.0, 2.7 * TXT, c, key="narrow")
    toggle("Strip_Toggle_Normalled", c, x, 51.0, 20)               # up = normalled
    label("Strip_ON", "ON", x, 41.5, 2.7 * TXT, c, key="narrow")
    toggle("Strip_Toggle_Break", c, x, 32.0, -20)
    label("Strip_BREAK", "BREAK", x, 21.5, 2.7 * TXT, c, key="narrow")
    label("Strip_CLIP", "CLIP", x, -41.0, 2.7 * TXT, c, key="narrow")
    red = place("led", "Strip_LED_Clip", c, x, -49.0)
    red.material_slots[0].link = "OBJECT"; red.material_slots[0].material = MATS["led_red"]
    red["level"] = 0.55
    place("led", "Strip_LED_Signal", c, x, -60.0)["level"] = 0.8


def build_master_section(c):
    """Master section from the reference: stereo LED meter, MASTER GAIN, BYPASS."""
    x = MASTER_X
    silk = Silk()
    silk.outline(x, (BOX_TOP + BOX_BOT) / 2, MASTER_X1 - MASTER_X0 - 2.4, BOX_TOP - BOX_BOT, 2.2)
    silk.ticks(x, -6.0, n=21, r0=14.6, r1=15.8, rl=16.9)
    so = obj("Silk_MasterSection", silk.mesh("Silk_MasterSection"), c)
    so.data.materials.append(MATS["silk"])

    # meter: glossy black window, two columns of nine rectangular LED segments
    bez = obj("Meter_Bezel", prism("Meter_Bezel", rounded_rect(x, 52.0, 34.0, 48.0, 2.0), F - 0.6, F), c)
    bez.data.materials.append(MATS["meter_bezel"])
    colours = ["red", "orange", "orange", "yellow", "yellow", "yellow", "green", "green", "green"]
    scale_txt = ["+3", "0", "-3", "-6", "-9", "-12", "-20", "-30", "-40"]
    seg = prism("Meter_Segment", rounded_rect(0, 0, 7.0, 3.5, 0.5, 2), F - 1.5, F - 0.4, zoff=0.0)
    lit = {"L": [0, 0, 0.7, 1, 1, 1, 1, 1, 1], "R": [0, 0, 0, 0.85, 1, 1, 1, 1, 1]}
    for ch, cx in (("L", x - 9.5), ("R", x + 9.5)):
        for k, col in enumerate(colours):
            z = 71.6 - k * 4.9
            o = obj(f"Meter_{ch}_{k}", seg, c, W(cx, 0, z))
            if not o.data.materials:
                o.data.materials.append(MATS["seg_green"])
            o.material_slots[0].link = "OBJECT"
            o.material_slots[0].material = MATS["seg_" + col]
            o["level"] = lit[ch][k]
    for k, t in enumerate(scale_txt):
        label(f"Meter_Scale_{k}", t, x, 71.6 - k * 4.9, 2.1 * TXT, c, key="narrow", y=F - 0.62)

    label("Lbl_MasterGain", "MASTER GAIN", x, 19.0, 4.4 * min(TXT, 1.15), c, key="narrow", spacing=1.05)
    k = place("knob", "Knob_Master_Gain", c, x, -6.0, scale=1.3, rot_y=math.radians(-135 + 270 * 0.62))
    k["value"] = 0.62
    for p in ("pointer_cap", "pointer_skirt"):
        po = obj(f"{k.name}_{p}", PARTS[p], c, k.location)
        po.rotation_euler = k.rotation_euler; po.scale = k.scale
    label("Lbl_Gain_Min", "-", x - 16.7, -23.0, 2.8 * TXT, c)
    label("Lbl_Gain_Inf", "∞", x - 13.6, -23.2, 5.2, c)
    label("Lbl_Gain_Max", "+12", x + 14.5, -23.0, 2.8 * TXT, c)
    label("Lbl_Bypass", "BYPASS", x, -40.0, 4.4 * min(TXT, 1.15), c, key="narrow", spacing=1.05)
    red = place("led", "LED_Bypass", c, x, -48.5)
    red.material_slots[0].link = "OBJECT"; red.material_slots[0].material = MATS["led_red"]
    red["level"] = 0.9
    place("footswitch", "Bypass_Footswitch", c, x, -65.0)


def build_screws(c):
    xm = (mod_x(2) + mod_x(3)) / 2
    for i, (x, z) in enumerate(((STRIP_X, 77.0), (STRIP_X, -77.0), (xm, -84.4), (MASTER_X1 + 1.6, -84.4),
                               (MASTER_X1 + 1.6, 84.4))):
        place("screw", f"Panel_Screw_{i}", c, x, z, scale=0.85)
        place("screw_x", f"Panel_Screw_{i}_Recess", c, x, z, scale=0.85)


def build_modules(master, c):
    mods = []
    for i, nm in enumerate(NAMES):
        x = mod_x(i)
        # copies of the master module (linked mesh data, so it is still modelled once);
        # nuts and toggles are tightened by hand, so each sits at its own angle
        mc = coll(f"Module_{i+1}_{nm.title()}", c)
        e = mc
        for src in master.objects:
            o = src.copy()
            o.name = f"{nm.title()}_{src.name}"
            o.location.x += x * MM
            if src.name.startswith("Jack_"):
                o.rotation_euler.y = RNG.uniform(0, math.pi / 3)
            if src.name.endswith("_Bat"):
                o.rotation_euler.x = math.radians(RNG.choice((-1, 1)) * RNG.uniform(16, 20))
                o.rotation_euler.z = math.radians(RNG.uniform(-2, 2))
            mc.objects.link(o)
        label(f"Title_{nm.title()}", nm, x, TITLE_Z, 7.0, c, key="narrow", spacing=1.05)
        for side, (kx, txt) in enumerate(zip((-JX, JX), KNOB_LABELS[i])):
            label(f"KnobLbl_{nm.title()}_{side+1}", txt, x + kx, KNOB_LBL_Z - 0.4 * (TXT - 1) / 0.27, 2.9 * TXT, c, key="narrow")
        if UI_BUILD or (i, "MOD") in PLUGGED:   # beside the jack, where a patched cable can't hide it
            label(f"ModTarget_{nm.title()}", MOD_TARGETS[i], x - 8.0, ROW_MOD, 2.9 * min(TXT, 1.07), c,
                  key="narrow", align="RIGHT")
        else:                       # free jack: the usual place, centred underneath
            label(f"ModTarget_{nm.title()}", MOD_TARGETS[i], x, ROW_MOD - 8.2, 2.9, c, key="narrow")
        for o in mc.objects:
            if "_LED_" in o.name:
                o["level"] = signal_level(i, o.name.split("_LED_")[1])
        for side, (kx, v) in enumerate(zip((-JX, JX), KNOB_VALUES[i])):
            ang = math.radians(-135 + 270 * v)
            # a knob's skirt never sits perfectly square on its shaft
            wob = (math.radians(RNG.uniform(-0.6, 0.6)), math.radians(RNG.uniform(-0.6, 0.6)))
            k = place("knob", f"Knob_{nm.title()}_{side+1}", c, x + kx, KNOB_Z, rot_y=ang)
            k.rotation_euler = (wob[0], ang, wob[1])
            k["value"] = v
            for p in ("pointer_cap", "pointer_skirt"):
                po = obj(f"{k.name}_{p}", PARTS[p], c, k.location)
                po.rotation_euler = k.rotation_euler
        mods.append(e)
    return mods


def jack_pos(m, j):
    """m = module index 0-5."""
    if j[0] == "M" and j[1:].isdigit():       # mult jack M<row><col>
        r, ci = int(j[1]), int(j[2])
        return mod_x(m) + PB_X[ci], PB_Z[r], PB_S
    x, z = JACKS[j]
    return mod_x(m) + x, z, 1.0


FIL, SAT, DLY, PIT, GAT, REV = range(6)
# The patch shown on the hardware: a real preset built from the spec's examples.
# Host input arrives normalled at Filter IN and the host output is taken from Reverb OUT.
#   Filter OUT is split (Filter mult row 0) into a dirty delay and a pitch shimmer;
#   the shimmer feeds the Reverb; Reverb OUT is split (Reverb mult row 0) and summed
#   with the Saturator (Saturator mult row 1) back into the Gate; the Gate ducks the
#   Filter cutoff via its MOD jack, and the Reverb tail wobbles the Delay time.
# colour, from (module, jack), to (module, jack)
CABLES = [
    # Patch preset, routed so no cable crosses panel text in the square-on view
    # (check with check_labels.py). Optional 4th value = slack in mm.
    ("red",    (FIL, "OUT"),  (FIL, "M00")),          # filter out into its mult
    ("yellow", (FIL, "M01"),  (SAT, "IN")),           # ... on into the saturator
    ("white",  (FIL, "M02"),  (PIT, "IN")),           # ... and in parallel to pitch
    ("orange", (SAT, "OUT"),  (DLY, "IN")),           # dirty delay: short hop across the gap
    ("orange", (DLY, "OUT"),  (DLY, "M02")),          # delay out into its mult
    ("yellow", (DLY, "M01"),  (SAT, "M10")),          # delay returns, low along the mults
    ("blue",   (PIT, "OUT"),  (REV, "IN"), 125.0),    # shimmer
    ("green",  (REV, "OUT"),  (REV, "M02")),          # reverb out into its mult
    ("green",  (REV, "M01"),  (SAT, "M11"), 22.0),    # rests on the plugs, not below the case
    ("white",  (SAT, "M12"),  (GAT, "IN")),
    ("orange", (GAT, "OUT"),  (GAT, "M02")),          # gate envelope into its mult ...
    ("orange", (GAT, "M01"),  (FIL, "MOD")),          # ... and on to Filter MOD, low under the labels
    ("red",    (REV, "M00"),  (DLY, "MOD")),          # reverb tail modulates delay time
    ("blue",   (GAT, "M10"),  (PIT, "M20")),
]
PLUGGED = {end for _, a, b, *_ in CABLES for end in (a, b)}


def signal_level(m, led):
    """LED brightness for a jack: lit where a cable carries audio, dark elsewhere."""
    rng = random.Random(f"{m}-{led}")
    if led[0] == "M" and led[1:].isdigit():      # mult row: lit if any jack in the row is used
        on = any((m, f"M{led[1]}{c}") in PLUGGED for c in range(3))
    else:
        on = (m, led) in PLUGGED or (m, led) == (0, "IN")   # host input is normalled to Filter IN
    return rng.uniform(0.45, 1.0) if on else 0.0


CABLE_R = 2.0


def plug_at(name, c, x, z, s, boot_mat):
    p = place("plug", name, c, x, z, scale=s)
    p.material_slots[2].link = "OBJECT"
    p.material_slots[2].material = boot_mat
    p.rotation_euler.y = (hash(name) % 360) * math.pi / 180   # boots never line up
    return p


def simulate_cables(specs, obstacles, steps=4000, iters=14):
    """Position-based rope simulation (mm, panel-relative z).

    Each cable is a chain of points with fixed length segments, gravity, a little bending
    stiffness, and collisions with the floor, the panel face, knobs, plug bodies and the
    other cables. The first/last three points are held by the plug boots.
    """
    import numpy as np
    xs, rest, fixed, cid, idx_in = [], [], [], [], []
    ranges = []
    off = 0
    for ci, sp in enumerate(specs):
        A, B, L = sp["a"], sp["b"], sp["length"]
        fixed_len = sum(np.linalg.norm(np.subtract(A[i + 1], A[i])) for i in range(2)) * 2
        free_len = max(L - fixed_len, 20.0)
        n_free = max(int(free_len / 4.0), 12)
        seg = free_len / n_free
        # initial guess: a droop between the two exit points
        pa, pb = np.array(A[2]), np.array(B[2])
        mids = []
        for k in range(1, n_free):
            t = k / n_free
            p = pa + (pb - pa) * t
            p[1] -= 30 * math.sin(math.pi * t)
            p[2] -= 0.25 * free_len * math.sin(math.pi * t)
            mids.append(p)
        pts = [np.array(A[0]), np.array(A[1]), pa] + mids + [pb, np.array(B[1]), np.array(B[0])]
        n = len(pts)
        r = [np.linalg.norm(pts[1] - pts[0]), np.linalg.norm(pts[2] - pts[1])] + [seg] * (n - 5) + \
            [np.linalg.norm(pts[-2] - pts[-3]), np.linalg.norm(pts[-1] - pts[-2])]
        xs += pts
        rest += r + [0.0]               # pad so rest aligns with point index
        f = np.zeros(n, bool); f[[0, 1, 2, n - 3, n - 2, n - 1]] = True
        fixed.append(f)
        cid += [ci] * n
        idx_in += list(range(n))
        ranges.append((off, off + n))
        off += n
    X = np.array(xs, float)
    P = X.copy()
    rest = np.array(rest)
    FIX = np.concatenate(fixed)
    W_ = (~FIX).astype(float)
    CID = np.array(cid); IDX = np.array(idx_in)
    # segment pairs (i, i+1) within cables
    seg_i = np.array([i for (a, b) in ranges for i in range(a, b - 1)])
    seg_r = rest[seg_i]
    bend_i = np.array([i for (a, b) in ranges for i in range(a + 1, b - 1)])
    floor_z = -Z0 + CABLE_R
    panel_y = F - 6.0 - CABLE_R
    g = 0.035
    near = (CID[:, None] == CID[None, :]) & (np.abs(IDX[:, None] - IDX[None, :]) < 4)
    for step in range(steps):
        V = (X - P) * (0.985 if step < steps * 0.6 else 0.9)   # settle at the end
        P = X.copy()
        X = X + V * W_[:, None]
        X[:, 2] -= g * W_
        for it in range(iters):
            d = X[seg_i + 1] - X[seg_i]
            ln = np.linalg.norm(d, axis=1) + 1e-9
            wi, wj = W_[seg_i], W_[seg_i + 1]
            ws = wi + wj + 1e-9
            corr = d * ((ln - seg_r) / ln / ws)[:, None]
            np.add.at(X, seg_i, corr * wi[:, None])
            np.add.at(X, seg_i + 1, -corr * wj[:, None])
            # bending stiffness: pull each free point toward its neighbours' midpoint
            mid = 0.5 * (X[bend_i - 1] + X[bend_i + 1])
            X[bend_i] += (mid - X[bend_i]) * (0.06 * W_[bend_i])[:, None]
            # floor, panel face
            X[:, 2] = np.where(W_ > 0, np.maximum(X[:, 2], floor_z), X[:, 2])
            X[:, 1] = np.where(W_ > 0, np.minimum(X[:, 1], panel_y), X[:, 1])
            # the wood case's bottom board: cables rest on its lip, then drape over the edge
            ledge_top = -PANEL_H / 2 + CABLE_R
            inside = (W_ > 0) & (X[:, 1] > CASE_FRONT - CABLE_R) & (X[:, 2] < ledge_top)
            if inside.any():
                up = ledge_top - X[:, 2]
                out_y = X[:, 1] - (CASE_FRONT - CABLE_R)
                lift = inside & (up < out_y)
                X[lift, 2] = ledge_top
                push = inside & ~lift
                X[push, 1] = CASE_FRONT - CABLE_R
            # cylinders sticking out of the panel (knobs, plugs)
            for (cx, cz, R, depth) in obstacles:
                R2 = R + CABLE_R
                dx, dz = X[:, 0] - cx, X[:, 2] - cz
                rr = np.hypot(dx, dz) + 1e-9
                inside = (rr < R2) & (X[:, 1] > F - depth - CABLE_R) & (W_ > 0)
                if inside.any():
                    push_r = R2 - rr
                    push_y = X[:, 1] - (F - depth - CABLE_R)
                    radial = inside & (push_r < push_y)
                    X[radial, 0] = cx + dx[radial] / rr[radial] * R2
                    X[radial, 2] = cz + dz[radial] / rr[radial] * R2
                    out = inside & ~radial
                    X[out, 1] = F - depth - CABLE_R
        if step % 2 == 0:
            # cable-cable contact
            D = X[:, None, :] - X[None, :, :]
            dist = np.linalg.norm(D, axis=2) + 1e-9
            hit = (dist < 2 * CABLE_R + 0.3) & ~near
            if hit.any():
                pen = np.where(hit, (2 * CABLE_R + 0.3 - dist) / dist * 0.5, 0.0)
                push = (D * pen[:, :, None]).sum(axis=1)
                X += push * W_[:, None]
        # friction where resting on the floor
        on_floor = (X[:, 2] <= floor_z + 0.05) & (W_ > 0)
        P[on_floor, 0] += (X[on_floor, 0] - P[on_floor, 0]) * 0.6
        P[on_floor, 1] += (X[on_floor, 1] - P[on_floor, 1]) * 0.6
    # relax away the small kinks that collision projection leaves behind
    for _ in range(25):
        mid = 0.5 * (X[bend_i - 1] + X[bend_i + 1])
        X[bend_i] += (mid - X[bend_i]) * (0.5 * W_[bend_i])[:, None]
        X[:, 2] = np.where(W_ > 0, np.maximum(X[:, 2], floor_z), X[:, 2])
        X[:, 1] = np.where(W_ > 0, np.minimum(X[:, 1], panel_y), X[:, 1])
    motion = float(np.abs(X - P).max())
    print(f"cable sim: {len(X)} points, last-step motion {motion:.4f} mm")
    return [X[a:b] for (a, b) in ranges]


def build_cables(c):
    specs, obstacles, meta = [], [], []
    for i in range(6):
        for kx in (-JX, JX):
            obstacles.append((mod_x(i) + kx, KNOB_Z, 10.0, 13.3))
    for idx, (col, a, b, *opt) in enumerate(CABLES):
        cmat, bmat = cable_mats(col)
        ends = []
        for tag, (m, j) in (("A", a), ("B", b)):
            x, z, s = jack_pos(m, j)
            mname = NAMES[m].title()
            plug_at(f"Plug_{idx:02d}{tag}_{mname}_{j}", c, x, z, s, bmat)
            obstacles.append((x, z, 4.7 * s, PLUG_TAIL * s))
            ends.append([(x, F - PLUG_BODY_END * s, z), (x, F - PLUG_TAIL * s, z),
                         (x, F - PLUG_TAIL * s - 6.0, z - 0.6)])
        # cable length: a little slack over the straight run, rounded to 10 mm
        run = math.dist(ends[0][1], ends[1][1])
        length = run + opt[0] if opt else max(100.0, round((run * 1.09 + 55.0) / 10) * 10)
        specs.append({"a": ends[0], "b": ends[1], "length": length})
        meta.append((idx, col, cmat))
    paths = simulate_cables(specs, obstacles)
    for (idx, col, cmat), pts in zip(meta, paths):
        cu = bpy.data.curves.new(f"Cable_{idx:02d}_{col}", "CURVE")
        cu.dimensions = "3D"
        cu.bevel_depth = CABLE_R * MM
        cu.bevel_resolution = 4
        cu.resolution_u = 3
        sp = cu.splines.new("NURBS")
        sp.points.add(len(pts) - 1)
        for p, q in zip(sp.points, pts):
            v = W(*q)
            p.co = (v.x, v.y, v.z, 1.0)
        sp.order_u = 4
        sp.use_endpoint_u = True
        cu.materials.append(cmat)
        obj(cu.name, cu, c)


def build_case(c):
    """Dark stained walnut case around the rack, front edges proud of the panel."""
    ox, ih, oh = PANEL_W / 2 + CASE_T, PANEL_H / 2, PANEL_H / 2 + CASE_T
    back = CASE_FRONT + 250.0
    boards = [
        ("Case_Top", [(-ox, ih), (ox, ih), (ox, oh), (-ox, oh)], CASE_FRONT, back, "wood_x"),
        ("Case_Bottom", [(-ox, -oh), (ox, -oh), (ox, -ih), (-ox, -ih)], CASE_FRONT, back, "wood_x"),
        ("Case_Left", [(-ox, -ih), (-ox + CASE_T, -ih), (-ox + CASE_T, ih), (-ox, ih)], CASE_FRONT, back, "wood_z"),
        ("Case_Right", [(ox - CASE_T, -ih), (ox, -ih), (ox, ih), (ox - CASE_T, ih)], CASE_FRONT, back, "wood_z"),
        ("Case_Back", [(-ox, -oh), (ox, -oh), (ox, oh), (-ox, oh)], back - CASE_T, back, "wood_x"),
    ]
    for name, pts, y0, y1, mat in boards:
        o = obj(name, prism(name, pts, y0, y1), c)
        o.data.materials.append(MATS[mat])
        bv = o.modifiers.new("Bevel", "BEVEL"); bv.width = 2.5 * MM; bv.segments = 4
        bv.limit_method = "ANGLE"
    # four rubber feet under the case
    foot = lathe("Case_Foot", [(0, 0), (9, 0), (9, 5), (8, 6), (0, 6)], 32, [0])
    foot.materials.append(MATS["washer"])
    for fx in (-ox + 30, ox - 30):
        for fy in (CASE_FRONT + 30, back - 30):
            fo = obj("Case_Foot", foot, c, (fx * MM, fy * MM, 0.0))
            fo.rotation_euler = (-math.pi / 2, 0, 0)    # lathe axis -Y -> +Z


def box_obj(name, c, x0, x1, y0, y1, z0, z1, mat, bevel=0.0):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co.x = x0 + (v.co.x + 0.5) * (x1 - x0)
        v.co.y = y0 + (v.co.y + 0.5) * (y1 - y0)
        v.co.z = z0 + (v.co.z + 0.5) * (z1 - z0)
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    o = obj(name, me, c)
    o.data.materials.append(mat)
    if bevel:
        bv = o.modifiers.new("Bevel", "BEVEL"); bv.width = bevel; bv.segments = 3
    return o


def build_studio(c):
    """Studio around the unit (reference/studio_wood_case.webp): dark desk, acoustic foam,
    monitors, mixing consoles either side, warm LED coves in the ceiling soffits."""
    desk = mat_wood("Desk_Walnut", "X")
    wall = simple("Wall_Dark", (0.020, 0.018, 0.017), rough=0.9)
    foam = simple("Acoustic_Foam", (0.012, 0.012, 0.013), rough=1.0)
    cab = simple("Monitor_Cabinet", (0.012, 0.012, 0.012), rough=0.45)
    cone = simple("Monitor_Cone", (0.008, 0.008, 0.008), rough=0.6)
    trim = mat_worn_metal("Monitor_Trim", (0.5, 0.5, 0.5), 0.3, 0.1)
    con_body = simple("Console_Body", (0.015, 0.015, 0.016), rough=0.45)
    con_panel = simple("Console_Panel", (0.035, 0.035, 0.037), 0.3, 0.4)
    cove = simple("LED_Cove", (0.9, 0.6, 0.3), rough=0.5)
    cb = cove.node_tree.nodes["Principled BSDF"]
    cb.inputs["Emission Color"].default_value = (1.0, 0.52, 0.18, 1)
    cb.inputs["Emission Strength"].default_value = 9.0

    box_obj("Desk", c, -1.7, 1.7, -0.55, 0.85, -0.045, 0.0, desk, bevel=0.006)
    box_obj("Back_Wall", c, -3.5, 3.5, 2.2, 2.25, -0.6, 2.6, wall)
    # ceiling soffits with warm LED strips along their front underside
    for side in (-1, 1):
        x0, x1 = (-2.4, -0.25) if side < 0 else (0.25, 2.4)
        box_obj(f"Soffit_{side}", c, x0, x1, 0.45, 2.2, 0.95, 1.25, wall)
        box_obj(f"LED_Cove_{side}", c, x0, x1, 0.46, 0.49, 0.935, 0.95, cove)
        ld = bpy.data.lights.new(f"Cove_Light_{side}", "AREA")
        ld.shape = "RECTANGLE"; ld.size = x1 - x0; ld.size_y = 0.04
        ld.energy = 10; ld.color = (1.0, 0.55, 0.22)
        lo = obj(f"Cove_Light_{side}", ld, c, ((x0 + x1) / 2, 0.50, 0.92))
        lo.rotation_euler = (math.radians(20), 0, 0)
    # acoustic wedge foam on the back wall
    bm = bmesh.new()
    for (fx0, fx1, fz0, fz1) in ((-2.0, -0.6, 0.15, 1.15), (0.7, 2.1, 0.15, 1.15)):
        n = int((fx1 - fx0) / 0.06)
        for i in range(n):
            xa = fx0 + i * 0.06
            for j in range(int((fz1 - fz0) / 0.3)):
                za, zb = fz0 + j * 0.3, fz0 + j * 0.3 + 0.29
                horiz = (i // 5 + j) % 2 == 0          # alternate wedge direction per tile
                y0, y1 = 2.2, 2.15
                if horiz:
                    vs = [(xa, y0, za), (xa + 0.06, y0, za), (xa + 0.03, y1, za),
                          (xa, y0, zb), (xa + 0.06, y0, zb), (xa + 0.03, y1, zb)]
                else:
                    vs = [(xa, y0, za), (xa + 0.06, y0, za), (xa + 0.06, y1, za + 0.145),
                          (xa, y0, zb), (xa + 0.06, y0, zb), (xa, y1, za + 0.145)]
                v = [bm.verts.new(p) for p in vs]
                if horiz:
                    bm.faces.new([v[0], v[2], v[5], v[3]]); bm.faces.new([v[2], v[1], v[4], v[5]])
                    bm.faces.new([v[0], v[1], v[2]]); bm.faces.new([v[3], v[5], v[4]])
                else:
                    bm.faces.new([v[0], v[1], v[2]]); bm.faces.new([v[0], v[2], v[5]])
                    bm.faces.new([v[5], v[2], v[4], v[3]])
    fo = obj("Acoustic_Foam", finish(bm, "Acoustic_Foam", 30), c)
    fo.data.materials.append(foam)

    # studio monitors (woofer, tweeter) behind the unit
    woofer = lathe("Woofer", [(0, 0), (60, 0), (62, 4), (58, 8), (50, 10), (30, 26), (14, 30),
                              (12, 26), (0, 22)], 48, [0], sharp_deg=60)
    woofer.materials.append(cone)
    tweeter = lathe("Tweeter", [(0, 0), (26, 0), (26, 3), (14, 6), (10, 14), (0, 16)], 40, [0])
    tweeter.materials.append(trim)
    for name, (mx, my, mz, sw, sh, sd) in (("Monitor_R", (1.05, 0.95, 0.12, 0.30, 0.46, 0.30)),
                                           ("Monitor_L", (-1.25, 1.1, 0.12, 0.28, 0.42, 0.28))):
        box_obj(name, c, mx - sw / 2, mx + sw / 2, my, my + sd, mz, mz + sh, cab, bevel=0.01)
        k = sw / 0.30
        wo = obj(name + "_Woofer", woofer, c, (mx, my - 0.001, mz + sh * 0.34)); wo.scale = (k,) * 3
        tw = obj(name + "_Tweeter", tweeter, c, (mx, my - 0.001, mz + sh * 0.78)); tw.scale = (k,) * 3

    # mixing consoles either side: sloped channel strips with faders and coloured knobs
    knob_m = lathe("Console_Knob", [(0, 0), (4.5, 0), (4.5, 7), (3.8, 8.5), (0, 8.8)], 20, [0])
    knob_m.materials.append(simple("Console_Knob_Black", (0.02, 0.02, 0.02), rough=0.4))
    caps = [simple(f"Console_Cap_{i}", col, rough=0.4) for i, col in
            enumerate(((0.5, 0.05, 0.03), (0.05, 0.25, 0.5), (0.08, 0.35, 0.08), (0.6, 0.5, 0.45)))]
    cap_m = [lathe(f"Console_Cap_{i}", [(0, 8.4), (3.0, 8.4), (3.0, 9.2), (0, 9.3)], 16, [0]) for i in range(4)]
    for m, mt in zip(cap_m, caps):
        m.materials.append(mt)
    fader = lathe("Console_Fader", [(0, 0), (5, 0), (5, 10), (0, 10)], 4, [0], rot0=math.radians(45))
    fader.materials.append(simple("Fader_Cap", (0.75, 0.74, 0.72), rough=0.3))
    tilt = math.radians(12)
    for side in (-1, 1):
        x0, x1 = (0.48, 1.65) if side > 0 else (-1.65, -0.48)
        cy0, cy1 = -0.45, 0.40
        o = box_obj(f"Console_{side}", c, x0, x1, cy0, cy1, 0.0, 0.05, con_body, bevel=0.01)
        top = box_obj(f"Console_Panel_{side}", c, x0 + 0.01, x1 - 0.01, cy0 + 0.01, cy1 - 0.01, 0.05, 0.056, con_panel)
        lift = 0.095
        for oo in (o, top):
            oo.rotation_euler.x = tilt
            oo.location.z = lift
        n_ch = int((x1 - x0 - 0.04) / 0.034)
        for ch in range(n_ch):
            cx = x0 + 0.03 + ch * 0.034
            for r in range(6):                           # knobs: rows from the back
                yy = cy1 - 0.06 - r * 0.075
                pos = Vector((cx, yy, 0.056)); pos.rotate(o.rotation_euler); pos.z += lift
                kk = obj(f"CK_{side}_{ch}_{r}", knob_m, c, pos)
                kk.rotation_euler = (tilt - math.pi / 2, 0, 0)
                cc = obj(f"CC_{side}_{ch}_{r}", cap_m[(r + ch // 4) % 4], c, pos)
                cc.rotation_euler = kk.rotation_euler
            pos = Vector((cx, cy0 + 0.07 + 0.08 * ((ch * 7) % 5) / 5, 0.056)); pos.rotate(o.rotation_euler); pos.z += lift
            fd = obj(f"CF_{side}_{ch}", fader, c, pos)
            fd.rotation_euler = (tilt - math.pi / 2, 0, 0); fd.scale = (1.0, 2.0, 1.4)

    w = bpy.context.scene.world or bpy.data.worlds.new("World")
    bpy.context.scene.world = w
    w.use_nodes = True
    wn, wl = w.node_tree.nodes, w.node_tree.links
    wn["Background"].inputs["Color"].default_value = (0.02, 0.016, 0.013, 1)
    wn["Background"].inputs["Strength"].default_value = 0.3

    target = Vector((0, 0.05, Z0 * MM))

    def area(name, loc, power, size, color=(1, 1, 1), size_y=None, aim=None):
        ld = bpy.data.lights.new(name, "AREA")
        ld.energy = power; ld.color = color
        if size_y:
            ld.shape = "RECTANGLE"; ld.size = size; ld.size_y = size_y
        else:
            ld.size = size
        lo = obj(name, ld, c, loc)
        lo.rotation_euler = ((aim or target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        lo.visible_camera = False
        return lo

    NEUTRAL, WARM, AMBER = (1.0, 0.97, 0.93), (1.0, 0.9, 0.78), (1.0, 0.62, 0.32)
    area("Key_Softbox", (-0.95, -0.95, 0.95), 42, 1.0, NEUTRAL, size_y=0.8)
    area("Top_Softbox", (0.05, -0.05, 0.85), 12, 0.7, WARM, size_y=0.5)
    area("Rim_Strip_Right", (0.95, 0.15, 0.45), 22, 0.12, WARM, size_y=0.9)
    area("Rim_Strip_Left", (-0.85, 0.35, 0.40), 15, 0.12, NEUTRAL, size_y=0.9)
    area("Fill_Card", (0.85, -0.85, 0.30), 3, 0.6, WARM)
    # Reflector card behind the camera, light-linked to the bright metal only (knob caps,
    # nuts, chrome): the silver hardware gets something to mirror, the black panel stays black.
    recv = bpy.data.collections.new("Metal_Receivers")
    shiny = {MATS[k].name for k in ("knob_cap", "chrome", "nut", "thread")}
    for o in bpy.context.scene.objects:
        if o.type == "MESH" and any(sl.material and sl.material.name in shiny for sl in o.material_slots):
            recv.objects.link(o)
    refl = area("Metal_Reflector", (0.0, -1.7, 0.75), 3 if UI_BUILD else 30, 1.4, NEUTRAL, size_y=0.6)
    refl.light_linking.receiver_collection = recv
    sp = bpy.data.lights.new("Backdrop_Glow", "SPOT")
    sp.energy = 60; sp.color = AMBER; sp.spot_size = math.radians(110); sp.spot_blend = 1.0
    sp.shadow_soft_size = 0.2
    spo = obj("Backdrop_Glow", sp, c, (0.1, 0.9, 0.15))
    spo.rotation_euler = (Vector((0.2, 2.2, 0.55)) - spo.location).to_track_quat("-Z", "Y").to_euler()

    def cam(name, loc, lens, aim=target, fstop=8, dof=False):
        cd = bpy.data.cameras.new(name)
        cd.lens = lens
        cd.sensor_width = 36
        co = obj(name, cd, c, loc)
        co.rotation_euler = (aim - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        cd.dof.use_dof = dof
        cd.dof.aperture_fstop = fstop
        cd.dof.focus_distance = (aim - Vector(loc)).length
        return co

    # Both views are dead square-on: optical axis level and perpendicular to the panel
    # (no tilt, no yaw), long lenses from far back so there is no perspective distortion,
    # and the whole case framed with margin on every side.
    def square_cam(name, lens, frame_w, fstop=11, dof=True, rise=0.0):
        dist = frame_w * lens / 36.0                    # 36 mm sensor width
        cd = bpy.data.cameras.new(name)
        cd.lens, cd.sensor_width, cd.sensor_fit = lens, 36, "HORIZONTAL"
        cd.clip_end = 50
        cd.shift_y = -rise / frame_w                    # architectural shift: no converging lines
        co = obj(name, cd, c, (0.0, CASE_FRONT * MM - dist, Z0 * MM + rise))
        co.rotation_euler = (math.pi / 2, 0.0, 0.0)
        cd.dof.use_dof = dof
        cd.dof.aperture_fstop = fstop
        cd.dof.focus_distance = dist + 0.012            # knob faces / jack nuts
        return co

    # hero: the studio behind, softly out of focus, unit about 74% of frame width
    hero = square_cam("Camera_Hero", 135, 0.70, fstop=4.0, rise=0.20)
    # front: tighter, unit about 86% of frame width
    square_cam("Camera_Front", 105, 0.60, fstop=5.6, rise=0.12)
    ortho = bpy.data.cameras.new("Camera_Ortho")
    ortho.type = "ORTHO"; ortho.ortho_scale = 0.56
    obj("Camera_Ortho", ortho, c, (0, -1.0, Z0 * MM)).rotation_euler = (math.pi / 2, 0, 0)
    bpy.context.scene.camera = hero


def main():
    sc = reset()
    build_materials()
    build_parts()
    root = coll("PatchRack")
    build_chassis(coll("Chassis", root))
    master = coll("Module_Master", root)
    build_master(master)
    bpy.context.view_layer.layer_collection.children["PatchRack"].children["Module_Master"].exclude = True
    hw = coll("Front_Hardware", root)
    build_modules(master, hw)
    build_strip(coll("Left_Strip", root))
    build_master_section(coll("Master_Section", root))
    build_case(coll("Wood_Case", root))
    build_screws(hw)
    build_cables(coll("Cables", root))
    build_studio(coll("Studio"))
    bpy.ops.wm.save_as_mainfile(filepath=BLEND)
    print("saved", BLEND)

    out = os.path.join(HERE, "renders")
    if "--preview" in ARGS or "--render" in ARGS:
        full = "--render" in ARGS
        sc.cycles.samples = 900 if full else 64
        sc.cycles.use_denoising = not full
        sc.cycles.filter_width = 1.2
        sc.render.resolution_percentage = 100 if full else 60
        cams = ARGS[ARGS.index("--cams") + 1].split(",") if "--cams" in ARGS else ["Hero", "Front"]
        for cname in cams:
            sc.camera = bpy.data.objects["Camera_" + cname]
            tag = "" if FINISH == "black" else f"_{FINISH}"
            sc.render.filepath = os.path.join(out, f"{'render' if full else 'preview'}_{cname.lower()}{tag}.png")
            bpy.ops.render.render(write_still=True)
            print("rendered", sc.render.filepath)
        sc.camera = bpy.data.objects["Camera_Hero"]
        bpy.ops.wm.save_mainfile()


main()
