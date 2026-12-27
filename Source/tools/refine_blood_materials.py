#!/usr/bin/env python3
"""Material refresh for ClassicRagdolls v0.63 (source patch, NOT a compiled ASI).

Enhances the supplied 10 packed decals with subdued liquid/material colour,
irregular edge break-up, fine satellite impacts, and low-frequency surface
variations while retaining all of v0.63's event routing / projector code.

To repeat from the *original* v0.63 source, run from the project root:
    python tools/refine_blood_materials.py
    python tools/pack_blood_art.py

No textures are imported from any other game. Original source decal data lives
in tools/BloodDecalData-v063-original.inl to avoid cumulative double filtering.
"""
from pathlib import Path
import re
import numpy as np
from scipy.ndimage import gaussian_filter, map_coordinates, distance_transform_edt
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
S = 256
ORDER = ['pool_round', 'pool_lobed', 'pool_flowing', 'spatter', 'spatter_wide',
         'splash', 'mist', 'wall_run', 'drops', 'smear']
P = ROOT / 'tools/BloodDecalData-v063-original.inl'
OUT = ROOT / 'src/BloodDecalData.inl'


def packed_arrays(src):
    t = src.read_text()
    def nums(label):
        match = re.search(r'\b' + label + r'\s*\[\s*\]\s*=\s*\{([^}]*)\}', t, re.S)
        if not match:
            raise ValueError('Missing ' + label)
        return np.fromstring(match.group(1), dtype=np.uint32, sep=',')
    pal = nums('bloodDecalPalette').astype(np.uint8).reshape(256, 3)
    offsets = nums('bloodDecalOffsets')
    stream = nums('bloodDecalStream').astype(np.uint8)
    frames = {}
    for f, key in enumerate(ORDER):
        idx = np.zeros(S*S, np.uint8)
        alpha = np.zeros(S*S, np.uint8)
        at = int(offsets[f]); end = int(offsets[f+1]); i = 0
        while at < end:
            aa, vv = int(stream[at]), int(stream[at+1]); at += 2
            if aa == 0:
                i += vv + 1
            else:
                alpha[i] = aa; idx[i] = vv; i += 1
        if i != S*S:
            raise ValueError(f'Bad packet for {key}: {i}')
        rgb = pal[idx].reshape(S,S,3)
        frames[key] = np.dstack((rgb, alpha.reshape(S,S))).copy()
    return frames


def nfield(rng, blur):
    noise = gaussian_filter(rng.normal(0, 1, (S, S)).astype(np.float32), blur, mode='reflect')
    return noise / (float(np.std(noise)) + 1e-5)


def microdrop(a, cx, cy, sx, sy, strength, rotation, rng):
    # Windowed antialiasing of individual tiny subpixel droplets. No full-frame
    # render calls; the number of marks and runtime decal size remain fixed.
    rad = int(3 * max(sx, sy) + 3)
    x0=max(0,int(cx)-rad);x1=min(S,int(cx)+rad+1)
    y0=max(0,int(cy)-rad);y1=min(S,int(cy)+rad+1)
    if x0>=x1 or y0>=y1:return
    y,x=np.mgrid[y0:y1,x0:x1]
    co,si=np.cos(rotation),np.sin(rotation)
    u=((x-cx)*co+(y-cy)*si)/sx
    v=(-(x-cx)*si+(y-cy)*co)/sy
    dist=np.sqrt(u*u+v*v)
    aa=np.clip((1.10-dist)*2.3,0,1) * strength
    view=a[y0:y1,x0:x1]
    np.maximum(view,aa,out=view)


def finish_art(key, im, seed):
    rng = np.random.default_rng(seed)
    alpha = im[...,3].astype(np.float32)/255
    pool = key.startswith('pool_')
    wall = key == 'wall_run'
    mist = key == 'mist'
    Y,X = np.mgrid[:S,:S].astype(np.float32)
    # Slightly deform the *silhouette* at two size scales; original vector
    # contours read as smooth blobs/circles at close range.
    warp = 1.85 if pool else 1.45 if key in ('spatter','spatter_wide','splash','drops') else .85
    dx = warp*(.65*nfield(rng,9.5)+.35*nfield(rng,3.2))
    dy = warp*(.65*nfield(rng,9.5)+.35*nfield(rng,3.2))
    alpha = map_coordinates(alpha,[Y+dy,X+dx],order=1,mode='constant',cval=0)
    alpha *= np.clip(.95+.06*nfield(rng,4.5)+.03*nfield(rng,.85),.68,1.0)
    # Create a subtle stained/absorbed outer boundary. Interior fluid should
    # stay dark and coherent, not be turned into a fuzzy flat red cloud.
    if pool:
        feather = gaussian_filter(alpha, 3.3)
        alpha = np.maximum(alpha, np.clip((feather-alpha)*.16,0,.11))
        # Tiny irregular satellites from shallow seepage around the edge.
        edge = np.argwhere((alpha>.21)&(alpha<.80))
        for j in range(min(19,len(edge))):
            r,c=edge[int(rng.integers(0,len(edge)))];rr,cc=(r-S*.5,c-S*.5)
            ll=max(1,np.hypot(rr,cc));off=rng.uniform(1.5,6.5)
            microdrop(alpha,c+off*cc/ll,r+off*rr/ll,rng.uniform(.6,1.8),rng.uniform(.5,1.5),rng.uniform(.25,.7),rng.random()*6.28,rng)
    elif key in ('spatter','spatter_wide','splash'):
        # No perfectly repeated round satellites: speck size clusters and
        # directional scatter vary with distance from the main impact.
        count={'spatter':160,'spatter_wide':210,'splash':135}[key]
        for j in range(count):
            x=rng.uniform(45,245)
            span = np.interp(x,[45,245],[10,90])
            y=128+rng.normal(0,span*.55)
            rr=rng.uniform(.30,1.70)*(1.2-.5*x/256)
            microdrop(alpha,x,y,max(.32,rr*rng.uniform(1.,2.6)),max(.32,rr*.6),rng.uniform(.30,.95),rng.normal(0,.3),rng)
    elif wall:
        # A few secondary downward spatters below the main wall impact.
        for j in range(85):
            x=rng.normal(121,34);y=rng.uniform(95,240)
            r=rng.uniform(.35,1.45)
            microdrop(alpha,x,y,r*.75,r*rng.uniform(.8,2.3),rng.uniform(.25,.75),np.pi/2,rng)
    elif key=='drops':
        for j in range(50):
            x=rng.uniform(22,236);y=rng.normal(128,29)
            r=rng.uniform(.30,1.5)
            microdrop(alpha,x,y,r*rng.uniform(.9,2.4),r*.7,rng.uniform(.15,.85),rng.normal(0,.30),rng)
    elif key=='smear':
        # Fine fabric/ground micro-abrasion. A dragging body should leave
        # intermittent material and stray pinpricks, not a single smooth brush.
        for j in range(90):
            x=rng.uniform(26,230);y=rng.normal(128,34)
            r=rng.uniform(.35,1.15)
            microdrop(alpha,x,y,r*rng.uniform(1.,2.9),r*.6,rng.uniform(.2,.75),rng.normal(0,.2),rng)
        alpha *= np.clip(.76+.27*nfield(rng,2.2)+.10*nfield(rng,.65),.22,1)
    elif mist:
        alpha *= np.clip(.64+.25*nfield(rng,1.1),.1,.97)
    # Texture breakup is a material variation, not a random patchwork hole.
    alpha = np.clip(alpha,0,1)
    alpha[[0,-1],:] = 0;alpha[:,[0,-1]]=0

    # More believable dark burgundy: hematite/brown variation, darker in thick
    # pools, tiny areas of wet reflectance. A broad uniform red tint looks fake.
    inner = distance_transform_edt(alpha>.45)
    body = np.clip(inner/(31 if pool else 12),0,1)
    broad=nfield(rng,14);med=nfield(rng,5);fine=nfield(rng,.70)
    thickness=np.clip(.42+.55*body + .075*broad+.042*med,0,1)
    if pool:
        thin=np.array([86,21,17.],np.float32);thick=np.array([29,5,7.],np.float32)
    elif mist:
        thin=np.array([85,26,22.],np.float32);thick=np.array([52,10,12.],np.float32)
    else:
        thin=np.array([100,24,19.],np.float32);thick=np.array([40,7,10.],np.float32)
    rgb=thin[None,None,:]*(1-thickness[:,:,None])+thick[None,None,:]*thickness[:,:,None]
    # Realistic blood has tiny clot/absorption contrast even inside flat pools.
    grain=np.clip(1.7*fine+2.9*med+3.0*broad,-16,16)
    rgb+=grain[:,:,None]*np.array([1.,.37,.31],np.float32)[None,None,:]
    # Sparse reflected wet patches (not a white glossy line painted across).
    direction = (X*.61+Y*.79-158)/27
    wet=np.exp(-(direction*direction))*np.clip(.6+.35*nfield(rng,7.5),0,1)*np.clip(body*1.2,0,1)
    rgb+=wet[:,:,None]*np.array([19.,9.,7.],np.float32)[None,None,:]
    # Oxidised/deep peripheral absorption halo, subtle brown and dark, no red
    # ring around the whole sticker.
    lip=np.exp(-((inner-2.6)/2.4)**2)*np.clip(alpha,.1,1)
    rgb-=lip[:,:,None]*np.array([13.,4.,3.],np.float32)[None,None,:]
    out=np.empty((S,S,4),np.uint8)
    out[...,:3]=np.clip(rgb,0,255).astype(np.uint8)
    out[...,3]=np.clip(alpha*255,0,255).astype(np.uint8)
    out[0,:,3]=out[-1,:,3]=out[:,0,3]=out[:,-1,3]=0
    return out


def encode(frames, path):
    rgb=np.concatenate([frames[k][...,:3].reshape(-1,3) for k in ORDER],axis=0)
    # 256-color shared palette; follows the unchanged v0.63 decoder format.
    pal_im=Image.fromarray(rgb.reshape(-1,S,3),'RGB').quantize(colors=256,method=Image.Quantize.MEDIANCUT)
    palette=np.array(pal_im.getpalette()[:768],dtype=np.uint8).reshape(256,3)
    index=np.array(pal_im,dtype=np.uint8).reshape(len(ORDER),S*S)
    alpha=np.stack([frames[k][...,3].reshape(-1) for k in ORDER])
    fringe=int(np.argmin(((palette.astype(int)-np.array([80,20,16]))**2).sum(axis=1)))
    offsets=[];raw=bytearray()
    for f in range(len(ORDER)):
        offsets.append(len(raw));i=0
        a=alpha[f];idx=index[f]
        while i<S*S:
            if a[i]==0:
                j=i+1
                while j<S*S and a[j]==0 and j-i<256:
                    j+=1
                raw.extend((0,j-i-1));i=j
            else:
                raw.extend((int(a[i]),int(idx[i])));i+=1
    offsets.append(len(raw))
    lines=[','.join(map(str,raw[i:i+40])) for i in range(0,len(raw),40)]
    out=['// Refined original blood material: v0.63 layout, 10 x 256px RGBA; rebuild the ASI to use.',
         '// Created with tools/refine_blood_materials.py, no third-party game texture data.',
         f'static constexpr unsigned bloodDecalFringe={fringe};',
         'static constexpr unsigned char bloodDecalPalette[]={' + ','.join(map(str,palette.reshape(-1)))+'};',
         'static constexpr unsigned bloodDecalOffsets[]={' + ','.join(map(str,offsets))+'};',
         'static constexpr unsigned char bloodDecalStream[]={',',\n'.join(lines),'};','']
    path.write_text('\n'.join(out))
    print('Wrote',path.name,'compressed bytes=',len(raw))
    # exact palette-quantized frames used by the ASI, for visual inspection
    return {k:np.dstack([palette[index[f]].reshape(S,S,3),alpha[f].reshape(S,S)]).astype(np.uint8) for f,k in enumerate(ORDER)}


def write_native_atlas(frames):
    atlas=Image.open(ROOT/'assets/blood-effects-atlas.png').convert('RGBA')
    w,h=atlas.size; halfw,halfh=w//2,h//2
    for (x,y),key in zip(((0,0),(1,0),(0,1),(1,1)),('pool_round','smear','spatter','drops')):
        frame=Image.fromarray(frames[key],'RGBA').resize((halfw,halfh),Image.Resampling.LANCZOS)
        atlas.paste(frame,(x*halfw,y*halfh))
    atlas.save(ROOT/'assets/blood-effects-atlas.png')


def preview(original,refined):
    # Show exact packed 256px data on two plausible neutral backgrounds. NOT a
    # game screenshot or an emulation of RenderWare blending.
    thumb=204;pad=10;titleh=43;rowh=thumb+40
    w=5*(thumb+pad)+pad;h=2*rowh+titleh+pad
    sheet=Image.new('RGB',(w,h),(21,23,26));d=ImageDraw.Draw(sheet)
    d.text((14,8),'Blood decal refresh  /  v0.63 original vs refined source art',fill=(238,239,240))
    for r,src in enumerate((original,refined)):
        for j,key in enumerate(ORDER[:5]):
            # First row: original, second row: refined, first 5 types only
            x=pad+j*(thumb+pad);y=titleh+r*rowh
            bg=Image.new('RGBA',(thumb,thumb),(128,123,113,255))
            art=Image.fromarray(src[key],'RGBA').resize((thumb,thumb),Image.Resampling.LANCZOS)
            bg.alpha_composite(art);sheet.paste(bg.convert('RGB'),(x,y))
            d.text((x,y+thumb+6),('original  ' if r==0 else 'refined  ')+key.replace('_',' '),fill=(224,226,229))
    path=ROOT/'assets/blood-material-comparison.png';sheet.save(path)
    print('Wrote',path)
    # All ten refined materials in a 5x2 contact sheet
    cols=5;rows=2;cell=256;gap=12;top=38
    out=Image.new('RGB',(gap+cols*(cell+gap),top+rows*(cell+gap+22)),(23,24,26));dr=ImageDraw.Draw(out)
    dr.text((gap,12),'Refined blood decals (source artwork only, not in-game rendering)',fill=(240,240,240))
    for i,key in enumerate(ORDER):
        j=i%cols;r=i//cols;x=gap+j*(cell+gap);y=top+r*(cell+gap+22)
        bg=Image.new('RGBA',(cell,cell), ((131,126,117,255) if r==0 else (99,99,98,255)))
        im=Image.fromarray(refined[key],'RGBA')
        if key=='wall_run':im=im.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        bg.alpha_composite(im);out.paste(bg.convert('RGB'),(x,y))
        dr.text((x,y+cell+6),key.replace('_',' '),fill=(220,222,224))
    out.save(ROOT/'assets/blood-material-refined-all.png')


def main():
    orig=packed_arrays(P)
    ref={key:finish_art(key,art,20261121+11*i) for i,(key,art) in enumerate(orig.items())}
    decoded=encode(ref,OUT)
    art_dir=ROOT/'assets/blood-refined';art_dir.mkdir(exist_ok=True)
    for key,rgba in decoded.items():
        im=Image.fromarray(rgba,'RGBA')
        if key=='wall_run': im=im.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        im.save(art_dir/(key+'.png'))
    write_native_atlas(decoded)
    preview(orig,decoded)
    print('IMPORTANT: ASI binaries are unchanged; compile both 32-bit plugins with updated .inl files.')


if __name__=='__main__': main()
