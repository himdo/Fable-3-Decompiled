import re, glob

files = glob.glob('Fable 3/**/*.cpp', recursive=True) + glob.glob('Fable 3/**/*.h', recursive=True)

ctrl = re.compile(r'^\s*(if|for|while|switch|else|return|namespace|case|do)\b')
name_re = re.compile(r'([A-Za-z_][\w]*)\s*\(')
pat_stub = re.compile(r'\b([A-Za-z0-9_]+)_stub\s*\(')

# self-stub phrases (the function ITSELF is a stub / incomplete)
self_pat = re.compile(
    r'\[STUB\]|'
    r'is a (documented )?(remaining )?(no-op )?stub|'
    r'remains? (a |documented )?(no-op |remaining )?stub|'
    r'no-op stub|'
    r'stub returns|'
    r'modelled skeleton|'
    r'deep chain is not implemented|'
    r'left as documented',
    re.I)
# callee-reference phrases (the marker is about OTHER functions)
callee_pat = re.compile(
    r'stay(s)? documented|'
    r'stay \[remaining stubs\]|'
    r'callees? (stay|is|are)|'
    r'leaves stay|'
    r'also call it',
    re.I)

placeholders = {}
named = {}

for f in files:
    lines = open(f, encoding='utf-8', errors='replace').read().splitlines()
    n = len(lines)
    for i, ln in enumerate(lines):
        if '_stub(' in ln:
            m = pat_stub.search(ln)
            if m and not ln.lstrip().startswith('//'):
                placeholders.setdefault(m.group(1), f)
        s = ln.rstrip()
        if not s or s.lstrip().startswith('//') or s.lstrip().startswith(('#', '}', '{', '*')):
            continue
        if ctrl.match(s):
            continue
        if '(' not in s or s.rstrip().endswith(';'):
            continue
        brace_line = None
        if re.search(r'\)\s*(const)?\s*\{', s):
            brace_line = i
        elif i + 1 < n and lines[i + 1].strip() == '{':
            brace_line = i + 1
        if brace_line is None:
            continue
        sig = s.split('{')[0]
        m = name_re.search(sig)
        if not m:
            continue
        name = m.group(1)
        if name in ('if', 'for', 'while', 'switch', '__declspec'):
            continue
        hdr = []
        j = i - 1
        while j >= 0:
            t = lines[j].strip()
            if t.startswith('//'):
                hdr.append(t)
                j -= 1
            elif t == '' and j - 1 >= 0 and lines[j - 1].strip().startswith('//'):
                hdr.append('')
                j -= 1
            else:
                break
        hdr.reverse()
        text = ' '.join(hdr)
        if not re.search(r'\[STUB\]|\[remaining stub|no-op stub|remaining stub', text, re.I):
            continue
        # implemented-if: header says it REPLACES its own stub AND no self phrase
        replaces = re.search(r'[Rr]eplaces the sub_[\w]+_stub', text)
        # self phrase within the first ~600 chars of header (the summary region)
        summary = text[:600]
        if self_pat.search(summary):
            named.setdefault(name, f)
        elif replaces and not callee_pat.search(text):
            pass  # implemented
        # else: marker only about callees -> skip

print("placeholders:", len(placeholders))
print("named stubs:", len(named))
print()
allf = sorted(set(placeholders) | set(named))
print("combined:", len(allf))
print(' '.join(x.replace('_stub','') for x in allf))
print()
print("=== named only ===")
for k in sorted(named):
    print(" ", k, named[k])