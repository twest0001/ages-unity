#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile every player-target assembly of our own code (Packages/com.twest.*,
# Assets/, shipped Samples~ copies and Assembly-CSharp) with Unity's Roslyn,
# outside Unity, with player defines: no UNITY_EDITOR, so no AGES_HOTSWAP.
# Catches editor-only API use in runtime code before a player build does.
#
#   python3 scripts/check_player_compile.py [<project>] [<outdir>] [--tests]
#
# Needs one player script compile in the project's Library (Unity leaves
# Library/Bee/artifacts/<hash>P.dag/*.rsp after any player or asset-bundle
# build); its rsp files give the player defines and Unity references. With
# --tests, UNITY_INCLUDE_TESTS runtime test assemblies are compiled too.
import json, glob, os, re, subprocess, sys
args = [a for a in sys.argv[1:] if not a.startswith('--')]
proj = args[0] if args else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
out = os.path.abspath(args[1]) if len(args) > 1 else os.path.abspath(os.path.join(proj, 'Library/AgesPlayerCompile'))
tests = '--tests' in sys.argv
os.chdir(proj)
U = os.path.expanduser('~/Unity/Hub/Editor/6000.7.0f1/Editor/Data')
DOTNET = U + '/DotNetSdk/dotnet'
CSC = U + '/DotNetSdk/sdk/10.0.303/Roslyn/bincore/csc.dll'
dags = sorted(glob.glob('Library/Bee/artifacts/*P.dag'), key=os.path.getmtime)
if not dags:
    sys.exit('no player script compile in Library/Bee/artifacts (*P.dag): run one player or asset-bundle build first')
D = dags[-1]
E = (sorted(glob.glob('Library/Bee/artifacts/*E.dag'), key=os.path.getmtime) or [D])[-1]
NUNIT = (glob.glob('Library/PackageCache/com.unity.ext.nunit@*/net472/unity-custom/nunit.framework.dll') or [''])[0]
os.makedirs(out, exist_ok=True)

def load(p): return json.loads(re.sub(r'(?m)^\s*//.*$', '', open(p).read()))
guid = {}
for m in glob.glob('Packages/com.twest.*/**/*.asmdef.meta', recursive=True) + glob.glob('Assets/**/*.asmdef.meta', recursive=True):
    g = re.search(r'guid: (\w+)', open(m).read())
    if g:
        try: guid[g.group(1)] = load(m[:-5])['name']
        except Exception: pass

asms = {}   # key -> dict
for p in glob.glob('Packages/com.twest.*/**/*.asmdef', recursive=True) + glob.glob('Assets/**/*.asmdef', recursive=True):
    j = load(p)
    inc, exc = j.get('includePlatforms', []), j.get('excludePlatforms', [])
    if not ((not inc or 'LinuxStandalone64' in inc) and 'LinuxStandalone64' not in exc): continue
    dc = j.get('defineConstraints', [])
    if 'UNITY_INCLUDE_TESTS' in dc and not tests: continue
    key = j['name'] + ('@samples' if 'Samples~' in p else '')
    refs = [guid.get(r[5:], r) if r.startswith('GUID:') else r for r in j.get('references', [])]
    asms[key] = dict(name=j['name'], dir=os.path.dirname(p), refs=refs, j=j)

asmdirs = [os.path.dirname(p) for p in glob.glob('Packages/com.twest.*/**/*.asmdef', recursive=True) + glob.glob('Assets/**/*.asmdef', recursive=True)]
def sources(d):
    own = []
    for root, dirs, files in os.walk(d):
        if root != d and any(os.path.abspath(root) == os.path.abspath(a) for a in asmdirs):
            dirs[:] = []; continue
        dirs[:] = [x for x in dirs if not x.startswith('.') and not x.endswith('~')]
        own += [os.path.join(root, f) for f in files if f.endswith('.cs')]
    return sorted(own)

def rsp_lines(name):
    p = f'{D}/{name}.rsp'
    if not os.path.exists(p): p = f'{D}/Ages.Runtime.rsp'
    return open(p).read().splitlines()

built = {}
def compile_one(key):
    a = asms[key]
    lines = rsp_lines(a['name'])
    keep = []
    for l in lines:
        if l.startswith('-out:') or l.startswith('-refout:'): continue
        if l.startswith('"') and l.endswith('.cs"') and not l.startswith('"Library/'): continue
        m = re.match(r'-r:"' + re.escape(D) + r'/(.+?)(\.ref)?\.dll"', l)
        if m:
            n = m.group(1)
            if any(v['name'] == n for v in asms.values()): continue   # ours: use fresh output
        keep.append(l)
    if tests:
        keep.append('-define:UNITY_INCLUDE_TESTS')
        keep.append(f'-r:"{E}/UnityEngine.TestRunner.ref.dll"')
    for r in a['refs']:
        if r in built: keep.append(f'-r:"{built[r]}"')
        elif os.path.exists(f'{D}/{r}.ref.dll'): keep.append(f'-r:"{D}/{r}.ref.dll"')
    # template rsp lacks package dll refs for new assemblies: add every Unity package ref.dll
    if not os.path.exists(f'{D}/{a["name"]}.rsp'):
        for dll in glob.glob(f'{D}/*.ref.dll'):
            n = os.path.basename(dll)[:-8]
            if not n.startswith('Ages') and n not in ('Assembly-CSharp', 'AgesVsmTest', 'VirtualGeometry.Runtime'):
                keep.append(f'-r:"{dll}"')
        if NUNIT: keep.append(f'-r:"{NUNIT}"')
    srcs = a['files'] if a.get('files') is not None else sources(a['dir'])
    o = os.path.join(out, key + '.dll')
    rsp = os.path.join(out, key + '.rsp')
    open(rsp, 'w').write('\n'.join(keep + [f'-out:"{o}"'] + [f'"{s}"' for s in srcs]) + '\n')
    r = subprocess.run([DOTNET, 'exec', CSC, '@' + rsp], capture_output=True, text=True)
    errs = [l for l in r.stdout.splitlines() if ': error ' in l]
    return r.returncode == 0, errs, len(srcs)

loose = [f for f in glob.glob('Assets/**/*.cs', recursive=True)
         if not any(f.startswith(d + '/') for d in asmdirs) and '/Editor/' not in f]
acs_refs = sorted({m.group(1) for m in re.finditer(re.escape(os.path.basename(D)) + r'/(.+?)\.ref\.dll', open(D + '/Assembly-CSharp.rsp').read())
                   if any(v['name'] == m.group(1) for v in asms.values())})
asms['Assembly-CSharp'] = dict(name='Assembly-CSharp', dir=None, refs=acs_refs, j={}, files=loose)
pending = list(asms)
failed = {}
progress = True
while pending and progress:
    progress = False
    for k in list(pending):
        deps = [r for r in asms[k]['refs'] if any(v['name'] == r for v in asms.values())]
        if any(d not in built and not any(asms[x]['name'] == d and x in failed for x in asms) for d in deps):
            continue
        ok, errs, n = compile_one(k)
        pending.remove(k); progress = True
        if ok:
            if not k.endswith('@samples'): built[asms[k]['name']] = os.path.join(out, k + '.dll')
            print(f'ok    {k} ({n} files)')
        else:
            failed[k] = errs
            print(f'FAIL  {k} ({n} files)')
            for e in sorted(set(errs))[:15]: print('      ' + e)
for k in pending: print(f'SKIP  {k} (dependency failed or missing)')
print(f'AGES-{"PASS" if not failed and not pending else "FAIL"} player compile: {len(built)} ok, {len(failed)} failed, {len(pending)} skipped')
sys.exit(1 if failed or pending else 0)
