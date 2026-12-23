import json,re,math,sys
P=['Main guns','Launch bays','Shield generator','Supply silos','Repair yard']
def ana(sd):
    d=json.load(open(f's{sd}.json')); ships=d['ships']
    stid=[k for k,v in ships.items() if v[1]=='STN'][0]
    fr=d['frames']; st=next(s for s in fr[0][1] if str(s[0])==stid); sx,sy=st[1],st[2]
    out={'seed':sd,'win':d['winner'],'h':d['hours']}
    ko=[]; 
    for e in d['log']:
        if e[1]==0 and 'STN' in e[4] and 'knocked out' in e[4]:
            for p in P:
                if p in e[4]: ko.append((round(e[0]/3600,2),p.split()[-1]))
    out['ko']=[k for k in ko if k[0]<30][:8]
    # attacker carriers hit / sunk by defender before first KO
    t0=ko[0][0]*3600 if ko else 30*3600
    out['first_ko_h']=ko[0][0] if ko else None
    cvhits=0; sunkA=[]; jam=0
    for e in d['log']:
        if e[0]>t0: break
        if e[1]==0 and re.search(r'torpedo hits? on \S+ \((carrier|light carrier)\)',e[4]): cvhits+=1
        if e[1]==0 and 'Good kill' in e[4] and re.search(r'\((carrier|light carrier|battleship)\)',e[4]): sunkA.append(e[4][12:60])
        if e[1]==0 and re.search(r'jamm',e[4],re.I): jam+=1
    out['def_hits_on_att_CV_before']=cvhits; out['att_capitals_sunk_before']=len(sunkA); out['jam_msgs_before']=jam
    # waves: frames where attacker bombers within 60 km of station
    waves=[]; last=-1e9
    for f in fr:
        t=f[0]
        bomb=[q for q in f[2] if q[0]==1 and q[4]==1 and q[5] in('bomber','heavy_bomber') and math.hypot(q[1]-sx,q[2]-sy)<60]
        if not bomb: continue
        if t-last>1800:
            esc=sum(q[3] for q in f[2] if q[0]==1 and q[4]==2 and math.hypot(q[1]-sx,q[2]-sy)<80)
            capnear=sum(q[3] for q in f[2] if q[0]==0 and q[5] not in('bomber','heavy_bomber','scout') and q[4] in(0,) and math.hypot(q[1]-sx,q[2]-sy)<80)
            fight_up=sum(q[3] for q in f[2] if q[0]==0 and q[5] not in('bomber','heavy_bomber','scout'))
            defstrike=sum(q[3] for q in f[2] if q[0]==0 and q[4]==1)
            waves.append(dict(t=round(t/3600,2),bombers=sum(q[3] for q in bomb),escort=esc,def_cap_near=capnear,def_fighters_up=fight_up,def_strike_out=defstrike))
        last=t
    out['waves']=waves[:4]
    return out
for sd in map(int,sys.argv[1:]):
    o=ana(sd); print(o['seed'],o['win'],o['h'],'firstKO',o['first_ko_h'],'defhitsCV',o['def_hits_on_att_CV_before'],'attCapSunk',o['att_capitals_sunk_before'],'jam',o['jam_msgs_before'])
    print('   KO',o['ko'])
    for w in o['waves']: print('   wave',w)
