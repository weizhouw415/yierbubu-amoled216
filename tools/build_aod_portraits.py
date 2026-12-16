from pathlib import Path
from PIL import Image, ImageDraw
import os
project=Path(__file__).resolve().parents[1]
base=Path(os.environ.get('YIER_SOURCE_ASSETS', project.parent/'board-projects/board_apps/assets/idle'))
output=project/'components/yierbubu/aod_portraits.h'
with output.open('w') as f:
 f.write('#pragma once\n#include <stdint.h>\n')
 for n in range(2):
  im=Image.open(base/str(n)/'phone/f000.png').convert('RGBA')
  im=im.crop((150,55,478,316))
  if n == 0: im=im.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
  im.thumbnail((100,82),Image.Resampling.LANCZOS)
  bg=Image.new('RGB',(104,84),'black'); bg.paste(im,((104-im.width)//2,(84-im.height)//2),im)
  data=[]
  for r,g,b in bg.getdata():
   v=((r>>3)<<11)|((g>>2)<<5)|(b>>3); data.extend((v&255,v>>8))
  f.write('static const uint8_t aod_portrait_%d[] = {\n'%n)
  for j in range(0,len(data),32): f.write(','.join(map(str,data[j:j+32]))+',\n')
  f.write('};\n')
print('Wrote',output)
