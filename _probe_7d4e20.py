import sys
import idapro

DB = r"D:\projects\hacking\Windows\Fable 3\Fable3.exe.i64"

rc = idapro.open_database(DB, run_auto_analysis=False)
print("open rc =", rc)

import ida_hexrays, ida_funcs, idautils, ida_bytes, idc, ida_name

out = []
m = out.append

for ea in (0x7D4E20, 0x7D4E30):
    f = ida_funcs.get_func(ea)
    m("ea=%X func=%s" % (ea, hex(f.start_ea) if f else None))

ea = 0x7D4E30
f = ida_funcs.get_func(ea)
if f:
    m("func %X-%X size=%d name=%s" % (f.start_ea, f.end_ea, f.end_ea - f.start_ea, idc.get_func_name(ea)))
    b = ida_bytes.get_bytes(f.start_ea, f.end_ea - f.start_ea)
    m("bytes=" + b.hex())
    m("--- disasm ---")
    for h in idautils.FuncItems(f.start_ea):
        m("%X  %s" % (h, idc.generate_disasm_line(h, 0)))
    m("--- callers ---")
    for c in idautils.CodeRefsTo(f.start_ea, 0):
        m("  caller %X %s" % (c, idc.get_func_name(c)))
    m("--- callees ---")
    for c in idautils.CodeRefsFrom(f.start_ea, 0):
        m("  callee %X %s" % (c, idc.get_func_name(c)))
    m("--- pseudocode ---")
    try:
        c = ida_hexrays.decompile(f.start_ea)
        m("\n".join(ida_funcs.get_func(f.start_ea).get_pseudocode().to_text()))
    except Exception as e:
        m("decompile err %r" % (e,))

idapro.close_database(True)

with open(r"D:\projects\hacking\Windows\Fable 3\Fable 3 Decomp Project\_7d4e20.txt", "w") as fh:
    fh.write("\n".join(out))
print("done")
