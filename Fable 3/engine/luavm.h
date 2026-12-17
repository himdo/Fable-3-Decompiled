// Fable 3 — engine Lua / KoreVM module declarations (the "Fable 3" Lua
// environment: the 1032-byte KoreVM host module, the CLuaManager /
// CEntityScriptHandleManager wrappers, and ReinitEngineLua). Implemented in
// engine/luavm.cpp (split out of gamemain.cpp, the frontend run module).

#ifndef F3_LUAVM_H
#define F3_LUAVM_H

#include "common/common.h"   // F3SharedBuffer

// int KoreGetVMCore(void)   (sub_673C50, 0x673C50 - 0x673C56)
// -- the 6-byte getter of the Kore VM core object (g_dword_1DBDD4C;
// 0 = no live VM).  5963 callers in the original.
int KoreGetVMCore(void);

// void DestroyLuaModule(int luaModule)   (sub_6281B0, 0x6281B0 - 0x6281B5)
// -- release the engine's "Fable 3" Lua module (the 1032-byte KoreVM host)
// by forwarding to DestroyLuaModuleBody (sub_5EDFE0).
void DestroyLuaModule(int luaModule);

// int ReinitEngineLua(void *obj, int flag)   (0x61A470 - 0x61A5D1)
// -- (re)build the engine's Lua environment (the +0xBC Lua module, the +0xC0
// CLuaManager, the +0xC4 CEntityScriptHandleManager).  obj = the CGameEngine.
int ReinitEngineLua(void *obj, int flag);

// int ReportLuaScriptError(int vmcore, int a2, int a3, F3SharedBuffer **pathSlot,
//                          F3SharedBuffer **msgSlot)   (sub_6281C0, 0x6281C0 - 0x6282E7)
// -- the Lua-module script error report emitter: snapshots the KoreVM value
// depth, builds the script's "@"-prefixed chunk name (the 0x1DBE290
// script-directory slot + the path slot through SharedSlotConcat /
// ResolvePathSlot / SharedSlotConcatLiteral), dispatches the run/format leaf
// (Sub604CF0, sub_604CF0 -- a documented remaining stub) and restores the
// depth through KoreValueStackSetDepth (sub_407440).  Returns 0 when the leaf
// reported an error or the hash-table insert conflicted, 1 otherwise.
// Declared here so engine/gamemain_banks.cpp's SpeechBankMountReportError
// (sub_616660) can dispatch the same report.
int ReportLuaScriptError(int vmcore, int a2, int a3, F3SharedBuffer **pathSlot,
                         F3SharedBuffer **msgSlot);

// void WorkerWaitAndFlush(void)   (sub_19D8250, 0x19D8250 - 0x19D8317)
// -- the a5<=0 path's wait/flush step (GetCurrentThreadId + the 4-slot
// dword_20B6BB8 walk + the byte_1E2E7B8 capture + sub_19C0660 -- the lock +
// the dispatch).  Calls no callees itself beyond the dispatch / flush chain.
void WorkerWaitAndFlush(void);

// int WorkerCommit(void)   (sub_19D0DC0, 0x19D0DC0 - 0x19D0E27)
// -- the a5<=0 path's commit: LeaveCriticalSection(0x20B68B0) + the
// GetCurrentThreadId walk + the byte_1E2E7B8 capture + the sub_19C0400
// dispatch.  Returns the thread id / dispatch result.
int WorkerCommit(void);

// void WorkerChannelPostRelease(int index, int channel)   (sub_19D0C00,
// 0x19D0C00 - 0x19D0C64)
// -- post the worker command 4 ("release table entry N") onto the worker
// command channel at dword_20B6BB8[channel]: the ring-buffer word sequence
// { opcode 4, command word, index } plus the +0x38/+0x3C cursor stamps.  The
// channel executor's opcode-4 case then runs the same step as
// WorkerWaitAndFlush / WorkerCommit's a2 <= 0 path -- dispatching
// vtable[0](g_unk_20B685C[index], 1).  index == -1 is the "already released"
// sentinel and posts nothing.  Called by engine/gamemain_gui.cpp's
// CGuiMaybeReleaseStep on its a2 > 0 path.
void WorkerChannelPostRelease(int index, int channel);

// int WorkerChannelPostStep(int value, int channel, DWORD object)   (sub_19D0CE0,
// 0x19D0CE0 - 0x19D0D4D)
// -- post the worker command 6 ("apply a worker step") onto the worker command
// channel at dword_20B6BB8[channel]: the ring-buffer word sequence
// { opcode 6, command word, value } plus the +0x38/+0x3C cursor stamps, with
// the vt[2] thiscall dispatch on `object` (this = object, the argument = the
// channel object) run before the closing stamps.  Returns the command-word
// pointer the emitter leaves in EAX (0 when the channel does not exist).  The
// channel executor's opcode-6 case (0x19D6A50) reads the words back and calls
// WorkerStepApply.  Called by engine/gamemain_gui.cpp's WorkerStepDispatch on
// its a3 > 0 path.
int WorkerChannelPostStep(int value, int channel, DWORD object);

// void WorkerStepApply(int index, DWORD object, double time)   (sub_19D5C50,
// 0x19D5C50 - 0x19D5CFA)
// -- run a worker step inline against the worker-step table (the
// dword_20B681C / dword_20B6820 base/end pair): time == -1.0 is the "now"
// sentinel (GetEngineTime() is used instead), then -- when 0 <= index < the
// element count and the element is non-null -- element->vt[4](element, object,
// time), and when element[+0x3C] is set and object->vt[1](object) answers
// 1 / 2 / 3 / 5 / 6 / 9 the owner chain sub_1959690(owner + 0x51C, element) /
// sub_1A1BFD0(owner + 0x52C, element) runs (owner = element[+0x14]; both are
// documented [remaining stubs]).  Called by the channel executor's opcode-6
// case and by engine/gamemain_gui.cpp's WorkerStepDispatch on its a3 <= 0
// path.
void WorkerStepApply(int index, DWORD object, double time);

// int g_unk_20B685C;  (0x20B685C) -- the two region cells -- the table base pointer
// (shared with gamemain_gui.cpp's +0xE4 container-walk release step).
// int g_unk_20B6860;  (0x20B6860) -- the table end pointer
extern int g_unk_20B685C;
extern int g_unk_20B6860;

// void ResetEngineTest(int luaModule)   (nullsub_28, 0x70DBB0)
// -- the one-byte `retn` no-op paired with RegisterEngineTest (the argument
// is unused; ReinitEngineLua pushes the Lua module, RunFrontEnd does not).
void ResetEngineTest(int luaModule);

// void RegisterEngineTest(int luaModule)   (sub_70DDB0, 0x70DDB0 - 0x70DEBA)
// -- register the "Debug.EngineTest" Lua module: ensure the "Debug" table
// (sub_633E70) + the "EngineTest" subtable (sub_67C2B0) and register the
// five methods (AddMistInstance, UpdateMaterialParameterFloat,
// UpdateMaterialParameterVec4, GetSelectedPrimitiveResourceID,
// SetSelectedPrimitive).  Called from ReinitEngineLua (flag set) and
// RunFrontEnd, always right after ResetEngineTest.
void RegisterEngineTest(int luaModule);

// int KoreRegisterBuiltinClosure(int mod, int fn, int v)   (sub_5FD310)
// -- a documented no-op in this build (the builtin-closure registration
// machinery is unreached while the VM is not running).  Declared here so
// engine/gamemain_gui.cpp's SlotElementPublish (sub_D6FE10) can register a
// slot element's built-in closure exactly as the original does.
void KoreRegisterBuiltinClosure(int mod, int fn, int v);

// int KoreHashTableInsert(int table, int a2, int a3, int a4)   (sub_5EC960)
// -- the setjmp/longjmp-guarded VM call / hash-table insert handler (defined
// in engine/luavm.cpp).  Declared here so engine/gamemain_gui.cpp's
// SlotElementPublish (sub_D6FE10) can insert a published slot-element record.
int KoreHashTableInsert(int table, int a2, int a3, int a4);

// int KoreValueStackSetDepth(int vmcore, int depth)   (sub_407440)
// -- the KoreVM value-stack depth setter (defined in engine/luavm.cpp).
// Declared here so engine/gamemain_gui.cpp's SlotElementPublish (sub_D6FE10)
// can restore the VM stack depth after publishing an element.
int KoreValueStackSetDepth(int vmcore, int depth);

#endif // F3_LUAVM_H
