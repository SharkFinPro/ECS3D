"""The rigged test character: 19 bones, a flat-shaded body and its clips."""
# +Y up, faces +Z, so its left is +X. 1.8 units tall with the soles at y = 0.
import math
import os

from glb import flat_faces
from glb_rig import multiply, rotate, world_transforms, write_rig

FPS = 30
ARM_REST = 35.0
ARM_DOWN = 6.0
LEG = 0.42
ANKLE_REST = 0.10
SKIN_RADIUS = 0.16
NEIGHBOR_WEIGHT = 0.45

SIDES = (("left_", 1.0), ("right_", -1.0))


def _rotation(axis, degrees):
    half = math.radians(degrees) / 2
    q = [0.0, 0.0, 0.0, math.cos(half)]
    q[axis] = math.sin(half)
    return tuple(q)


def rx(degrees):
    return _rotation(0, degrees)


def ry(degrees):
    return _rotation(1, degrees)


def rz(degrees):
    return _rotation(2, degrees)


def _skeleton():
    identity = (0.0, 0.0, 0.0, 1.0)
    bones = [("hips", None, (0.0, 0.94, 0.0), identity)]

    def add(name, parent, translation, rotation=identity):
        names = [bone[0] for bone in bones]
        bones.append((name, names.index(parent), translation, rotation))

    add("spine", "hips", (0.0, 0.10, 0.0))
    add("chest", "spine", (0.0, 0.16, 0.0))
    add("neck", "chest", (0.0, 0.28, 0.0))
    add("head", "neck", (0.0, 0.08, 0.0))
    for side, x in SIDES:
        add(side + "shoulder", "chest", (0.05 * x, 0.22, 0.0))
        add(side + "upper_arm", side + "shoulder", (0.13 * x, 0.0, 0.0), rz(ARM_REST * x))
        add(side + "forearm", side + "upper_arm", (0.0, -0.28, 0.0))
        add(side + "hand", side + "forearm", (0.0, -0.25, 0.0))
    for side, x in SIDES:
        add(side + "thigh", "hips", (0.10 * x, 0.0, 0.0))
        add(side + "shin", side + "thigh", (0.0, -LEG, 0.0))
        add(side + "foot", side + "shin", (0.0, -LEG, 0.0))
    return bones


BONES = _skeleton()

# Rings per part, as (y, half width, half depth, center x, center z) in the bone's space.
# The sided parts are the left ones; the right ones mirror center x.
PARTS = {
    "hips": [(-0.07, 0.125, 0.08, 0, 0), (0.02, 0.155, 0.10, 0, 0), (0.12, 0.128, 0.083, 0, 0)],
    "spine": [(-0.02, 0.122, 0.078, 0, 0), (0.18, 0.137, 0.087, 0, 0)],
    "chest": [(-0.02, 0.14, 0.09, 0, 0), (0.17, 0.18, 0.11, 0, 0.005), (0.29, 0.15, 0.075, 0, 0)],
    "neck": [(-0.03, 0.052, 0.052, 0, 0), (0.11, 0.046, 0.048, 0, 0)],
    "head": [(-0.01, 0.062, 0.072, 0, 0.012), (0.08, 0.095, 0.11, 0, 0.008), (0.24, 0.08, 0.09, 0, 0)],
    "shoulder": [(-0.06, 0.06, 0.055, 0.08, 0), (0.045, 0.085, 0.065, 0.075, 0)],
    "upper_arm": [(0.035, 0.05, 0.052, 0, 0), (-0.08, 0.052, 0.054, 0, 0), (-0.31, 0.036, 0.038, 0, 0)],
    "forearm": [(0.028, 0.038, 0.04, 0, 0), (-0.07, 0.044, 0.046, 0, 0), (-0.275, 0.026, 0.031, 0, 0)],
    "hand": [(0.025, 0.024, 0.032, 0, 0), (-0.07, 0.027, 0.048, 0, 0), (-0.16, 0.016, 0.032, 0, 0)],
    "thigh": [(0.045, 0.072, 0.078, 0, 0), (-0.10, 0.08, 0.084, 0, 0), (-0.45, 0.05, 0.055, 0, 0)],
    "shin": [(0.03, 0.05, 0.053, 0, 0), (-0.11, 0.057, 0.062, 0, -0.008), (-0.445, 0.034, 0.038, 0, 0)],
    "foot": [(0.035, 0.04, 0.046, 0, 0), (-0.045, 0.05, 0.085, 0, 0.035), (-0.10, 0.056, 0.12, 0, 0.055)],
}
# Wide enough around the hips to enclose the thighs' tops.
COAT = [(0.12, 0.158, 0.112, 0, 0), (-0.08, 0.20, 0.122, 0, 0), (-0.33, 0.24, 0.15, 0, 0)]


def _ring(y, half_x, half_z, center_x, center_z):
    return [(center_x + sx * half_x, y, center_z + sz * half_z)
            for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))]


def _loft(rings, mirror=1.0):
    """Closed, flat-shaded loft through rectangular cross-sections."""
    loops = [_ring(y, hx, hz, cx * mirror, cz) for y, hx, hz, cx, cz in rings]
    faces = [loops[0], loops[-1]]
    for lo, hi in zip(loops, loops[1:]):
        faces.extend([lo[k], lo[(k + 1) % 4], hi[(k + 1) % 4], hi[k]] for k in range(4))
    return flat_faces(faces)


def _parts():
    meshes = {}
    for i, bone in enumerate(BONES):
        side, x = next((s for s in SIDES if bone[0].startswith(s[0])), ("", 1.0))
        meshes[i] = [_loft(PARTS[bone[0][len(side):]], x)]
    return meshes


def _influences(bone, position):
    """Return the strongest neighbor of a vertex and its weight, or None away from every joint."""
    joints = [(child, BONES[child][2]) for child in range(len(BONES)) if BONES[child][1] == bone]
    if BONES[bone][1] is not None:
        joints.append((BONES[bone][1], (0.0, 0.0, 0.0)))
    distance, neighbor = min((math.dist(position, origin), other) for other, origin in joints)
    if distance >= SKIN_RADIUS:
        return None
    return neighbor, NEIGHBOR_WEIGHT * (1 - distance / SKIN_RADIUS)


def _skinned_body():
    """Merge the rest-posed parts into one mesh, blending each vertex toward a nearby joint's bone."""
    # A neighbor never gets more than 0.45, so a vertex's strongest bone is always its part's bone:
    # splitting the mesh by strongest bone gives back the rigid parts exactly.
    positions, normals, uvs, indices, joints, weights, owners = [], [], [], [], [], [], []
    rest = world_transforms(BONES)
    for bone, (mesh,) in _parts().items():
        rotation, origin = rest[bone]
        base = len(positions)
        for p, n, uv in zip(*mesh[:3]):
            turned = rotate(rotation, p)
            positions.append(tuple(turned[k] + origin[k] for k in range(3)))
            normals.append(rotate(rotation, n))
            uvs.append(uv)
            neighbor, share = _influences(bone, p) or (0, 0.0)
            own = round(1 - share, 6)
            joints.append((bone, neighbor if own < 1 else 0, 0, 0))
            weights.append((own, 1 - own, 0.0, 0.0))
            owners.append(bone)
        indices.extend(base + i for i in mesh[3])
    _check_split(indices, joints, weights, owners)
    return "mannequin", (positions, normals, uvs, indices), joints, weights


def _check_split(indices, joints, weights, owners):
    strongest = [j[max(range(4), key=w.__getitem__)] for j, w in zip(joints, weights)]
    if strongest != owners:
        raise ValueError("a vertex's strongest bone is not its part's bone")
    if any(len({strongest[i] for i in indices[t:t + 3]}) != 1 for t in range(0, len(indices), 3)):
        raise ValueError("a triangle spans two parts")


def _smooth(x):
    x = min(max(x, 0.0), 1.0)
    return x * x * (3 - 2 * x)


def _arm(pose, side, x, swing, elbow, out=ARM_DOWN):
    pose[(side + "upper_arm", "rotation")] = multiply(rx(swing), rz(out * x))
    pose[(side + "forearm", "rotation")] = rx(-elbow)


def _standing():
    pose = {}
    for side, x in SIDES:
        _arm(pose, side, x, 0.0, 0.0)
    return pose


def _leg(pose, side, thigh, knee, foot):
    pose[(side + "thigh", "rotation")] = rx(thigh)
    pose[(side + "shin", "rotation")] = rx(knee)
    pose[(side + "foot", "rotation")] = rx(foot)
    return LEG * math.cos(math.radians(thigh)) + LEG * math.cos(math.radians(thigh + knee))


def _hips_at(pose, height):
    pose[("hips", "translation")] = (0.0, height, 0.0)


# Angles in degrees, the flight height in units.
WALK = {"swing": 26, "bias": -2, "knee": 55, "knee_base": 6, "arm": 22, "elbow": 14, "elbow_swing": 10,
        "lean": 3, "hip_twist": 5, "chest_twist": 5, "flight": 0.0}
RUN = {"swing": 42, "bias": -10, "knee": 95, "knee_base": 24, "arm": 42, "elbow": 85, "elbow_swing": 15,
       "lean": 14, "hip_twist": 7, "chest_twist": 9, "flight": 0.07}


def _gait_legs(pose, p, gait):
    reach = []
    for i, (side, _) in enumerate(SIDES):
        phase = (p + 0.5 * i) % 1.0
        swinging = math.sin(2 * math.pi * (phase - 0.5)) ** 2 if phase > 0.5 else 0.0
        thigh = gait["bias"] - gait["swing"] * math.cos(2 * math.pi * phase)
        knee = gait["knee_base"] + gait["knee"] * swinging
        # Level through stance; the toes trail early in the swing and are level again before touching down.
        droop = math.sin(2 * math.pi * (phase - 0.5)) ** 2 if 0.5 < phase < 0.75 else 0.0
        foot = -(thigh + knee) * (1 - 0.6 * droop)
        reach.append(_leg(pose, side, thigh, knee, foot))
    height = ANKLE_REST + max(reach)
    q = (2 * p) % 1.0
    if q > 0.7:
        height += gait["flight"] * math.sin(math.pi * (q - 0.7) / 0.3)
    _hips_at(pose, height)


def gait_pose(p, gait):
    """One pose of a walk or run at phase p, which starts with the left foot touching down."""
    pose = {}
    _gait_legs(pose, p, gait)
    wave = math.cos(2 * math.pi * p)
    for side, x in SIDES:
        # Arms swing against the legs on their side.
        _arm(pose, side, x, gait["arm"] * wave * x, gait["elbow"] - gait["elbow_swing"] * wave * x)
    hips = -gait["hip_twist"] * wave
    pose[("hips", "rotation")] = ry(hips)
    pose[("spine", "rotation")] = rx(gait["lean"])
    pose[("chest", "rotation")] = ry(gait["chest_twist"] * wave - hips)
    pose[("neck", "rotation")] = rx(-0.6 * gait["lean"])
    return pose


def idle_pose(p):
    """One slow breath."""
    breath = (1 - math.cos(2 * math.pi * p)) / 2
    pose = _standing()
    pose[("spine", "rotation")] = rx(-1.0 * breath)
    pose[("chest", "rotation")] = rx(-1.5 * breath)
    pose[("neck", "rotation")] = rx(2.0 * breath)
    for i, (side, _) in enumerate(SIDES):
        shoulder = BONES[[bone[0] for bone in BONES].index(side + "shoulder")]
        pose[(shoulder[0], "translation")] = (shoulder[2][0], shoulder[2][1] + 0.006 * breath, shoulder[2][2])
    return pose


def wave_pose(t):
    """The right arm rises to the side, waves twice and comes down, in 1.5 seconds."""
    raised = _smooth(t / 0.3) * _smooth((1.5 - t) / 0.3)
    u = min(max((t - 0.3) / 0.9, 0.0), 1.0)
    pose = _standing()
    _arm(pose, "right_", -1.0, 0.0, 0.0, out=ARM_DOWN + (150 - ARM_DOWN) * raised)
    pose[("right_forearm", "rotation")] = rz(-20 * raised + 32 * math.sin(4 * math.pi * u))
    return pose


def _track(frame, keys):
    """Ease between (frame, value) keys."""
    for (f0, v0), (f1, v1) in zip(keys, keys[1:]):
        if frame <= f1:
            return v0 + (v1 - v0) * _smooth((frame - f0) / (f1 - f0))
    return keys[-1][1]


def jump_pose(frame):
    """Crouch, push off (frame 9), fly (13 to 27), land in a crouch and stand."""
    air = min(max((frame - 13) / 14, 0.0), 1.0)
    if frame <= 9:
        crouch = 50 * _smooth(frame / 9)
    elif frame <= 13:
        # Accelerating out of the crouch carries into the flight.
        crouch = 50 * (1 - ((frame - 9) / 4) ** 2)
    elif frame <= 27:
        crouch = 0.0
    else:
        crouch = _track(frame, [(27, 0), (30, 42), (36, 0)])
    tuck = 28 * math.sin(math.pi * air) ** 2
    pose = {}
    reach = [_leg(pose, side, -crouch - tuck, 2 * (crouch + tuck), -crouch - tuck) for side, _ in SIDES]
    _hips_at(pose, ANKLE_REST + (max(reach) if air in (0.0, 1.0) else 2 * LEG) + 0.35 * 4 * air * (1 - air))
    arm = _track(frame, [(0, 0), (9, 40), (17, -95), (27, -40), (30, -20), (36, 0)])
    elbow = _track(frame, [(0, 0), (9, 20), (17, 25), (30, 30), (36, 0)])
    for side, x in SIDES:
        _arm(pose, side, x, arm, elbow)
    pose[("spine", "rotation")] = rx(0.45 * crouch)
    pose[("neck", "rotation")] = rx(-0.3 * crouch)
    return pose


def _clip(name, frames, pose_at):
    """Sample pose_at(frame) at every frame from 0 to frames inclusive."""
    poses = [pose_at(i) for i in range(frames + 1)]
    times = [i / FPS for i in range(frames + 1)]
    return name, times, {key: [pose[key] for pose in poses] for key in poses[0]}


def _clips():
    # Looping clips take the phase modulo the length, so the last key repeats the first.
    return [
        _clip("idle", 60, lambda i: idle_pose((i % 60) / 60)),
        _clip("walk", 30, lambda i: gait_pose((i % 30) / 30, WALK)),
        _clip("run", 21, lambda i: gait_pose((i % 21) / 21, RUN)),
        _clip("wave", 45, lambda i: wave_pose(i / FPS)),
    ]


def _check_closed(clip):
    name, _, channels = clip
    for (bone, path), values in channels.items():
        if max(abs(a - b) for a, b in zip(values[0], values[-1])) > 1e-6:
            raise ValueError("clip %s: %s %s does not end where it starts" % (name, bone, path))


def _ankles(clip, key):
    """Return the left and right ankle positions at a key."""
    pose = world_transforms(BONES, {channel: values[key] for channel, values in clip[2].items()})
    names = [bone[0] for bone in BONES]
    return [pose[names.index(side + "foot")][1] for side, _ in SIDES]


def _check_grounded(clip):
    for key in range(len(clip[1])):
        if any(ankle[1] < ANKLE_REST - 0.001 for ankle in _ankles(clip, key)):
            raise ValueError("clip %s: an ankle sinks below its rest height at key %d" % (clip[0], key))


def _check_left_leads(clip):
    left, right = _ankles(clip, 0)
    if abs(left[1] - ANKLE_REST) > 0.001 or left[2] <= right[2] or right[1] < left[1]:
        raise ValueError("clip %s does not start with the left foot touching down" % clip[0])


def write_models(folder):
    """Write the five rigged .glb files into folder."""
    idle, walk, run, wave = _clips()
    jump = _clip("jump", 36, jump_pose)
    for clip in (idle, walk, run, wave, jump):
        _check_closed(clip)
    for clip in (walk, run):
        _check_grounded(clip)
        _check_left_leads(clip)

    parts = _parts()
    coat = dict(parts)
    coat[0] = parts[0] + [_loft(COAT)]
    files = {
        "mannequin": {"meshes": parts, "clips": (idle, walk, run, wave)},
        "mannequin_coat": {"meshes": coat},
        "mannequin_skinned": {"clips": (walk,), "skin": _skinned_body()},
        "mannequin_parts": {"meshes": parts},
        "mannequin_clips": {"clips": (jump,)},
    }
    for name, content in files.items():
        write_rig(os.path.join(folder, name + ".glb"), BONES, **content)
