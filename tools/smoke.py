"""Before a release: each of the three games, hidden and silent, starts a map, opens a town and starts a siege. Every shader has to
compile with every art filter, and the town has to look like the game's own painting of it. All at once, under a minute.
  python tools/smoke.py [hota|era|com ..]     exit code 1 and what's wrong, or "smoke -> ok"
"""
import os, re, subprocess, sys, time
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAMES = { # the test copies: folder, exe, where our DLL goes, the map
    'hota': ('run', 'h3hota HD.exe', '', '[HotA] Daggerwin Valley'),
    'era': (r'work\era', 'h3era hd.exe', r'Mods\Heroes3D\EraPlugins\Heroes3D.dll', 'Arrogance'),
    'com': (r'work\comhd', 'Heroes3 HD.exe', r'_HD3_Data\ddraw.dll', '')}

def alike(ours, theirs): # two pictures of the same thing, coarsely: 1, of different ones: about 0
    import numpy as np
    a, b = [np.asarray(i.convert('L').resize((40, 18)), float).ravel() for i in (ours, theirs)]
    return float(np.corrcoef(a, b)[0, 1]) if a.std() > 1 and b.std() > 1 else 0.

def one(name):
    import h3 # (its folder and pipe are in the environment)
    from PIL import Image
    folder, _, dll, map_ = GAMES[name]
    bad = []
    r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'game.py')] + (['MAP=' + map_] if map_ else []) + ['H3HD_SIZE=1280x800', 'H3HD_SHADERS=1', '--', 'check'], cwd=ROOT, capture_output=True, text=True)
    if r.returncode or 'check -> ok' not in r.stdout: bad.append('the map: ' + (r.stdout + r.stderr).strip()[-700:])
    else:
        p = h3.Pipe(5)
        def until(ok, n=8):
            e = time.time() + n
            while time.time() < e:
                if ok(): return True
                time.sleep(.1)
        if not until(lambda: ' tiles, level' in p('stats')): bad.append('not on the map')
        for _ in range(3): # the town at the top of the list
            for _ in range(2): p('click 1740 212'); time.sleep(.15)
            if until(lambda: p('dialog').startswith('open'), 3): break
        time.sleep(2.5) # (its depth is made)
        for f in (2, 6, 0): p('set town_filter %d' % f); time.sleep(.4)
        for what in ('hd', 'shot'): getattr(h3, what)(p, 'smoke_%s_%s' % (name, what))
        ours, theirs = [Image.open(os.path.join(ROOT, 'work', 'smoke_%s_%s.png' % (name, w))) for w in ('hd', 'shot')]
        k = alike(ours.crop((0, 0, 1280, 600)), theirs.crop((535, 207, 1235, 535))) # (what the camera sees of it: .67 to .96, an empty town 0)
        if k < .5: bad.append('the town is not what the game paints: %.2f (work/smoke_%s_*.png)' % (k, name))
        for _ in range(4):
            p('key 0x1b')
            if until(lambda: not p('dialog').startswith('open'), 1): break
        p('poke %x 0' % (int(p('u32 0x699420').split()[0], 16) + 0x539c)) # (1 by itself. With some of WoG's mods it's 0: battles were all pink)
        p('battle 10 10 0 0 20 2 20 12 3 5 / 14 20 16 15 26 2')
        if not until(lambda: '112x80 tiles' in p('stats') or (name == 'era' and p('key 0x0d') and time.sleep(.4)), 14): bad.append('no battle, dialog %s (work/smoke_%s_stuck.png)' % (p('dialog'), name)), h3.shot(p, 'smoke_%s_stuck' % name) # (its scripts have notices)
        time.sleep(1.5)
        if p('check') != 'ok': bad.append('check in the battle failed')
        if 'gone' in p('stats'): bad.append('the game is gone')
        p('quit'), p.f.close()
        print(name, 'town like the painting: %.2f' % k)
    bad += [l.strip() for l in h3.log().splitlines() if re.search('failed|CRASH', l)][:6]
    h3.stop()
    if bad: sys.exit(name + ': ' + '\n  '.join(bad))

if __name__ == '__main__':
    if sys.argv[1:2] == ['-']: one(sys.argv[2]); sys.exit()
    todo = {}
    for n in sys.argv[1:] or GAMES:
        folder, exe, dll, _ = GAMES[n]
        run = os.path.join(ROOT, folder)
        if not os.path.exists(os.path.join(run, exe)): sys.exit('no test copy of the game in ' + run)
        env = dict(os.environ, H3_NAME='smoke_' + n, H3_RUN=run, H3_EXE=exe)
        if n == 'era': env['H3_MOD'] = os.path.join(run, r'Mods\Heroes3D')
        if n == 'com': subprocess.run(['cmd', '/c', 'copy', '/y', os.path.join(ROOT, os.environ.get('H3_DLL', r'build\test\ddraw.dll')), os.path.join(run, dll)], stdout=subprocess.DEVNULL, check=True)
        todo[n] = subprocess.Popen([sys.executable, __file__, '-', n], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    out = {n: (q.communicate()[0].strip(), q.returncode) for n, q in todo.items()}
    for n, (t, _) in out.items(): print(t)
    if any(c for _, c in out.values()): sys.exit('smoke -> BAD')
    print('smoke -> ok')
