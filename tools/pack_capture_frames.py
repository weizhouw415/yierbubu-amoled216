import json, struct, sys, zlib
from pathlib import Path
import numpy as np
from PIL import Image
if len(sys.argv) != 5: raise SystemExit('usage: pack_capture_frames.py BASE_FRAMES CAPTURE_DIR BACKGROUND_DIR OUTPUT')
base=Path(sys.argv[2]); background_dir=Path(sys.argv[3])
blob=Path(sys.argv[1]).read_bytes()
magic,w,h,ch,n,fs,total=struct.unpack_from('<8s6I',blob)
assert magic==b'YIERFRM3' and (w,h,ch,fs)==(480,480,2,480*480*2)
slots=64; seqbase=100; seqcount=14
headerlen=64+2*n*24+2*seqcount*(8+64*4)
entries=[]
for i in range(2*n):
 off,size,x,y,rx,ry=struct.unpack_from('<II4f',blob,64+i*24)
 entries.append([blob[off:off+size] if size else None,(x,y,rx,ry),False])
metas=[None]*(2*seqcount)
seqs=['exit','switch','fishing','phone','sleep','tea','boba','noodle','drumstick','whistle','nosePick','cheekRub','stretch','makeup']
exit_ms=[0,0,1340,650,950,850,800,800,800,330,440,700,600,500]
def rgb565_to_rgb(v):
 v=v.astype(np.uint16)
 return np.stack([((v>>11)&31)*255//31,((v>>5)&63)*255//63,(v&31)*255//31],axis=-1).astype('uint8')
def aligned_switch(directory, frames):
    """Register the close-up to the surrounding wide shots in the 600x500 capture."""
    def load(index):
        with Image.open(directory / frames[index]['file']) as source:
            return source.convert('RGBA')

    if len(frames) != 58 or load(18).size != (600, 500):
        raise ValueError("Unexpected switch capture; check the close-up boundaries")
    # The chair is stationary and isolated to the right in frame 18.
    chair = load(18)
    chair.paste((0, 0, 0, 0), (0, 0, 427, 500))
    chair_mask = np.asarray(chair)[:, :, 3] > 0
    fixed = {}
    for index in range(20, 37):
        pair = np.array(load(index))
        pair[chair_mask] = 0
        # Scale about the floor, keeping the original jump arc and shadows.
        actors = Image.fromarray(pair).crop((90, 100, 450, 420))
        actors = actors.resize((299, 266), Image.Resampling.LANCZOS)
        scene = chair.copy()
        scene.alpha_composite(actors, (126, 151))
        fixed[index] = scene

    # Replace the two baked-in dissolves that still contain the oversized pair.
    fixed[19] = load(18)
    fixed[37] = load(38)
    return fixed

chair=[];desk=[];masks=[];bases=[]
for c in range(2):
 a=np.fromfile(background_dir/f'chair{c}.raw',dtype='<u2').reshape(480,480)
 d=np.fromfile(background_dir/f'desk{c}.raw',dtype='<u2').reshape(480,480)
 chair.append(Image.fromarray(rgb565_to_rgb(a)).convert('RGBA'));desk.append(rgb565_to_rgb(d));masks.append(a!=d)
 blank=np.full((480,480),((242>>3)<<11)|((242>>2)<<5)|(240>>3),dtype='<u2');bases.append((d,a,blank))
 for slot, raw in zip((61,62,63),(d,a,blank)):
  entries[c*n+seqbase+slot]=[zlib.compress(raw.astype('<u2').tobytes(),9),(0.,0.,0.,0.),False]
for c in range(2):
 for sid,kind in enumerate(seqs):
  directory=base/('0' if kind=='switch' else str(c))/kind;mf=directory/'manifest.json'
  if not mf.exists():continue
  info=json.loads(mf.read_text()); frames=info.get('frames',[])
  if not frames:continue
  if kind in ('exit', 'noodle', 'drumstick', 'boba', 'whistle', 'cheekRub', 'stretch'):
   frames=frames[::2] + ([frames[-1]] if len(frames)%2==0 else [])
  assert len(frames)<=slots,(c,kind,len(frames))
  times=[int(f['tMs']) for f in frames];hold=int(info.get('holdMs') or max(0,times[-1]-exit_ms[sid]));metas[c*seqcount+sid]=(hold,times)
  aligned = aligned_switch(directory, frames) if kind == 'switch' and c == 0 else {}
  for j,frame in enumerate(frames):
   if kind=='switch' and c==1:
    entries[c*n+seqbase+sid*slots+j]=entries[seqbase+sid*slots+j]
    continue
   source = aligned.get(j) or Image.open(directory/frame['file']).convert('RGBA')
   im=source.resize((480,400),Image.Resampling.LANCZOS)
   bg=Image.new('RGBA',(480,480),(242,242,240,255)) if kind in ('switch','exit') else chair[c].copy()
   bg.alpha_composite(im,(0,40)); pixels=np.array(bg.convert('RGB'))
   if kind not in ('switch','exit','fishing'):pixels[masks[c]]=desk[c][masks[c]]
   a=pixels.astype(np.uint16);rgb=((a[:,:,0]>>3)<<11)|((a[:,:,1]>>2)<<5)|(a[:,:,2]>>3)
   base_pixels=bases[c][2 if kind in ('switch','exit') else (1 if kind=='fishing' else 0)]
   data=zlib.compress(np.bitwise_xor(rgb,base_pixels).astype('<u2').tobytes(),9)
   entries[c*n+seqbase+sid*slots+j]=[data,(0.,0.,0.,0.),True]
  print(c,kind,len(frames),flush=True)
header=bytearray(headerlen);struct.pack_into('<8s6I',header,0,magic,w,h,ch,n,fs,0)
chunks=[];known={};pos=headerlen
for i,(data,head,delta) in enumerate(entries):
 if not data:continue
 if data in known:off=known[data]
 else:off=pos;known[data]=off;chunks.append(data);pos+=len(data)
 struct.pack_into('<II4f',header,64+i*24,off,len(data) | (0x80000000 if delta else 0),*head)
metaoff=64+2*n*24
for i,m in enumerate(metas):
 if m:
  hold,t=m;struct.pack_into('<II',header,metaoff+i*264,len(t),hold)
  struct.pack_into('<%dI'%len(t),header,metaoff+i*264+8,*t)
struct.pack_into('<I',header,28,pos)
out=Path(sys.argv[4]);out.write_bytes(header+b''.join(chunks))
print('packed bytes',pos,'capacity',hex(0xbf0000),'fits',pos<=0xbf0000,flush=True)
if pos>0xbf0000:sys.exit(1)
