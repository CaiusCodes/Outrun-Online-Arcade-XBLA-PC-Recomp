"""Hand-drawn rear view of our red open sports car. Origin = ground, centre. 400 units = 2 m wide."""
def g(i,stops,x1=0,y1=0,x2=0,y2=1,user=False):
    u=' gradientUnits="userSpaceOnUse"' if user else ''
    return f'<linearGradient id="{i}" x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}"{u}>'+''.join(f'<stop offset="{o}" stop-color="{c}"'+(f' stop-opacity="{a[0]}"' if a else '')+'/>' for o,c,*a in stops)+'</linearGradient>'
def rad(i,stops,cx=.5,cy=.5,r=.5):
    return f'<radialGradient id="{i}" cx="{cx}" cy="{cy}" r="{r}">'+''.join(f'<stop offset="{o}" stop-color="{c}"'+(f' stop-opacity="{a[0]}"' if a else '')+'/>' for o,c,*a in stops)+'</radialGradient>'
DAY=dict(r0='#FF6B52',r1='#EE3A34',r2='#D8232A',r3='#B0161F',r4='#7C0D17',deck0='#FF8468',deck1='#E8322F',hi='#FFC2A8',edge='#FFD9C6',black='#17151C',black2='#26232D',slat='#3A3743',
  gl0='#D9F3F8',gl1='#8CC8DA',glo=.62,frame='#23222B',frameh='#8D93A3',seat='#C98A4E',seat2='#9C6233',seat3='#E3AC72',skin='#F0B78E',skin2='#CF8A62',hair='#5A3420',hair2='#3B2013',hair3='#7D4D30',
  bl='#F5C65A',bl2='#D99A33',bl3='#FFE79A',bl4='#B57722',shirt='#F7F4EC',shirt2='#CBD3DD',top='#2C7FB8',top2='#1D5F92',ty='#17171C',ty2='#2C2C35',chrome=['#FFFFFF','#B9BEC9','#5D6270','#E6E9EF'],mir0='#EAF7FB',mir1='#7FB9CF',lamp0='#FF8A70',lamp1='#F0261F',lamp2='#A50E12',sh='#0A1420',so=.42)
NIGHT=dict(DAY,r0='#F2525A',r1='#CC2434',r2='#A81628',r3='#7C0D20',r4='#4C0818',deck0='#F06A78',deck1='#B81C30',hi='#FF9FA8',edge='#C9B6FF',black='#0C0B16',black2='#181627',slat='#292744',
  gl0='#7E92DC',gl1='#26336F',glo=.5,frame='#0F1026',frameh='#8D9BE0',seat='#8A5A46',seat2='#5E3A38',seat3='#B07A5C',skin='#C98F80',skin2='#935C60',hair='#2E1C22',hair2='#1B1018',hair3='#4E3338',
  bl='#E0AF58',bl2='#A87238',bl3='#FFE3A0',bl4='#7A4C30',shirt='#BFC6EA',shirt2='#7F88BE',top='#2B5AA0',top2='#1C3D78',ty='#08080F',ty2='#191A2B',chrome=['#E6E9FF','#7E86B4','#33375C','#B6BEE8'],mir0='#93A6EA',mir1='#2A3672',lamp0='#FFD2B4',lamp1='#FF3B2E',lamp2='#C4141A',sh='#02030C',so=.7)
def car(c,id='c',glow=False):
    I=lambda n:f'url(#{id}{n})'
    d=[g(id+'body',[(0,c['r1']),(.35,c['r2']),(.72,c['r3']),(1,c['r4'])]),
       g(id+'side',[(0,'#000',.42),(.10,'#000',.10),(.2,'#000',0),(.8,'#000',0),(.92,'#000',.14),(1,'#000',.46)],0,0,1,0),
       g(id+'deck',[(0,c['deck0']),(.55,c['r1']),(1,c['deck1'])]),
       g(id+'hump',[(0,c['r3']),(.45,c['r2']),(1,c['r1'])]),
       g(id+'bump',[(0,c['r1']),(.5,c['r2']),(1,c['r3'])]),
       g(id+'glass',[(0,c['gl0'],c['glo']),(1,c['gl1'],c['glo'])]),
       g(id+'ty',[(0,'#000'),(.5,c['ty2']),(1,c['ty'])]),
       g(id+'pan',[(0,'#08070B'),(1,c['black2'])]),
       g(id+'chr',list(zip((0,.4,.7,1),c['chrome']))),
       g(id+'seat',[(0,c['seat3']),(.35,c['seat']),(1,c['seat2'])]),
       g(id+'hr',[(0,c['bl3']),(.4,c['bl']),(1,c['bl2'])],0,-303,0,-198,True),
       g(id+'mir',[(0,c['mir0']),(1,c['mir1'])]),
       rad(id+'lamp',[(0,c['lamp0']),(.45,c['lamp1']),(1,c['lamp2'])],.42,.36,.62),
       rad(id+'sh',[(0,c['sh'],c['so']),(.72,c['sh'],c['so']*.8),(1,c['sh'],0)]),
       rad(id+'gl',[(0,'#FF4A38',.75),(.35,'#FF3A2E',.28),(1,'#FF3A2E',0)])]
    BODY='M-176 -44 C-192 -58 -203 -84 -204 -112 C-205 -146 -192 -172 -166 -187 C-146 -198 -122 -203 -96 -205 C-40 -209 40 -209 96 -205 C122 -203 146 -198 166 -187 C192 -172 205 -146 204 -112 C203 -84 192 -58 176 -44 Z'
    BY=.78;TOP=-152;RS=.86          # body height factor, deck line, size of the round parts
    rnd=lambda x,y,t:f'<g transform="translate({x} {y}) scale({RS} {RS/BY:.4f}) translate({-x} {-y})">{t}</g>'
    o=[]
    A=o.append
    A(f'<ellipse cx="6" cy="-3" rx="232" ry="20" fill="{I("sh")}"/>')
    # --- tyres
    for s in(-1,1):
        x=s*160
        A(f'<rect x="{x-35}" y="-80" width="70" height="80" rx="12" fill="{I("ty")}"/>')
        for k in(-20,-7,7,20):A(f'<path d="M{x+k} -40V-4" stroke="#000" stroke-width="3.4" opacity=".55"/>')
        for k in range(4):
            y=-32+k*8;A(f'<path d="M{x-33} {y}l9 3M{x+33} {y}l-9 3" stroke="#000" stroke-width="2" opacity=".5"/>')
    A(f'<g transform="translate(0 {TOP}) scale(1 .71) translate(0 200)">')
    # --- cockpit, back to front: windscreen, dash, wheel, people, seats
    A(f'<path d="M-134 -198 C-128 -214 -112 -226 -100 -230 L100 -230 C112 -226 128 -214 134 -198Z" fill="{c["black"]}"/>')
    WS='M-122 -214 C-114 -244 -104 -270 -96 -283 Q-93 -288 -86 -289 C-40 -295 40 -295 86 -289 Q93 -288 96 -283 C104 -270 114 -244 122 -214 Z'
    A(f'<path d="{WS}" fill="{I("glass")}"/>')
    A(f'<clipPath id="{id}ws"><path d="{WS}"/></clipPath><g clip-path="url(#{id}ws)"><path d="M10 -300 L36 -300 L-4 -205 L-30 -205Z" fill="#fff" opacity=".26"/><path d="M46 -300 L54 -300 L14 -205 L6 -205Z" fill="#fff" opacity=".26"/><path d="M-130 -236 C-60 -246 60 -246 130 -236 V-200 H-130Z" fill="{c["black2"]}"/><path d="M-130 -236 C-60 -246 60 -246 130 -236" fill="none" stroke="{c["slat"]}" stroke-width="2.4"/></g>')
    A(f'<path d="{WS}" fill="none" stroke="{c["frame"]}" stroke-width="6.500" stroke-linejoin="round"/><path d="M-95 -284 Q-92 -288 -86 -289 C-40 -295 40 -295 86 -289 Q92 -288 95 -284" fill="none" stroke="{c["frameh"]}" stroke-width="1.800" transform="translate(0 -1.800)"/>')
    # interior mirror
    A(f'<path d="M0 -290V-279" stroke="{c["frame"]}" stroke-width="3"/><rect x="-15" y="-281" width="30" height="10" rx="4" fill="{c["frame"]}"/><rect x="-12.500" y="-279" width="25" height="6" rx="2.500" fill="{I("mir")}"/>')
    A(f'</g><g transform="translate(0 {TOP+9}) scale(.84) translate(0 200)">')
    # steering wheel
    A(f'<path d="M-84 -224 A24 19 0 0 1 -36 -224" transform="translate(4 -8)" fill="none" stroke="{c["black"]}" stroke-width="5"/>')
    # driver
    A(f'''<path d="M-99 -200 C-101 -224 -92 -236 -72 -240 L-42 -240 C-22 -236 -14 -224 -15 -200Z" fill="{c["shirt"]}"/><path d="M-40 -240 C-22 -236 -14 -224 -15 -200 H-34 C-32 -218 -34 -232 -40 -240Z" fill="{c["shirt2"]}"/>
<path d="M-67 -262 H-47 V-243 Q-57 -234 -67 -243Z" fill="{c["skin2"]}"/><path d="M-72 -241 Q-57 -230 -42 -241 L-45 -246 Q-57 -238 -69 -246Z" fill="{c["shirt"]}" stroke="{c["shirt2"]}" stroke-width="1.200"/>
<path d="M-80 -271 q-5 -1 -4.500 5 q.500 6 5.500 6.500Z" fill="{c["skin"]}"/><path d="M-34 -271 q5 -1 4.500 5 q-.500 6 -5.500 6.500Z" fill="{c["skin2"]}"/>
<path d="M-79.500 -266 C-83 -288 -74 -301 -57 -301 C-40 -301 -31 -288 -34.500 -266 C-35.500 -257 -40 -252 -45 -250 Q-57 -254 -69 -250 C-74 -252 -78.500 -257 -79.500 -266Z" fill="{c["hair"]}"/>
<path d="M-45 -250 C-40 -252 -35.500 -257 -34.500 -266 C-31 -288 -40 -301 -57 -301 C-46 -296 -42 -284 -44 -268 C-45 -260 -48 -254 -53 -252Z" fill="{c["hair2"]}"/>
<path d="M-76 -276 C-76 -290 -69 -297 -60 -298 C-67 -293 -71 -286 -71 -276Z" fill="{c["hair3"]}"/><path d="M-66 -284 C-65 -291 -61 -295 -56 -297 M-61 -262 C-62 -270 -61 -277 -58 -283" fill="none" stroke="{c["hair2"]}" stroke-width="1.600" stroke-linecap="round" opacity=".7"/>''')
    # passenger: shoulders, bare arm along the door, long blonde hair blown to the right
    A(f'''<path d="M19 -200 C17 -222 26 -233 42 -237 L72 -237 C90 -233 97 -222 97 -200Z" fill="{c["skin"]}"/><path d="M74 -236 C90 -232 97 -222 97 -200 H82 C84 -216 82 -228 74 -236Z" fill="{c["skin2"]}"/>
<path d="M24 -200 L25 -214 Q58 -220 91 -214 L92 -200Z" fill="{c["top"]}"/>''')
    # seats (in front of the people)
    for x in(-57,57):
        A(f'<path d="M{x-37} -190 C{x-39} -210 {x-36} -221 {x-26} -224 Q{x} -229 {x+26} -224 C{x+36} -221 {x+39} -210 {x+37} -190Z" fill="{I("seat")}"/><path d="M{x-29} -222.500 Q{x} -228 {x+29} -222.500" fill="none" stroke="{c["seat3"]}" stroke-width="2.200" stroke-linecap="round"/><path d="M{x-13} -224V-196M{x+13} -224V-196" stroke="{c["seat2"]}" stroke-width="1.600"/>')
    # long blonde hair, over the seat back, blown to the right
    HAIR='M37 -270 C35 -291 45 -303 60 -303 C76 -303 85 -291 85 -277 C92 -269 103 -267 116 -272 C112 -263 105 -258 98 -256 C110 -252 124 -254 137 -263 C131 -247 117 -239 103 -239 C111 -235 121 -235 131 -240 C122 -226 105 -220 92 -222 C92 -216 95 -211 100 -208 C90 -205 81 -207 76 -212 C74 -206 70 -201 64 -198 C61 -202 60 -206 60 -210 C56 -205 51 -202 45 -201 C45 -206 45 -210 46 -213 C40 -212 35 -214 31 -218 C36 -224 35 -232 35 -240 C35 -252 38 -258 37 -270Z'
    A(f'''<clipPath id="{id}hc"><path d="{HAIR}"/></clipPath><path d="{HAIR}" fill="{I("hr")}"/><g clip-path="url(#{id}hc)">
<path d="M85 -277 C74 -262 74 -248 84 -238 C80 -226 72 -216 58 -206 L70 -190 L150 -200 L150 -290Z" fill="{c["bl2"]}"/>
<path d="M85 -277 C79 -266 81 -256 92 -250 C104 -243 120 -247 140 -266 C130 -245 112 -239 96 -243 C80 -247 74 -260 85 -277Z" fill="{c["bl"]}"/>
<path d="M82 -246 C84 -234 96 -229 112 -232 C122 -234 128 -237 134 -243 C126 -226 108 -221 94 -225 C84 -228 79 -236 82 -246Z" fill="{c["bl"]}"/>
<path d="M78 -240 C74 -228 74 -216 84 -206 L102 -206 C92 -212 88 -220 90 -228 C85 -230 81 -234 78 -240Z" fill="{c["bl"]}"/>
<path d="M43 -272 C42 -288 50 -298 61 -299 C53 -290 51 -279 52 -266 C53 -250 44 -240 42 -224 C36 -238 44 -254 43 -272Z" fill="{c["bl3"]}"/></g>
<path d="M67 -298 C61 -283 66 -268 65 -253 C64 -238 57 -227 60 -211 M74 -293 C69 -279 73 -268 72 -254 C71 -240 67 -230 70 -216 M50 -262 C54 -248 46 -236 46 -216" fill="none" stroke="{c["bl4"]}" stroke-width="1.700" stroke-linecap="round" opacity=".7"/>''')
    A('</g>')
    # door mirrors (we see the glass)
    for s in(-1,1):
        A(f'<g transform="scale({s} 1) translate(143 {TOP+4}) scale(.84) translate(-143 200)"><path d="M128 -196 L149 -220 L160 -216 L144 -190Z" fill="{c["r3"]}"/><path d="M143 -240 Q144 -245 150 -245 H177 Q186 -245 186 -236 L183 -221 Q182 -216 176 -216 H151 Q145 -216 144 -222Z" fill="{c["r2"]}"/><path d="M144 -241 Q146 -245 150 -245 H177 Q184 -245 186 -239 Q165 -243 144 -241Z" fill="{c["deck0"]}"/><path d="M149 -237 H179 L176.500 -223 Q176 -220.500 173 -220.500 H153 Q150 -220.500 149.800 -223Z" fill="{I("mir")}"/><path d="M157 -237 H164 L158 -220.500 H152Z" fill="#fff" opacity=".45"/></g>')
    # --- body
    A(f'<g transform="translate(0 {TOP+205*BY}) scale(1 {BY})">')
    A(f'<path d="{BODY}" fill="{I("body")}"/>')
    # deck (top surface) with two fender crowns
    A(f'<path d="M-186 -170 C-178 -180 -166 -187 -150 -192 C-130 -199 -112 -203 -96 -205 C-40 -209 40 -209 96 -205 C112 -203 130 -199 150 -192 C166 -187 178 -180 186 -170 C130 -163 60 -160 0 -160 C-60 -160 -130 -163 -186 -170Z" fill="{I("deck")}"/>')
    A(f'<path d="M-181 -171 C-172 -182 -152 -190 -128 -194 C-140 -188 -147 -180 -150 -168.500 Z" fill="{c["hi"]}" opacity=".55"/><path d="M181 -171 C172 -182 152 -190 128 -194 C140 -188 147 -180 150 -168.500 Z" fill="{c["hi"]}" opacity=".28"/>')
    A(f'<path d="M-104 -204.500 C-108 -192 -112 -178 -114 -166" stroke="{c["r3"]}" stroke-width="1.800" fill="none"/><path d="M104 -204.500 C108 -192 112 -178 114 -166" stroke="{c["r3"]}" stroke-width="1.800" fill="none"/>')
    # louvred engine cover
    A(f'<path d="M-72 -199 Q0 -203 72 -199 L84 -168 Q0 -171.500 -84 -168Z" fill="{c["black"]}"/>')
    for k in range(5):
        t=k/4;y=-195+24*t;w=71+9.5*t;A(f'<path d="M{-w:.1f} {y:.1f} Q0 {y-3.6:.1f} {w:.1f} {y:.1f}" stroke="{c["r2"]}" stroke-width="{2.6+.7*t:.1f}" fill="none"/>')
    # tail lip
    A(f'<path d="M-193 -163 C-130 -156 -60 -154 0 -154 C60 -154 130 -156 193 -163 L186 -171.500 C130 -164 60 -161.500 0 -161.500 C-60 -161.500 -130 -164 -186 -171.500Z" fill="{c["r2"]}"/><path d="M-186 -171.500 C-130 -164 -60 -161.500 0 -161.500 C60 -161.500 130 -164 186 -171.500" fill="none" stroke="{c["edge"]}" stroke-width="2.200" opacity=".85"/><path d="M-195 -160 C-130 -153 -60 -151 0 -151 C60 -151 130 -153 195 -160 L193 -163.500 C130 -156.500 60 -154.500 0 -154.500 C-60 -154.500 -130 -156.500 -193 -163.500Z" fill="{c["r4"]}"/>')
    # rear panel
    A(f'<path d="M-190 -148 Q0 -140 190 -148 Q196 -148 196 -141 L193 -112 Q192 -105 185 -105 Q0 -99 -185 -105 Q-192 -105 -193 -112 L-196 -141 Q-196 -148 -190 -148Z" fill="{I("pan")}"/>')
    for k in range(5):
        y=-137+7*k;A(f'<path d="M-82 {y} Q0 {y+3} 82 {y}" stroke="{c["slat"]}" stroke-width="2.600" fill="none"/>')
    # bumper + plate
    A(f'<path d="M-197 -100 Q0 -92 197 -100 C194 -82 187 -66 178 -56 Q0 -50 -178 -56 C-187 -66 -194 -82 -197 -100Z" fill="{I("bump")}"/><path d="M-196 -99 Q0 -91 196 -99" fill="none" stroke="{c["hi"]}" stroke-width="2.200" opacity=".8"/><path d="M-186 -70 Q0 -63 186 -70" fill="none" stroke="{c["r4"]}" stroke-width="2" opacity=".6"/>')
    A(f'<path d="{BODY}" fill="{I("side")}"/>')
    for x in(-164,-119,119,164):
        A(rnd(x,-125,f'<circle cx="{x}" cy="-125" r="19" fill="#050409"/><circle cx="{x}" cy="-125" r="17.500" fill="none" stroke="{I("chr")}" stroke-width="2"/><circle cx="{x}" cy="-125" r="15" fill="{I("lamp")}"/><circle cx="{x}" cy="-125" r="8.500" fill="none" stroke="{c["lamp2"]}" stroke-width="1.600" opacity=".7"/><ellipse cx="{x-4.500}" cy="-131" rx="4.600" ry="3" fill="#fff" opacity=".85" transform="rotate(-24 {x-4.5} -131)"/>'))
    A('<g transform="translate(0 -80) scale(.92 1.12) translate(0 78.75)">');A(f'<rect x="-46" y="-91.500" width="92" height="26" rx="4" fill="{c["r4"]}"/><rect x="-43" y="-90" width="86" height="22.500" rx="2.500" fill="{"#FBF7EA" if not glow else "#EDE4D6"}" stroke="#2A2730" stroke-width="1.300"/>')
    # plate letters drawn as strokes, so no font is needed:  O U T R U N
    A('<g transform="translate(0 -78.750)" fill="none" stroke="#1D2B57" stroke-width="2.900" stroke-linejoin="round" stroke-linecap="round"><path d="M-33.500 -4.500H-30.500Q-29 -4.500 -29 -3V3Q-29 4.500 -30.500 4.500H-33.500Q-35 4.500 -35 3V-3Q-35 -4.500 -33.500 -4.500Z"/><path d="M-22.200 -4.500V3Q-22.200 4.500 -20.700 4.500H-17.700Q-16.200 4.500 -16.200 3V-4.500"/><path d="M-9.600 -4.500H-3.200M-6.400 -4.500V4.500"/><path d="M3.400 4.500V-4.500H7.800Q9.600 -4.500 9.600 -2.300Q9.600 0 7.800 0H3.400M6.800 .2L9.600 4.500"/><path d="M16.200 -4.500V3Q16.200 4.500 17.700 4.500H20.700Q22.200 4.500 22.200 3V-4.500"/><path d="M29 4.500V-4.500L35 4.500V-4.500"/></g>')
    A('</g>')
    # diffuser, fins, four exhaust pipes
    A(f'<path d="M-122 -56 Q0 -51 122 -56 L108 -27 Q104 -20 96 -20 H-96 Q-104 -20 -108 -27Z" fill="{c["black"]}"/><path d="M-122 -56 Q0 -51 122 -56" fill="none" stroke="{c["slat"]}" stroke-width="2"/>')
    for x in(-34,-17,0,17,34):A(f'<path d="M{x} -51V-20" stroke="{c["slat"]}" stroke-width="3"/>')
    for x in(-88,-62,62,88):A(rnd(x,-37,f'<circle cx="{x}" cy="-37" r="11.500" fill="{I("chr")}"/><circle cx="{x}" cy="-37" r="8" fill="#08070B"/><path d="M{x-6} -33 A8 8 0 0 0 {x+6} -33" fill="none" stroke="{c["slat"]}" stroke-width="1.600"/>'))
    if glow:
        for s in(-1,1):A(f'<ellipse cx="{s*142}" cy="-125" rx="92" ry="66" fill="{I("gl")}" style="mix-blend-mode:screen"/>')
    A('</g>')
    return ''.join(d),''.join(o)
if __name__=='__main__':
    a,b=car(DAY,'d');e,f=car(NIGHT,'n',True)
    open('t_car.svg','w').write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1000 680" width="1000" height="680"><defs>{a}{e}</defs><rect width="500" height="680" fill="#5F707B"/><rect x="500" width="500" height="680" fill="#1D2654"/></svg>'.replace('</svg>',f'<g transform="translate(250 330)">{b}</g><g transform="translate(750 330)">{f}</g><g transform="translate(250 620) scale(.75)">{b}</g><g transform="translate(750 620) scale(.75)">{f}</g></svg>'))
