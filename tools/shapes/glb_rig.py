"""glTF 2.0 binary writer for rigged, triangle-only models: bones, meshes, clips and one skin."""
# Plain data in:
#   bones     (name, parent index or None, rest translation, rest rotation as xyzw), parents first
#   meshes    {bone index: [(positions, normals, uvs, indices), ...]} in the bone's own space
#   clips     (name, key times, {(bone name, "rotation" or "translation"): one value per time})
#   skin      (node name, (positions, normals, uvs, indices) in model space, joints, weights)
import math
import struct

from glb import clean, container, pad, validate

_FLOAT = 5126
_UINT8 = 5121
_UINT16 = 5123
_ARRAY_BUFFER = 34962
_ELEMENT_ARRAY_BUFFER = 34963
_FORMATS = {_FLOAT: "f", _UINT8: "B", _UINT16: "H"}
_WIDTHS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
_TOLERANCE = 1e-5


def multiply(a, b):
    """Hamilton product of two xyzw quaternions: rotate by b, then by a."""
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz)


def rotate(q, v):
    """Rotate a vector by a unit xyzw quaternion."""
    turned = multiply(multiply(q, (v[0], v[1], v[2], 0.0)), (-q[0], -q[1], -q[2], q[3]))
    return turned[:3]


def world_transforms(bones, pose=None):
    """Return each bone's model-space (rotation, position), at rest or with a pose's values."""
    pose = pose or {}
    out = []
    for name, parent, translation, rotation in bones:
        local_r = pose.get((name, "rotation"), rotation)
        local_t = pose.get((name, "translation"), translation)
        if parent is None:
            out.append((local_r, tuple(local_t)))
            continue
        parent_r, parent_t = out[parent]
        offset = rotate(parent_r, local_t)
        out.append((multiply(parent_r, local_r), tuple(parent_t[k] + offset[k] for k in range(3))))
    return out


def _check_unit(q):
    if abs(math.sqrt(sum(c * c for c in q)) - 1.0) > _TOLERANCE:
        raise ValueError("quaternion %s is not of unit length" % (q,))


def _check_bones(bones):
    for i, (name, parent, _, rotation) in enumerate(bones):
        if (parent is None) != (i == 0) or (parent is not None and not 0 <= parent < i):
            raise ValueError("bone %s needs a parent listed before it; only the first is the root" % name)
        _check_unit(rotation)


def _check_rotations(clip, bone, values):
    for q in values:
        _check_unit(q)
    for a, b in zip(values, values[1:]):
        if sum(x * y for x, y in zip(a, b)) < 0:
            raise ValueError("clip %s: %s flips to the opposite quaternion" % (clip, bone))


def _check_clip(bones, name, times, channels):
    known = {(bone[0], path) for bone in bones for path in ("rotation", "translation")}
    if set(channels) - known:
        raise ValueError("clip %s animates unknown channels %s" % (name, sorted(set(channels) - known)))
    if any(b <= a for a, b in zip(times, times[1:])):
        raise ValueError("clip %s: key times must increase" % name)
    for (bone, path), values in channels.items():
        if len(values) != len(times):
            raise ValueError("clip %s: %s %s needs one value per time" % (name, bone, path))
        if path == "rotation":
            _check_rotations(name, bone, values)


class _Buffer:
    """The binary chunk and the accessors and buffer views that describe it."""

    def __init__(self):
        self.data = b""
        self.views = []
        self.accessors = []

    def add(self, rows, component, kind, target=None, bounds=False):
        """Append one tightly packed accessor in its own view and return its index."""
        values = [c for row in rows for c in row]
        raw = struct.pack("<%d%s" % (len(values), _FORMATS[component]), *values)
        view = {"buffer": 0, "byteOffset": len(self.data), "byteLength": len(raw)}
        if target:
            view["target"] = target
        self.views.append(view)
        self.data += pad(raw, b"\0")
        accessor = {"bufferView": len(self.views) - 1, "componentType": component, "count": len(rows),
                    "type": kind}
        if bounds:
            accessor["min"] = [min(row[k] for row in rows) for k in range(_WIDTHS[kind])]
            accessor["max"] = [max(row[k] for row in rows) for k in range(_WIDTHS[kind])]
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def _cleaned(rows):
    return [tuple(clean(c) for c in row) for row in rows]


def _primitive(buffer, mesh):
    positions, normals, uvs, indices = mesh
    validate(positions, normals, uvs, indices)
    attributes = {
        "POSITION": buffer.add(_cleaned(positions), _FLOAT, "VEC3", _ARRAY_BUFFER, bounds=True),
        "NORMAL": buffer.add(_cleaned(normals), _FLOAT, "VEC3", _ARRAY_BUFFER),
        "TEXCOORD_0": buffer.add(_cleaned(uvs), _FLOAT, "VEC2", _ARRAY_BUFFER),
    }
    index_rows = [(i,) for i in indices]
    return {"attributes": attributes,
            "indices": buffer.add(index_rows, _UINT16, "SCALAR", _ELEMENT_ARRAY_BUFFER)}


def _bone_nodes(buffer, bones, meshes):
    nodes, gltf_meshes = [], []
    for i, (name, _, translation, rotation) in enumerate(bones):
        node = {"name": name, "translation": [clean(c) for c in translation],
                "rotation": [clean(c) for c in rotation]}
        children = [j for j, bone in enumerate(bones) if bone[1] == i]
        if children:
            node["children"] = children
        if meshes.get(i):
            node["mesh"] = len(gltf_meshes)
            gltf_meshes.append({"name": name, "primitives": [_primitive(buffer, m) for m in meshes[i]]})
        nodes.append(node)
    return nodes, gltf_meshes


def _inverse_bind(rotation, position):
    """Column-major inverse of a rigid transform."""
    inverse = (-rotation[0], -rotation[1], -rotation[2], rotation[3])
    columns = [rotate(inverse, axis) for axis in ((1, 0, 0), (0, 1, 0), (0, 0, 1))]
    columns.append(rotate(inverse, [-c for c in position]))
    matrix = []
    for i, column in enumerate(columns):
        matrix.extend(clean(c) for c in column)
        matrix.append(1.0 if i == 3 else 0.0)
    return tuple(matrix)


def _skinned_primitive(buffer, mesh, joints, weights):
    weights = _cleaned(weights)
    if len(joints) != len(mesh[0]) or len(weights) != len(mesh[0]):
        raise ValueError("every vertex needs joints and weights")
    if any(abs(sum(w) - 1.0) > 1e-6 for w in weights):
        raise ValueError("weights must sum to 1")
    primitive = _primitive(buffer, mesh)
    primitive["attributes"]["JOINTS_0"] = buffer.add(joints, _UINT8, "VEC4", _ARRAY_BUFFER)
    primitive["attributes"]["WEIGHTS_0"] = buffer.add(weights, _FLOAT, "VEC4", _ARRAY_BUFFER)
    return primitive


def _channel_keys(times, values, rest):
    """Return the times and values to write, or None for a channel that stays at rest."""
    # A constant channel that differs from rest still needs keys, but only at both ends.
    if all(max(abs(a - b) for a, b in zip(v, rest)) <= 1e-6 for v in values):
        return None
    if all(v == values[0] for v in values):
        return (times[0], times[-1]), (values[0], values[0])
    return times, values


def _animation(buffer, bones, clip):
    name, times, channels = clip
    _check_clip(bones, name, times, channels)
    times = tuple(clean(t) for t in times)
    inputs = {}
    samplers, targets = [], []
    for node, (bone, _, translation, rotation) in enumerate(bones):
        for path, rest in (("rotation", rotation), ("translation", translation)):
            if (bone, path) not in channels:
                continue
            keys = _channel_keys(times, _cleaned(channels[(bone, path)]), _cleaned([rest])[0])
            if keys is None:
                continue
            key_times, values = keys
            if key_times not in inputs:
                inputs[key_times] = buffer.add([(t,) for t in key_times], _FLOAT, "SCALAR", bounds=True)
            output = buffer.add(values, _FLOAT, "VEC4" if path == "rotation" else "VEC3")
            targets.append({"sampler": len(samplers), "target": {"node": node, "path": path}})
            samplers.append({"input": inputs[key_times], "interpolation": "LINEAR", "output": output})
    return {"name": name, "channels": targets, "samplers": samplers}


def _add_skin(buffer, bones, document, skin):
    name, mesh, joints, weights = skin
    matrices = [_inverse_bind(*transform) for transform in world_transforms(bones)]
    primitive = _skinned_primitive(buffer, mesh, joints, weights)
    document["nodes"].append({"name": name, "mesh": len(document["meshes"]), "skin": 0})
    document["meshes"].append({"name": name, "primitives": [primitive]})
    document["scenes"][0]["nodes"].append(len(document["nodes"]) - 1)
    document["skins"] = [{"joints": list(range(len(bones))), "skeleton": 0,
                          "inverseBindMatrices": buffer.add(matrices, _FLOAT, "MAT4")}]


def write_rig(path, bones, meshes=None, clips=(), skin=None):
    """Write bones, their meshes, animation clips and an optional skinned mesh as one .glb."""
    _check_bones(bones)
    buffer = _Buffer()
    nodes, gltf_meshes = _bone_nodes(buffer, bones, meshes or {})
    document = {
        "asset": {"generator": "ECS3D tools/shapes", "version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": nodes,
        "meshes": gltf_meshes,
    }
    if skin:
        _add_skin(buffer, bones, document, skin)
    # glTF forbids empty arrays.
    if not document["meshes"]:
        del document["meshes"]
    if clips:
        document["animations"] = [_animation(buffer, bones, clip) for clip in clips]
    document["accessors"] = buffer.accessors
    document["bufferViews"] = buffer.views
    document["buffers"] = [{"byteLength": len(buffer.data)}]

    with open(path, "wb") as f:
        f.write(container(document, buffer.data))
