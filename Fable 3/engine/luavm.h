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

// int *EngineLuaGlobalTable(int *obj, int luaModule)   (sub_67C390)
// -- builds / re-reads a Kore global-table pair into obj (the {value, refblock}
// pair).  Exported so engine/gamemain_gui.cpp's CGuiCaptureStateEval (the
// "UnwrappingGift" / "Guild" Lua gates) can drive the same pair helpers.
int *EngineLuaGlobalTable(int *obj, int luaModule);

// DWORD *KoreLookupBuiltinValue(DWORD *thisPair, DWORD *out, const char *name)
// -- looks up the named builtin value in thisPair, writing the resolved
// {value, refblock} pair into out.  Returns the resolved pair.
DWORD *KoreLookupBuiltinValue(DWORD *thisPair, DWORD *out, const char *name);

// void KoreReleaseLookupPair(DWORD *pair)   (sub_6F0310)
// -- drops the reference held by a lookup pair: InterlockedDecrement the
// pair's refblock and free it (via the block's vt[1] + LHFree) at zero.
void KoreReleaseLookupPair(DWORD *pair);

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
// (Sub604CF0, sub_604CF0 -- the KoreRecordNameString forwarder) and restores the
// depth through KoreValueStackSetDepth (sub_407440).  Returns 0 when the leaf
// reported an error or the hash-table insert conflicted, 1 otherwise.
// Declared here so engine/gamemain_banks.cpp's SpeechBankMountReportError
// (sub_616660) can dispatch the same report.
int ReportLuaScriptError(int vmcore, int a2, int a3, F3SharedBuffer **pathSlot,
                         F3SharedBuffer **msgSlot);

// void WorkerWaitAndFlush(void)   (sub_19D8250, 0x19D8250 - 0x19D8317)
// -- the a5<=0 path's wait/flush step (GetCurrentThreadId + the 4-slot
// dword_20B6BB8 walk + the byte_1E2E7B8 capture + WorkerChannelResume --
// the lock + the dispatch).  Calls no callees itself beyond the dispatch /
// flush chain.
void WorkerWaitAndFlush(void);

// int WorkerCommit(void)   (sub_19D0DC0, 0x19D0DC0 - 0x19D0E27)
// -- the a5<=0 path's commit: LeaveCriticalSection(0x20B68B0) + the
// GetCurrentThreadId walk + the byte_1E2E7B8 capture + the WorkerChannelFlush
// dispatch.  Returns the thread id / dispatch result.
int WorkerCommit(void);

// char WorkerChannelFlushedFlag(int index)   (sub_19E1AC0, 0x19E1AD0)
// -- the worker command channel's +0x48 flushed/synced flag read by channel
// index (the flag WorkerSyncWait reads as wasSynced).  0 on an un-created
// channel (this build never creates them).  Called by engine/gamemain_gui.cpp's
// EngineLockWorkerJoin to gate its channel-1 resume / re-stamp pair.
char WorkerChannelFlushedFlag(int index);

// void WorkerChannelResumeIndex(int index)   (sub_19E1D30, 0x19E1D40)
// -- the resume-by-index wrapper: WorkerChannelResume(dword_20B6BB8[index]).
// No-op on an un-created channel.  Called by engine/gamemain_gui.cpp's
// EngineLockWorkerJoin.
void WorkerChannelResumeIndex(int index);

// int WorkerChannelFlushIndex(int index, double time)   (sub_19E1B90,
// 0x19E1BA0) -- the flush-by-index wrapper: WorkerChannelFlush(dword_20B6BB8[
// index], time).  No-op on an un-created channel.  Called by
// engine/gamemain_gui.cpp's EngineLockWorkerJoin.
int WorkerChannelFlushIndex(int index, double time);

// int WorkerSyncWait(int index)   (sub_19D1570, 0x19D1570 - 0x19D164A)
// -- the per-slot wait/poll follow step: flush the worker command channel
// at dword_20B6BB8[index] when it is not flushed, post the opcode-0x11 sync
// command carrying a fresh manual-reset event (plus the 0xF0F0F0F0 / opcode-4
// name/handle record), resume the channel, then pump-wait in 1-second slices
// until the worker signals the event, flush again when the channel started
// un-flushed, and close the event.  Returns CloseHandle's BOOL (0 when the
// channel does not exist in this build).  Called by WorkerWaitAndFlush's
// non-owner-thread path and engine/gamemain_gui.cpp's WorkerChannelSyncWait
// forward (sub_19E1D20).
int WorkerSyncWait(int index);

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

// int WorkerChannelPostUpdate(int value, int channel, DWORD object)   (sub_19D0D50,
// 0x19D0D50 - 0x19D0DBC)
// -- post the worker command 5 ("update an existing record") onto the worker
// command channel at dword_20B6BB8[channel]: the ring-buffer word sequence
// { opcode 5, command word, value } plus the +0x38/+0x3C cursor stamps, with
// the vt[3] (offset 0x0C) thiscall dispatch on `object` run before the closing
// stamps -- the opcode-6 emitter's byte-identical twin apart from the opcode
// constant and that vtable slot.  Returns the command-word pointer the emitter
// leaves in EAX (0 when the channel does not exist).  Called by
// GuiMistSpriteRefresh (sub_19E25B0) below on its mode > 0 path.
int WorkerChannelPostUpdate(int value, int channel, DWORD object);

// int WorkerChannelPostPooledSlot(int poolIndex, int buffer, int value)
// (sub_19D19C0, 0x19D19C0 - 0x19D1AB8)
// -- take a record handle off the per-index handle pool (g_koreHandlePool at
// 0x20B6A24) and post the worker command 3 onto the channel at
// dword_20B6BB8[poolIndex]: the buffer's vt[4] query gates the pop, the ring
// words are { opcode 3, command word, pooled handle, value } and the buffer's
// vt[3] thiscall dispatch runs as the emitter's inline half.  Returns the
// pooled handle (-1 when the pool is empty -- KoreHandlePoolRefill is a
// [remaining stub] in this build).  Called by KoreFinishMistInstance on its
// a3 > 0 path and, through it, by engine/gamemain_gui.cpp's GuiMistSpriteCreate.
int WorkerChannelPostPooledSlot(int poolIndex, int buffer, int value);

// void WorkerStepApply(int index, DWORD object, double time)   (sub_19D5C50,
// 0x19D5C50 - 0x19D5CFA)
// -- run a worker step inline against the worker-step table (the
// dword_20B681C / dword_20B6820 base/end pair): time == -1.0 is the "now"
// sentinel (GetEngineTime() is used instead), then -- when 0 <= index < the
// element count and the element is non-null -- element->vt[4](element, object,
// time), and when element[+0x3C] is set and object->vt[1](object) answers
// 1 / 2 / 3 / 5 / 6 / 9 the owner chain sub_1959690(owner + 0x51C, element)
// [remaining stub] / WorkerOwnerTrackElement(owner + 0x52C, element) (the
// sub_1A1BFD0 tracking-deque register, now implemented) runs (owner =
// element[+0x14]).  Called by the channel executor's opcode-6
// case and by engine/gamemain_gui.cpp's WorkerStepDispatch on its a3 <= 0
// path.
void WorkerStepApply(int index, DWORD object, double time);

// int GuiMistSpriteRefresh(int value, int object, int mode)   (sub_19E25B0,
// 0x19E25C0 - 0x19E260D)
// -- refresh an already-live mist-instance record: the deferred / direct twin
// of KoreFinishMistInstance (sub_19E2610) that engine/gamemain_gui.cpp's
// GuiMistSpriteCreate pairs with.  mode > 0 posts the worker command 5
// ("update an existing record") through WorkerChannelPostUpdate with
// value = value / channel = mode / dispatch object = object and returns the
// command-word pointer (0 when the channel does not exist); mode <= 0 runs
// WorkerWaitAndFlush(), the module-static WorkerStepRetime(value, object,
// -1.0) retime (the opcode-5 element dispatch, sub_19D5CF0) and
// WorkerCommit().  49 call sites; the GUI sites all take the mode = 1 form.
int GuiMistSpriteRefresh(int value, int object, int mode);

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

// int KoreRecordNameString(int vmcore, int member, int w0, int w1,
//                          const char *str)   (sub_604C60, 0x604C60 - 0x604CF0)
// -- the VM's name / chunk record entry point (defined in engine/luavm.cpp):
// packages w0 / w1 into the { data, len } span the frame carries, collapses the
// dot runs of `str` into a scratch buffer when it is shorter than 0x103
// characters, and runs the frame through the TSC-timed closure-run pair
// (KoreTimedClosureRun / KoreClosureFrameRun).  `member` is the host member the
// frame carries -- every caller passes *vmcore + 0x288.  Declared here so
// engine/gamemain_gui.cpp's SlotElementRecordString (sub_604D50) can record a
// slot element's string into its record.
int KoreRecordNameString(int vmcore, int member, int w0, int w1, const char *str);

// DWORD *KoreKeyRecord(int obj)   (sub_19FAF90, 0x19FAF90 - 0x19FAF94)
// -- the key object's record getter (defined in engine/luavm.cpp): returns the
// pointer stored at the object's +0x04 -- the Kore value record a slot element
// publishes through.  Byte-identical (the original 4 bytes:
// mov eax,[ecx+4]; retn).  Declared here so engine/gamemain_gui.cpp's
// SlotElementPublish (sub_D6FE10) can read a published element's record.
typedef DWORD *(__thiscall *KoreKeyRecordFn)(int);
DWORD *KoreKeyRecord(int obj);

// int KoreFormatValue(int table, int valuePtr, int *outLen)   (sub_5EF090)
// -- reformat a value-stack cell as an interned string (defined in
// engine/luavm.cpp): for a float (type 3) it formats with "%0.14g", hashes
// and interns; for a pointer (type 4) it returns the pointee; otherwise
// null.  On a float / pointer hit it rewrites the cell in place to
// {entry, 4} and, when `outLen` is non-null, writes entry[0] & 0x3FFFFFFF.
// Declared here so engine/gamemain_gui.cpp's SlotElementPublishClosure
// (sub_D6FDF0) can format a slot element's pending record cell.
int KoreFormatValue(int table, int valuePtr, int *outLen);

// ---- the "Character Interaction Setup" closure-registration exports -------

// The 12-byte "callable reference" the global-function lookup writes into the
// caller's out slot: { the callable object, its 12-byte refcounted control
// block, the name's shared slot }.  (The same layout luavm.cpp's
// KoreLookupGlobalFunction documents.)
typedef struct
{
    void           *obj;    // +0x00 the callable object (block[1](block[2]) + LHFree)
    volatile LONG  *ctrl;   // +0x04 the refcounted control block (InterlockedDecrement)
    F3SharedBuffer *slot;   // +0x08 the name's shared slot (ReleaseSharedSlot)
} F3LuaFuncRef;

// void *KoreLookupGlobalFunction(void *pair, F3LuaFuncRef *out, const char *name,
//                                const void *key)   (sub_700140, 0x700140 - 0x700297)
// -- resolves a named global on a module's GlobalTable {value, ctrl} pair and
// builds the 12-byte callable reference into the caller's out slot (the
// documented no-op stub in this build -- the out is always {0, 0, initialised
// slot}).  __thiscall (the pair in ECX) + `retn 0Ch`.  Declared here so
// engine/gamemain_gui.cpp's CharacterInteractionSetup (sub_CB2D00) can run the
// same lookup.
void *KoreLookupGlobalFunction(void *pair, F3LuaFuncRef *out,
                               const char *name, const void *key);

// F3LuaFuncRef *KoreLookupFunctionRef(int *thisPair, F3LuaFuncRef *out,
//                                     const char *name, const char *key)
//      (sub_64DEB0, 0x64DEB0 - 0x64DFEE, 318 bytes)
// -- the 0x64Dxxx sibling of KoreLookupGlobalFunction: resolve a named global
// function on a module's {value, ctrl} pair and build the 12-byte callable
// reference into the caller's out slot (the same F3LuaFuncRef triple, with the
// key bound as the reference's own shared slot).  __thiscall (the pair in ECX)
// + `retn 0Ch`; the return (the out pointer) is dead at every call site.
// Declared here so engine/gamemain_gui.cpp's FieldCreateScriptCall /
// OnActionUseCreateScriptCall can build the ".Create" script function value.
// IDA renamed sub_1_64DEA0 -> KoreLookupFunctionRef.
F3LuaFuncRef *KoreLookupFunctionRef(int *thisPair, F3LuaFuncRef *out,
                                    const char *name, const char *key);

// int LuaCreateEffectCall(int this_, int a2, int a3, int a4, int a5)
//      (sub_1_929220, 0x929230 - 0x929301, 225 bytes)
// -- __thiscall + `retn 10h`: the ".Create" Lua call (registers the Slun builtin
// closure over the funcRef's +4 VM module, pushes the call arguments, then
// KoreHashTableInsert key 4 / tag -6).  In this build the funcRef.obj is always
// 0 (KoreLookupGlobalFunction is a no-op stub), so the body never runs.  Declared
// here so engine/gamemain_gui.cpp's UseEffectCreatePublish (sub_1_918080) can
// run it.  IDA renamed sub_1_929220 -> LuaCreateEffectCall.
int LuaCreateEffectCall(int this_, int a2, int a3, int a4, int a5);

// int LuaAddScriptCall(int funcRef, int a2, unsigned char *flagPtr)
//      (sub_1_6FAB60, 0x6FAB70 - 0x6FAC32, 194 bytes)
// -- __thiscall (the F3LuaFuncRef in ECX) + `retn 8`: the "AddScript" record
// registration -- the sibling of LuaCreateEffectCall / CharacterInteractionClosure5/7.
// When the funcRef's object word is live, register the Slun builtin closure over
// the object's +4 VM module, fetch the module global pair (KoreGlobalGetByIntPair +
// LuaPushGlobalValue over the a2 pair), push the single tagged flag word
// {*flagPtr, tag 1}, then KoreHashTableInsert key 2 / tag -4 (rolling the cursor
// back on a hit).  In this build the funcRef.obj is always 0 (KoreLookupGlobalFunction
// is a no-op stub), so the body never runs.  Declared here so engine/gamemain_gui.cpp's
// GeneralScriptManagerAddScript (sub_1_6F1AC0) can run it.  IDA renamed
// sub_1_6FAB60 -> LuaAddScriptCall.
int LuaAddScriptCall(int funcRef, int a2, unsigned char *flagPtr);

// int LuaCreateScriptCall(int funcRef, int pathPair, int namePair, int holder,
//                         int entity)
//      (sub_1_DE0F10, 0xDE0F20 - 0xDE107D, 349 bytes)
// -- __thiscall (the F3LuaFuncRef in ECX) + `retn 10h`: the ".Create" script
// function-call step -- the sibling of LuaAddScriptCall / LuaCreateEffectCall /
// CharacterInteractionClosure5/7.  Zero-initialises the path pair, then on a live
// funcRef.obj registers the Slun builtin closure over the callable object's +4 VM
// module, fetches the module global pair, pushes the converted name pair + the
// dereferenced entity word and inserts the record (KoreHashTableInsert key 3 /
// tag -5); the insert-hit lane builds + releases the throwaway shared slot and the
// zero-insert "ReturnFromFunction: " lane (cursor-minus-8 cell tagged 5 / 12)
// counted-assigns the "ReturnFromFunction: <name>" {block, ctrl} pair into the
// path pair.  The holder argument is never read; the return (the path pair) is
// dead at both call sites.  Declared here so engine/gamemain_gui.cpp's
// FieldCreateScriptCall (sub_1_DD3CE0) can run it.  IDA renamed sub_1_DE0F10 ->
// LuaCreateScriptCall.
int LuaCreateScriptCall(int funcRef, int pathPair, int namePair, int holder, int entity);

// int CharacterInteractionClosure7(int *funcRef, int a2, int a3, int *a4,
//                                  int a5, int a6, int a7, int a8)
//      (sub_CB4BE0, 0xCB4BE0 - 0xCB4CFD, 285 bytes)
// int CharacterInteractionClosure5(int *funcRef, int a2, int a3, int *a4,
//                                  int a5, int a6)   (sub_CB4CF0,
//      0xCB4D00 - 0xCB4DF6, 246 bytes)
// -- the "Character Interaction Setup" closure-registration pair: when the
// reference's object word is set, register the "Slun" builtin closure
// (KoreRegisterBuiltinClosure + sub_628D00), fetch the module global pair
// (KoreGlobalGetByIntPair + sub_67BDB0), push the call arguments onto the
// value stack (sub_6F99F0 / sub_630BC0 / sub_62D800) and insert the record
// (KoreHashTableInsert key 7/-9 or key 5/-7), then roll the cursor back and
// release the throwaway shared slot.  __thiscall (the F3LuaFuncRef in ECX) +
// `retn 1Ch` / `retn 14h`.  Defined in engine/luavm.cpp (the value-stack push
// helpers are luavm-internal); called by engine/gamemain_gui.cpp's
// CharacterInteractionSetup (sub_CB2D00).
int CharacterInteractionClosure7(int *funcRef, int a2, int a3, int *a4,
                                 int a5, int a6, int a7, int a8);
int CharacterInteractionClosure5(int *funcRef, int a2, int a3, int *a4,
                                 int a5, int a6);

// void KoreHeapSizeClassTableRelease(void *table)
//      (sub_1_19FE500, 0x19FE510 - 0x19FE5B2, 162 bytes)
// -- tear down one 20-byte Kore-heap size-class table: free every class head
// in the +0x08 array (maxBlockSize >> 2 of them, _msize-accounted into
// 0x2075C78), release the arena node's VirtualAlloc region chain through
// KoreHeapArenaRegionRelease (sub_1_19FD520, luavm-internal), then free the
// arena node (+0x0C), the class-head array (+0x08) and the per-size lookup
// table (+0x04).  thiscall (the table in ECX), no stack args, no result.
// The table is one of the two sub-objects of the 80-byte VM-heap object
// KoreLuaHeapObjectCtor (sub_717370) builds: +0x00 (small sizes, max 0x40) and
// +0x14 (large sizes, max 0x100); +0x28 is the region-list object released by
// sub_1_19FEA20.  Declared here so engine/gamemain_gui.cpp's
// GuiAudioBlockRelease (sub_1_D6FD70, 0xD6FD80) can release the two
// sub-tables of the 80-byte audio VM-heap block at 0x1DD4228.
void KoreHeapSizeClassTableRelease(void *table);

// void KoreHeapRegionListRelease(void *obj)
//      (sub_1_19FEA20, 0x19FEA30 - 0x19FEB22, 242 bytes)
// -- release the VirtualAlloc region-list object at +0x28 of the 80-byte
// VM-heap object: for every region node on the obj[+0x18] list, return each
// cached free block (the obj[+0x08]-slot arrays, chained through block
// +0x0C) to the 16-byte block allocator at 0x2075C28 under its spin lock
// (KoreHeapReturnBlock / KoreHeapUnlock, luavm-internal), then VirtualQuery
// the node base, take RegionSize off the 0x2075C40 / 0x2075C44 totals and
// MEM_RELEASE it.  thiscall (the object in ECX), no stack args, no used
// result.  Declared here so engine/gamemain_gui.cpp's GuiAudioBlockRelease
// (sub_1_D6FD70, 0xD6FD80) can release the third sub-object of the
// 80-byte audio VM-heap block at 0x1DD4228.
void KoreHeapRegionListRelease(void *obj);

// F3SharedBuffer **SetGameflowScriptState(F3SharedBuffer **arg)
//      (sub_615BF0, 0x615BF0 - 0x615C00, 16 bytes)
// -- copies the arg slot into the GameflowScriptState slot (0x1DBD0D0) via
// CopySharedSlot.  Declared here so engine/gamethread.cpp's
// CStartupComponentImplRelease (0x71E630) can run its empty-string slot
// round trip during the impl release/rebuild.
F3SharedBuffer **SetGameflowScriptState(F3SharedBuffer **arg);

#endif // F3_LUAVM_H
