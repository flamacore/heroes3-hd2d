# The installer on made-up game folders, without a window: python tools/setup_test.py
import hashlib, http.server, os, shutil, subprocess, sys, tempfile, threading, time
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'dist', 'heroes3-hd2d-setup.exe')
OURS = {'ddraw.dll': 'build/ddraw.dll', 'h3rt.exe': 'helper/bin/h3rt.exe', 'h3rt_nvngx.dll_forwarder.dll': 'helper/bin/h3rt_nvngx.dll_forwarder.dll'}
SET = os.path.join('_HD3_Data', 'Settings')
DD = os.path.join('_HD3_Data', 'ddraw.dll')
TEXT = '<Lang> = 1\r\n<Graphics.v2.Mode> = %s\r\n<Name> = J\xfcrgen \xa9\r\n'.encode('latin1')
top = tempfile.mkdtemp(prefix='h3hd-setup-')
n = 0

def rd(*p): return open(os.path.join(*p), 'rb').read()
def wr(b, *p): open(os.path.join(*p), 'wb').write(b)
def run(*a):
    r = subprocess.run([EXE, *a, '--quiet'], capture_output=True, timeout=30)
    return r.returncode, r.stdout.decode('utf8').strip()
def game(name, mode=b'5', ini=True, exe=True, of='hota', hd=' HD.exe'): # (hd: HD Mod lets the player choose that name)
    d = os.path.join(top, name); os.makedirs(os.path.join(d, SET), exist_ok=True)
    if exe: wr(b'x', d, '_HD3_Data', 'Heroes3.exe'); wr(b'x', d, 'HD_Launcher.exe') # (HD Mod's own, whatever the game)
    if exe and of != 'sod': wr(b'x', d, 'h3%s' % of + hd)
    wr(b'x', d, 'Heroes3.exe' if of == 'sod' else 'h3%s.exe' % of)
    for k in ('hota', 'era', 'sod'): wr(TEXT.replace(b'%s', b'-1'), d, SET, '#default#%s.ini' % k) # (HD Mod brings them all)
    if ini: wr(TEXT.replace(b'%s', mode), d, SET, of + '.ini')
    return d
def all_of(d): return {os.path.relpath(os.path.join(p, f), d): rd(p, f) for p, _, fs in os.walk(d) for f in fs}
def ours(d, both=False): return all(rd(d, f) == rd(ROOT, s) for f, s in OURS.items()) and both == os.path.exists(os.path.join(d, DD)) and (not both or rd(d, DD) == rd(d, 'ddraw.dll'))
def ok(what, c, *info):
    global n
    n += not c
    print('ok  ' if c else 'BAD ', what, *([] if c else info))

try:
    d = game('Heroes 3 \u0416\u00fc\u540d (test)'); was = all_of(d)
    r = run('--install', d + '\\')
    ok('install: spaces, other alphabets', r[0] == 0 and ours(d) and rd(d, SET, 'hota.ini') == TEXT.replace(b'%s', b'4'), r)
    wr(rd(d, SET, 'hota.ini') + b'<New> = 7\r\n', d, SET, 'hota.ini'); wr(b'old', d, 'h3rt.exe')
    r = run('--install', d)
    ok('update: the first back-up stays', r[0] == 0 and ours(d) and rd(d, SET, 'hota.ini.before-hd') == was[os.path.join(SET, 'hota.ini')] and not os.path.exists(os.path.join(d, 'ddraw.dll.before-hd')), r)
    wr(b'l', d, 'h3hd.log'); r = run('--remove', d); was[os.path.join(SET, 'hota.ini')] += b'<New> = 7\r\n'
    ok('remove: as before, later settings kept', r[0] == 0 and all_of(d) == was, r, sorted(set(all_of(d)) ^ set(was)))
    ok('remove twice does nothing', run('--remove', d)[0] == 0 and all_of(d) == was)

    d = game('wog', of='era'); was = all_of(d); r = run('--install', d)
    ok('Wake of Gods: sent to the mod, nothing changed', r[0] == 1 and 'heroes3-hd2d-era' in r[1] and all_of(d) == was, r)
    for f, s in OURS.items(): shutil.copyfile(os.path.join(ROOT, s), os.path.join(d, f)) # (as our versions up to 0.1.11 left it)
    wr(rd(d, SET, 'era.ini'), d, SET, 'era.ini.before-hd'); wr(TEXT.replace(b'%s', b'4'), d, SET, 'era.ini'); wr(b'sun=2', d, 'h3hd.ini')
    r = run('--remove', d); ok('... and removed, but the settings stay for the mod', r[0] == 0 and all_of(d) == {**was, 'h3hd.ini': b'sun=2'}, r)
    d = game('both'); game('both', b'0', of='era'); was = all_of(d); r = run('--install', d)
    ok('both in one folder: both set', r[0] == 0 and rd(d, SET, 'era.ini') == rd(d, SET, 'hota.ini') == TEXT.replace(b'%s', b'4'), r)
    r = run('--remove', d); ok('... and both back as they were', r[0] == 0 and all_of(d) == was, r)
    d = game('wog without HD Mod', exe=False, of='era'); r = run('--install', d); ok('Wake of Gods without HD Mod: refused, with its address', r[0] == 1 and 'heroes3hd/eng/download' in r[1], r)

    d = game('complete', ini=False, of='sod'); was = all_of(d); r = run('--install', d)
    ok("Complete: installed, also beside HD Mod's copy of the game", r[0] == 0 and ours(d, True) and rd(d, SET, 'sod.ini') == TEXT.replace(b'%s', b'4') and not os.path.exists(os.path.join(d, SET, 'hota.ini')), r)
    r = run('--install', d); ok('... updated', r[0] == 0 and ours(d, True) and not [f for f in all_of(d) if 'ddraw.dll.' in f], r)
    r = run('--remove', d); was[os.path.join(SET, 'sod.ini')] = TEXT.replace(b'%s', b'-1'); ok('... and removed', r[0] == 0 and all_of(d) == was, r, sorted(set(all_of(d)) ^ set(was)))
    d = game('complete with a wrapper', of='sod'); wr(b'theirs', d, DD); was = all_of(d); r = run('--install', d); ok("... a ddraw.dll in there is put aside", r[0] == 0 and ours(d, True), r); r = run('--remove', d); ok('... and comes back', r[0] == 0 and all_of(d) == was, r)
    d = game('hota and complete'); game('hota and complete', b'0', of='sod'); was = all_of(d); r = run('--install', d); ok('Horn of the Abyss and Complete played in one folder: both', r[0] == 0 and ours(d, True) and rd(d, SET, 'sod.ini') == rd(d, SET, 'hota.ini') == TEXT.replace(b'%s', b'4'), r)
    r = run('--remove', d); ok('... and both back as they were', r[0] == 0 and all_of(d) == was, r)
    d = game('complete without HD Mod', exe=False, of='sod'); was = all_of(d); r = run('--install', d); ok('Complete without HD Mod: refused, with its address', r[0] == 1 and 'heroes3hd/eng/download' in r[1] and all_of(d) == was, r)

    d = game('wrapper'); wr(b'another wrapper', d, 'ddraw.dll'); was = all_of(d)
    r = run('--install', d); ok("another program's ddraw.dll is put aside", r[0] == 0 and ours(d) and rd(d, 'ddraw.dll.before-hd') == b'another wrapper', r)
    wr(b'came later', d, 'ddraw.dll'); r = run('--install', d); ok('... also when it came later', ours(d) and rd(d, 'ddraw.dll.before-hd') == b'came later', r)
    run('--remove', d); ok('... and comes back', rd(d, 'ddraw.dll') == b'came later' and set(all_of(d)) == set(was))
    run('--install', d); wr(b'not ours', d, 'ddraw.dll'); run('--remove', d); ok('remove leaves a ddraw.dll that is not ours', rd(d, 'ddraw.dll') == b'not ours')

    d = game('never started', ini=False); r = run('--install', d); ok('hota.ini not there yet', r[0] == 0 and rd(d, SET, 'hota.ini') == TEXT.replace(b'%s', b'4'), r)
    d = game('no HD Mod', exe=False); was = all_of(d); r = run('--install', d); ok('no HD Mod: refused, with its address', r[0] == 1 and 'heroes3hd/eng/download' in r[1] and all_of(d) == was, r)
    d = game('no settings yet', ini=False); os.remove(os.path.join(d, SET, '#default#hota.ini')); r = run('--install', d); ok('HD Mod never started: says so', r[0] == 1 and 'HD_Launcher' in r[1], r)
    d = game('another name', hd='_HD.exe'); was = all_of(d); r = run('--install', d); ok("HD Mod's program has another name", r[0] == 0 and ours(d) and rd(d, SET, 'hota.ini') == TEXT.replace(b'%s', b'4'), r)
    r = run('--remove', d); ok('... and removed', r[0] == 0 and all_of(d) == was, r)
    r = run('--install', os.path.join(top, 'nowhere')); ok('no such folder: refused', r[0] == 1, r)
    d = game('old'); wr(b'<Lang> = 1\r\n', d, SET, 'hota.ini'); was = all_of(d); r = run('--install', d); ok('HD Mod too old: refused, nothing touched', r[0] == 1 and all_of(d) == was, r)
    d = game('empty value', b''); r = run('--install', d); ok('no value: set', rd(d, SET, 'hota.ini') == TEXT.replace(b'%s', b'4'), r)

    d = game('inside'); e = shutil.copy(EXE, d); r = subprocess.run([e, '--install', d, '--quiet'], capture_output=True, timeout=30); ok('started from the game folder', r.returncode == 0 and ours(d), r)
    d = game('running', hd='_HD.exe'); e = game('elsewhere')
    shutil.copy(os.path.join(os.environ['SystemRoot'], 'System32', 'PING.EXE'), os.path.join(d, 'h3hota_HD.exe')); was = all_of(d)
    p = subprocess.Popen([os.path.join(d, 'h3hota_HD.exe'), '-n', '30', '127.0.0.1'], stdout=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW); time.sleep(.5)
    r = run('--install', d); ok('the game is running: refused', p.poll() is None and r[0] == 1 and all_of(d) == was, r)
    ok('another copy is running: fine', run('--install', e)[0] == 0 and ours(e)); p.kill(); p.wait()

    d = game('locked'); run('--install', d); h = open(os.path.join(d, 'h3rt.exe'), 'rb'); r = run('--install', d); h.close(); ok('a file in use: says so, leaves no rests', r[0] == 1 and 'h3rt.exe' in r[1] and ours(d) and not [f for f in all_of(d) if f.endswith('.new')], r)

    real = os.path.join(ROOT, 'run', 'nvngx_dlss.dll') # NVIDIA's, for testing only
    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(s):
            b = b'not it' * 1000 if 'bad' in s.path else rd(real)
            s.send_response(200); s.send_header('Content-Length', len(b)); s.send_header('Cache-Control', 'no-store'); s.end_headers(); s.wfile.write(b)
        def log_message(s, *a): pass
    if os.path.exists(real):
        w = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H); threading.Thread(target=w.serve_forever, daemon=True).start(); u = 'http://127.0.0.1:%d/' % w.server_port
        d = game('dlss'); r = run('--install', d, '--dlss', u + 'good.dll'); ok('DLSS: fetched', r[0] == 0 and rd(d, 'nvngx_dlss.dll') == rd(real), r)
        run('--remove', d); ok('... and removed again', not os.path.exists(os.path.join(d, 'nvngx_dlss.dll')))
        wr(b'my own', d, 'nvngx_dlss.dll'); r = run('--install', d, '--dlss', u + 'good2.dll'); run('--remove', d); ok("the player's own DLSS file stays", r[0] == 0 and rd(d, 'nvngx_dlss.dll') == b'my own', r)
        d = game('dlss bad'); r = run('--install', d, '--dlss', u + 'bad.dll'); ok('DLSS: a wrong file is thrown away, the rest is in', r[0] == 2 and ours(d) and not [f for f in all_of(d) if 'nvngx_dlss' in f], r)
        w.shutdown(); w.server_close(); d = game('dlss off'); r = run('--install', d, '--dlss', u + 'gone.dll'); ok('DLSS: no connection, the rest is in', r[0] == 2 and ours(d) and not [f for f in all_of(d) if 'nvngx_dlss' in f], r)
    else: print('skip DLSS: no', real)
finally:
    shutil.rmtree(top, ignore_errors=True) # (made above)
print('setup ->', 'ok' if not n else '%d bad' % n)
sys.exit(n > 0)
