import math,random,sys
from car import car,DAY as CD,NIGHT as CN,g,rad
H=660;HZ=262;XL,XR=-400,1120
def poly(pts,fill,ex=''): return '<path d="M'+'L'.join(f'{x:.1f} {y:.1f}' for x,y in pts)+f'Z" fill="{fill}" {ex}/>'
def curve(pts):   # smooth line through points (Catmull-Rom)
    d=f'M{pts[0][0]:.1f} {pts[0][1]:.1f}'
    for i in range(len(pts)-1):
        p0=pts[max(0,i-1)];p1=pts[i];p2=pts[i+1];p3=pts[min(len(pts)-1,i+2)]
        d+=f'C{p1[0]+(p2[0]-p0[0])/6:.1f} {p1[1]+(p2[1]-p0[1])/6:.1f} {p2[0]-(p3[0]-p1[0])/6:.1f} {p2[1]-(p3[1]-p1[1])/6:.1f} {p2[0]:.1f} {p2[1]:.1f}'
    return d
def hill(pts,base,fill,ex=''): return f'<path d="{curve(pts)}L{pts[-1][0]} {base}L{pts[0][0]} {base}Z" fill="{fill}" {ex}/>'
# ------------------------------------------------ road geometry: p = 1/depth, y = HZ + 398 p
VX=470
def cx(p): return VX-250*math.sin(2.2*p)*(1-.35*p)+95*p*p
def hw(p): return 392*p
def Y(p): return HZ+398*p
PS=[.0025+(i/160)**1.7*1.02 for i in range(161)]
def edge(k,p0=0,p1=2): return [(cx(p)+hw(p)*k,Y(p)) for p in PS if p0<=p<=p1]
def band(a,b,fill,p0=0,p1=2,ex=''):
    q=[p for p in PS if p0<p<p1];q=([p0] if p0>0 else [])+q+([p1] if p1<2 else [])
    return poly([(cx(p)+hw(p)*a,Y(p)) for p in q]+[(cx(p)+hw(p)*b,Y(p)) for p in q[::-1]],fill,ex)
def cloud(i,x,y,s,c,u,op=1):
    B=[(-92,-14,24),(-60,-30,34),(-14,-50,46),(36,-38,38),(74,-20,28),(104,-10,18)]
    circ=''.join(f'<circle cx="{a}" cy="{b}" r="{r}"/>' for a,b,r in B)
    sh=''.join(f'<circle cx="{a-7}" cy="{b-10}" r="{r}"/>' for a,b,r in B)
    return f'<clipPath id="cl{i}"><path d="M-130 -120H140V-9Q140 6 122 6H-108Q-126 6 -126 -9Z"/></clipPath><clipPath id="ck{i}">{circ}<rect x="-108" y="-26" width="222" height="32" rx="16"/></clipPath><g transform="translate({x} {y}) scale({s})" opacity="{op}"><g clip-path="url(#cl{i})"><g fill="{u}">{circ}<rect x="-114" y="-26" width="234" height="32" rx="16"/></g><g clip-path="url(#ck{i})" fill="{c}">{sh}</g></g></g>'
def boat(x,y,s,a,b,h,refl,rc='#fff'):
    return f'''<g transform="translate({x} {y}) scale({s})"><g fill="{rc}" opacity="{refl}"><rect x="-15" y="9" width="32" height="2.200" rx="1.100"/><rect x="-9" y="14" width="24" height="2" rx="1"/><rect x="-3" y="19" width="14" height="1.800" rx=".900"/></g>
<path d="M0 -55V1" stroke="{h}" stroke-width="1.300"/><path d="M1.200 -53C15 -38 22 -20 23 -5H1.200Z" fill="{a[0]}"/><path d="M1.200 -53C15 -38 22 -20 23 -5H14C13 -22 9 -38 1.200 -53Z" fill="{a[1]}"/><path d="M-1.200 -46C-9 -32 -15 -17 -17 -5H-1.200Z" fill="{b}"/>
<path d="M-22 -1H27C25 5 21 8 17 8H-12C-17 7 -20 4 -22 -1Z" fill="{h}"/><path d="M-22 -1H27L26.200 1.200H-21Z" fill="#fff" opacity=".75"/></g>'''
def bez(a,b,c,t): return ((1-t)**2*a[0]+2*(1-t)*t*b[0]+t*t*c[0],(1-t)**2*a[1]+2*(1-t)*t*b[1]+t*t*c[1])
def palm(x,y,h,lean,c,seed=1,size=None,simple=False):
    """trunk (light side, ring marks) + arching fronds with hanging leaflets"""
    r=random.Random(seed);S=size or h*.40;o=[]
    A=(x,y);C=(x+lean*1.15,y-h);Bz=(x+lean*.05,y-h*.52)
    w0=max(1,h*.0165);L=[];R=[];M=[]
    for i in range(31):
        t=i/30;q=bez(A,Bz,C,t);w=w0*(1-.42*t)*(1+.35*max(0,1-t*9));L.append((q[0]-w,q[1]));R.append((q[0]+w,q[1]));M.append((q[0]+w*.15,q[1]))
    o.append(poly(L+R[::-1],c['tr']));o.append(poly(M+R[::-1],c['tr2']))
    if not simple:
        n=int(h/15)
        for i in range(1,n):
            t=i/n;q=bez(A,Bz,C,t);w=w0*(1-.42*t);o.append(f'<path d="M{q[0]-w:.1f} {q[1]:.1f}Q{q[0]:.1f} {q[1]+w*.55:.1f} {q[0]+w:.1f} {q[1]-w*.1:.1f}" stroke="{c["tr3"]}" stroke-width="{max(.6,w0*.16):.1f}" fill="none"/>')
    def frond(ang,ln,droop,col,col2):
        a=math.radians(ang);dx,dy=math.cos(a),-math.sin(a)
        P0=C;P1=(C[0]+dx*ln*.55,C[1]+dy*ln*.75-ln*.10);sg=1 if dx>=0 else -1;st=max(0,-dy-.55)/.45;P2=(C[0]+dx*ln+sg*ln*.42*st,C[1]+dy*ln*(.55+.12*st)+droop*ln)
        N=15 if simple else 26;out=[]
        for side in(1,-1):
            for k in range(1,N+1):
                t=k/N;q=bez(P0,P1,P2,t);q2=bez(P0,P1,P2,min(1,t+.03));q1=bez(P0,P1,P2,t-.03);tx,ty=q2[0]-q1[0],q2[1]-q1[1];m=math.hypot(tx,ty) or 1;tx/=m;ty/=m
                nx,ny=(-ty,tx) if sg>0 else (ty,-tx)      # the hanging side
                wl=ln*.27*math.sin(math.pi*min(1,.12+t*.84))**.7*(1 if side>0 else .62)
                ex=q[0]+tx*wl*.62+nx*side*wl*.62;ey=q[1]+ty*wl*.62+ny*side*wl*.62+wl*(.30 if side>0 else .16)
                b=ln/N*.52
                out.append((side,f'M{q[0]-tx*b:.1f} {q[1]-ty*b:.1f}Q{(q[0]+ex)/2+tx*wl*.12:.1f} {(q[1]+ey)/2+ty*wl*.12-wl*.04:.1f} {ex:.1f} {ey:.1f}Q{(q[0]+ex)/2-tx*wl*.02+tx*b:.1f} {(q[1]+ey)/2+wl*.02:.1f} {q[0]+tx*b:.1f} {q[1]+ty*b:.1f}Z'))
        s=f'<path d="{"".join(d for sd,d in out if sd>0)}" fill="{col}"/><path d="{"".join(d for sd,d in out if sd<0)}" fill="{col2}"/>'
        s+=f'<path d="M{P0[0]:.1f} {P0[1]:.1f}Q{P1[0]:.1f} {P1[1]:.1f} {P2[0]:.1f} {P2[1]:.1f}" stroke="{c["rib"]}" stroke-width="{max(.6,ln*.012):.1f}" fill="none" stroke-linecap="round"/>'
        return s
    back=[(54,.82,.22),(126,.82,.22),(20,.95,.34),(160,.95,.34)];front=[(80,.74,.12),(103,.70,.12),(40,1.0,.26),(140,1.0,.26),(2,.92,.52),(178,.92,.52),(-24,.70,.55),(204,.70,.55)]
    for a,l,d in back:o.append(frond(a+r.uniform(-5,5),S*l*r.uniform(.94,1.06),d,c['f3'],c['f3']))
    for a,l,d in front:o.append(frond(a+r.uniform(-5,5),S*l*r.uniform(.94,1.06),d,c['f1'],c['f2']))
    if not simple:
        for a,b in((-.022,.012),(.012,.024),(.034,.006)):o.append(f'<circle cx="{C[0]+a*S*1.6:.1f}" cy="{C[1]+S*.03+b*S:.1f}" r="{S*.026:.1f}" fill="{c["nut"]}"/>')
    return '<g>'+''.join(o)+'</g>'
def bush(x,y,s,c,seed=1):
    r=random.Random(seed);B=[(-.62,-.22,.30),(-.25,-.42,.40),(.2,-.46,.42),(.58,-.24,.32)];B=[(a*s,b*s*r.uniform(.85,1.15),q*s) for a,b,q in B]
    f=lambda k,dx,dy,m:'<g fill="%s">'%k+''.join(f'<circle cx="{x+a+dx*s:.1f}" cy="{y+b+dy*s:.1f}" r="{q*m:.1f}"/>' for a,b,q in B)+'</g>'
    return f'<ellipse cx="{x+.08*s:.1f}" cy="{y+.02*s:.1f}" rx="{s*1.05:.1f}" ry="{s*.12:.1f}" fill="{c["bsh"]}" opacity=".45"/>'+f(c['b1'],0,0,1)+f'<rect x="{x-.88*s:.1f}" y="{y-.3*s:.1f}" width="{1.74*s:.1f}" height="{.3*s:.1f}" rx="{.12*s:.1f}" fill="{c["b1"]}"/>'+f(c['b2'],-.05,-.07,.72)
def villa(x,y,s,wall,shade,roof,roof2,win,lit=None,seed=0):
    w,h=30*s,20*s;o=f'<rect x="{x:.1f}" y="{y-h:.1f}" width="{w:.1f}" height="{h+3*s:.1f}" fill="{wall}"/><rect x="{x+w*.72:.1f}" y="{y-h:.1f}" width="{w*.28:.1f}" height="{h+3*s:.1f}" fill="{shade}"/>'
    o+=poly([(x-2.5*s,y-h+.3),(x+4*s,y-h-8*s),(x+w-4*s,y-h-8*s),(x+w+2.5*s,y-h+.3)],roof)+poly([(x+w*.72,y-h+.3),(x+w*.72,y-h-8*s),(x+w-4*s,y-h-8*s),(x+w+2.5*s,y-h+.3)],roof2)
    r=random.Random(seed)
    for k in(.13,.42):o+=f'<rect x="{x+w*k:.1f}" y="{y-h+6*s:.1f}" width="{5*s:.1f}" height="{8*s:.1f}" rx="{.8*s:.1f}" fill="{(lit if lit and r.random()<.75 else win)}"/>'
    return o
T_DAY=dict(night=False,sky=[(0,'#0F7FD2'),(.45,'#3FAEE6'),(.8,'#A2E0F1'),(1,'#DDF6F4')],sea=[(0,'#7ADBDD'),(.10,'#36BFD0'),(.4,'#149DC2'),(1,'#0A6C9E')],rd=[(0,'#97A5AC'),(.25,'#6C7B85'),(1,'#414D57')],
 m0='#A9D3E6',m1='#6FACCB',m1b='#5C9ABD',m2='#3F86A8',m2b='#337897',h1='#53BC84',h2='#2FA173',h3='#1F8A66',land=[(0,'#46B57E'),(.3,'#36A874'),(1,'#279064')],stripe='#46B881',sand='#F8E0AE',sand2='#E5C283',foam='#FFFFFF',gl='#DDFBF8',line='#FFFFFF',eline='#FFFFFF',
 rail='#FFFFFF',rail2='#C4D3DB',post='#8399A6',shadow='#22303A',pal=dict(f1='#12805F',f2='#1FA277',f3='#0B5F4A',rib='#0A5442',tr='#A8703F',tr2='#7F4F2C',tr3='#6B4124',nut='#6B3F22'),
 b=dict(b1='#1C7F5C',b2='#32A277',bsh='#145C46'),roof='#F2683C',roof2='#CF4E28',win='#2A7E97',walls=[('#FFFFFF','#DCE7EC'),('#FFF0D2','#EBD3AA'),('#FFE0C0','#EDC097')])
T_NIGHT=dict(night=True,sky=[(0,'#060A28'),(.45,'#14205E'),(.8,'#3A3F98'),(1,'#7A66C0')],sea=[(0,'#4A4FA8'),(.12,'#2B3685'),(.45,'#172260'),(1,'#0A1036')],rd=[(0,'#4A5598'),(.25,'#2C3670'),(1,'#161C40')],
 m0='#4B4DA4',m1='#2C3680',m1b='#263074',m2='#1B2660',m2b='#17204F',h1='#1A2558',h2='#131C48',h3='#0F173C',land=[(0,'#17214F'),(.3,'#111A42'),(1,'#0B1232')],stripe='#17214F',sand='#2A356E',sand2='#1D2654',foam='#8D9BE8',gl='#AEBBFF',line='#E6EBFF',eline='#FFC872',
 rail='#7C8BD4',rail2='#46539A',post='#333E7C',shadow='#050817',pal=dict(f1='#14285A',f2='#22417C',f3='#0D1A42',rib='#0B1538',tr='#33375F',tr2='#1F2246',tr3='#171A38',nut='#171A38'),
 b=dict(b1='#101A44',b2='#17234F',bsh='#060A20'),roof='#3A2F66',roof2='#2C2450',win='#1A2150',walls=[('#39427F','#2A3266'),('#40477F','#2E3568'),('#453F78','#322E60')])
def scene(T,car_x=None,car_s=.87,car_y=606,x0=0,x1=720,front=True,hero=(644,474,374,-26),moon=(322,72)):
    r=random.Random(5);N=T['night'];d=[];o=[];A=o.append
    d+=[g('s',T['sky']),g('w',T['sea']),g('rd',T['rd'],0,HZ,0,H,True),g('ld',T['land'],0,HZ,0,H,True),
        rad('sun',[(0,'#FFFFFF',.85),(.3,'#FFFBE0',.35),(1,'#FFFBE0',0)]),rad('mg',[(0,'#FFE9B8',.55),(.35,'#FFE1B0',.2),(1,'#FFE1B0',0)]),rad('cg',[(0,'#FFAE78',.6),(.5,'#E07AA8',.22),(1,'#E07AA8',0)]),
        rad('lg',[(0,'#FFF1C9',.95),(.18,'#FFD98C',.55),(.5,'#FFC872',.16),(1,'#FFC872',0)]),rad('lp',[(0,'#FFD98C',.42),(.55,'#FFC872',.16),(1,'#FFC872',0)]),rad('tl',[(0,'#FF3A2E',.6),(.5,'#FF2E3A',.2),(1,'#FF2E3A',0)]),
        g('hb',[(0,'#FFF3CF',0),(.25,'#FFF0C4',.16),(.6,'#FFF0C4',.36),(1,'#FFF0C4',0)],0,274,0,468,True),g('haze',[(0,'#fff',0),(1,'#fff',.45 if not N else .10)])]
    W=XR-XL
    A(f'<rect x="{XL}" width="{W}" height="{HZ+2}" fill="url(#s)"/>')
    if N:
        mx,my=moon;pts=[]
        while len(pts)<120:
            x,y=r.uniform(XL,XR),r.random()**1.3*205
            if math.hypot(x-mx,y-my)<62 or math.hypot(x-548,y-130)<86 or math.hypot(x-525,y-175)<56 or any(math.hypot(x-a,y-b)<17 for a,b in pts):continue
            pts.append((x,y));s=r.choice([.7,.9,1.1,1.1,1.6]);A(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{s}" fill="#fff" opacity="{r.uniform(.45,.95):.2f}"/>')
        A(f'<circle cx="{mx}" cy="{my}" r="150" fill="url(#mg)"/><circle cx="{mx}" cy="{my}" r="40" fill="#FFF4D6"/><clipPath id="mc"><circle cx="{mx}" cy="{my}" r="40"/></clipPath><g clip-path="url(#mc)" fill="#F1DFB4"><circle cx="{mx-14}" cy="{my-11}" r="8.500"/><circle cx="{mx+13}" cy="{my+13}" r="10.500"/><circle cx="{mx+16}" cy="{my-16}" r="5"/><circle cx="{mx-12}" cy="{my+18}" r="5"/><circle cx="{mx-29}" cy="{my+3}" r="4"/></g>')
    else:
        for i,(x,y,s) in enumerate([(402,206,.88),(66,214,.50),(-190,150,1.0),(840,150,1.1),(1030,70,.7),(-345,226,.5)]):A(cloud(i,x,y,s,'#FFFFFF','#CBE9F6'))
    # mountains, two layers with a shaded side
    A(hill([(XL,214),(-330,190),(-250,150),(-190,176),(-110,206),(-30,216),(40,206),(110,190),(170,176),(222,150),(262,144),(306,162),(350,192),(410,217),(470,236),(540,250)],HZ+2,T['m1']))
    A(poly([(262,144.5),(286,151.5),(306,162.5),(330,179),(350,192.5),(380,206),(410,217.5),(470,236.5),(500,246),(500,264),(330,264),(300,232),(316,214),(290,198),(296,178),(272,162)],T['m1b']))
    A(poly([(-250,150.5),(-220,160),(-190,176.5),(-150,194),(-110,206.5),(-60,264),(-180,264),(-214,232),(-196,210),(-226,190),(-222,172)],T['m1b']))
    A(hill([(XL,240),(-300,226),(-200,236),(-90,244),(20,240),(120,232),(210,212),(276,206),(340,222),(410,242),(480,254)],HZ+2,T['m2']))
    A(f'<rect x="{XL}" y="{HZ-60}" width="{W}" height="62" fill="url(#haze)"/>')
    if N:A(f'<ellipse cx="60" cy="{HZ}" rx="330" ry="150" fill="url(#cg)"/>')
    # city
    x=-388 if N else -372;end=300 if N else 128;refl=[]
    while x<end:
        w=r.choice([18,22,26,30]);mid=(60 if N else 20);env=(150 if N else 66)*math.exp(-((x-mid)/(170 if N else 90))**2)+(38 if N else 16)+(40 if N else 26)*math.exp(-((x+250)/80)**2)
        h=max(14,env*r.uniform(.62,1.06));h=round(h/7)*7+3
        if x+w>end+14:break
        y=HZ-h
        if N:
            a,b=r.choice([('#1B2763','#131C4C'),('#22306F','#182255'),('#161F54','#0F1740')]);col=r.choice(['#FFD98A','#FFE9BC','#9CE4FF','#FFBE72'])
            A(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{a}"/><rect x="{x+w-5}" y="{y}" width="5" height="{h}" fill="{b}"/>')
            if h>112:A(f'<path d="M{x+w/2} {y-20}V{y}" stroke="{b}" stroke-width="2"/><circle cx="{x+w/2}" cy="{y-20}" r="2" fill="#FF6456"/>')
            nx=int((w-7)//5);off=(w-5-nx*5+1.6)/2
            for i in range(nx):
                for j in range(int((h-6)//7)):
                    if r.random()<.62:A(f'<rect x="{x+off+i*5:.1f}" y="{y+5+j*7:.1f}" width="3.200" height="4" fill="{col}" opacity="{r.choice([.55,.8,1])}"/>')
            refl.append((x,w,h,col))
        else:
            a,b,wi=r.choice([('#F4FAFC','#CFE2EC','#8FBDD0'),('#FFF3E0','#EAD3B4','#C7AD93'),('#DDEEF5','#B7D4E2','#86B4C9')])
            A(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{a}"/><rect x="{x+w-5}" y="{y}" width="5" height="{h}" fill="{b}"/>')
            for j in range(int((h-6)//6)):A(f'<rect x="{x+3}" y="{y+5+j*6}" width="{w-11}" height="2.200" fill="{wi}"/>')
        x+=w+(0 if N else r.choice([1,1,5]))
    if not N:A(f'<rect x="{XL}" y="{HZ-3}" width="{128-XL+6}" height="4" rx="2" fill="#3E9A79"/>')
    # sea
    A(f'<rect x="{XL}" y="{HZ}" width="{W}" height="{H-HZ}" fill="url(#w)"/>')
    if N:
        A(f'<clipPath id="sea"><rect x="{XL}" y="{HZ}" width="{W}" height="400"/></clipPath><ellipse cx="60" cy="{HZ}" rx="380" ry="110" fill="url(#cg)" opacity=".75" clip-path="url(#sea)"/>')
        for x,w,h,col in refl:
            for k in range(int(2+h/16)):
                y=HZ+4+k*7+r.uniform(-1,1);ww=w*r.uniform(.35,.8);A(f'<rect x="{x+r.uniform(0,w-ww):.1f}" y="{y:.1f}" width="{ww:.1f}" height="{1.8+k*.08:.1f}" rx="1" fill="{col}" opacity="{max(.10,.62-.06*k):.2f}"/>')
        for i in range(20):
            y=HZ+5+i*8.2;ww=26+i*1.1+r.uniform(-9,9);A(f'<rect x="{moon[0]-ww/2+r.uniform(-5,5):.1f}" y="{y:.1f}" width="{ww:.1f}" height="{2+i*.06:.1f}" rx="1.200" fill="#FFF1CC" opacity="{.8-.03*i:.2f}"/>')
    bs=[(214,HZ+17,.85,'#FF8A3D'),(300,HZ+9,.55,'#E4392F'),(168,HZ+58,1.35,'#FFC93C'),(-120,HZ+24,1.0,'#E4392F'),(-250,HZ+52,1.4,'#FF8A3D'),(-30,HZ+11,.6,'#FFC93C')]
    if N:bs=[(b[0]+(70 if b[0]==168 else 0),b[1],b[2],{'#FF8A3D':'#8E6A9C','#E4392F':'#8A4C80','#FFC93C':'#A98A94'}[b[3]]) for b in bs if b[0] not in(214,300)]+[(352,HZ+13,.6,'#8E6A9C')]
    n=0;used=[(x-34*s,y+q*s,68*s) for x,y,s,c in bs for q in(-8,2,10,18,26)]
    while n<(74 if not N else 46):
        y=HZ+6+r.random()**1.35*350;s=(y-HZ)/398;x=r.uniform(XL,440);w=(14+120*s)*r.uniform(.6,1.3)
        if any(abs(y-b)<4+9*s and x<a+c+12 and a<x+w+12 for a,b,c in used):n+=.2;continue
        used.append((x,y,w));n+=1;A(f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{1.3+3*s:.1f}" rx="{.65+1.5*s:.2f}" fill="{T["gl"]}" opacity="{.62 if not N else .16}"/>')
    sl=('#FFFFFF','#DCE9F0') if not N else ('#BAC4F4','#8A95D4');hc='#17384C' if not N else '#0A0F30'
    for x,y,s,c in bs:
        A(boat(x,y,s,sl,c,hc,.55 if not N else .22,'#fff' if not N else '#AEBBFF'))
        if N:A(f'<circle cx="{x}" cy="{y-55*s:.1f}" r="1.800" fill="#FFE9BC"/>')
    # headland + villas
    A(hill([(466,262.500),(510,240),(560,206),(620,184),(680,150),(760,124),(850,140),(940,112),(1030,96),(XR,104)],HZ+2,T['h1']))
    A(hill([(468,262.500),(530,250),(600,232),(670,212),(750,196),(830,206),(920,182),(1020,172),(XR,176)],HZ+2,T['h2']))
    vs=[(566,226,.9),(606,212,.95),(642,196,.9),(596,246,1.05),(640,232,1.1),(686,220,1.1),(680,180,.9),(560,252,.8),(728,172,.95),(738,214,1.1),(776,190,1),(800,226,1.15),(846,196,1),(884,220,1.15),(930,192,1),(960,226,1.2),(1006,196,1.05),(1050,222,1.2)]
    for i,(x,y,s) in enumerate(sorted(vs,key=lambda v:v[1])):
        A(villa(x,y,s,*T['walls'][i%3],T['roof'],T['roof2'],T['win'],'#FFD27A' if N else None,seed=i+3))
        A(f'<circle cx="{x-5*s:.1f}" cy="{y-1:.1f}" r="{6*s:.1f}" fill="{T["h3"]}"/><circle cx="{x+36*s:.1f}" cy="{y:.1f}" r="{7*s:.1f}" fill="{T["h3"]}"/>')
    # ground
    A(poly(edge(-1.62)+[(XR,Y(PS[-1])),(XR,HZ+9),(cx(.0025),HZ+1)],T['sand2']));A(poly(edge(-1.52)+[(XR,Y(PS[-1])),(XR,HZ+9),(cx(.0025),HZ+1)],T['sand']))
    G=edge(1.10);A(poly(G+[(XR,Y(PS[-1])),(XR,HZ+1),(cx(.0025),HZ+1)],'url(#ld)'))
    A(f'<clipPath id="gr"><path d="M{"L".join(f"{x:.1f} {y:.1f}" for x,y in edge(1.10))}L{XR} {H}L{XR} {HZ}Z"/></clipPath><g clip-path="url(#gr)" fill="{T["stripe"]}" opacity=".55">')
    for i in range(9):
        p=.05+i*.105;y=Y(p);A(f'<path d="M440 {y:.1f}Q760 {y-20*p:.1f} {XR} {y+16*p:.1f}V{y+20*p+6:.1f}Q760 {y+4:.1f} 440 {y+18*p+3:.1f}Z"/>')
    A('</g>')
    A(band(1.0,1.20,T['sand']));A(band(1.18,1.20,T['sand2']))
    A(band(-1.0,1.0,'url(#rd)'))
    A(band(-1.0,-.985,T['shadow'],ex='opacity=".25"'))
    for s in(-1,1):A(band(s*.925-.016,s*.925+.016,T['eline']))
    zs=[.88]+[2.66+.62*i for i in range(92)]
    for z in zs:
        a,b=1/(z+.26),1/max(z,.98)
        if a<1:
            for k in(-.32,.32):A(band(k-.0125,k+.0125,T['line'],a,min(1.02,b),'opacity=".96"'))
    # lamps' light on the road
    lamps=[]
    if N:
        z=1.72
        while z<16:lamps.append(1/z);z*=1.40
        for p in lamps:A(f'<ellipse cx="{cx(p)+hw(p)*.45:.1f}" cy="{Y(p):.1f}" rx="{430*p:.1f}" ry="{64*p:.1f}" fill="url(#lp)"/>')
    # guard rail on the sea side
    k=-1.17;hr=78;E=[(cx(p)+hw(p)*k,Y(p),p) for p in PS]
    A(poly([(x-6*p,y+2*p) for x,y,p in E]+[(x+34*p,y+9*p) for x,y,p in E[::-1]],T['shadow'],'opacity=".16"'))
    z=1.20;L=[]
    while z<16:L.append(1/z);z+=.27
    for p in L[::-1]:
        x=cx(p)+hw(p)*k;w=11*p;A(f'<rect x="{x-w/2:.1f}" y="{Y(p)-hr*.8*p:.1f}" width="{max(.7,w):.1f}" height="{hr*.8*p:.1f}" fill="{T["post"]}"/>')
    A(poly([(x,y-hr*p) for x,y,p in E]+[(x,y-hr*.52*p) for x,y,p in E[::-1]],T['rail2']))
    A(poly([(x,y-hr*p) for x,y,p in E]+[(x,y-hr*.80*p) for x,y,p in E[::-1]],T['rail']))
    A(poly([(x,y-hr*.72*p) for x,y,p in E]+[(x,y-hr*.60*p) for x,y,p in E[::-1]],T['rail']))
    # right side: bushes, palms, lamps, far to near
    items=[]
    for i,(z,kk) in enumerate(([(12.5,1.45),(7.6,1.55),(4.7,1.62)] if not N else [(9,2.5),(5.2,2.35)])):
        p=1/z;items.append((p,palm(cx(p)+hw(p)*kk,Y(p),(1020*p+14),(-1)**i*70*p,T['pal'],seed=i+2,simple=p<.12)))
    for i,(z,kk,s) in enumerate([(8,2.0,150),(6.1,2.5,170),(4.7,1.95,150),(3.9,2.7,190),(3.2,1.72,130),(2.75,2.35,170),(2.3,1.72,120),(1.95,2.1,170),(1.62,1.62,110)]):
        p=1/z;items.append((p,bush(cx(p)+hw(p)*kk,Y(p),s*p*.62,T['b'],i)))
    for p in lamps:
        x=cx(p)+hw(p)*1.13;y=Y(p);h=770*p;w=max(1,9*p);ax=x-190*p;t=y-h
        items.append((p+.001,f'<ellipse cx="{x:.1f}" cy="{y:.1f}" rx="{16*p:.1f}" ry="{4*p:.1f}" fill="#050817" opacity=".5"/><path d="M{x:.1f} {y:.1f}V{t+90*p:.1f}Q{x:.1f} {t:.1f} {ax+16*p:.1f} {t:.1f}" stroke="#39457F" stroke-width="{w:.1f}" fill="none" stroke-linecap="round"/><path d="M{x-w*.28:.1f} {y:.1f}V{t+90*p:.1f}" stroke="#6E7BC0" stroke-width="{w*.3:.1f}" stroke-linecap="round" opacity=".65"/><circle cx="{ax:.1f}" cy="{t+5*p:.1f}" r="{170*p:.1f}" fill="url(#lg)"/><path d="M{ax-30*p:.1f} {t+5*p:.1f}Q{ax-26*p:.1f} {t-9*p:.1f} {ax:.1f} {t-9*p:.1f}H{ax+22*p:.1f}V{t+5*p:.1f}Z" fill="#4A5796"/><rect x="{ax-28*p:.1f}" y="{t+4*p:.1f}" width="{46*p:.1f}" height="{max(1.2,7*p):.1f}" rx="{3*p:.1f}" fill="#FFF6DC"/>'))
    if hero:items.append(((hero[1]-HZ)/398,f'<ellipse cx="{hero[0]+22}" cy="{hero[1]}" rx="46" ry="6" fill="{T["b"]["bsh"]}" opacity=".5"/>'+palm(*hero,T['pal'],seed=9,size=172)))
    for p,s in sorted(items,key=lambda t:t[0]):A(s)
    # car
    c=CN if N else CD;X=car_x if car_x is not None else 356
    if N:
        a,b=car_s*150,car_s
        A(band(-.62,.84,'url(#hb)',.03,.54,ex='filter="url(#bl)"'))
        d.append('<filter id="bl" x="-10%" y="-10%" width="120%" height="120%"><feGaussianBlur stdDeviation="11"/></filter>')
        for s in(-1,1):A(f'<ellipse cx="{X+s*142*b:.0f}" cy="{car_y+20*b:.0f}" rx="{150*b:.0f}" ry="{36*b:.0f}" fill="url(#tl)"/>')
    dd,cc=car(c,'c',N);d.append(dd);A(f'<g transform="translate({X} {car_y}) scale({car_s})">{cc}</g>')
    return ''.join(d),''.join(o)
def write(n,T,x0,x1,**k):
    d,o=scene(T,x0=x0,x1=x1,**k);w=x1-x0
    open(n+'.svg','w').write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{x0} 0 {w} {H}" width="{w}" height="{H}"><defs>{d}</defs>{o}</svg>')
if __name__=='__main__':
    write('day',T_DAY,0,720);write('night',T_NIGHT,0,720,hero=None);write('daywide',T_DAY,0,1080);write('nightwide',T_NIGHT,-360,720,hero=None)
