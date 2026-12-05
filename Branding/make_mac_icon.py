import numpy as np
from PIL import Image, ImageFilter
SRC={'V1':'/mnt/user-data/uploads/689116ee-image.png','V2':'/mnt/user-data/uploads/7b882beb-image.png'}
CROP={'V1':(0,0,1024,1024),'V2':(92,92,932,932)}   # V2 plate is smaller in frame, so crop in a little
def squircle_mask(size, n=5.0, ss=4):
    S=size*ss
    y,x=np.mgrid[0:S,0:S]
    nx=(x+0.5-S/2)/(S/2); ny=(y+0.5-S/2)/(S/2)
    m=(np.abs(nx)**n+np.abs(ny)**n<=1.0).astype(np.uint8)*255
    return Image.fromarray(m,'L').resize((size,size),Image.LANCZOS)
def make(tag):
    im=Image.open(SRC[tag]).convert('RGB').crop(CROP[tag]).resize((824,824),Image.LANCZOS)
    mask=squircle_mask(824)
    icon=Image.new('RGBA',(1024,1024),(0,0,0,0))
    # soft drop shadow
    sh=Image.new('L',(1024,1024),0); sh.paste(mask,(100,100+12))
    sh=sh.filter(ImageFilter.GaussianBlur(14)).point(lambda v:int(v*0.45))
    shadow=Image.new('RGBA',(1024,1024),(0,0,0,0)); shadow.putalpha(sh)
    icon.alpha_composite(shadow)
    tile=im.convert('RGBA'); tile.putalpha(mask)
    icon.alpha_composite(tile,(100,100))
    # hairline highlight on the edge
    return icon
for t in SRC:
    ic=make(t); ic.save(f'icon_{t}_1024.png')
    ic.save(f'Coastr_{t}.icns',format='ICNS',sizes=[(16,16),(32,32),(64,64),(128,128),(256,256),(512,512),(1024,1024)])
# comparison sheet at several sizes on light and dark
sizes=[256,128,64,32,16]
sheet=Image.new('RGBA',(2*(256+128+64+32+16+110)+40,560),(0,0,0,255))
sheet.paste((238,238,238,255),(0,0,sheet.width//2,280)); 
sheet.paste((40,40,40,255),(0,280,sheet.width,560))
sheet.paste((238,238,238,255),(0,0,sheet.width,280))
for row,bg in enumerate([(238,238,238,255),(36,36,40,255)]):
    sheet.paste(bg,(0,row*280,sheet.width,row*280+280))
    x=10
    for t in ('V1','V2'):
        base=Image.open(f'icon_{t}_1024.png')
        for s in sizes:
            sheet.alpha_composite(base.resize((s,s),Image.LANCZOS),(x,row*280+10)); x+=s+22
        x+=30
sheet.save('compare.png'); print(sheet.size)
