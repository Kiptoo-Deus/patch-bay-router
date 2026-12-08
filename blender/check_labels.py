"""Report every panel label that a cable or plug covers in the square-on view.
Run: Blender -b patch_rack.blend -P check_labels.py
Prints one line per covered label: label text, its object, and what covers it."""
import bpy
from mathutils import Vector

dg = bpy.context.evaluated_depsgraph_get()
PAD = 0.0004  # 0.4 mm around the glyphs


def visible(o):
    return o.visible_get() and not any(c.name == "Module_Master" for c in o.users_collection)


labels = []
for o in bpy.context.scene.objects:
    if o.type == "FONT" and visible(o):
        pts = [o.matrix_world @ Vector(c) for c in o.bound_box]
        xs, zs = [p.x for p in pts], [p.z for p in pts]
        labels.append((o, min(xs) - PAD, max(xs) + PAD, min(zs) - PAD, max(zs) + PAD))

blockers = []
for o in bpy.context.scene.objects:
    if not visible(o):
        continue
    if (o.type == "CURVE" and o.name.startswith("Cable_")) or (o.type == "MESH" and o.name.startswith("Plug_")):
        ev = o.evaluated_get(dg)
        me = ev.to_mesh()
        vs = [(o.matrix_world @ v.co) for v in me.vertices]
        ev.to_mesh_clear()
        blockers.append((o.name, vs))

hits = 0
for lo, x0, x1, z0, z1 in labels:
    def over(name, vs):
        r = 0.0018 if name.startswith("Cable") else 0.0   # cable tube radius: surface verts straddle the text
        return any(x0 - r <= v.x <= x1 + r and z0 - r <= v.z <= z1 + r for v in vs)
    by = sorted({"_".join(name.split("_")[:3]) for name, vs in blockers if over(name, vs)})
    if by:
        hits += 1
        print(f"COVERED  {lo.data.body!r:14} {lo.name:28} by {', '.join(by)}")
print(f"{hits} covered labels of {len(labels)}")
