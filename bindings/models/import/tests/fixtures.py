"""Generate small local fixtures using only the Python standard library."""
import base64
import json
from pathlib import Path
import struct
import sys
import zlib

out = Path(sys.argv[1])
out.mkdir(exist_ok=True, parents=True)


def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))


png = (b'\x89PNG\r\n\x1a\n' +
       chunk(b'IHDR', struct.pack('>IIBBBBB', 2, 2, 8, 2, 0, 0, 0)) +
       chunk(b'IDAT', zlib.compress(bytes.fromhex('00ff403040ff30004030ffffffff'))) +
       chunk(b'IEND', b''))
vertices = (-1, -1, 0, 1, -1, 0, 0, 1, 0)
geometry = struct.pack('<9f6f3H2x', *vertices, 0, 1, 1, 1, .5, 0, 0, 1, 2)
blob = geometry + png
gltf = {
    'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0]}],
    'nodes': [{'children': [1], 'translation': [3, 0, 0]}, {'mesh': 0, 'scale': [2, 1, 1]}],
    'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'TEXCOORD_0': 1},
                                'indices': 2, 'material': 0}]}],
    'materials': [{'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}}}],
    'textures': [{'source': 0}], 'images': [{'bufferView': 3, 'mimeType': 'image/png'}],
    'buffers': [{'byteLength': len(blob)}],
    'bufferViews': [{'buffer': 0, 'byteOffset': offset, 'byteLength': size}
                    for offset, size in [(0, 36), (36, 24), (60, 6), (68, len(png))]],
    'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 3, 'type': 'VEC3',
                   'min': [-1, -1, 0], 'max': [1, 1, 0]},
                  {'bufferView': 1, 'componentType': 5126, 'count': 3, 'type': 'VEC2'},
                  {'bufferView': 2, 'componentType': 5123, 'count': 3, 'type': 'SCALAR'}],
}


def binary_chunk(tag, data):
    data += (b' ' if tag == b'JSON' else b'\0') * (-len(data) % 4)
    return struct.pack('<I', len(data)) + tag + data


chunks = binary_chunk(b'JSON', json.dumps(gltf).encode()) + binary_chunk(b'BIN\0', blob)
glb = struct.pack('<4sII', b'glTF', 2, 12 + len(chunks)) + chunks
(out/'triangle.glb').write_bytes(glb)
(out/'broken.glb').write_bytes(glb[:-10])
pbr = gltf['materials'][0]['pbrMetallicRoughness']
pbr.update(baseColorFactor=[1, .75, .5, 1], metallicFactor=.3, roughnessFactor=.6)
material = binary_chunk(b'JSON', json.dumps(gltf).encode()) + binary_chunk(b'BIN\0', blob)
(out/'material.glb').write_bytes(struct.pack('<4sII', b'glTF', 2, 12 + len(material)) + material)
(out/'mesh.bin').write_bytes(blob)
for name, uri in [('triangle', 'mesh.bin'), ('escape', '../mesh.bin'),
                  ('remote', 'https://example.invalid/mesh.bin'), ('link', 'link.bin'),
                  ('inline', 'data:application/octet-stream;base64,' + base64.b64encode(blob).decode())]:
    gltf['buffers'][0]['uri'] = uri
    (out/f'{name}.gltf').write_text(json.dumps(gltf))
(out/'link.bin').unlink(missing_ok=True)
(out/'link.bin').symlink_to('mesh.bin')
gltf['buffers'][0]['uri'] = 'mesh.bin'
gltf['images'] = [{'uri': 'missing.png'}]
(out/'missing.gltf').write_text(json.dumps(gltf))
gltf['images'] = [{'uri': 'https://example.invalid/x.png'}]
(out/'url.gltf').write_text(json.dumps(gltf))
gltf['images'] = [{'uri': 'large.png'}]
large = (b'\x89PNG\r\n\x1a\n' +
         chunk(b'IHDR', struct.pack('>IIBBBBB', 4097, 1, 8, 2, 0, 0, 0)) +
         chunk(b'IDAT', zlib.compress(bytes(4097 * 3 + 1))) + chunk(b'IEND', b''))
(out/'large.png').write_bytes(large)
(out/'large.gltf').write_text(json.dumps(gltf))
(out/'large.obj').write_text('v 0 0 0\nv 1 0 0\nv 0 1 0\n' + 'f 1 2 3\n' * 250001)
with (out/'oversize.obj').open('wb') as file:
    file.truncate(32 * 1024 * 1024 + 1)
gltf['images'] = [{'uri': 'missing.png'}]
gltf['accessors'][0]['byteOffset'] = 99999
(out/'broken.gltf').write_text(json.dumps(gltf))
obj = 'v -1 -1 0\nv 1 -1 0\nv 0 1 0\n'
(out/'triangle.obj').write_text(obj + 'f -3 -2 -1\n')
(out/'broken.obj').write_text(obj + 'f 1 2 4\n')
stl = struct.pack('<80sI12fH', b'Glimpse', 1, 0, 0, 1, *vertices, 0)
(out/'triangle.stl').write_bytes(stl)
(out/'broken.stl').write_bytes(stl[:-1])
(out/'ascii.stl').write_text('''solid triangle
 facet normal 0 0 1
 outer loop
 vertex -1 -1 0
 vertex 1 -1 0
 vertex 0 1 0
 endloop
 endfacet
endsolid triangle
''')
