#!/usr/bin/env python3
"""Build Binaries/thor and thorPkg/Include/{APRIORI,DXE,RAW}.inc for Mu-Silicium.

The module set and order are pong's (Nothing Phone 2, SM8475, a working Silicium port); every vendor
binary is replaced by this phone's own one from uefi_a.img, matched by FILE_GUID. Vendor files stay
local (never commit them).

usage: gen_thor_binaries.py SECTIONS_DIR MU_DIR
"""
import json, os, re, shutil, sys

sections_dir, mu = sys.argv[1], sys.argv[2]
man = json.load(open(os.path.join(sections_dir, 'manifest.json'), encoding='utf-8'))

# thor modules by GUID
mods = {}
for s in man['Sections']:
    m = mods.setdefault(s['Module'], {'guid': s['Guid'].upper(), 'type': s['ModuleType'], 'secs': []})
    m['secs'].append(s)
by_guid = {}
for idx, m in sorted(mods.items()):
    m['ui'] = next((s['Name'] for s in m['secs'] if s['SectionType'] == 'UI' and s['Name']), None)
    by_guid.setdefault(m['guid'], []).append(m)

def sec_file(m, kind):
    f = [s for s in m['secs'] if s['SectionType'] == kind]
    return os.path.join(sections_dir, f[0]['File']) if f else None

def pick(guid):
    c = by_guid.get(guid.upper(), [])
    if not c:
        return None
    if len(c) > 1:  # identical duplicates are fine; differing ones are not
        hs = {tuple(s['Sha256'] for s in m['secs'] if s['SectionType'] in ('PE32', 'DXE_DEPEX')) for m in c}
        if len(hs) != 1:
            sys.exit(f'ambiguous GUID {guid}')
    return c[0]

pong_bin = os.path.join(mu, 'Binaries/pong')
thor_bin = os.path.join(mu, 'Binaries/thor')
pong_inc = os.path.join(mu, 'Platforms/Nothing/pongPkg/Include')
thor_inc = os.path.join(mu, 'Platforms/Xiaomi/thorPkg/Include')
os.makedirs(thor_inc, exist_ok=True)

done, missing, used = {}, [], set()

def port_inf(rel):
    """rel: path below Binaries/pong. Returns the thor path or None."""
    if rel in done:
        return done[rel]
    text = open(os.path.join(pong_bin, rel)).read()
    guid = re.search(r'FILE_GUID\s*=\s*([0-9A-Fa-f-]+)', text).group(1)
    m = pick(guid)
    if m is None or not sec_file(m, 'PE32'):
        missing.append((rel, guid))
        done[rel] = None
        return None
    used.add(m['guid'])
    d = os.path.join(thor_bin, os.path.dirname(rel))
    os.makedirs(d, exist_ok=True)
    out = []
    has_depex = sec_file(m, 'DXE_DEPEX')
    for line in text.splitlines():
        b = re.match(r'\s*(PE32|DXE_DEPEX|TE|UI)\|([^|]+)\|', line)
        if b:
            kind, name = b.group(1), b.group(2)
            src = sec_file(m, 'PE32' if kind == 'TE' else kind) if kind != 'UI' else None
            if kind == 'UI':
                continue
            if src is None:
                continue  # thor has no such section (e.g. no DEPEX)
            shutil.copyfile(src, os.path.join(d, name))
        out.append(line)
    text = '\n'.join(out) + '\n'
    if has_depex and 'DXE_DEPEX|' not in text:
        base = re.search(r'BASE_NAME\s*=\s*(\S+)', text).group(1)
        shutil.copyfile(has_depex, os.path.join(d, base + '.depex'))
        text = text.replace('[Binaries.AARCH64]\n', f'[Binaries.AARCH64]\n  DXE_DEPEX|{base}.depex|*\n')
    open(os.path.join(thor_bin, rel), 'w').write(text)
    done[rel] = rel
    return rel

for inc in ('APRIORI.inc', 'DXE.inc'):
    out = []
    for line in open(os.path.join(pong_inc, inc)).read().splitlines():
        mm = re.match(r'(\s*)INF (.*)Binaries/pong/(\S+)', line)
        if mm:
            r = port_inf(mm.group(3))
            if r is None:
                out.append(f'{mm.group(1)}# (not in thor firmware) INF {mm.group(2)}Binaries/pong/{mm.group(3)}')
                continue
            line = f'{mm.group(1)}INF {mm.group(2)}Binaries/thor/{r}'
        out.append(line)
    open(os.path.join(thor_inc, inc), 'w').write('\n'.join(out) + '\n')

# RAW: this phone's own free-form files (configs, panels, logos), its GUIDs
raw_dir = os.path.join(thor_bin, 'RawFiles')
os.makedirs(raw_dir, exist_ok=True)
plain, panels = [], []
skip = {'uefiplat.cfg'}  # the memory/config maps are MemoryMapLib/ConfigurationMapLib
for idx, m in sorted(mods.items()):
    if m['type'] != 'FREEFORM' or not m['ui'] or m['ui'] in skip:
        continue
    raw = sec_file(m, 'RAW')
    if not raw:
        continue
    name = m['ui']
    shutil.copyfile(raw, os.path.join(raw_dir, name))
    block = (f'  FILE FREEFORM = {m["guid"]} {{\n    SECTION UI = "{name}"\n'
             f'    SECTION RAW = Binaries/thor/RawFiles/{name}\n  }}\n')
    used.add(m['guid'])
    (panels if name.lower().startswith('panel') else plain).append(block)
raw_inc = ''.join(plain) + '\n!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1\n' + '\n'.join(panels) + '!endif\n'
open(os.path.join(thor_inc, 'RAW.inc'), 'w').write(raw_inc)

print('ported INFs:', sum(1 for v in done.values() if v))
print('not in thor firmware:')
for r, g in missing:
    print('  ', r, g)
print('raw files:', len(plain), 'panels:', len(panels))
print('thor modules not used (for review):')
for idx, m in sorted(mods.items()):
    if m['guid'] not in used and m['type'] not in ('FREEFORM',):
        print(f'   {idx:04d} {m["type"]:12} {m["ui"]} {m["guid"]}')
