"""Generate a closed, indexed GLB near the 250,000-triangle import ceiling."""
from math import cos, sin, tau
from pathlib import Path
from struct import pack
import json
import sys

rows, cols = 480, 256
positions, normals, indices = bytearray(), bytearray(), bytearray()
for i in range(rows):
    a = tau*i/rows
    for j in range(cols):
        b = tau*j/cols
        x, y = 1.0+.45*cos(b), .45*sin(b)
        positions.extend(pack('<3f', x*cos(a), x*sin(a), y))
        normals.extend(pack('<3f', cos(b)*cos(a), cos(b)*sin(a), sin(b)))
        first, next_row = cols*i, cols*((i+1)%rows)
        k = (j+1)%cols
        indices.extend(pack('<6I',first+j,next_row+j, next_row+k, first+j,next_row+k,first+k))
buf = positions+normals+indices
doc = dict(asset=dict(version='2.0'), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)],
           meshes=[dict(primitives=[dict(attributes=dict(POSITION=0, NORMAL=1), indices=2)])],
           buffers=[dict(byteLength=len(buf))], bufferViews=[
               dict(buffer=0, byteLength=len(positions)),
               dict(buffer=0, byteOffset=len(positions),byteLength=len(normals)),
               dict(buffer=0, byteOffset=len(positions)+len(normals),byteLength=len(indices))],
           accessors=[
               dict(bufferView=0, componentType=5126,count=rows*cols,type='VEC3',
                    min=[-1.45,-1.45,-.45],max=[1.45,1.45,.45]),
               dict(bufferView=1, componentType=5126,count=rows*cols,type='VEC3'),
               dict(bufferView=2, componentType=5125,count=rows*cols*6,type='SCALAR')])
text = json.dumps(doc).encode()
text += b' '*(-len(text)%4)
Path(sys.argv[1]).write_bytes(pack('<4sIII4s',b'glTF',2,28+len(buf)+len(text),len(text),b'JSON')
                              + text + pack('<I4s',len(buf),b'BIN\0') + buf)
