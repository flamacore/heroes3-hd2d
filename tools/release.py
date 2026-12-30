"""One release for every repository. The version comes from src/version.h; build.bat and helper\\build.bat first.

  python tools/release.py                  packs, tests, fills the ERA mod's repository, says what is behind. Publishes nothing
  python tools/release.py publish NOTES.md heroes3-hd2d (commit everything before) and heroes3-hd2d-era, the same files in both
  python tools/release.py vcmi FOLDER      merges what changed here since the last time into a checkout of the VCMI version;
                                           what both sides changed is marked there as a git conflict. Then build and test it there
  python tools/release.py vcmi FOLDER done the merge is in: the next one starts from here
"""
import hashlib, json, os, re, shutil, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ERA = os.path.join(os.path.dirname(ROOT), 'Heroes3-HD-ERA') # next to this one
REPO, ERA_REPO = 'flamacore/heroes3-hd2d', 'flamacore/heroes3-hd2d-era'
MOD = {'build/ddraw.dll': 'EraPlugins/Heroes3D.dll', 'helper/bin/h3rt.exe': 'h3rt.exe', 'helper/bin/h3rt_nvngx.dll_forwarder.dll': 'h3rt_nvngx.dll_forwarder.dll'}
LICENCES = ['LICENSE', 'vendor/include/imgui/LICENSE.txt', 'vendor/include/GL/LICENSE.txt', 'vendor/include/stb/LICENSE.txt']
ASSETS = ['dist/heroes3-hd2d-setup.exe', 'dist/heroes3-hd2d-manual.zip']

def path(*p): return os.path.join(ROOT, *p)
def rd(p): return open(p, 'rb').read()
def wr(b, p): open(p, 'wb').write(b)
def text(p): return rd(p).decode('utf-8').replace('\r\n', '\n')
def run(*a, cwd=ROOT, ok=(0,)):
    r = subprocess.run(a, cwd=cwd, capture_output=True)
    if r.returncode not in ok: sys.exit('%s\n%s' % (' '.join(a), (r.stdout + r.stderr).decode('utf-8', 'replace')[-1500:]))
    return r.stdout.decode('utf-8', 'replace').strip()
VERSION = re.search(r'V_TEXT\s+"([\d.]+)"', text(path('src/version.h'))).group(1)

def private(b): # the user's name or folders in something that goes out
    names = {os.environ.get('USERNAME', ''), os.environ.get('COMPUTERNAME', ''), 'C:\\Users\\'} - {''}
    return [n for n in names if len(n) > 3 and (n.lower().encode() in b.lower() or n.lower().encode('utf-16le') in b.lower())]

def fill_era():
    if not os.path.exists(os.path.join(ERA, 'mod.json')): sys.exit('no ERA mod in ' + ERA + ': git clone https://github.com/' + ERA_REPO)
    os.makedirs(os.path.join(ERA, 'EraPlugins'), exist_ok=True)
    for a, b in MOD.items(): shutil.copyfile(path(a), os.path.join(ERA, b))
    wr('\n\n'.join(('-' * 78 + '\nIncluded: ' + f.split('/')[2] + '\n\n' if i else '') + text(path(f)).strip() for i, f in enumerate(LICENCES)).encode() + b'\n', os.path.join(ERA, 'LICENSE'))
    j, n = re.subn(r'("mod_version": ")[^"]*', r'\g<1>' + VERSION, text(os.path.join(ERA, 'mod.json')))
    assert n == 1 and json.loads(j)
    wr(j.encode(), os.path.join(ERA, 'mod.json'))

def check():
    for f in MOD: assert VERSION.encode('utf-16le') in rd(path(f)) or f != 'build/ddraw.dll', f + ' is an older build'
    print(run(sys.executable, path('tools/smoke.py'))) # (the games themselves: map, town, battle)
    run('cmd', '/c', path('package.bat'))
    t = run(sys.executable, path('tools/setup_test.py'))
    if 'BAD' in t or 'setup -> ok' not in t: sys.exit(t)
    fill_era()
    for f in [path(x) for x in ASSETS + list(MOD)] + [os.path.join(ERA, f) for f in run('git', 'ls-files', '-co', cwd=ERA).split('\n')]:
        if private(rd(f)): sys.exit('%s contains %s' % (f, private(rd(f))))
    print('packed and tested:', VERSION, '| the ERA mod is filled, changed:', run('git', 'status', '--short', cwd=ERA).replace('\n', ',') or 'nothing')

def publish(notes):
    if run('git', 'status', '--porcelain'): sys.exit('commit first')
    if run('git', 'tag', '-l', 'v' + VERSION) or run('git', 'ls-remote', '--tags', 'origin', 'v' + VERSION): sys.exit('v%s is out already: raise src/version.h' % VERSION)
    run('gh', 'repo', 'view', ERA_REPO) # (there before anything goes out)
    check()
    run('git', 'push', 'origin', 'main')
    run('gh', 'release', 'create', 'v' + VERSION, *ASSETS, '-R', REPO, '--latest', '--target', run('git', 'rev-parse', 'HEAD'), '--title', 'Heroes3D ' + VERSION, '--notes-file', notes)
    up = {a['name']: a['digest'] for a in json.loads(run('gh', 'release', 'view', 'v' + VERSION, '-R', REPO, '--json', 'assets'))['assets']}
    for a in ASSETS: assert up[os.path.basename(a)] == 'sha256:' + hashlib.sha256(rd(path(a))).hexdigest(), a + ' arrived differently'
    run('git', 'add', '-A', cwd=ERA)
    if run('git', 'status', '--porcelain', cwd=ERA): run('git', 'commit', '-m', VERSION + '\n\nhttps://github.com/%s/releases/tag/v%s' % (REPO, VERSION), cwd=ERA)
    run('git', 'push', '-u', 'origin', 'main', cwd=ERA)
    assert json.loads(run('gh', 'api', 'repos/%s/contents/mod.json' % ERA_REPO, '-H', 'Accept: application/vnd.github.raw'))['mod_version'] == VERSION
    print('out:', VERSION, 'in', REPO, 'and', ERA_REPO)

def vcmi(folder, done=False, write=True): # its hd2d\ holds our src\ and helper\ files under the same names, changed for VCMI
    tag = 'ported/' + run('git', 'branch', '--show-current', cwd=folder)
    if done: run('git', 'tag', '-f', tag, 'HEAD'); return print(tag, 'is at', run('git', 'log', '-1', '--format=%h %s'))
    if not run('git', 'tag', '-l', tag): sys.exit('no tag %s: git tag %s <the commit its files were taken from>' % (tag, tag))
    if write and run('git', 'status', '--porcelain', cwd=folder): sys.exit('commit there first')
    lf, to, clash = lambda b: b.replace(b'\r\n', b'\n'), os.path.join(folder, 'hd2d'), {}
    for f in run('git', 'diff', '--name-only', tag, 'HEAD', '--', 'src', 'helper').split('\n'):
        t = os.path.join(to, os.path.basename(f))
        if not f or not os.path.exists(t): continue
        old = subprocess.run(['git', 'show', '%s:%s' % (tag, f)], cwd=ROOT, capture_output=True).stdout
        with tempfile.TemporaryDirectory() as d:
            p = [os.path.join(d, x) for x in ('VCMI', 'before', 'now')]
            for q, b in zip(p, (rd(t), old, subprocess.run(['git', 'show', 'HEAD:' + f], cwd=ROOT, capture_output=True).stdout)): wr(lf(b), q)
            r = subprocess.run(['git', 'merge-file', '-p', '--diff3', '-L', 'VCMI', '-L', 'before', '-L', 'heroes3-hd2d', *p], capture_output=True)
        if r.returncode > 127: sys.exit(r.stderr.decode())
        if r.stdout == lf(rd(t)): continue
        clash[os.path.basename(f)] = r.returncode
        if write: wr(r.stdout.replace(b'\n', b'\r\n') if b'\r\n' in rd(t) else r.stdout, t)
    print(tag[7:], 'since', run('git', 'log', '-1', '--format=%h (%ad)', '--date=short', tag) + ':', ', '.join('%s%s' % (f, ' (%d to settle)' % n if n else '') for f, n in clash.items()) or 'nothing new')

if __name__ == '__main__':
    a = sys.argv[1:]
    if not a:
        check()
        for f in (r'G:\Heroes3-VCMI', r'G:\Heroes3-VCMI\work\develop'):
            if os.path.isdir(f): vcmi(f, write=False)
    elif a[0] == 'publish' and len(a) == 2: publish(os.path.abspath(a[1]))
    elif a[0] == 'vcmi' and len(a) > 1: vcmi(a[1], a[2:] == ['done'])
    else: sys.exit(__doc__)
