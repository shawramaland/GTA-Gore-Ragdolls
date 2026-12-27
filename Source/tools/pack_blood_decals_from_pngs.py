#!/usr/bin/env python3
"""Pack editable assets/blood-refined/*.png into v0.63 C++ texture arrays.

Input: 10 transparent 256x256 PNG files (wall_run.png is authored right way
up). Output: src/BloodDecalData.inl, assets/blood-effects-atlas.png and
src/BloodArtData.inl. Rebuild the 32-bit Windows ASI for game use.
"""
from pathlib import Path
import subprocess
import sys
from PIL import Image
import numpy as np
import refine_blood_materials as r

assets=r.ROOT/'assets/blood-refined'
frames={}
for key in r.ORDER:
    file=assets/(key+'.png')
    im=Image.open(file).convert('RGBA')
    if im.size!=(256,256):
        raise ValueError(f'{file}: expected exactly 256x256, got {im.size}')
    if key=='wall_run': im=im.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
    rgba=np.array(im,dtype=np.uint8)
    rgba[0,:,3]=rgba[-1,:,3]=rgba[:,0,3]=rgba[:,-1,3]=0
    frames[key]=rgba
packed=r.encode(frames,r.OUT)
r.write_native_atlas(packed)
subprocess.run([sys.executable,str(r.ROOT/'tools/pack_blood_art.py')],check=True)
r.preview(r.packed_arrays(r.P),packed)
print('Repacked custom PNGs. Compile the ASI; copying the PNGs into the game does NOT apply them.')
