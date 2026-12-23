"""Wrap the Blood vertex stream in a glTF 2.0 binary container."""
import json
from struct import iter_unpack, pack
import sys

rows, cols = 480, 256
count = rows * cols
vertices = sys.stdin.buffer.read(count * 24 + 1)
if len(vertices) != count * 24:
    sys.exit("Expected 480 rings of 256 vertices")
points = list(iter_unpack("<3f12x", vertices))
indices = bytearray()
for i in range(rows):
    a, b = cols*i, cols*((i+1) % rows)
    for j in range(cols):
        k = (j+1) % cols
        indices.extend(pack("<6I", a+j, b+j, b+k, a+j, b+k, a+k))
data = vertices + indices
doc = {
    "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
    "nodes": [{"mesh": 0}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1},
                                "indices": 2, "material": 0}]}],
    "materials": [{"pbrMetallicRoughness": {"baseColorFactor": [.76, .006, .052, 1],
                   "metallicFactor": .38, "roughnessFactor": .25}}],
    "buffers": [{"byteLength": len(data)}],
    "bufferViews": [
        {"buffer": 0, "byteLength": len(vertices), "byteStride": 24},
        {"buffer": 0, "byteOffset": len(vertices), "byteLength": len(indices)}],
    "accessors": [
        dict(bufferView=0, componentType=5126, count=count, type="VEC3",
             min=list(map(min, zip(*points))), max=list(map(max, zip(*points)))),
        dict(bufferView=0, byteOffset=12, componentType=5126, count=count, type="VEC3"),
        dict(bufferView=1, componentType=5125, count=count*6, type="SCALAR")],
}
header = json.dumps(doc).encode()
header += b" " * (-len(header) % 4)
sys.stdout.buffer.write(pack("<4sIII4s", b"glTF", 2, 28+len(header)+len(data), len(header), b"JSON")
                        + header + pack("<I4s", len(data), b"BIN\0") + data)
