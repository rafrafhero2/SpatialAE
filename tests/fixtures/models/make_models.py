"""Writes the small model files the textured view is tested with.

Every file is generated here (no third-party assets):
  box.obj/.mtl   a red box, 2 x 1 x 1
  textured.glb   a box, 1 x 2 x 1, with an embedded colour texture (PBR)
  metal.gltf     a metallic box, buffers inline (PBR, no texture)
  box.fbx        a box, ASCII FBX 7.4
  broken.glb     a truncated file: must fail and fall back to its box

Run: python make_models.py   (writes next to this script)
"""
import base64
import json
import pathlib
import struct
import zlib

HERE = pathlib.Path(__file__).resolve().parent

# face normal, then its four corners (counter-clockwise from outside)
FACES = [
    ((0, 0, 1), [(-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)]),
    ((0, 0, -1), [(1, -1, -1), (-1, -1, -1), (-1, 1, -1), (1, 1, -1)]),
    ((1, 0, 0), [(1, -1, 1), (1, -1, -1), (1, 1, -1), (1, 1, 1)]),
    ((-1, 0, 0), [(-1, -1, -1), (-1, -1, 1), (-1, 1, 1), (-1, 1, -1)]),
    ((0, 1, 0), [(-1, 1, 1), (1, 1, 1), (1, 1, -1), (-1, 1, -1)]),
    ((0, -1, 0), [(-1, -1, -1), (1, -1, -1), (1, -1, 1), (-1, -1, 1)]),
]
UVS = [(0, 1), (1, 1), (1, 0), (0, 0)]


def png(width, height, pixel):
    raw = b"".join(b"\0" + b"".join(bytes(pixel(x, y)) for x in range(width)) for y in range(height))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def gltf_box(half, material, image=None):
    pos, nrm, uvs, idx = b"", b"", b"", b""
    for f, (n, corners) in enumerate(FACES):
        for c, uv in zip(corners, UVS):
            pos += struct.pack("<3f", *(a * b for a, b in zip(c, half)))
            nrm += struct.pack("<3f", *n)
            uvs += struct.pack("<2f", *uv)
        idx += struct.pack("<6H", *(f * 4 + i for i in (0, 1, 2, 0, 2, 3)))
    parts = [pos, nrm, uvs, idx] + ([image] if image else [])
    blob, views = b"", []
    for p in parts:
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(p)})
        blob += p + b"\0" * (-len(p) % 4)
    doc = {
        "asset": {"version": "2.0", "generator": "SpatialAe test fixture"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": "Box"}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                                    "indices": 3, "material": 0}]}],
        "materials": [material],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 24, "type": "VEC3",
             "min": [-h for h in half], "max": list(half)},
            {"bufferView": 1, "componentType": 5126, "count": 24, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": 24, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": 36, "type": "SCALAR"}],
        "bufferViews": views, "buffers": [{"byteLength": len(blob)}],
    }
    if image:
        doc["images"] = [{"bufferView": 4, "mimeType": "image/png"}]
        doc["textures"] = [{"source": 0}]
    return doc, blob


def write_glb(path, doc, blob):
    j = json.dumps(doc, separators=(",", ":")).encode()
    j += b" " * (-len(j) % 4)
    body = struct.pack("<II", len(j), 0x4E4F534A) + j + struct.pack("<II", len(blob), 0x004E4942) + blob
    data = struct.pack("<III", 0x46546C67, 2, 12 + len(body)) + body
    path.write_bytes(data)
    return data


def write_obj():
    v, vt, vn, f = [], [f"vt {u} {1 - w}" for u, w in UVS], [], []
    for i, (n, corners) in enumerate(FACES):
        vn.append("vn %d %d %d" % n)
        v += ["v %g %g %g" % (c[0], c[1] * 0.5, c[2] * 0.5) for c in corners]
        f.append("f " + " ".join(f"{i * 4 + k + 1}/{k + 1}/{i + 1}" for k in range(4)))
    (HERE / "box.obj").write_text("\n".join(["mtllib box.mtl", "o Box"] + v + vt + vn + ["usemtl Red"] + f) + "\n")
    (HERE / "box.mtl").write_text("newmtl Red\nKd 0.8 0.1 0.08\nKs 0.2 0.2 0.2\nNs 60\n")


def write_fbx():
    verts, poly = [], []
    for i, (_, corners) in enumerate(FACES):
        for c in corners:
            verts += [c[0] * 50, c[1] * 50, c[2] * 50]
        poly += [i * 4, i * 4 + 1, i * 4 + 2, -(i * 4 + 3) - 1]
    j = lambda a: ",".join(str(x) for x in a)
    (HERE / "box.fbx").write_text(f"""; FBX 7.4.0 project file
FBXHeaderExtension:  {{
	FBXHeaderVersion: 1003
	FBXVersion: 7400
}}
GlobalSettings:  {{
	Version: 1000
	Properties70:  {{
		P: "UpAxis", "int", "Integer", "",1
		P: "UpAxisSign", "int", "Integer", "",1
		P: "FrontAxis", "int", "Integer", "",2
		P: "FrontAxisSign", "int", "Integer", "",1
		P: "CoordAxis", "int", "Integer", "",0
		P: "CoordAxisSign", "int", "Integer", "",1
		P: "UnitScaleFactor", "double", "Number", "",1
	}}
}}
Objects:  {{
	Geometry: 1000, "Geometry::Box", "Mesh" {{
		Vertices: *{len(verts)} {{
			a: {j(verts)}
		}}
		PolygonVertexIndex: *{len(poly)} {{
			a: {j(poly)}
		}}
		GeometryVersion: 124
		LayerElementMaterial: 0 {{
			Version: 101
			Name: ""
			MappingInformationType: "AllSame"
			ReferenceInformationType: "IndexToDirect"
			Materials: *1 {{
				a: 0
			}}
		}}
		Layer: 0 {{
			Version: 100
			LayerElement:  {{
				Type: "LayerElementMaterial"
				TypedIndex: 0
			}}
		}}
	}}
	Model: 2000, "Model::Box", "Mesh" {{
		Version: 232
	}}
	Material: 3000, "Material::Green", "" {{
		Version: 102
		ShadingModel: "phong"
		Properties70:  {{
			P: "DiffuseColor", "Color", "", "A",0.1,0.6,0.2
		}}
	}}
}}
Connections:  {{
	C: "OO",2000,0
	C: "OO",1000,2000
	C: "OO",3000,2000
}}
""")


def main():
    write_obj()
    write_fbx()
    # Checker; the image's top-left quarter is red, so the orientation shows.
    checker = png(64, 64, lambda x, y: (220, 40, 40, 255) if x < 32 and y < 32
                  else ((235, 235, 235, 255) if (x // 8 + y // 8) % 2 else (40, 90, 200, 255)))
    doc, blob = gltf_box((0.5, 1.0, 0.5), {"name": "Checker", "pbrMetallicRoughness": {
        "baseColorTexture": {"index": 0}, "metallicFactor": 0.0, "roughnessFactor": 0.5}}, checker)
    data = write_glb(HERE / "textured.glb", doc, blob)
    (HERE / "broken.glb").write_bytes(data[:200])
    doc, blob = gltf_box((1.0, 1.0, 1.0), {"name": "Metal", "pbrMetallicRoughness": {
        "baseColorFactor": [0.9, 0.7, 0.3, 1.0], "metallicFactor": 0.8, "roughnessFactor": 0.35}})
    doc["buffers"][0]["uri"] = "data:application/octet-stream;base64," + base64.b64encode(blob).decode()
    (HERE / "metal.gltf").write_text(json.dumps(doc, indent=1) + "\n")


if __name__ == "__main__":
    main()
