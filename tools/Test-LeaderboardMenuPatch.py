"""Independently verify the local leaderboards' menu script against the original bytecode: no Gamer Card (X) and no
My Scores (Y) in either footer, both buttons do nothing, the boards always open on the top scores, the rest unchanged.

  python tools/Test-LeaderboardMenuPatch.py --probe <build>/pc_menu_patch_probe.exe --data-root <folder with private/assets>
"""
import argparse,hashlib,json,struct,subprocess,tempfile
from pathlib import Path
from smos_bytecode import decode
root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--probe',type=Path,default=root/'out/build/win-amd64-release/pc_menu_patch_probe.exe')
parser.add_argument('--data-root',type=Path,default=root)
parser.add_argument('--report',type=Path,default=None)
args=parser.parse_args()
probe=args.probe.resolve()
asset=args.data_root/'private/assets/PL_XB/Scripts/frontend.sbn'
package=asset.read_bytes();original=package[0x960:0x960+7562]
u=lambda b,p:struct.unpack_from('>I',b,p)[0]
code=lambda b:{i['offset']+80:i for i in decode(b[80:80+u(b,16)])}
def labels(b):
    link=u(b,24)+4+13*8;array=link+u(b,link)
    result=[]
    for p in range(array+16,array+16+u(b,array)*8,8):
        text=(p+u(b,p))&0xffffffff
        result.append(b[text:b.index(0,text)].decode())
    return result
# Left out by a branch over them: the X and Y rows of the footer with Select and Back and of the one with Back, and the
# four places that write the Y row's label (two at the start, two after Y).
skipped=[(0x589,0x59f),(0x59f,0x5b5),(0x5d5,0x5eb),(0x5eb,0x601),(0xc1c,0xc29),(0xc29,0xc36),(0xea1,0xeae),(0xeae,0xebb)]
inside=lambda p:any(a<=p<b for a,b in skipped)
# Same instruction, another operand: the rows of each footer, and the input masks of X and Y.
changed={0x5b5:'080000000002',0x601:'080000000001',0xe59:'0000',0xe79:'0000'}
with tempfile.TemporaryDirectory(prefix='leaderboard-test-') as temp:
    source=Path(temp)/'original.bin';output=Path(temp)/'patched.bin'
    source.write_bytes(original)
    subprocess.run([str(probe),str(source),str(output)],check=True,capture_output=True)
    patched=output.read_bytes()
    assert len(patched)==len(original)
    before,after=code(original),code(patched)
    for p,i in before.items():
        if inside(p):continue
        if p in changed:assert after[p]=={**i,'operands':changed[p]} and i['operands']!=changed[p]
        else:assert after[p]==i,hex(p)
    for a,b in skipped:
        assert after[a]['opcode']==0x15 and after[a]['target']+80==b
        assert all(i['opcode']==0x18 or i==before.get(p) for p,i in after.items() if a<p<b)  # what is left there never runs
    assert all(p in before or inside(p) for p in after)
    for i in [*before.values(),*after.values()]:
        if 'target'in i:assert not any(a<i['target']+80<b for a,b in skipped)
    # Evaluate the actual footer-building instructions, including arrays and
    # branches, to prove which icon/text descriptors are left.
    def footers(ops):
        pc=0x55d;stack=[];variables={}
        while pc<0x60b:
            i=ops[pc];op=i['opcode'];operands=bytes.fromhex(i['operands']);pc+=i['size']
            if op==2:stack.append(int.from_bytes(operands,'big'))
            elif op==0x22:
                n=int.from_bytes(operands[1:],'big');values=stack[-n:];del stack[-n:];stack.append(values)
            elif op==0x27:variables[int.from_bytes(operands,'big')]=stack.pop()
            elif op==0x15:pc=i['target']+80
            else:raise AssertionError(f'Unexpected executed footer opcode {op:x}')
        assert not stack
        return variables
    previous,current=footers(before),footers(after)
    # Original: Select, Back, Gamer Card (X), My Scores (Y); the second footer has no Select.
    assert [v[2] for v in previous[12]]==[0xa96f5fbe,0x88d78eb4,0x428c46f6,0x8b979764]
    assert [v[2] for v in previous[13]]==[0x88d78eb4,0x428c46f6,0x8b979764]
    assert current=={12:previous[12][:2],13:previous[13][:1]}
    # Nothing that runs writes into a row that isn't there any more (op 28 stores into an array's row).
    assert not [hex(p) for p,i in after.items() if i['opcode']==0x28 and i['operands'] in ('02000c','02000d')]
    # X and Y: the input is tested against 0, so the branch over the action is always taken.
    for p,end in [(0xe59,0xe77),(0xe79,0xf15)]:
        assert after[p]['opcode']==0x52 and int(after[p]['operands'],16)==0
        assert after[p+3]['opcode']==0x4c
        assert after[p+4]['opcode']==0x14 and after[p+4]['target']+80==end
    card_calls=[p for p,i in after.items() if i.get('native_index')==61]
    assert card_calls==[0xe6b] and 0xe60<=card_calls[0]<0xe77
    # The boards open on filter 0, the top scores: it is stored at the start and when a board opens. Only the action of Y
    # ever stored another one (variable 0x15), and nothing else jumps into that.
    stores=[p for p,i in after.items() if i['opcode']==0x27 and i['operands']=='0015']
    assert stores==[0x641,0xc19,0xe85,0xe9e]
    for p in stores[:2]:assert after[p-2]['opcode']==0x51 and after[p-2]['operands']=='00'
    assert not [p for p,i in after.items() if 'target'in i and 0xe80<=i['target']+80<0xebb and not 0xe80<=p<0xebb]
    # The list of filters has no Xbox LIVE friends either.
    assert labels(original)==['LEGEND_FILTER_MINE','LEGEND_FILTER_FRIENDS','LEGEND_FILTER_GLOBAL']
    assert labels(patched)==['LEGEND_FILTER_MINE','LEGEND_FILTER_GLOBAL']
    assert u(patched,0x1cd0)==u(patched,0x1cd4)==2
    for i,bad in enumerate((original[:-1],bytes(len(original)),original[:99]+b'\xff'+original[100:])):
        source.write_bytes(bad);badout=Path(temp)/f'bad{i}.bin'
        assert subprocess.run([str(probe),str(source),str(badout)],capture_output=True).returncode!=0
        assert not badout.exists()
    assert asset.read_bytes()==package
    report={'default':'local top scores','friends_filter_removed':True,'footer_rows_left':[len(current[12]),len(current[13])],
        'gamer_card_x_removed':True,'my_scores_y_removed':True,
        'original_instructions_unchanged':sum(not inside(p) and p not in changed for p in before),
        'original_branches_checked':sum('target'in i for i in before.values()),'malformed_scripts_rejected':3,
        'assets_preserved':True,'patched_sha256':hashlib.sha256(patched).hexdigest()}
    if args.report:args.report.write_text(json.dumps(report,indent=2))
    print(json.dumps(report,indent=2))
