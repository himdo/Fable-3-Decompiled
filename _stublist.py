import re, glob

names = {}
pat = re.compile(r'\b([A-Za-z0-9_]+_stub)\s*\(')
files = glob.glob('Fable 3/**/*.cpp', recursive=True) + glob.glob('Fable 3/**/*.h', recursive=True)
for f in files:
    lines = open(f, encoding='utf-8', errors='replace').read().splitlines()
    for i, ln in enumerate(lines):
        if '_stub(' not in ln:
            continue
        m = pat.search(ln)
        if not m:
            continue
        name = m.group(1)
        # definition line must start with a type/qualifier before the name
        prefix = ln[:m.start(1)]
        if not re.search(r'(static|extern|inline|void|int|char|unsigned|\*)', prefix):
            continue
        # skip call sites / comments: prefix should end with whitespace
        has_def = ('{' in ln) and (';' not in ln.split('{')[0])
        if not has_def:
            for j in range(i + 1, min(i + 8, len(lines))):
                if '{' in lines[j] and '//' not in lines[j].split('{')[0]:
                    has_def = True
                    break
                if lines[j].rstrip().endswith(';') and '{' not in lines[j]:
                    break
        d = names.setdefault(name, [f, has_def])
        if has_def:
            d[1] = True

only_decl = sorted(n for n, (f, h) in names.items() if not h)
defined = sorted(n for n, (f, h) in names.items() if h)
print("total unique:", len(names), "defined:", len(defined), "decl-only:", len(only_decl))
print("DECL-ONLY:")
for n in only_decl:
    print("  ", n, names[n][0])
print("DEFINED:")
for n in defined:
    print("  ", n)