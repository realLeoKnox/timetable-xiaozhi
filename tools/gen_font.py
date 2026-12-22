"""Run from project root: python3 tools/gen_font.py font.otf timetable.json"""
import sys,json,re
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
font=ImageFont.truetype(sys.argv[1],16)
chars=set(map(chr,range(32,127)))
for path in ('main/main.c','main/ui.h','main/voice.c','main/dialogue.inc'):
    chars.update(re.findall('[^\\x00-\\x7f]',Path(path).read_text()))
for c in json.load(open(sys.argv[2]))['data']['courses']:
    for k in ('teacher','location','course_name'):
        chars.update(c.get(k) or '')
    for d in c.get('changes',[]): chars.update(d.get('location') or '')
chars=sorted(c for c in chars if c.isprintable())
with open('main/font16.h','w') as out:
    print('/* Noto Sans CJK SC subset, see OFL.txt */\n#pragma once\n#include <stdint.h>',file=out)
    print('#define FONT16_COUNT',len(chars),file=out)
    print('typedef struct { uint32_t cp; uint8_t adv; uint8_t bits[32]; } font16_glyph_t;\nstatic const font16_glyph_t font16_glyphs[FONT16_COUNT]={',file=out)
    for ch in chars:
        adv=8 if ord(ch)<128 else 16
        im=Image.new('L',(26,28))
        ImageDraw.Draw(im).text((1,0),ch,font=font,fill=255)
        box=im.getbbox()
        tile=Image.new('L',(16,16))
        if box:
            g=im.crop(box)
            g=g.resize((min(g.width,adv),min(g.height,16)),Image.Resampling.LANCZOS)
            y=(16-g.height)//2 if adv==16 else max(0,min(16-g.height,box[1]-5))
            tile.paste(g,((adv-g.width)//2,y))
        bits=tile.point(lambda p:255 if p>=92 else 0,'1').tobytes()
        print('  {0x%04X,%d,{%s}},'%(ord(ch),adv,','.join(map(str,bits))),file=out)
    print('};',file=out)
print(len(chars),'glyphs')
