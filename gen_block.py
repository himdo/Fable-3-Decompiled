# -*- coding: utf-8 -*-
# Builds the CLuaManagerImplRegisterWorld replacement block for luavm.cpp.
from gen_data import TARGETS, UPS, SITES

def _hdr(name, s, e):
    return "// %s (0x%X - 0x%X)" % (name, s, e)

# the two stubs whose code name differs from their Lua builtin name
LUA_OF = {
    "DrawTextBuiltin": "DrawText",
    "IsToStartGameflowBuiltin": "IsToStartGameflow",
}
NOTES = {
    "DrawTextBuiltin": " (the bare DrawText name is the windows.h DrawText -> DrawTextA macro, which would overload the Win32 declaration, so the stub takes the Builtin suffix)",
    "IsToStartGameflowBuiltin": " (sub_615D60 already owns the IsToStartGameflow name -- the engine-Lua bool-get registered by RegisterEngineLuaFunctions)",
}

def emit_target(t):
    name, s, e, form = t
    if form == "n":
        lua = LUA_OF.get(name, name)
        note = NOTES.get(name, "")
        return [
            _hdr(name, s, e) + " -- the \"" + lua + "\" world builtin" + note + " (out of scope): no-op stub.",
            "static int " + name + "(void *impl) { (void)impl; return 0; }",
            "",
        ]
    if form.startswith("flag:"):
        off = form[5:]
        return [
            _hdr(name, s, e) + " -- the \"" + name + "\" builtin: reads the impl flag at +0x"
            + off[2:] + " (`mov al, [ecx+" + off + "]; retn`, 7 bytes).  Byte-identical.",
            "static int __declspec(naked) " + name + "(void *impl)",
            "{",
            "    (void)impl;   // reads ECX (the impl thiscall object)",
            "    __asm",
            "    {",
            "        mov al, [ecx+" + off + "]",
            "        retn",
            "    }",
            "}",
            "",
        ]
    if form.startswith("retn:"):
        imm = form[5:]
        extra = {
            "WorldNoop_6EEDD0": " (nullsub_24, the \"StartMGSProfiler\" target: pops 0x10, `retn 10h` + int3, 3 bytes).  Byte-identical.",
            "WorldNoop_6EEDE0": " (nullsub_25, the \"StopMGSProfiler\" target: pops 4, `retn 4` + int3, 3 bytes).  Byte-identical.",
            "WorldNoop_6EEFB0": " (nullsub_26, the \"AddConsoleKeyShortcut\" target: pops 8, `retn 8` + int3, 3 bytes).  Byte-identical.",
        }[name]
        return [
            _hdr(name, s, e) + " -- argument-popping thunk" + extra,
            "static int __declspec(naked) " + name + "(void *impl)",
            "{",
            "    (void)impl;",
            "    __asm",
            "    {",
            "        retn " + imm,
            "    }",
            "}",
            "",
        ]
    if form.startswith("jmp:"):
        tgt = form[4:]
        extra = {
            "GetWorldMapInstance": " (0x6EEF60 - 0x6EEF65): `jmp sub_A108C0`; sub_A108C0 is not implemented anywhere in the project, so this stays a documented no-op stub.",
            "GetTickRate": " (0x6EEBA0 - 0x6EEBA5): `jmp sub_673C70` (the game-time-scale getter, referenced only from gamemain_gui.cpp comments); the project has no absolute `jmp XXXh` precedent in any __asm block, so this stays a documented no-op stub.",
            "J_CGuiMaybeCoreValue": " (0x6EF060 - 0x6EF065): `jmp CGuiMaybeCoreValue` -- the \"GetCurrentWorldFrame\" target; CGuiMaybeCoreValue is static in engine/gamemain_gui.cpp (0x659320) so luavm.cpp cannot reach it, and the project has no absolute `jmp XXXh` precedent in any __asm block, so this stays a documented no-op stub.",
        }[name]
        return [
            _hdr(name, s, e) + " -- 5-byte thunk" + extra,
            "static int " + name + "(void *impl) { (void)impl; return 0; }",
            "",
        ]
    # core
    return [
        _hdr(name, s, e) + " -- the \"GetWorldFrame\" int-get target (the real CGuiMaybeCoreValue is static in engine/gamemain_gui.cpp; the original 0x6F92EA pushes 0x659320 into EngineLuaRegisterIntGet).  Out of scope here: no-op stub.",
        "static int " + name + "(void *impl) { (void)impl; return 0; }",
        "",
    ]

def build_block():
    L = []
    A = L.append

    # ---- forward declarations + slot global ----
    A("// Forward declarations for the helpers CLuaManagerImplRegisterWorld uses that")
    A("// are defined further down this file.")
    A("static void *KoreValueArraySlot(void *table, int size);                      // sub_5DC450 (0x5DC450 - 0x5DC49E)")
    A("static void EngineLuaStoreGlobalName(DWORD *pair, DWORD *Size, const char *Source);  // sub_67C540 (0x67C540 - 0x67C6DC)")
    A("static void EngineLuaRegisterIntGet(int *obj, const char *name, void *fn);           // sub_618590 (0x618590 - 0x61860C)")
    A("static void ReleaseLookupCtrl(DWORD ctrl);     // the pair epilogue; the original inlines it at every release site")
    A("static DWORD *EngineLuaEnsureTable(DWORD *thisPair, DWORD *out, const char *name);   // sub_67C2B0 (0x67C2B0 - 0x67C381)")
    A("static DWORD *EngineLuaDebugTable(DWORD *out, int luaModule);                           // sub_633E70 (0x633E70 - 0x633EE8)")
    A("")
    A("static F3SharedBuffer *g_slot_1DCA570 = 0;   // 0x1DCA570: \"CameraManager\" -- the sub_856C20() name slot (the static initializer sub_1A63F80 fills it)")
    A("")
    A("// ----------------------------------------------------------------")
    A("//  The 110 world/entity Lua builtin bodies (the closure target")
    A("//  pointers) + the \"GetWorldFrame\" int-get target")
    A("// ----------------------------------------------------------------")
    A("//  Every registration below stores {impl, target} into a fresh value-array")
    A("//  slot; the closure machinery calls target(impl, ...) through it.  The")
    A("//  bodies are the individual world/entity builtins (the entity create /")
    A("//  reload / draw / quest / camera / limbo / text / gameflow families), out")
    A("//  of scope for this pass, so each is a documented no-op stub keeping its")
    A("//  IDA address and Lua name.  The four flag readers and the three")
    A("//  argument-popping thunks are byte-identical naked asm (see their")
    A("//  comments); the three `jmp` thunks (to sub_A108C0 / sub_673C70 /")
    A("//  CGuiMaybeCoreValue) stay documented no-op stubs.")
    for t in TARGETS:
        for ln in emit_target(t):
            A(ln)

    # ---- upvalue stubs ----
    A("// ----------------------------------------------------------------")
    A("//  The 47 upvalue marshalling functions")
    A("// ----------------------------------------------------------------")
    A("//  Each registration's closure embeds one upvalue function (the maker's")
    A("//  KoreRegisterBuiltinClosure argument): the argument marshaller the")
    A("//  builtin's closure calls before its target.  All 47 open identically --")
    A("//  read the top VM stack cell (*(*(*vm+32)-8)): tag 7 (table) -> its +0x10/")
    A("//  +0x14 data pair, tag 2 (string) -> its +0x00/+0x04 data pair, otherwise")
    A("//  the global nil pair (g_dword_1DBCFE0 / g_dword_1DBCFE4) -- and 18 of")
    A("//  them convert through a per-family converter (sub_6FC3F0 / sub_6FCAE0 /")
    A("//  sub_702600 / sub_702730 / ...);  the rest marshal extra arguments")
    A("//  (KoreGetNumberArg / KoreGetArgStringBytes / KoreGetArgSlot /")
    A("//  KoreFormatValue + SetSharedSlot / ReleaseSharedSlot) and push either a")
    A("//  {result, tag 1} pair or a tag-3 float, advancing the cursor at vm+28")
    A("//  by 8.  VM-internal -- out of scope; each is a documented no-op stub")
    A("//  keeping its IDA address.  (KoreRegisterBuiltinClosure is a no-op stub")
    A("//  in this build, so the upvalue pointer is discarded and the stubs lose")
    A("//  no observable behaviour.)")
    for s, e, name, served in UPS:
        A(_hdr(name, s, e) + " -- " + served + ".  No-op stub.")
        A("static int " + name + "(void *vm) { (void)vm; return 0; }")
        A("")

    # ---- RegisterWorldBuiltin ----
    A("// ----------------------------------------------------------------")
    A("//  RegisterWorldBuiltin -- the one shared registration body")
    A("// ----------------------------------------------------------------")
    A("//  The original registers the 99 helper-reached builtins through 43")
    A("//  distinct 98-byte registration helpers (sub_7002E0 / sub_700350 /")
    A("//  sub_705890 ... sub_706A80 / sub_708DF0 / sub_708E60 / sub_708ED0 /")
    A("//  sub_708F40) and the 11 inline closure blocks through 7 distinct")
    A("//  116-byte closure makers (sub_703850 / sub_7038D0 / sub_7039D0 /")
    A("//  sub_703A50 / sub_703B50 / sub_704150 / sub_7043D0);  every helper is")
    A("//  a byte-shape clone differing only in which maker it calls, and every")
    A("//  maker differs only in which upvalue function it embeds.  Following")
    A("//  the in-repo EngineLuaRegisterNamedClosure precedent (the five 124-byte")
    A("//  RegisterEngineTest helpers collapsed into one shared body), the whole")
    A("//  family collapses into this one function -- each call site supplies its")
    A("//  own upvalue function pointer, and the original's per-site helper /")
    A("//  maker addresses are kept in the call-site comments below.")
    A("//")
    A("//  The body (verified against sub_705890 / sub_7035D0 and the inline")
    A("//  blocks): value = pair[0] (the {value, ctrl} context pair; bail when")
    A("//  null) -- the value-stack buffer object; cursor = buffer[+0x1C]; fetch")
    A("//  the builtin's value cell over the module's +0xCC global pair")
    A("//  (KoreGlobalGetByIntPair, sub_5DF650) into the cursor and advance the")
    A("//  cursor by 8; take the 8-byte value-array slot (KoreValueArraySlot,")
    A("//  sub_5DC450) and store {impl, fn} -- the object the closure's thiscall")
    A("//  receives plus the builtin target; install the builtin closure with the")
    A("//  upvalue (KoreRegisterBuiltinClosure, sub_5FD310, 1 upvalue); store the")
    A("//  name (EngineLuaStoreGlobalName, sub_67C540) and the builtin name")
    A("//  (KoreRegisterBuiltinName, sub_4076D0, -2); roll the cursor back;")
    A("//  return pair[0] (every caller discards it).")
    A("//")
    A("// [NOT byte-identical] -- the collapsed reconstruction of the 43 helper +")
    A("// 7 maker clones; the original's makers compile the {impl, fn} stores")
    A("// through memcpy_s, and the helper rolls the cursor back with")
    A("// `add dword ptr [esi+1Ch], -8` instead of writing the saved value.")
    A("static int RegisterWorldBuiltin(int *pair, const char *name, int impl, int fn, int upvalue)")
    A("{")
    A("    int value = pair[0];")
    A("    if (value != 0)")
    A("    {")
    A("        int *table = *(int **)value;          // the value-stack buffer object")
    A("        int  cursor = *(int *)(table + 0x1C);")
    A("        KoreGlobalGetByIntPair((int)table, (int)*(int **)table + 204,")
    A("                               pair[1], (int *)cursor);                    // sub_5DF650")
    A("        *(int *)(table + 0x1C) = cursor + 8;")
    A("        int *slot = (int *)KoreValueArraySlot(table, 8);                   // sub_5DC450")
    A("        slot[0] = impl;")
    A("        slot[1] = fn;")
    A("        KoreRegisterBuiltinClosure((int)table, upvalue, 1);                // sub_5FD310")
    A("        EngineLuaStoreGlobalName((DWORD *)pair, (DWORD *)table, name);     // sub_67C540")
    A("        KoreRegisterBuiltinName((int)table, -2, name);                     // sub_4076D0")
    A("        *(int *)(table + 0x1C) = cursor;                                   // roll back")
    A("    }")
    A("    return value;")
    A("}")
    A("")

    # ---- the function ----
    A("//  CLuaManagerImplRegisterWorld  (0x6F87C0 - 0x6F9682)  -- the world/entity")
    A("//  registration pass of the serialise run.  Builds the \"Debug\" table pair")
    A("//  (EngineLuaDebugTable, sub_633E70), registers the 29 Debug-table builtins")
    A("//  over it, then the module's global pair (EngineLuaGlobalTable, sub_67C390")
    A("//  -- called mid-function at 0x6F8C27) and the 64 module-global builtins")
    A("//  over it, then the 7 subtables \"Timing\" / \"AIManagerCFunctions\" /")
    A("//  \"CameraManager\" (the g_slot_1DCA570 name) / \"Logging\" / \"ScriptFunction\" /")
    A("//  \"Text\" / \"QuestTracker\" (EngineLuaEnsureTable, sub_67C2B0) with their 17")
    A("//  builtin registrations + the \"GetWorldFrame\" int-get on the Timing table")
    A("//  (EngineLuaRegisterIntGet, sub_618590), and finally releases the nine")
    A("//  {value, ctrl} pairs.  The 110 builtin registrations are 99 registration")
    A("//  helper calls + 11 inline closure blocks -- all collapsed into")
    A("//  RegisterWorldBuiltin above (see its family comment).  thiscall (the impl")
    A("//  in ECX) + one stack arg (the impl's +0 word = the Lua module); sole")
    A("//  caller CLuaManagerImplInitialiseSerialise (0x6F9696).")
    A("//")
    A("//  int CLuaManagerImplRegisterWorld(void *impl, int luaModule)")
    A("//")
    A("// [NOT byte-identical] placement-dependent (the ~118 relative calls), it refs")
    A("// the high-VA .rdata name strings, and the original's ___security_cookie /")
    A("// __security_check_cookie prologue is not reproduced.  The original keeps the")
    A("// nine pairs as adjacent stack locals (var_4C .. var_C) and releases them in")
    A("// the order QuestTracker / Text / ScriptFunction / Logging / CameraManager /")
    A("// AIManagerCFunctions / Timing / _G / Debug, the compiler having merged each")
    A("// pair's zeroing into the NEXT block's prologue (not reproduced -- each")
    A("// release is followed by its own zeroing); the Debug pair is never zeroed and")
    A("// its ctrl supplies the return value.")
    A("static int CLuaManagerImplRegisterWorld(void *impl, int luaModule)")
    A("{")
    A("    // the two table pairs (the original's var_44 / var_4C stack locals)")
    A("    int debugPair[2];")
    A("    int globalPair[2];")
    A("    // the subtable pairs (the original's var_C .. var_14 stack locals)")
    A("    int timingPair[2];")
    A("    int aiManagerPair[2];")
    A("    int cameraManagerPair[2];")
    A("    int loggingPair[2];")
    A("    int scriptFunctionPair[2];")
    A("    int textPair[2];")
    A("    int questTrackerPair[2];")
    A("")

    seen_section = set()
    for site in SITES:
        kind = site[0]
        if kind == "dbg":
            A("    // ---- the Debug-table builtins (0x6F87EE - 0x6F8C15) ----")
            A("    EngineLuaDebugTable((DWORD *)debugPair, luaModule);            // sub_633E70 (0x6F87E6)")
            A("")
        elif kind == "glob":
            A("    // ---- the module-global builtins (0x6F8C27 - 0x6F92BE) ----")
            A("    EngineLuaGlobalTable(globalPair, luaModule);                   // sub_67C390 (0x6F8C27)")
            A("")
        elif kind == "reg":
            _, pair, lua, target, uv, comment = site
            line = ("    RegisterWorldBuiltin(%s, \"%s\", (int)impl, (int)%s, (int)%s);   // %s"
                    % (pair, lua, target, uv, comment))
            A(line)
        elif kind == "ens":
            _, outvar, nameexpr, comment = site
            if "timingPair" in outvar and "seen_section" not in seen_section:
                A("    // ---- the subtables (0x6F92C3 - 0x6F94B2) ----")
                seen_section.add("seen_section")
            A("    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)&%s, %s);   // %s" % (outvar, nameexpr, comment))
        elif kind == "int":
            _, pair, name, fnexpr, comment = site
            A("    EngineLuaRegisterIntGet(%s, \"%s\", %s);   // %s" % (pair, name, fnexpr, comment))

    # ---- epilogue ----
    A("")
    A("    // ---- the epilogue: release the nine pairs (0x6F94B7 - 0x6F967F) ----")
    A("    // (each release is the ctrl block's own InterlockedDecrement / dispatch /")
    A("    // LHFree -- ReleaseLookupCtrl; the original merged each pair's zeroing")
    A("    // into the NEXT block's prologue, which is not reproduced)")
    for name in ["questTrackerPair", "textPair", "scriptFunctionPair", "loggingPair",
                 "cameraManagerPair", "aiManagerPair", "timingPair", "globalPair"]:
        A("    ReleaseLookupCtrl(%s[1]);" % name)
        A("    %s[0] = 0;" % name)
        A("    %s[1] = 0;" % name)
        A("")
    A("    // the Debug pair: never zeroed -- its ctrl release result is the return")
    A("    // value (the original's final InterlockedDecrement / LHFree eax; the")
    A("    // caller discards it, and LHFree is void in this build).")
    A("    {")
    A("        int result = debugPair[1];")
    A("        if (result != 0)")
    A("        {")
    A("            result = InterlockedDecrement((volatile LONG *)debugPair[1]);")
    A("            if (result == 0)")
    A("            {")
    A("                DWORD *b = (DWORD *)debugPair[1];")
    A("                ((void (*)(DWORD))b[1])(b[2]);")
    A("                LHFree(b);")
    A("            }")
    A("        }")
    A("        return result;")
    A("    }")
    A("}")
    return "\n".join(L) + "\n"
