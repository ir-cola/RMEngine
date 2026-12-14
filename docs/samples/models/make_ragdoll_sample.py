# Makes plugins/rm_engine/animation_x_physics/templates/ragdoll_3d/Assets/Models/mannequin.gltf: a wooden-doll
# style person with bones, for the ragdoll sample (docs/RAGDOLL.md). Run from the repository root:
#   python docs/samples/models/make_ragdoll_sample.py
#
#   mannequin.gltf   a person 1.83 m tall made of boxes, one box per bone (each box follows only its bone),
#                    T pose when bound, facing +Z, its left at +X, hips at 1 m. The bones have Mixamo's
#                    names ("mixamorig:Hips", "mixamorig:LeftForeArm" ...) so the ragdoll finds the roles
#                    by name. Two animations that loop:
#                      "Idle"  4 s: arms down, breathing (the chest leans a little)
#                      "Wave"  2 s: the left arm down, the right arm up and waving
#                    The buffer is written inside the file (data: URI).
#
# Only the Python standard library. Everything here is made by this script (no licence to follow).
import base64, json, math, os, struct

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
OUT = os.path.join(ROOT, "plugins", "rm_engine", "animation_x_physics", "templates", "ragdoll_3d", "Assets", "Models", "mannequin.gltf")

# --- Bones: name, parent, position relative to the parent (bound: no rotation) -----------------------
bones = []
def bone(name, parent, t):
    bones.append({"name": "mixamorig:" + name, "parent": parent, "t": t})
    return len(bones) - 1

hips = bone("Hips", -1, [0, 1.0, 0])
spine = bone("Spine", hips, [0, 0.1, 0])
spine1 = bone("Spine1", spine, [0, 0.12, 0])
spine2 = bone("Spine2", spine1, [0, 0.12, 0])
neck = bone("Neck", spine2, [0, 0.15, 0])
head = bone("Head", neck, [0, 0.1, 0])
bone("HeadTop_End", head, [0, 0.24, 0])
arm_of = {}
for sx, side in ((1, "Left"), (-1, "Right")):
    sh = bone(side + "Shoulder", spine2, [0.05 * sx, 0.1, 0])
    arm = bone(side + "Arm", sh, [0.1 * sx, 0, 0])
    fore = bone(side + "ForeArm", arm, [0.28 * sx, 0, 0])
    hand = bone(side + "Hand", fore, [0.25 * sx, 0, 0])
    bone(side + "HandMiddle1", hand, [0.12 * sx, 0, 0])
    arm_of[side] = (arm, fore, hand)
for sx, side in ((1, "Left"), (-1, "Right")):
    up = bone(side + "UpLeg", hips, [0.1 * sx, -0.05, 0])
    leg = bone(side + "Leg", up, [0, -0.45, 0])
    foot = bone(side + "Foot", leg, [0, -0.42, 0])
    bone(side + "ToeBase", foot, [0, -0.05, 0.12])

def world(i):
    p = [0.0, 0.0, 0.0]
    while i >= 0:
        p = [p[k] + bones[i]["t"][k] for k in range(3)]
        i = bones[i]["parent"]
    return p

def index(name):
    return next(i for i, b in enumerate(bones) if b["name"] == "mixamorig:" + name)

# --- Boxes: bone, min corner, max corner (bound, model space), material (0 body / 1 skin) -----------
boxes = [
    ("Hips", [-0.16, 0.9, -0.1], [0.16, 1.1, 0.1], 0),
    ("Spine", [-0.15, 1.1, -0.095], [0.15, 1.22, 0.095], 0),
    ("Spine1", [-0.16, 1.22, -0.1], [0.16, 1.34, 0.1], 0),
    ("Spine2", [-0.19, 1.34, -0.11], [0.19, 1.52, 0.11], 0),
    ("Neck", [-0.04, 1.5, -0.04], [0.04, 1.6, 0.04], 1),
    ("Head", [-0.1, 1.59, -0.11], [0.1, 1.83, 0.11], 1),
]
for sx, side in ((1, "Left"), (-1, "Right")):
    def xs(a, b):
        return sorted([a * sx, b * sx])
    for name, a, b, half, mat in (("Arm", 0.15, 0.43, 0.05, 0), ("ForeArm", 0.43, 0.68, 0.042, 1), ("Hand", 0.68, 0.84, 0.035, 1)):
        x0, x1 = xs(a, b)
        boxes.append((side + name, [x0, 1.44 - half, -half], [x1, 1.44 + half, half], mat))
    x0, x1 = 0.1 * sx - 0.075, 0.1 * sx + 0.075
    boxes.append((side + "UpLeg", [x0, 0.5, -0.08], [x1, 0.97, 0.08], 0))
    boxes.append((side + "Leg", [x0 + 0.015, 0.08, -0.06], [x1 - 0.015, 0.5, 0.06], 0))
    boxes.append((side + "Foot", [x0 + 0.01, 0.0, -0.06], [x1 - 0.01, 0.08, 0.2], 1))

FACES = [([1, 0, 0], 0), ([-1, 0, 0], 0), ([0, 1, 0], 1), ([0, -1, 0], 1), ([0, 0, 1], 2), ([0, 0, -1], 2)]

def sub(a, b): return [a[i] - b[i] for i in range(3)]
def cross(a, b): return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
def dot(a, b): return sum(a[i] * b[i] for i in range(3))

class Part:
    def __init__(self):
        self.pos, self.nrm, self.joint, self.idx = [], [], [], []
    def quad(self, corners, n, j):
        # Front faces are counter-clockwise seen from outside (glTF): turn the corners if needed.
        a, b, c, d = corners
        if dot(cross(sub(b, a), sub(c, a)), n) < 0:
            a, b, c, d = d, c, b, a
        base = len(self.pos)
        for p in (a, b, c, d):
            self.pos.append(p)
            self.nrm.append(n)
            self.joint.append(j)
        self.idx += [base, base + 1, base + 2, base, base + 2, base + 3]

parts = [Part(), Part()]
for name, lo, hi, mat in boxes:
    j = index(name)
    for n, axis in FACES:
        u, v = [k for k in range(3) if k != axis]
        side = hi[axis] if n[axis] > 0 else lo[axis]
        corners = []
        for su, sv in ((0, 0), (1, 0), (1, 1), (0, 1)):
            p = [0.0, 0.0, 0.0]
            p[axis] = side
            p[u] = hi[u] if su else lo[u]
            p[v] = hi[v] if sv else lo[v]
            corners.append(p)
        parts[mat].quad(corners, [float(x) for x in n], j)

# --- The buffer ---------------------------------------------------------------------------------

buf = bytearray()
views, accessors = [], []

def add(data, target=None):
    while len(buf) % 4:
        buf.append(0)
    view = {"buffer": 0, "byteOffset": len(buf), "byteLength": len(data)}
    if target:
        view["target"] = target
    buf.extend(data)
    views.append(view)
    return len(views) - 1

def accessor(data, component, count, kind, target=None, mn=None, mx=None):
    a = {"bufferView": add(data, target), "componentType": component, "count": count, "type": kind}
    if mn is not None:
        a["min"], a["max"] = mn, mx
    accessors.append(a)
    return len(accessors) - 1

FLOAT, USHORT = 5126, 5123
ARRAY, ELEMENTS = 34962, 34963
primitives = []
for mat, part in enumerate(parts):
    n = len(part.pos)
    pos = accessor(struct.pack("<%df" % (3 * n), *[v for p in part.pos for v in p]), FLOAT, n, "VEC3", ARRAY,
                   [min(p[i] for p in part.pos) for i in range(3)], [max(p[i] for p in part.pos) for i in range(3)])
    nrm = accessor(struct.pack("<%df" % (3 * n), *[v for p in part.nrm for v in p]), FLOAT, n, "VEC3", ARRAY)
    joints = accessor(struct.pack("<%dH" % (4 * n), *[v for j in part.joint for v in (j, 0, 0, 0)]), USHORT, n, "VEC4", ARRAY)
    weights = accessor(struct.pack("<%df" % (4 * n), *[v for _ in part.joint for v in (1.0, 0.0, 0.0, 0.0)]), FLOAT, n, "VEC4", ARRAY)
    idx = accessor(struct.pack("<%dH" % len(part.idx), *part.idx), USHORT, len(part.idx), "SCALAR", ELEMENTS)
    primitives.append({"attributes": {"POSITION": pos, "NORMAL": nrm, "JOINTS_0": joints, "WEIGHTS_0": weights},
                       "indices": idx, "material": mat})

# Inverse bind matrices (column by column): every bone is bound without rotation at its model position.
ibm = []
for i in range(len(bones)):
    w = world(i)
    ibm += [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -w[0], -w[1], -w[2], 1]
ibm_accessor = accessor(struct.pack("<%df" % len(ibm), *ibm), FLOAT, len(bones), "MAT4")

FIRST_BONE = 2  # nodes: 0 the person (not a bone), 1 the mesh, then the bones in order

def q_axis(axis, angle):
    s = math.sin(angle / 2)
    return [axis[0] * s, axis[1] * s, axis[2] * s, math.cos(angle / 2)]

def animation(name, duration, step, rotations):
    # rotations: bone name -> function of time giving a quaternion. Bones not named keep the bound pose.
    keys = int(round(duration / step))
    times = [duration * k / keys for k in range(keys + 1)]
    t_acc = accessor(struct.pack("<%df" % len(times), *times), FLOAT, len(times), "SCALAR", None, [0.0], [duration])
    samplers, channels = [], []
    for name_, f in rotations.items():
        values = [v for t in times for v in f(t)]
        out = accessor(struct.pack("<%df" % len(values), *values), FLOAT, len(times), "VEC4")
        samplers.append({"input": t_acc, "output": out, "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers) - 1, "target": {"node": FIRST_BONE + index(name_), "path": "rotation"}})
    return {"name": name, "samplers": samplers, "channels": channels}

DOWN = math.radians(72)
Z, X = [0, 0, 1], [1, 0, 0]
# Both loop: the angles are sines whose period is the length of the animation.
idle = animation("Idle", 4.0, 0.25, {
    "LeftArm": lambda t: q_axis(Z, -DOWN + 0.03 * math.sin(math.pi * t / 2)),
    "RightArm": lambda t: q_axis(Z, DOWN - 0.03 * math.sin(math.pi * t / 2)),
    "Spine1": lambda t: q_axis(X, 0.03 * math.sin(math.pi * t / 2)),
    "Neck": lambda t: q_axis(X, -0.03 * math.sin(math.pi * t / 2)),
})
wave = animation("Wave", 2.0, 1 / 12, {
    "LeftArm": lambda t: q_axis(Z, -DOWN),
    "RightArm": lambda t: q_axis(Z, -math.radians(55)),
    "RightForeArm": lambda t: q_axis(Z, -math.radians(35) + 0.5 * math.sin(2 * math.pi * t)),
})

nodes = [{"name": "Mannequin", "children": [1, FIRST_BONE]}, {"name": "MannequinMesh", "mesh": 0, "skin": 0}]
for i, b in enumerate(bones):
    node = {"name": b["name"], "translation": b["t"]}
    kids = [FIRST_BONE + k for k, c in enumerate(bones) if c["parent"] == i]
    if kids:
        node["children"] = kids
    nodes.append(node)

doc = {
    "asset": {"version": "2.0", "generator": "RM Engine sample (docs/samples/models/make_ragdoll_sample.py)"},
    "scene": 0,
    "scenes": [{"nodes": [0]}],
    "nodes": nodes,
    "skins": [{"name": "MannequinSkin", "joints": [FIRST_BONE + i for i in range(len(bones))], "skeleton": FIRST_BONE,
               "inverseBindMatrices": ibm_accessor}],
    "meshes": [{"name": "MannequinMesh", "primitives": primitives}],
    "materials": [
        {"name": "Body", "pbrMetallicRoughness": {"baseColorFactor": [0.32, 0.45, 0.62, 1], "metallicFactor": 0, "roughnessFactor": 0.7}},
        {"name": "Wood", "pbrMetallicRoughness": {"baseColorFactor": [0.86, 0.7, 0.5, 1], "metallicFactor": 0, "roughnessFactor": 0.6}},
    ],
    "animations": [idle, wave],
    "accessors": accessors,
    "bufferViews": views,
    "buffers": [{"byteLength": len(buf), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(buf)).decode()}],
}

os.makedirs(os.path.dirname(OUT), exist_ok=True)
with open(OUT, "w", encoding="utf-8", newline="\n") as f:
    json.dump(doc, f, indent=1)
    f.write("\n")
print("wrote", OUT, len(bones), "bones", len(buf), "bytes of buffer")
