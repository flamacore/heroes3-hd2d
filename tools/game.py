# to the first map: python tools/game.py [MAP=its file's name] [ENV=VAL ..] [-- commands]
import sys,time,os,shutil,h3
a=sys.argv[1:]; i=a.index('--') if '--' in a else len(a)
env=dict(x.split('=',1) for x in a[:i]); one=env.pop('MAP','')
h3.stop(); time.sleep(.3)
M,ALL=h3.RUN+r'\Maps',h3.RUN+r'\MapsAll' # (the game offers the first of its list: with MAP, the only one)
if os.path.isdir(ALL): shutil.rmtree(M); os.rename(ALL,M)
if one: os.rename(M,ALL); os.mkdir(M); shutil.copy(ALL+'\\'+one+'.h3m',M)
GW,GH=[int(v) for v in env.pop('H3_GAME','1770x996').split('x')] # HD Mod's resolution
def at(x,y): return 'click %d %d'%(x+(GW-800)//2,y+(GH-600)//2) # in the middle's 800 x 600
h3.start(env); p=h3.Pipe()
t=time.time()
def wait(c,ok,n=20):
    e=time.time()+n
    while time.time()<e:
        if ok(p(c)): return True
        time.sleep(.15)
if not wait('frames',lambda r:r.isdigit() and int(r)>3): sys.exit('no picture: '+h3.log()[-600:])
time.sleep(1.2)
p(at(648,82)); time.sleep(1); p(at(648,82)); time.sleep(1.3)
for _ in range(4): # (Begin may come too early)
    p(at(496,555))
    if wait('mouse',lambda r:r.startswith('tile') and all(abs(int(x))<300 for x in r[5:].split(',')[:2]) and not p('dialog').endswith('00000000'),4): break # (and the map's window is there: the mouse alone can say so in the menu)
else: h3.shot(p,'stuck'); sys.exit('never got into the game: work/stuck.png'); 
n=0; e=time.time()+12
while n<5 and time.time()<e: # the letters at the start of a game
    if p('dialog').startswith('open'): n=0; time.sleep(.3); p('key 0x0d')
    else: n+=1
    time.sleep(.25)
print('in the game after %.1f s'%(time.time()-t))
for c in ' '.join(a[i+1:]).split(';'):
    c=c.strip()
    if not c: continue
    if c.startswith('sleep'): time.sleep(float(c.split()[1])); continue
    r=h3.shot(p,c.split()[1]) if c.startswith('shot ') else h3.hd(p,c[3:]) if c.startswith('hd ') else p(c)
    print(c[:60],'->',r[:1500])
bad=[l for l in h3.log().splitlines(1) if 'failed' in l]
if bad: sys.exit('IN THE LOG: '+''.join(bad[:4]))
