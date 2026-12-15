#!/usr/bin/env python3
import argparse
import json
import struct
import sys

import numpy as np
from scipy.spatial import cKDTree

COMPONENT_DTYPE = {
    5120: np.int8,
    5121: np.uint8,
    5122: np.int16,
    5123: np.uint16,
    5125: np.uint32,
    5126: np.float32,
}
TYPE_COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def read_glb(path):
    blob = open(path, "rb").read()
    magic, version, _ = struct.unpack_from("<III", blob, 0)
    if magic != 0x46546C67:
        raise ValueError(f"{path} is not a GLB")
    if version != 2:
        raise ValueError(f"{path} is glTF version {version}, expected 2")
    json_len, _ = struct.unpack_from("<II", blob, 12)
    gltf = json.loads(blob[20 : 20 + json_len])
    bin_off = 20 + json_len
    bin_len, _ = struct.unpack_from("<II", blob, bin_off)
    return gltf, blob[bin_off + 8 : bin_off + 8 + bin_len]


def read_accessor(gltf, buf, index):
    a = gltf["accessors"][index]
    view = gltf["bufferViews"][a["bufferView"]]
    offset = view.get("byteOffset", 0) + a.get("byteOffset", 0)
    ncomp = TYPE_COMPONENTS[a["type"]]
    dtype = COMPONENT_DTYPE[a["componentType"]]
    stride = view.get("byteStride")
    if stride and stride != ncomp * np.dtype(dtype).itemsize:
        rows = [
            np.frombuffer(buf, dtype=dtype, count=ncomp, offset=offset + i * stride)
            for i in range(a["count"])
        ]
        return np.stack(rows)
    return np.frombuffer(buf, dtype=dtype, count=a["count"] * ncomp, offset=offset).reshape(
        a["count"], ncomp
    )


def find_primitive(gltf):
    for node_index, node in enumerate(gltf["nodes"]):
        if "mesh" in node and "skin" in node:
            mesh = gltf["meshes"][node["mesh"]]
            return node_index, mesh["primitives"][0]
    raise ValueError("no skinned mesh node found")


class BufferBuilder:
    def __init__(self):
        self.chunks = []
        self.length = 0
        self.views = []
        self.accessors = []

    def _align(self):
        pad = (4 - self.length % 4) % 4
        if pad:
            self.chunks.append(b"\0" * pad)
            self.length += pad

    def add(self, array, component_type, type_name, target=None, extras=None):
        self._align()
        data = np.ascontiguousarray(array, dtype=COMPONENT_DTYPE[component_type]).tobytes()
        view = {"buffer": 0, "byteOffset": self.length, "byteLength": len(data)}
        if target is not None:
            view["target"] = target
        self.chunks.append(data)
        self.length += len(data)
        self.views.append(view)
        accessor = {
            "bufferView": len(self.views) - 1,
            "componentType": component_type,
            "count": len(array),
            "type": type_name,
        }
        if extras:
            accessor.update(extras)
        self.accessors.append(accessor)
        return len(self.accessors) - 1

    def data(self):
        self._align()
        return b"".join(self.chunks)


def build(solid_path, rig_path, out_path):
    solid_gltf, solid_bin = read_glb(solid_path)
    rig_gltf, rig_bin = read_glb(rig_path)

    _, solid_prim = find_primitive(solid_gltf)
    _, rig_prim = find_primitive(rig_gltf)

    positions = read_accessor(solid_gltf, solid_bin, solid_prim["attributes"]["POSITION"]).astype(
        np.float32
    )
    normals = read_accessor(solid_gltf, solid_bin, solid_prim["attributes"]["NORMAL"]).astype(
        np.float32
    )
    if "TEXCOORD_0" in solid_prim["attributes"]:
        uvs = read_accessor(
            solid_gltf, solid_bin, solid_prim["attributes"]["TEXCOORD_0"]
        ).astype(np.float32)
    else:
        uvs = np.zeros((len(positions), 2), np.float32)
    indices = read_accessor(solid_gltf, solid_bin, solid_prim["indices"]).astype(np.uint32).ravel()

    cage_pos = read_accessor(rig_gltf, rig_bin, rig_prim["attributes"]["POSITION"]).astype(
        np.float64
    )
    cage_joints = read_accessor(rig_gltf, rig_bin, rig_prim["attributes"]["JOINTS_0"])
    cage_weights = read_accessor(rig_gltf, rig_bin, rig_prim["attributes"]["WEIGHTS_0"]).astype(
        np.float64
    )

    distance, nearest = cKDTree(cage_pos).query(positions.astype(np.float64))
    if distance.max() > 1e-3:
        raise ValueError(
            f"bind poses disagree: max transfer distance {distance.max():.6f} m"
        )

    joints = cage_joints[nearest].astype(np.uint8)
    weights = cage_weights[nearest]
    totals = weights.sum(axis=1, keepdims=True)
    if (totals <= 0).any():
        raise ValueError("transferred a vertex with zero total weight")
    weights = (weights / totals).astype(np.float32)

    rig_skin = rig_gltf["skins"][0]
    joint_nodes = rig_skin["joints"]
    if len(joint_nodes) > 65:
        raise ValueError(f"skeleton has {len(joint_nodes)} joints, palette holds 65")
    if int(joints.max()) >= len(joint_nodes):
        raise ValueError("joint index out of range after transfer")
    ibm = read_accessor(rig_gltf, rig_bin, rig_skin["inverseBindMatrices"]).astype(np.float32)

    remap = {node: i for i, node in enumerate(joint_nodes)}
    mesh_node_index = len(joint_nodes)
    armature_index = mesh_node_index + 1

    nodes = []
    for node_index in joint_nodes:
        src = rig_gltf["nodes"][node_index]
        node = {"name": src.get("name", f"joint_{node_index}")}
        for key in ("translation", "rotation", "scale"):
            if key in src:
                node[key] = src[key]
        children = [remap[c] for c in src.get("children", []) if c in remap]
        if children:
            node["children"] = children
        nodes.append(node)

    parent_of = {}
    for node_index in joint_nodes:
        for child in rig_gltf["nodes"][node_index].get("children", []):
            if child in remap:
                parent_of[child] = node_index
    root_joints = [remap[n] for n in joint_nodes if n not in parent_of]

    nodes.append({"name": "Ch36", "mesh": 0, "skin": 0})

    armature_src = next(n for n in rig_gltf["nodes"] if n.get("name") == "Armature")
    armature = {"name": "Armature", "children": [mesh_node_index] + root_joints}
    for key in ("translation", "rotation", "scale"):
        if key in armature_src:
            armature[key] = armature_src[key]
    nodes.append(armature)

    buf = BufferBuilder()
    a_pos = buf.add(
        positions,
        5126,
        "VEC3",
        target=34962,
        extras={
            "min": positions.min(axis=0).tolist(),
            "max": positions.max(axis=0).tolist(),
        },
    )
    a_nrm = buf.add(normals, 5126, "VEC3", target=34962)
    a_uv = buf.add(uvs, 5126, "VEC2", target=34962)
    a_jnt = buf.add(joints, 5121, "VEC4", target=34962)
    a_wgt = buf.add(weights, 5126, "VEC4", target=34962)
    a_idx = buf.add(indices.reshape(-1, 1), 5125, "SCALAR", target=34963)
    a_ibm = buf.add(ibm.reshape(-1, 16), 5126, "MAT4")

    binary = buf.data()
    gltf = {
        "asset": {"version": "2.0", "generator": "delve/tools/make_character_glb.py"},
        "scene": 0,
        "scenes": [{"name": "Scene", "nodes": [armature_index]}],
        "nodes": nodes,
        "meshes": [
            {
                "name": "Ch36",
                "primitives": [
                    {
                        "attributes": {
                            "POSITION": a_pos,
                            "NORMAL": a_nrm,
                            "TEXCOORD_0": a_uv,
                            "JOINTS_0": a_jnt,
                            "WEIGHTS_0": a_wgt,
                        },
                        "indices": a_idx,
                        "mode": 4,
                    }
                ],
            }
        ],
        "skins": [{"name": "Armature", "joints": list(range(len(joint_nodes))), "inverseBindMatrices": a_ibm}],
        "accessors": buf.accessors,
        "bufferViews": buf.views,
        "buffers": [{"byteLength": len(binary)}],
    }

    json_bytes = json.dumps(gltf, separators=(",", ":")).encode()
    json_bytes += b" " * ((4 - len(json_bytes) % 4) % 4)
    total = 12 + 8 + len(json_bytes) + 8 + len(binary)
    with open(out_path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total))
        f.write(struct.pack("<II", len(json_bytes), 0x4E4F534A))
        f.write(json_bytes)
        f.write(struct.pack("<II", len(binary), 0x004E4942))
        f.write(binary)

    print(f"wrote {out_path}")
    print(f"  {len(positions)} vertices, {len(indices) // 3} triangles, {len(joint_nodes)} joints")
    print(f"  max weight transfer distance {distance.max() * 1000:.4f} mm")
    print(f"  file size {total / 1024:.0f} KiB")


DESCRIPTION = """\
Retarget a solid body mesh onto the skeleton of a rigged reference sharing the
same bind pose, transferring skin weights by nearest neighbour.

The shipped Wireframe_Character export is a cage of ~24 micron struts that
rasterizes to stray pixels at game scale. The solid version of the same body
carries a 703-bone Rigify skeleton that cannot drive the 65-bone Mixamo clips.
Recover it with:

    git show 555d65e:assets/meshes/character.glb > /tmp/solid_character.glb
"""


def main():
    ap = argparse.ArgumentParser(
        description=DESCRIPTION, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    ap.add_argument("--solid", required=True, help="GLB holding the solid body mesh")
    ap.add_argument("--rig", required=True, help="GLB holding the skeleton and skin weights")
    ap.add_argument("--out", required=True, help="destination GLB")
    args = ap.parse_args()
    try:
        build(args.solid, args.rig, args.out)
    except (ValueError, OSError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
