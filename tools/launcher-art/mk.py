from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from fontTools import subset
U=list(range(0x20,0x7f))+list(range(0xa0,0x180))+[0x2013,0x2014,0x2018,0x2019,0x201c,0x201d,0x2026,0x2022,0xb7]
def out(f,name,file):
    o=subset.Options();o.name_IDs=[0,13,14];o.layout_features=['kern','liga','mark','mkmk','ccmp'];o.hinting=True;o.notdef_outline=True
    if 'Night' in name:
        from fontTools.ttLib.removeOverlaps import removeOverlaps as ro;ro(f)
    s=subset.Subsetter(o);s.populate(unicodes=U);s.subset(f)
    # No STAT (left by the variable-font instancer): with it Windows names the family from its axis values
    # ("OutRun Launcher Night 500 Mediu"), the lookup misses and the launcher falls back to Segoe UI.
    if 'STAT' in f:del f['STAT']
    n=f['name']
    for i,t in((1,name),(2,'Regular'),(3,name+' 1'),(4,name),(6,name.replace(' ',''))):n.setName(t,i,3,1,0x409);n.setName(t,i,1,0,0)
    f['head'].macStyle=0;f['OS/2'].fsSelection=(f['OS/2'].fsSelection&~0x21&~0x100)|0x40;f['OS/2'].usWeightClass=400;f['post'].italicAngle=0
    f.save('../setup/portable/launcher/'+file)
for w,k in((400,'Regular'),(500,'Medium'),(600,'SemiBold')):out(TTFont(f'Kanit-{k}.ttf'),f'OutRun Launcher Day {w}',f'day-{w}.ttf')
out(TTFont('Kanit-ExtraBoldItalic.ttf'),'OutRun Launcher Day 800','day-800.ttf')
from fontTools.ttLib.removeOverlaps import removeOverlaps
for w in(500,600):out(instancer.instantiateVariableFont(TTFont('Exo2.ttf'),{'wght':w}),f'OutRun Launcher Night {w}',f'night-{w}.ttf')
out(instancer.instantiateVariableFont(TTFont('Exo2-Italic.ttf'),{'wght':900}),'OutRun Launcher Night 900','night-900.ttf')
