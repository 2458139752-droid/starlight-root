#!/usr/bin/env python3
"""Draw original layered night-sky art. No frames of the reference are embedded."""
from math import sin, cos, pi, exp, hypot
from pathlib import Path
from random import Random
from PIL import Image, ImageDraw, ImageFilter

W, H, S = 1120, 550, 2
SIZE = W*S, H*S
ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'assets'
R = Random(934125)

def point(p): return tuple(round(v*S) for v in p)

def smooth(pts, density=19):
    q = [pts[0], *pts, pts[-1]]
    out = []
    for j in range(len(pts)-1):
        a,b,c,d = q[j:j+4]
        n = max(3, round(hypot(c[0]-b[0], c[1]-b[1])/density))
        for i in range(n):
            t=i/n
            out.append(tuple(.5*(2*b[k]+(c[k]-a[k])*t+(2*a[k]-5*b[k]+4*c[k]-d[k])*t*t+(-a[k]+3*b[k]-3*c[k]+d[k])*t*t*t) for k in (0,1)))
    return out+[pts[-1]]

def stroke(d, path, color, width=1):
    d.line([point(p) for p in path], fill=color, width=max(1, round(width*S)), joint='curve')

def polygon(d, path, color): d.polygon([point(p) for p in path], fill=color)

def ellipse(d,x,y,rx,ry,c): d.ellipse([point((x-rx,y-ry)),point((x+rx,y+ry))],fill=c)

def make_backdrop():
    small=Image.new('RGB',(W//3,H//3)); p=small.load()
    for y in range(small.height):
        for x in range(small.width):
            u,v=x/small.width,y/small.height
            g=exp(-5*((u-.49)**2+(v-.43)**2))
            h=exp(-16*((u-.32)**2+(v-.80)**2))
            p[x,y]=(round(3+7*g),round(9+15*g+9*h),round(20+36*g+19*h))
    bg=small.resize(SIZE,Image.Resampling.BICUBIC).convert('RGBA')
    ribbons=Image.new('RGBA',SIZE); d=ImageDraw.Draw(ribbons)
    for i in range(11):
        k=i*7
        top=smooth([(-44,524-k*.36),(154,345-k*.9),(346,313-k),(568,50-k*.6),(681,44-k*.64),(868,228-k*.42),(1109,267-k*.44),(1200,272-k*.2)],7)
        bot=smooth([(-44,551-k*.36),(166,369-k*.9),(365,338-k),(580,76-k*.6),(682,65-k*.64),(859,253-k*.42),(1119,283-k*.44),(1200,299-k*.2)],7)
        polygon(d,top+bot[::-1],(8+i*2,30+i*3,87+i*7,50-i*2))
        stroke(d,top,(42+i*2,83+i*3,171+i*5,70-i*2),1.2)
    bg.alpha_composite(ribbons.filter(ImageFilter.GaussianBlur(2*S)))
    bg.alpha_composite(ribbons)
    d=ImageDraw.Draw(bg,'RGBA')
    for i in range(98):
        x,y=R.uniform(0,W),R.uniform(0,H); r=R.uniform(.25,1.15)
        ellipse(d,x,y,r,r,(104,160,222,R.randrange(14,86)))
    return bg

TOP=[(161,170),(219,132),(313,102),(395,105),(468,122),(552,119),(672,94),(755,100),(852,116),(942,120),(1020,102),(1060,77)]
BOT=[(179,412),(235,442),(336,447),(426,438),(513,421),(606,439),(704,451),(803,448),(896,429),(966,390),(1010,337),(1070,239)]
RAIL=[(261,89),(192,113),(151,157),(124,220),(126,303),(157,378),(212,425),(271,453)]
BLUE=[(21,46,87),(35,73,137),(49,94,167),(65,119,189),(84,144,210),(108,164,218),(127,178,219),(66,91,156),(101,124,187),(18,34,81)]
GOLD=[(240,193,78),(211,166,63),(255,214,99),(173,138,70),(242,221,150)]

def fiber_layer(d, guide, count, spread=16, base_width=1.1, gold=.04):
    for i in range(count):
        off=R.gauss(0,spread*.48); phase=R.random()*6.3
        pts=[]; end=R.uniform(.41,1)
        for j,(x,y) in enumerate(guide):
            u=j/(len(guide)-1)
            if u>end and j>2: break
            pts.append((x+R.uniform(-11,11)+off*.25,y+off+sin(u*8+phase)*(3+abs(off)*.24)+R.uniform(-3,3)))
        color=R.choice(GOLD if R.random()<gold else BLUE)
        stroke(d,smooth(pts,6),(*color,R.randrange(62,183)),R.uniform(.36,base_width))

def vortex(d,cx,cy,rx,ry,turn=1.5,arms=3,stroke_count=28,rotation=0):
    for arm in range(arms):
        for line in range(stroke_count):
            phase=arm*2*pi/arms+R.gauss(0,.255)+rotation
            size=R.uniform(.73,1.11); start=R.uniform(.025,.35); stop=R.uniform(.69,1.12)
            path=[]
            for i in range(73):
                t=start+(stop-start)*i/72
                a=phase+t*turn*2*pi+sin(t*12+line)*.027
                rad=(.09+.91*t)*size
                path.append((cx+rx*rad*cos(a)*(1+.11*sin(a*3)),cy+ry*rad*sin(a)*(1+.095*cos(a*3))))
            c=R.choice(GOLD if R.random()<.055 else BLUE)
            stroke(d,path,(*c,R.randrange(46,195)),R.uniform(.40,2.4))

def orbital(d,x,y,r,moon=False):
    for j in range(32):
        rad=r*(1.15+j*.041); a0=R.uniform(0,2*pi); sweep=R.uniform(1,5.8)
        path=[]
        for i in range(47):
            a=a0+i*sweep/46; warp=1+.07*sin(3*a+j*.19)+.04*cos(5*a-j*.2)
            path.append((x+rad*warp*cos(a),y+rad*warp*sin(a)*.89))
        c=R.choice(GOLD if j<12 or R.random()<.12 else BLUE)
        stroke(d,path,(*c,R.randrange(70,206)),R.uniform(.45,2.2))
    if moon:
        path=[(x+r*cos(a*pi/70),y+r*sin(a*pi/70)) for a in range(-19,107)]
        path += [(x+6+r*.79*cos(a*pi/70),y-6+r*.86*sin(a*pi/70)) for a in range(114,-49,-1)]
        polygon(d,path,(255,212,73,255));
        for j in range(11):
            a0=.36+j*.12; rr=r-R.uniform(.5,5)
            stroke(d,[(x+rr*cos(a0+i*.019),y+rr*sin(a0+i*.019)) for i in range(110)],(255,244,154,120+j*10),1.1)
    else:
        ellipse(d,x,y,r,r*.91,(245,192,50,255)); ellipse(d,x-.7,y-.8,r*.8,r*.73,(255,222,87,255))
        for j in range(25):
            t=R.uniform(0,6.3); rr=R.uniform(.1,.77)*r
            ellipse(d,x+rr*cos(t),y+rr*sin(t),R.uniform(.5,2.7),R.uniform(.55,2.35),R.choice([(255,248,184,255),(255,235,130,255),(255,215,56,255)]))

def panel():
    art=Image.new('RGBA',SIZE); d=ImageDraw.Draw(art)
    shell=smooth(TOP,7)+smooth([TOP[-1],(1021,149),(1049,164),(1001,248),BOT[-1]],7)+smooth(BOT[::-1],7)+smooth([BOT[0],(148,374),(146,261),(161,170)],7)
    # Deep navy body matching the opaque glass panel in the reference.
    polygon(d,shell,(3,13,34,255))
    shade=Image.new('RGBA',SIZE); ds=ImageDraw.Draw(shade)
    for i in range(14):
        u=i/13
        polygon(ds,shell,(4,18+int(u*10),38+int(u*30),max(8,int(34*(1-abs(u-.45)*1.4)))))
    art.alpha_composite(shade)
    interior=Image.new('RGBA',SIZE); di=ImageDraw.Draw(interior)
    for i in range(18):
        shift=i*7
        path=smooth([(194,210+shift),(339,158+shift),(472,185+shift),(568,166+shift),(715,158+shift),(822,180+shift),(984,146+shift)],8)
        stroke(di,path,(29,72,148,max(2,42-i*2)),32)
    mask=Image.new('L',SIZE); ImageDraw.Draw(mask).polygon([point(p) for p in shell],fill=255)
    from PIL import ImageChops
    interior.putalpha(ImageChops.multiply(interior.getchannel('A'),mask)); art.alpha_composite(interior)
    bold=Image.new('RGBA',SIZE); d=ImageDraw.Draw(bold)
    for path in (TOP,BOT,RAIL):
        for w,c in [(30,(23,48,107,94)),(17,(27,58,125,155)),(7,(38,79,157,98))]: stroke(d,smooth(path,7),c,w)
    art.alpha_composite(bold.filter(ImageFilter.GaussianBlur(8*S))); art.alpha_composite(bold)
    l=Image.new('RGBA',SIZE); d=ImageDraw.Draw(l)
    # Silicon blue edge fibers and small broken golden highlights.
    # Feathery right-hand tail: thin feathers streaming out past the glass body.
    for endY,spread in [(-16,22),(28,19),(452,20),(500,17)]:
        for k in range(34):
            gy=endY+R.gauss(0,spread*.30)
            guide=[(886, (140 if endY<250 else 372)+R.gauss(0,8)),
                   (970, (132 if endY<250 else 396)+gy*.15),
                   (1055, (111 if endY<250 else 412)+gy*.36),
                   (1124+R.uniform(0,62), (96 if endY<250 else 430)+gy*.52),
                   (1196+R.uniform(0,76), (60 if endY<250 else 462)+gy*.64)]
            color=R.choice(GOLD if k%11==0 else BLUE)
            stroke(d,smooth(guide,5),(*color,R.randrange(70,198)),R.uniform(.35,1.9))
    fiber_layer(d,TOP,170,18,2.35,.07); fiber_layer(d,TOP[::-1],118,14,1.4,.045)
    fiber_layer(d,BOT,160,13,2.15,.095); fiber_layer(d,BOT[::-1],112,16,1.3,.06)
    for j in range(64):
        dx=R.gauss(0,7); dy=R.gauss(0,3)
        path=smooth([(x+dx*sin(pi*i/7)+R.uniform(-3,3),y+dy) for i,(x,y) in enumerate(RAIL)],6)
        stroke(d,path,(*R.choice(GOLD if j%10==0 else BLUE),R.randrange(98,209)),R.uniform(.55,2.6))
    for k in range(13):
        yy=130+k*18
        guide=[(258,yy+R.uniform(-30,20)),(380,yy+R.uniform(-18,10)),(493,yy+R.uniform(-23,13)),(647,yy+R.uniform(-15,12)),(769,yy+R.uniform(-20,17)),(922,yy-R.uniform(0,22)),(1006+k*2,yy-58)]
        fiber_layer(d,guide,R.randrange(6,16),7,1.35,.014)
    # Painted starry swirls inside the left vortex (static texture only).
    vortex(d,384,235,140,104,1.14,3,62,1.2); vortex(d,325,299,84,67,1.5,3,39,.5)
    vortex(d,418,182,155,75,1,2,32,1.6); vortex(d,228,237,53,67,1.29,3,20,1.1)
    art.alpha_composite(l.filter(ImageFilter.GaussianBlur(2.1*S))); art.alpha_composite(l)
    # Brush silhouettes: cypress & very small lights on a distant ridge.
    land=Image.new('RGBA',SIZE); d=ImageDraw.Draw(land)
    hills=smooth([(156,417),(225,403),(283,400),(335,396),(389,409),(449,415),(486,405),(547,403),(593,412),(639,408),(702,400),(785,401),(862,392),(925,392),(974,380)],5)
    polygon(d,hills+[(940,415),(859,440),(753,448),(635,430),(505,421),(392,437),(235,443)],(3,10,26,226))
    tree=[(218,419),(236,390),(233,376),(245,351),(247,324),(255,304),(251,286),(259,269),(254,258),(263,236),(263,221),(269,244),(267,260),(275,276),(273,299),(284,329),(282,358),(296,397),(316,422)]
    polygon(d,tree,(3,10,20,255))
    for j in range(160):
        y=R.uniform(225,420); a=(y-225)/195; x=265+R.gauss(0,1+18*a*a)
        c=R.choice([(13,23,41,231),(22,32,49,221),(33,42,59,190),(84,73,46,138),(146,108,50,120),(8,12,24,245)])
        stroke(d,[(x,y),(x-R.uniform(0,2+a*13),y+R.uniform(2,12))],c,R.uniform(.5,1.7))
    for j in range(135):
        x=R.uniform(310,923); y=411+R.gauss(0,4.2)-(x-310)*.027
        rad=R.uniform(.28,1.6); c=R.choice([(213,152,66,156),(255,205,97,216),(139,143,147,168),(83,114,169,152)])
        ellipse(d,x,y,rad,rad*.66,c)
    art.alpha_composite(land)
    lights=[(295,176,17,False),(334,137,9,False),(372,129,4.9,False),(426,150,10,False),(466,176,25,True),(233,265,9,False),(329,308,18,False),(205,240,4.3,False),(340,238,5.1,False)]
    gl=Image.new('RGBA',SIZE); d=ImageDraw.Draw(gl)
    for x,y,r,_ in lights: ellipse(d,x,y,r*1.6,r*1.42,(255,184,43,192))
    art.alpha_composite(gl.filter(ImageFilter.GaussianBlur(12*S)))
    art.alpha_composite(gl.filter(ImageFilter.GaussianBlur(5*S)))
    l=Image.new('RGBA',SIZE); d=ImageDraw.Draw(l)
    for x,y,r,m in lights: orbital(d,x,y,r,m)
    art.alpha_composite(l.filter(ImageFilter.GaussianBlur(2.7*S))); art.alpha_composite(l)
    return art

def main():
    OUT.mkdir(exist_ok=True)
    for name,pic in [('backdrop',make_backdrop()),('panel',panel())]:
        pic=pic.resize((W,H),Image.Resampling.LANCZOS)
        (OUT/f'{name}.rgba').write_bytes(pic.tobytes())
        print(f'{name}: {W}x{H} RGBA, {W*H*4} bytes')

if __name__ == '__main__': main()
