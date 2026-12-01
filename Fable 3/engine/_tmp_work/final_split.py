#!/usr/bin/env python3
"""Split gamemain.cpp into topic files (reads from _tmp_work/_ORIG.cpp)."""
import re
import os
import shutil

QUOTE = re.compile(r'"(?:[^"\\]|\\.)*"')
SINGLE = re.compile(r"'(?:[^'\\]|\\.)'")
BLOCK = re.compile(r'/\*.*?\*/')
LINE = re.compile(r'//[^\n]*')

GEN = ('if', 'for', 'while', 'switch', 'return', 'do', 'else', 'case', 'static',
       'typedef', 'struct', 'union', 'enum', '__declspec', 'extern',
       'void', 'int', 'char', 'long', 'DWORD', 'BYTE', 'unsigned', 'float',
       'double', 'bool', 'SHORT', 'BOOL', 'LONG', 'WORD', 'HRESULT', 'sizeof',
       'align', 'const', 'volatile', 'signed', 'unsigned-char', 'char16', 'char32')

def strip(ln):
    ln = QUOTE.sub('""', ln)
    ln = SINGLE.sub("''", ln)
    ln = BLOCK.sub('', ln)
    ln = LINE.sub('', ln)
    return ln

lines = open('_tmp_work/_ORIG.cpp', encoding='utf-8', errors='replace').read().splitlines()
n = len(lines)

pending = []
chunks = []
i = 0
while i < n:
    s = lines[i]
    if strip(s).strip() == '':
        pending.append(s)
        i += 1
        continue
    start = i - len(pending)
    body = list(pending)
    pending = []
    cleaned0 = strip(s).strip()
    if cleaned0.startswith('#'):
        chunks.append({'start': start + 1, 'end': i + 1, 'text': '\n'.join(body + [s]), 'lines': body + [s], 'symbol': '#'})
        i += 1
        continue
    depth = 0
    seen_brace = False
    j = i
    while j < n:
        cleaned = strip(lines[j])
        if '{' in cleaned:
            seen_brace = True
        depth += cleaned.count('{') - cleaned.count('}')
        body.append(lines[j])
        last = cleaned.rstrip()
        if depth == 0:
            if last.endswith(';') or (seen_brace and last.endswith('}')):
                break
            j += 1
            continue
        j += 1
    chunks.append({'start': start + 1, 'end': j + 1, 'text': '\n'.join(body), 'lines': body})
    i = j + 1

NAME_FUNC = re.compile(r'(\w+)\s*\(')
NAME_ASSIGN = re.compile(r'(\w+)\s*[=\[\]]')
NAME_LASTSEM = re.compile(r'(\w+)\s*;')

def primary_symbol(body):
    for ln in body:
        s = strip(ln).strip()
        if not s:
            continue
        if s.startswith('#'):
            return '#'
        m = re.search(r'\(\s*(?:WINAPI\s*)?\*(\w+)(?:\[[^\]]*\])?\s*\)', s)
        if m and m.group(1) not in GEN:
            return m.group(1)
        for m in NAME_FUNC.finditer(s):
            if m.group(1) not in GEN:
                return m.group(1)
        for m in NAME_ASSIGN.finditer(s):
            if m.group(1) not in GEN:
                return m.group(1)
        for m in NAME_LASTSEM.finditer(s):
            if m.group(1) not in GEN:
                return m.group(1)
        return '???'
    return '???'

for c in chunks:
    if c.get('symbol') != '#':
        c['symbol'] = primary_symbol(c['lines'])
print("parsed chunks:", len(chunks))

RANGES = [
    (1, 46, 'HEADER'),
    (47, 159, 'gamemain.cpp'),
    (160, 423, 'gamemain_disk.cpp'),
    (424, 473, 'gamemain.cpp'),
    (474, 525, 'gamemain_videopts.cpp'),
    (526, 1681, 'gamemain_xml.cpp'),
    (1682, 1737, 'gamemain_videopts.cpp'),
    (1738, 1993, 'gamemain_sharedslot.cpp'),
    (1994, 2189, 'gamemain_videopts.cpp'),
    (2190, 2210, 'gamemain_sharedslot.cpp'),
    (2211, 2432, 'gamemain_xml.cpp'),
    (2433, 2697, 'gamemain_videopts.cpp'),
    (2698, 3067, 'gamemain_path.cpp'),
    (3068, 3228, 'gamemain_accessibility.cpp'),
    (3229, 3721, 'gamemain_path.cpp'),
    (3722, 3769, 'gamemain.cpp'),
    (3770, 5515, 'gamemain_graphics.cpp'),
    (5516, 5802, 'gamemain.cpp'),
    (5803, 6061, 'gamemain_banks.cpp'),
    (6062, 7806, 'gamemain_filesys.cpp'),
    (7807, 9277, 'gamemain_videos.cpp'),
    (9278, 10985, 'gamemain_gui.cpp'),
    (10986, 13174, 'gamemain_banks.cpp'),
    (13175, 13326, 'gamemain_banks.cpp'),
    (13327, 14846, 'gamemain_vfs.cpp'),
    (14847, 18247, 'gamemain_audio.cpp'),
    (18248, 18766, 'gamemain_manager.cpp'),
    (18767, 19415, 'gamemain_package.cpp'),
    (19416, 21387, 'gamemain_package.cpp'),
    (21388, 21414, 'gamemain_package.cpp'),
    (21415, 21807, 'gamemain_mastering.cpp'),
    (21808, 24040, 'gamemain_net.cpp'),
    (24041, 24890, 'gamemain.cpp'),
    (24891, 24895, 'gamemain.cpp'),
    (24896, 24958, 'gamemain_filesys.cpp'),
    (24959, 26490, 'gamemain_filesys.cpp'),
    (26491, 27201, 'gamemain.cpp'),
]

def file_for(start_line):
    for s, e, f in RANGES:
        if s <= start_line <= e:
            return f
    raise RuntimeError(f"no range for start line {start_line}")

files = {}
for c in chunks:
    f = file_for(c['start'])
    files.setdefault(f, []).append(c)

hm_text = open('gamemain.h', encoding='utf-8').read()
hm_syms = set()
# strip comments before matching: only actual declarations count
hm_stripped = []
for ln in hm_text.splitlines():
    s = strip(ln).strip()
    if s:
        hm_stripped.append(s)
hm_stripped = chr(10).join(hm_stripped)
for m in re.finditer(r'(\w+)\s*\(', hm_stripped):
    hm_syms.add(m.group(1))
for m in re.finditer(r'(g_\w+)', hm_stripped):
    hm_syms.add(m.group(1))

STRUCT_TYPE_MAP = {
    181: 'CDiskFileWin32', 2103: 'F3CXMLReadStreamVT', 2124: 'F3OptionReaderRegion',
    2253: 'XmlStringTable', 2487: 'F3VideoOptions', 3851: 'F3GraphicsEntityObj',
    3884: 'F3CsurfaceSlot', 3913: 'F3StateDescriptor', 4039: 'F3StateRecord',
    5813: 'F3CsGuard', 7493: 'CLegacyMemoryFile', 19395: 'F3EntryArray',
    20560: 'F3List28', 20580: 'F3ListTree28', 20902: 'F3OfferDataSlotsInit',
    20923: 'F3WString28',
}

# extra fixed typedefs that are file-local to the split (emitted once in the header)
FIXED_EXTRA_TYPES = [
    'typedef int (__cdecl *F3XmlReportHandler)(char *message);',
]
FIXED_EXTRA_SYMBOLS = {'F3XmlReportHandler'}

STRUCT_CHUNKS = [c for cs in files.values() for c in cs if c['start'] in STRUCT_TYPE_MAP]

def file_text_stripped(cs):
    # join chunk texts, strip comments/blank lines, keep only code
    out = []
    for c in cs:
        for ln in c['lines']:
            s = strip(ln).strip()
            if not s:
                continue
            out.append(s)
    return ' '.join(out)

all_symbols = {}
for f, cs in files.items():
    text = chr(10).join(c['text'] for c in cs)
    defined = set()
    for c in cs:
        sy = c['symbol']
        if sy.startswith('#') or sy == '???':
            continue
        if sy in STRUCT_TYPE_MAP.values():
            continue
        defined.add(sy)
        all_symbols.setdefault(sy, []).append(f)

extern_syms = {}
for sy, fs in all_symbols.items():
    n_files = len(set(fs))
    # count files whose text mentions this symbol
    used_in = set()
    for f, cs in files.items():
        text = file_text_stripped(cs)
        if re.search(chr(92) + 'b' + re.escape(sy) + chr(92) + 'b', text):
            used_in.add(f)
    if sy in hm_syms or len(used_in) >= 2:
        extern_syms[sy] = list(used_in)

def first_decl_line(t):
    lines_ = t.splitlines()
    for ln in lines_:
        s = strip(ln).strip()
        if not s or s.startswith('#'):
            continue
        return ln
    return ''

def emit_file(fname, chunk_list):
    out = [HEADER_BLOCK, '', COMMON_INCLUDES, '']
    for c in chunk_list:
        sy = c['symbol']
        if c['start'] in STRUCT_TYPE_MAP:
            if STRUCT_TYPE_MAP[c['start']] == 'F3OfferDataSlotsInit':
                pass
            else:
                continue
        if sy in FIXED_EXTRA_SYMBOLS:
            continue
        t = c['text']
        if sy in extern_syms or sy in hm_syms:
            # strip static from the first non-comment line of the chunk
            lines_out = []
            stripped = False
            for ln in t.splitlines():
                if not stripped and strip(ln).strip().startswith('static'):
                    ln = re.sub(r'^static\s+', 'extern ', ln, count=1)
                    stripped = True
                lines_out.append(ln)
            t = '\n'.join(lines_out)
            # for uninitialized global decls (e.g. `BYTE g[0x58];`) emit a
            # real definition with a zero initializer
            first = None
            for idx, ln in enumerate(lines_out):
                s = strip(ln).strip()
                if s and not s.startswith('#'):
                    first = (idx, ln)
                    break
            if first is not None:
                f_idx, f = first
                stripped_f = strip(f)
                core_check = stripped_f.strip()
                if stripped_f.strip().startswith(('struct', 'typedef', 'extern "C"')):
                    pass
                elif '(' not in core_check and '=' not in core_check and ';' in core_check:
                    first_semi = core_check.find(';')
                    decl_core = core_check[:first_semi].rstrip()
                    orig_semi = f.find(';')
                    comment = f[orig_semi + 1:].strip() if orig_semi != -1 else ''
                    lines = lines_out[:]
                    lines[f_idx] = decl_core + ' = {0};' + comment
                    t = '\n'.join(lines)

        if fname == 'gamemain.cpp':
            # drop the F3_VT macro here: it is defined in gamemain_internal.h
            t = '\n'.join(ln for ln in t.splitlines() if ln.strip() != '#define F3_VT(OBJ) ((void **)(*(void **)(OBJ)))')
        out.append(t)
        out.append('')
    return '\n'.join(out)

def declare_for_header(c):
    text = c['text']
    if text.lstrip().startswith(('struct ', 'typedef')):
        return None
    # collect full signature lines (strip comments) up to the '{'
    sig_lines = []
    for ln in text.splitlines():
        s = strip(ln).strip()
        if not s or s.startswith('#'):
            continue
        if '{' in s:
            head = s.split('{', 1)[0].strip()
            if head:
                sig_lines.append(head)
            break
        sig_lines.append(s)
    decl = ' '.join(sig_lines).strip()
    decl = re.sub(r'__declspec\(align\([^)]*\)\)', '', decl).strip()
    decl = re.sub(r'__declspec\(.*?\)', '', decl).strip()
    decl = re.sub(r'^static\s+', '', decl).strip()
    decl = decl.rstrip()
    if decl.endswith('{'):
        decl = decl[:-1].strip()
    if decl.endswith(';'):
        decl = decl[:-1].strip()
    if '=' in decl:
        decl = decl.split('=', 1)[0].strip()
    if decl.endswith(','):
        decl = decl[:-1].strip()
    if not decl:
        return None
    if not decl.startswith(('extern', 'struct ', 'typedef', '#')):
        decl = 'extern ' + decl
    return decl + ';'

HEADER_BLOCK = '''// =============================================================
//  Fable 3 (Fable3.exe) - frontend run module (RunFrontEnd, 0x61CB70)
//
//  This file is part of the gamemain.cpp split: each file owns one
//  functional area (see engine/gamemain.h for the public API).
// =============================================================
'''
COMMON_INCLUDES = '''#include <stdio.h>
#include "gamemain.h"
#include "gamemain_internal.h"
#include "luavm.h"
#include "xlip.h"
#include "banktree.h"
#include "namemap.h"
#include "subnode.h"
#include "common/common.h"
#include "engine/engine.h"
#include "gameengine.h"
#include "gamethread.h"
#include "manager.h"
#include "netinit.h"
#include "save/save.h"
#include "worker.h"
#include "xlive.h"
#include <windows.h>
#include <objbase.h>
#include <process.h>
#include <wchar.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <setjmp.h>
#include <wctype.h>
#include <mbstring.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>
#include <intrin.h>
#include <time.h>
#include <direct.h>
#include <stdexcept>
#include <d3d9.h>
'''

hdr = [
    '// gamemain_internal.h - internal declarations for the gamemain.cpp split',
    '// (auto-generated). Do not include from external modules; gamemain.h is',
    '// the public API.',
    '',
    '#ifndef GAMEMAIN_INTERNAL_H',
    '#define GAMEMAIN_INTERNAL_H',
    '',
    '#include "gamemain.h"',
    '#include "common/common.h"',
    '',
    "// F3_VT(OBJ): read OBJ vtable (the first word) as a void ** so its slots",
    "// can be indexed. (OBJ is a class instance pointer.)",
    "#define F3_VT(OBJ) ((void **)(*(void **)(OBJ)))",
    "",
]
for t in FIXED_EXTRA_TYPES:
    hdr.append(t)
    hdr.append('')

struct_chunk_text = []
member_fn_struct_text = []
seen_types = set()
for c in STRUCT_CHUNKS:
    sy = STRUCT_TYPE_MAP[c['start']]
    if sy in seen_types or sy == 'F3OfferDataSlotsInit':
        continue
    seen_types.add(sy)
    text = c['text'].strip()
    if sy == 'CLegacyMemoryFile':
        member_fn_struct_text.append(text)
    else:
        struct_chunk_text.append(text)

for t in struct_chunk_text:
    hdr.append(t)
    hdr.append('')

dedup = set()
for sy, fs in extern_syms.items():
    if sy in hm_syms or sy in FIXED_EXTRA_SYMBOLS:
        continue
    for f, cs in files.items():
        for c in cs:
            if c['symbol'] == sy:
                decl = declare_for_header(c)
                if decl and decl not in dedup:
                    hdr.append(decl)
                    hdr.append('')
                    dedup.add(decl)
                break
        else:
            continue
        break

for t in member_fn_struct_text:
    hdr.append(t)
    hdr.append('')

hdr.append('#endif // GAMEMAIN_INTERNAL_H')
internal_header_text = '\n'.join(hdr)

staging = os.path.join('_tmp_work', 'out')
if os.path.exists(staging):
    shutil.rmtree(staging)
os.makedirs(staging, exist_ok=True)

for fname, cs in files.items():
    if fname == 'HEADER':
        continue
    with open(os.path.join(staging, fname), 'w', encoding='utf-8', newline='\n') as out:
        out.write(emit_file(fname, cs))
with open(os.path.join(staging, 'gamemain_internal.h'), 'w', encoding='utf-8', newline='\n') as out:
    out.write(internal_header_text)

for fname, cs in files.items():
    if fname == 'HEADER':
        continue
    with open(fname, 'w', encoding='utf-8', newline='\n') as out:
        out.write(open(os.path.join(staging, fname), encoding='utf-8').read())
with open('gamemain_internal.h', 'w', encoding='utf-8', newline='\n') as out:
    out.write(internal_header_text)

for fname, cs in files.items():
    if fname == 'HEADER':
        continue
    print(f"wrote {fname} ({len(cs)} chunks)")
print("\nextern symbols:", len(extern_syms))
for sy in sorted(extern_syms):
    for f, cs in files.items():
        for c in cs:
            if c['symbol'] == sy:
                print(f'{sy}  <-  chunk {c["start"]}-{c["end"]}  first line: {c["lines"][0][:100]}')
                break
