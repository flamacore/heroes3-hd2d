# The hidden test game's remote control. h3.py start [ENV=VAL..] | stop | "command; command; ..."
#   shot NAME: the game's own picture -> work\NAME.png; hd NAME [1]: ours (1: and its layers)
import ctypes as C,os,sys,glob,shutil,time,struct
from ctypes import wintypes as W
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RUN=os.environ.get('H3_RUN',ROOT+r'\run'); NAME=os.environ.get('H3_NAME','a'); EXE=os.environ.get('H3_EXE','h3hota HD.exe'); MOD=os.environ.get('H3_MOD') # (ERA: its mod folder to run from, as a plugin)
class SI(C.Structure): _fields_=[('cb',W.DWORD),('r',W.LPWSTR),('desk',W.LPWSTR),('title',W.LPWSTR)]+[(n,W.DWORD) for n in 'x y xs ys xc yc fill flags'.split()]+[('show',W.WORD),('cb2',W.WORD),('r2',C.c_void_p),('i',W.HANDLE),('o',W.HANDLE),('e',W.HANDLE)]
class PI(C.Structure): _fields_=[('p',W.HANDLE),('t',W.HANDLE),('pid',W.DWORD),('tid',W.DWORD)]
def stop():
    try: Pipe(.3)('quit')
    except SystemExit: pass
def start(env={}):
    stop()
    u,k=C.WinDLL('user32',use_last_error=True),C.WinDLL('kernel32',use_last_error=True)
    u.CreateDesktopW.restype=W.HANDLE; u.CreateDesktopW.argtypes=[W.LPCWSTR,W.LPCWSTR,C.c_void_p,W.DWORD,W.DWORD,C.c_void_p]
    if not u.CreateDesktopW('h3hd',None,None,0,0x1ff,None): raise SystemExit('no desktop: %d'%C.get_last_error())
    at=MOD or RUN
    for f,to in ((os.environ.get('H3_DLL',r'build\test\ddraw.dll'),MOD+r'\EraPlugins\Heroes3D.dll' if MOD else RUN+r'\ddraw.dll'),(r'helper\bin\h3rt.exe',at),(r'helper\bin\h3rt_nvngx.dll_forwarder.dll',at)): # (the last game and its helper may still be closing)
        for t in range(50):
            if not os.path.exists(ROOT+'\\'+f): break
            try: shutil.copy(ROOT+'\\'+f,to); break
            except PermissionError: time.sleep(.1)
        else: raise SystemExit(f+' is in use')
    e=dict(os.environ,H3HD_TEST=NAME,**env); e['__COMPAT_LAYER']='RunAsInvoker'
    s=SI(cb=C.sizeof(SI),desk='winsta0\\h3hd'); p=PI()
    if not k.CreateProcessW(RUN+'\\'+EXE,None,None,None,False,0x400|0x8|0x200,C.create_unicode_buffer('\0'.join('%s=%s'%i for i in sorted(e.items()))+'\0\0'),RUN,C.byref(s),C.byref(p)): raise SystemExit('not started: %d'%C.get_last_error())
    return p.pid
class Pipe:
    def __init__(s,wait=30):
        t=time.time()
        while 1:
            try: s.f=open(r'\\.\pipe\h3hd_'+NAME,'r+b',0); return
            except OSError:
                if time.time()-t>wait: raise SystemExit('no game: '+log()[-600:])
                time.sleep(.1)
    def __call__(s,c):
        try:
            s.f.write(c.encode()+b'\n'); r=b''
            while not r.endswith(b'\n'):
                x=s.f.read(1)
                if not x: return 'gone'
                r+=x
            return r.decode('latin1').strip()
        except OSError: return 'gone'
def log():
    try: return open(RUN+(r'\Debug\Era\log.txt' if MOD else r'\h3hd.log'),errors='replace').read()
    except OSError: return ''
def shot(p,name):
    from PIL import Image
    r=p('shot '+RUN+r'\shot.raw')
    if r!='ok': return r
    d=open(RUN+r'\shot.raw','rb').read(); w,h=struct.unpack('<2i',d[:8])
    Image.frombytes('RGB',(w,h),d[8:],'raw','BGRX').save(ROOT+r'\work\%s.png'%name); return '%dx%d'%(w,h)
def hd(p,a): # hd NAME [1: the layers too]: what the player sees
    from PIL import Image
    a=a.split(); base=ROOT+'\\work\\'+a[0]
    for f in glob.glob(base+'*.bmp'): os.remove(f)
    r=p('hd %s.bmp %s'%(base,' '.join(a[1:])))
    if not glob.glob(base+'*.bmp'): sys.exit('no picture came')
    for f in glob.glob(base+'*.bmp'): Image.open(f).save(f[:-3]+'png',compress_level=1); os.remove(f)
    return r
if __name__=='__main__':
    a=sys.argv[1:]
    if a[0]=='start': print('pid',start(dict(x.split('=',1) for x in a[1:]))); a=['frames']
    if a[0]=='stop': stop(); sys.exit()
    p=Pipe()
    for c in ' '.join(a).split(';'):
        c=c.strip()
        if not c: continue
        if c.startswith('sleep'): time.sleep(float(c.split()[1])); continue
        r=shot(p,c.split()[1]) if c.startswith('shot ') else hd(p,c[3:]) if c.startswith('hd ') else p(c)
        print(c[:60],'->',r[:3000])
        if r=='gone': print(log()[-1500:]); break
