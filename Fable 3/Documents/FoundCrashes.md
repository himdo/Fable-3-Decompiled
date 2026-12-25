# FoundCrashes

Crashes found while running the debug build of `Fable 3` under `cdb`, and the
fixes applied. One `##` section per crash, newest last.

---

## 1. `CreateCsurface` dispatched the wrong device vtable slot — jump to `0x00000001` (2026-12-06)

- **Symptom:** first-chance access violation `c0000005`, *"Attempt to execute
  non-executable address 00000001"*, on the **GameThread** during start-up.
  `!analyze -v`:

  ```
  ExceptionAddress: 00000001
     ExceptionCode: c0000005 (Access violation)
     Parameter[0]: 00000008   (Parameter[1]: 00000001)
  Attempt to execute non-executable address 00000001
  FAULTING_THREAD:  00008050      ->  # 4  Id: ... "GameThread"
  ```

  Registers: `eip=00000001 esp=<stack> ebp=00000000`, and the process died
  right after (no window ever appeared).

- **Stack:** `k` could not unwind (frame IP not in any module), so the call
  site was recovered from `dps @esp` plus breakpoint tracing:

  ```
  033ed9fc  00000001                     <- esp; the value `ret` popped
  033eda00  00000001
  033eda04  00000001
  033eda08  00000000
  033eda0c  00f069e0  Fable3!g_dword_1D9AF60+0xe0   (texture row 2)
  033eda10  00000001
  033eda14  011271d4  Fable3!g_dword_1DB1334        (surface out-param)
  033eda18  00000000
  033eda1c  00e93c75  Fable3!ResetGraphicsSurfaces+0xd5   <- live frame
  ...
  033eda80  00e8d05e  Fable3!RunFrontEnd+0x3ce
  ```

  Breakpoint trace pinned it exactly:

  ```
  === CCS about to call device vt3 ===      (00e9303f: push ecx / call eax)
  === CCS device vt3 RETURNED ===           (00e93042)
      esp = 0345d5ac + 4   -> callee cleaned only 4 bytes
  === AT ret ===  [esp] = 00000001
  (3700.1cd4): Access violation - eip=00000001
  ```

  Call chain: `RunFrontEnd` -> `ResetGraphicsSurfaces` -> `CreateCsurface`
  -> device `lpVtbl[3]` -> (stack left 36 bytes dirty) -> `ret` -> `0x1`.

- **Root cause:** two transcription errors in `CreateCsurface`
  (`engine/gamemain_graphics.cpp`):

  1. **Wrong vtable slot.** The original (`Fable3.exe` `CreateCsurface`,
     `0x1A042B0`) dispatches `*(_DWORD*)dword_1E2EEF4 + 0x60` — **slot 24**
     (the volume-texture create). The reconstruction used `[3]`, the status
     query. Confirmed against the original for every sibling device dispatch:
     `SubmitStateRegistration` 344/4=86, `CreateTexture` 92/4=23,
     `ResetGraphicsSurfaces` 100/4=25, `IsDeviceLost` 12/4=3,
     `EndFrame` 168/4=42, `BeginFrame` 164/4=41, `PresentFrame` 172/4=43,
     `FlushRenderFrame` 68/4=17, `IsDisplayReady` 12/4=3 — all already
     correct; only `CreateCsurface` was wrong.

  2. **Swapped arguments.** The original pushes
     `(device, dims[0], dims[1], dims[2], 1, flags, row, fmt, &out, 0)`
     (`[esi]`, `[esi+4]`, `[esi+8]`, then `1`). The reconstruction pushed
     `(..., dims[0], dims[1], 1, dims[2], ...)` — depth and mipmap level
     swapped.

  The slot error is what made it fatal: the slot-3 method takes one argument,
  so it cleaned 4 of the 40 bytes `CreateCsurface` had pushed. `CreateCsurface`
  then executed its `ret` with `dims[0]` (= 1) sitting on top of the stack and
  jumped to address `0x00000001`.

- **Fix:** `Fable 3/engine/gamemain_graphics.cpp`, `CreateCsurface`
  - dispatch slot `[3]` -> `[24]` (offset `0x60`), matching the original's
    `*(_DWORD*)dword_1E2EEF4 + 0x60`;
  - argument order `dims[0], dims[1], 1, dims[2]` ->
    `dims[0], dims[1], dims[2], 1` (width, height, depth, then level).

  With 10 pushed args (40 bytes) and a 9-parameter callee (`ret 36`) the stack
  is now balanced, and `ecx` already holds the device for the COM `this`.

- **Verification:** see the retry entry below / final run state.
---

## 2. `CManagerWin32_SetFlag` (naked thiscall) called through a cdecl pointer — bad `ECX` (2026-12-06)

- **Symptom:** first-chance access violation `c0000005`, *"Attempt to write to
  address `bbb5e185`"*, on the **GameThread** shortly after start-up
  (this is *past* crash #1 — the game got further).

  ```
  ExceptionAddress: 001592c4 (Fable3!CManagerWin32_SetFlag+0x00000004)
     ExceptionCode: c0000005 (Access violation)
     Parameter[0]: 00000001   Parameter[1]: bbb5e185
  Attempt to write to address bbb5e185
  ```

- **Stack:**

  ```
  02dddbbc 001592c4 Fable3!CManagerWin32_SetFlag+0x4
  02dddd4c 0015b7aa Fable3!GameThread+0x35a
  02ddfef4 00196d8e Fable3!_callthreadstart+0x1b
  02ddff2c 00196e2a Fable3!_threadstart+0x76
  ```

  Faulting instruction and registers:

  ```
  eax=00159280 ebx=02dddd78 ecx=bbb5e159 edx=00000000 esi=001e4a90 edi=00000000
  eip=001592c4
  Fable3!CManagerWin32_SetFlag+0x4:
  001592c4 88412c   mov byte ptr [ecx+2Ch],al    ds:002b:bbb5e185=??
  ```

- **Root cause:** calling-convention mismatch at the `vt[10]` dispatch in
  `RunFrontEnd` (`engine/gamemain.cpp`).

  `CManagerWin32_SetFlag` is `__declspec(naked)` and byte-identical to the
  original's slot-10 body:

  ```asm
  mov al, [esp+4]      ; the single stack argument (the flag)
  mov byte ptr [ecx+2Ch], al
  retn 4
  ```

  i.e. a **thiscall**: `this` in `ECX`, one argument at `[esp+4]`, and the
  callee cleans 4 bytes. The call site cast it to a plain C function pointer:

  ```c
  ((void (*)(void *, int))vt[10])(mgr, (unsigned char)g_byte_1DBD01F);
  ```

  A cdecl cast pushes *both* `mgr` and the flag and leaves `ECX` undefined, so
  inside the naked body `[esp+4]` held `mgr` instead of the flag and
  `[ecx+0x2C]` wrote through whatever garbage `ECX` happened to hold
  (`0xbbb5e159`).

- **Fix:** `Fable 3/engine/gamemain.cpp`, `RunFrontEnd` step 11 — dispatch
  slot 10 through a `__thiscall` function-pointer type so MSVC stages `mgr`
  in `ECX` and pushes only the flag:

  ```c
  ((void (__thiscall *)(void *, int))vt[10])(mgr, (unsigned char)g_byte_1DBD01F);
  ```

  Slot 8 (`CManagerWin32_GetWindow`) on the next line is a plain C function in
  this build that ignores its argument, so it deliberately keeps the cdecl
  form (noted in a comment at the call site).

- **Verification:** see the retry entry below / final run state.

---

## 3. `KoreHeapInitGrow` wrote the API-table flag through `h[1]` without the indirection — heap overrun (2026-12-06)

- **Symptom:** first-chance access violation `c0000005`, *"Attempt to write to
  address `033ffa10`"*, on the **GameThread** during Lua re-init inside
  `RunFrontEnd`.

  ```
  ExceptionAddress: 00dd28c6 (Fable3!KoreHeapInitGrow+0x000002f6)
     ExceptionCode: c0000005 (Access violation)
     Parameter[0]: 00000001   Parameter[1]: 033ffa10
  Attempt to write to address 033ffa10
  ```

- **Stack:** (this one unwound cleanly)

  ```
  034fd45c 00dd28c6 Fable3!KoreHeapInitGrow+0x2f6
  034fd4d0 00dd926c Fable3!KoreModulePacing+0x8c
  034fd4f0 00dd93ab Fable3!CLuaManagerImplRunSerialiseScript+0xeb
  034fd528 00ddd750 Fable3!ReinitEngineLua+0xb0
  034fd53c 00dad8ab Fable3!RunFrontEnd+0xc1b
  034fd6c4 00dab7aa Fable3!GameThread+0x35a
  ```

  Faulting instruction and the preceding context:

  ```
  eax=0009001f ebx=033f1f74 ecx=033fef50 edx=ffff7fc0 esi=00000000 edi=0000001f
  00dd28c0 8b4b04        mov ecx,dword ptr [ebx+4]        ; ecx = h[1]
  00dd28c3 83c418        add esp,18h
  00dd28c6 c681c00a000001 mov byte ptr [ecx+0AC0h],1      ; ds:002b:033ffa10=??
  ```

- **Root cause:** two compounding mistakes on the *"set the API-table +0x2B0
  flag"* store in `KoreHeapInitGrow` case 6
  (`engine/luavm.cpp`):

  ```c
  *(char *)((int *)h[1] + 0x2B0) = 1;
  ```

  1. **Missing indirection.** The API table lives *behind* the heap's +0x04
     word. The original is `*(_BYTE *)(*(_DWORD *)v16 + 688) = 1;` with
     `v16 = h[1]` — i.e. `*(int *)h[1]` first. `case 1` of the same function
     already dereferenced correctly (`int table = *(int *)h[1];`), and so does
     the original's low-memory-warn dispatch
     (`**(_DWORD **)(v5 + 4) + 692`).
  2. **Scaled offset.** `0x2B0` is a *byte* offset, but adding it to an
     `int *` scaled it by four to `0xAC0` (2752).

  Together the store went to `h[1] + 2752` instead of `*(int*)h[1] + 688`,
  running off the end of the block into uncommitted memory.

- **Fix:** `Fable 3/engine/luavm.cpp`, `KoreHeapInitGrow` — three accesses to
  the API table corrected to go through `*(int *)h[1]` with byte offsets:

  ```c
  // case 6, low-memory printer   (original: **(_DWORD **)(v5+4) + 692)
  int *table = *(int **)h[1];
  // case 6, the +0x2B0 flag      (original: *(_BYTE *)(*(_DWORD *)v16 + 688) = 1)
  *(char *)((char *)(*(int *)h[1]) + 0x2B0) = 1;
  // epilogue, the +0x2A8/+0x2AC QPC counter (original: v21 = *v18; (v21+680))
  int *table = *(int **)h[1];
  ```

- **Verification:** see the retry entry below / final run state.

## 4. KoreFindFreeBlock runs off the block table (missing cell indirection)

**Symptom** -- first-chance `c0000005` *reading* an unmapped address inside
`Fable3!KoreFindFreeBlock+0x27` (`cmp dword ptr [esi+eax*4+4],edi`), reached
from `ReinitEngineLua` on GameThread. `ecx`/`eax` held an index around
`0x0386_9BB2`, so `[rows + idx*20]` landed ~1.2 GB past the row array.

**Stack**

```
Fable3!KoreFindFreeBlock+0x27
Fable3!KoreFindGlobalRow+0x56
Fable3!KoreTableSet+0x83
Fable3!KoreArraySet+0x2a
Fable3!KoreLookupSlotByIndex+0x18a   (KoreSlotSet inlined)
Fable3!ReinitEngineLua+0x11d
Fable3!RunFrontEnd+0xc1b
Fable3!GameThread+0x35a
```

**Root cause** -- `KoreSlotSet` (engine/luavm.cpp, original `sub_407A90` ->
`sub_5E0630`) treats the value-array cell as the table itself. The cell is a
`{payload, type}` *pair*: `cell[1] == 5` marks it as "holds a table", and the
payload word `cell[0]` is the actual table descriptor. The original
(`sub_5E0630`) is

```c
if ( a2[1] == 5 )  KoreArraySet(*a2, Size, ArgList, a4);
else { v4 = KoreEnsureBackingTable(*a2, Size, 0, 0, ArgList);
       KoreArraySet(v4, Size, ArgList, a4); }
```

while the reconstruction passed `cell` (the pair address). Everything then
read the pair as a table: `t[1]` was the constant `5` (used as the hash mask),
`t[2]` was the following heap word, and `t[3]`/`t[4]` were unrelated fields.
Measured at the fault, the "table" was

```
+0x00 02c023f8   <- the real descriptor (never read)
+0x04 00000005   <- read as the hash mask
+0x08 02c02458   <- read as the row array (actually heap string data)
+0x0C 00100000   +0x10 02c02428
```

so the first row's `next` field was the ASCII word `"INDI"` (0x49444E49) and
`(next - rows) / 20` produced the bogus index 0x0386_9BB2.

**Fix** -- engine/luavm.cpp `KoreSlotSet`: pass `cellp[0]` (the payload word)
to `KoreArraySet` / `KoreEnsureBackingTable` instead of the cell address; the
cell address is still used only for the `cellp[1] == 5` type test.

**Verification** -- pending.

## 5. KoreLookupBuiltinValue dereferences an uninitialised pair (EngineLuaGlobalTable stub)

**Symptom** -- first-chance `c0000005` *reading* address `0x0000000C` at
`Fable3!KoreLookupBuiltinValue+0x44` (`mov ecx,dword ptr [ecx+0Ch]`, ecx = 0),
on GameThread during the Lua re-init.

**Stack**

```
Fable3!KoreLookupBuiltinValue+0x44
Fable3!EngineLuaEnsureTable+0x1b
Fable3!RegisterEngineTest+0x26      (EngineLuaDebugTable inlined)
Fable3!RunFrontEnd+0xe15
Fable3!GameThread+0x35a
```

**Root cause** -- `EngineLuaGlobalTable` (engine/luavm.cpp, original
`sub_67C390`) was a pure no-op stub:

```c
static void EngineLuaGlobalTable(int *obj, int luaModule) { (void)obj; (void)luaModule; }
```

The original appends `"_G"` to the module string pool, resolves it through the
builtin string op (`sub_5E4E10`) and assembles the `{value, ctrl}` pair into
its first argument with `sub_67C090` (`"GlobalTable"`). Because the stub never
wrote the output, `EngineLuaDebugTable` left `RegisterEngineTest`'s
`classPair[2]` local **uninitialised**, and the very next call
(`EngineLuaEnsureTable(classPair, testPair, "EngineTest")`) fed that stack
garbage to `KoreLookupBuiltinValue`. Measured at the fault the "pair" was

```
thisPair 0305d7a0 -> { 0305d960, 004ac598 }   both stack/image garbage
table    0305d960 -> { 02f57fe8, 0, ... }
buffer   02f57fe8 -> { 0305d960, ... }
```

so `buffer[0] + 0xCC` landed on a zero `{value, tag}` cell; `KoreGlobalGetBy-
IntPair` took the non-type-5 branch and `KoreGlobalGetByIntIndirect` read
`[0 + 0x0C]`.

**Fix** -- engine/luavm.cpp: `EngineLuaGlobalTable` now zeroes the output pair,
matching the documented "`{value, ctrl}` pair always stays `{0, 0}`" stub
behaviour of its siblings (`EngineLuaStoreGlobalName` and the registration
family). `sub_5E4E10` remains unimplemented, so the global-table registration
is still a no-op, but the pair is now well defined instead of garbage.

**Verification** -- pending.

## 6. MountVideoFile pushes a half-initialised vector element (garbage refblock)

**Symptom** -- first-chance `c0000005` *writing* to `00f121a5` at
`KERNEL32!InterlockedIncrement+0xb` (`lock xadd dword ptr [ecx],eax`), reached
from the video-vector push during `RunFrontEnd`. The target address is
unaligned and sits inside the image's code section, so the write faults.

**Stack**

```
KERNEL32!InterlockedIncrement+0xb
Fable3!SehVecFill+0x25
Fable3!SehVecInsert+0x124
Fable3!MountVideoFile+0xa1
Fable3!RunFrontEnd+0xe3b
Fable3!GameThread+0x35a
```

**Root cause** -- `MountVideoFile` (engine/gamemain_videos.cpp, original
`0x61BFE0`) appended to the +0x30 video vector through

```c
void *value = video;
...
SehVecPushBack((char *)obj + 0x30, &value);
```

but `SehVecPushBack`/`SehVecInsert`/`SehVecFill` all treat their element
argument as an 8-byte `{obj, refblock}` **pair** and `InterlockedIncrement`
the second word. `value` was a single pointer, so the refblock word was
whatever stack slot happened to follow it -- measured at the fault as
`0x00f121a5`, an unaligned address inside `Fable3!.text`.

The original gets the pair right by stack adjacency: `sub_61BFE0` keeps the
`CLegacyMemoryFile` pointer `v8` at `[esp+8h]` and the 12-byte wrapper
`lpAddend` at `[esp+0Ch]`, then passes `&v8`, so the pair is
`{video, wrapper}`.

**Fix** -- build the pair explicitly:

```c
void *value[2];
value[0] = video;
value[1] = wrapper;
SehVecPushBack((char *)obj + 0x30, value);
```

which reproduces the original's `{video, wrapper}` regardless of stack
layout (and still yields `{0, 0}` when the file or the wrapper alloc fails).

**Verification** -- pending.

## 7. KoreDumpVMStats reads the module block as if it were the VM

**Symptom** -- two different failures in the post-pump teardown, both inside
the Lua-module release, varying between runs:

* `c0000374` *Critical error* (heap corruption) reported by `RtlFreeHeap`
  from `Fable3!free` under `CLuaManagerImplDtor` <- `CGameEngineCleanup+0x58`;
* `c0000005` *reading* `032ef01c` at `Fable3!KoreDumpVMStats+0x5`
  (`mov ebx,dword ptr [esi+0CCh]`, esi = 032eef50) under
  `DestroyLuaModuleBody+0x1e` <- `CGameEngineCleanup+0x9e`.

**Stack**

```
Fable3!KoreDumpVMStats+0x5
Fable3!DestroyLuaModuleBody+0x1e
Fable3!CGameEngineCleanup+0x9e
Fable3!GameThread+0x36f
```

**Root cause** -- `KoreDumpVMStats` (engine/luavm.cpp, original `sub_5DEB70`)
bound its VM pointer to the module block itself:

```c
static void KoreDumpVMStats(int mod)
{
    int *vm = (int *)mod;          // <-- the block, not the VM
    ...
    int registrySize = KoreFindFirstFreeAlloc(vm[0xCC / 4]);
```

The original dereferences first -- `v2 = *a1;` and then reads
`*(_DWORD *)(*a1 + 204)`, `*(*a1 + 692)`, `v2[48]`, `v2[49]`, `*(*a1 + 8)` --
so every stat field lives one indirection deeper, at `*mod`. The module block
is only 176 bytes (0x32EEF50..0x32EF000 measured), so `mod + 0xCC` ran off the
end of the allocation into the next (unmapped) page; the bogus
`KoreFindFirstFreeAlloc` argument then also wrote through a stray pointer,
which is what the heap manager later reported as corruption.

**Fix** -- engine/luavm.cpp:

```c
int *vm = (int *)*(int *)mod;
```

The `vm == 0` guard now tests `*mod`, which keeps the same stub-world
zeroed-block no-op behaviour. All the other fields in the function were
already expressed relative to `vm` and are unchanged.

**Verification** -- pending.

## Crash #8 -- heap corruption c0000374 in CLuaManagerImplDtor (wrong wrapper slots)

**Symptom.** `Critical error detected c0000374` (heap corruption) raised inside the
CRT/ntdll heap manager during `free` on the GameThread, reproducibly at the start of
the engine teardown.

**Stack.**
```
free
 <- Fable3!CLuaManagerImplDtor+0x9e4
 <- Fable3!CLuaManagerDeletingDtor+0x11
 <- Fable3!CGameEngineCleanup+0x58
 <- Fable3!GameThread+0x36f
 <- _callthreadstart / _threadstart
```

**Root cause.** `CLuaManagerImplDtor` (engine/luavm.cpp, original sub_6F7680) freed the
wrong member word in two clusters. IDA ground truth:

```
; the +0x214 cluster
006F773D  lea ebx,[esi+214h]
006F774E  call sub_6EDDE0
006F7753  mov ecx,[ebx+18h]      ; this[0x22C]
006F7757  call LHFree
006F775C  mov edx,[ebx]          ; this[0x214]   <-- the wrapper
006F7765  call LHFree

; the +0xE4 cluster
006F7DE5  lea ebx,[esi+0E4h]
006F7DF6  call sub_7088A0
006F7DFB  mov edx,[ebx+18h]      ; this[0xFC]
006F7DFF  call LHFree
006F7E04  mov eax,[ebx]          ; this[0xE4]    <-- the wrapper
006F7E0D  call LHFree
```

The reconstruction used `this8[85]` (+0x154) and `this8[58]` (+0xE8) where the
original uses `this[0x214]` (this8[133]) and `this[0xE4]` (this8[57]).

`+0x154` is the owner block of the 0x158 shared slot, so it was released *here* and
then released a second time by the shared-slot walk further down
(`ReleaseSharedSlot(&this8[86]); OwnerBlockRelease(&this8[85])`) -- a double free, which
is exactly what the heap manager reports as c0000374. `+0xE8` is one word past the head
of its cluster and is not a heap block at all.

Cross-checking the rest of the destructor against the original also showed that the
owner-block walk was missing four entries: the original releases owner blocks
`this[0x1EC]`, `this[0x19C]`, `this[0x14C]` and `this[0x12C]` (with their size words
`this[0x1E8]`, `this[0x198]`, `this[0x148]`, `this[0x128]` zeroed) in between the
shared-slot pairs. Those were leaks rather than corruption, but are now reproduced.

**Fix.** engine/luavm.cpp `CLuaManagerImplDtor`:
- `this8[85]` -> `this8[133]` for the +0x214 wrapper,
- `this8[58]` -> `this8[57]` for the +0xE4 wrapper,
- four `OwnerBlockRelease(&this8[123|103|83|75]); this8[122|102|82|74] = 0;` lines added
  at the positions the original disassembles them.

**Verification.** pending -- rebuild and re-run under cdb.

## Crash #9 -- Permanent Bank Mounter faults on the freed GameThread stack

**Symptom.** First-chance `c0000005` reading `????????` at
`Fable3!MountVideoFile+0x6e` (`mov ecx,dword ptr [ebx+3Ch]`, ebx = the CGameEngine
pointer) on the thread named "Permanent Bank Mounter". The heap-corruption break of
crash #8 was gone by this point, so this was the only remaining fault, and it always
occurred after the GameThread had already finished.

**Stack.**
```
Fable3!MountVideoFile+0x6e
 <- Fable3!MountPermanentBanks+0x97
 <- Fable3!_callthreadstart / _threadstart
```

`~*k` at the fault showed the main thread already inside
`WinMain -> RunGame -> PumpWorker -> NtUserWaitMessage` and **no thread named
"GameThread"** in the process at all -- the GameThread had returned.

**Root cause.** Thread lifetime, not a transcription defect. `GameThread`
(original 0x615380) keeps the whole 356-byte `CGameEngine` in the stack local
`char ArgList[356]`, and `RunFrontEnd` publishes the bank-mounting thread with

```c
dw[0x80 / 4] = (DWORD)_beginthread(MountPermanentBanks, 0x40000u, obj);
```

so the mounter works on a pointer into the GameThread's stack. Nothing in the
original ever reads engine +0x80 again (verified across GameThread, RunGame,
RunFrontEnd, MountPermanentBanks, CGameEngineShutdown / Cleanup / Destroy), so the
thread is fire-and-forget: `_threadstarte` releases the 256 KB stack as soon as
`GameThread` returns, and the mounter -- which does real file-subsystem I/O in
`MountAnimsBank` -- then dereferences freed (unmapped) memory. In the original the
mounter normally wins the race and the fault is never seen.

**Fix.** engine/gamethread.cpp: after `RunFrontEnd` / `CGameEngineShutdown` /
`CGameEngineCleanup` and before `CGameEngineDestroy`, join the mounter thread
(`WaitForSingleObject` on engine +0x80, then `CloseHandle` and clear the slot).
The engine is still fully constructed at that point, so the mounter sees a valid
object and the teardown still runs afterwards. This is a deliberate, commented
deviation from the original's byte stream -- the original simply never loses the
race.

**Verification.** pending -- rebuild and re-run under cdb.

## Crash #10 -- CLegacyMemoryFileGetLength dereferences an undefined ECX

**Symptom.** First-chance `c0000005` reading `????????` at
`Fable3!CLegacyMemoryFileGetLength+0x3` (`mov eax,dword ptr [ecx]`, ecx =
`0xcccce2ff`) on the "Permanent Bank Mounter" thread.

**Stack.**
```
Fable3!CLegacyMemoryFileGetLength+0x3
 <- Fable3!FileDataInputStreamCtor+0x46
 <- Fable3!OpenDataStreamFile+0xcd
 <- Fable3!MountPermanentBanks+0x108
 <- Fable3!_callthreadstart / _threadstart
```

(The GameThread was still alive here, parked in the new join from crash #9, so the
mounter got as far as step 3 -- opening `particle_bank.bnk`.)

**Root cause.** Another naked-thiscall-dispatched-as-stdcall defect, the same class
as crash #2. `CLegacyMemoryFileGetLength` (engine/gamemain_filesys.cpp, original
sub_17FDD50) is `__declspec(naked)` and its first instruction is
`mov ecx,[ecx+8]` -- the object arrives in ECX, thiscall style. But
`FileDataInputStreamCtor` (engine/gamemain_banks.cpp) dispatched it as

```c
int v4 = (int)((int (WINAPI *)(void *))F3_VT(legacyFile)[9])(legacyFile);
```

`WINAPI` is `__stdcall`, so the object went on the stack and ECX was never set; the
naked body then read `[garbage+8]` and dereferenced the result. The neighbouring
vt[7] slot (`CLegacyMemoryFileGetCounter`, sub_17FDD40) is the same naked-thiscall
shape and had the same defect on the next line.

**Fix.**
- engine/gamemain_banks.cpp `FileDataInputStreamCtor`: dispatch vt[9] and vt[7]
  through `int (__thiscall *)(void *)` casts.
- engine/luavm.cpp `LogScriptError`: the same function is called *directly* there,
  which is a cdecl call and leaves ECX undefined too; it now goes through a
  `__thiscall` pointer as well.

**Verification.** pending -- rebuild and re-run under cdb.

## Crash #11 -- CLegacyMemoryFileGetLength walks into a null inner file handle

**Symptom.** First-chance `c0000005` reading address 0 at
`Fable3!CLegacyMemoryFileGetLength+0x3` (`mov eax,dword ptr [ecx]`, ecx = 0) on the
"Permanent Bank Mounter" thread. Same site as crash #10, but ECX is now correct --
the object really is the `CLegacyMemoryFile` and its inner handle is null.

**Stack.**
```
Fable3!CLegacyMemoryFileGetLength+0x3
 <- Fable3!FileDataInputStreamCtor+0x47
 <- Fable3!OpenDataStreamFile+0xcd
 <- Fable3!MountPermanentBanks+0x108
```

**Root cause.** Not a transcription defect this time -- a missing-input one.
A breakpoint on `Win32FileSystemOpen` showed every disk open in the run handed it a
*relative* name and failed:

```
"build_version.txt"
"data\art\videos\microsoft_logo.bik"
"data\art\videos\lionhead_logo.bik"
"particle_bank.bnk"
```

Two things conspire:

1. `CreateFileSystemWrapper` (engine/gamemain_filesys.cpp, original sub_18ABA60) is
   a documented **remaining stub** -- it builds a 48-byte wrapper with the vtable and
   refcount only, so the wrapper's root-path `F3WString` at +0x8 keeps cap 0 / len 0
   and `Win32FileSystemOpen` prefixes an empty root.
   *(Since fixed: the function now carries its real body -- `Win32FileSystemCtor`
   0x18AB850 over the CWD-resolved `Win32FileSystemBuildRootPath` 0x5AF470 root
   path, the `GetWin32DeviceSlot` 0x18C4270 device at +0x28 and the
   `GetRequestManagerSlot` 0x18A4670 COM base at +0x24, plus the real 32-byte
   `CFileManifest`. Only cause 2 below still stands.)*
2. Neither `particle_bank.bnk` nor the two logo `.bik` files exist anywhere in the
   tree, so even a correct root would not find them.

`CLegacyMemoryFileOpen` (mode 1) therefore leaves the object's +8 inner handle at
zero, and `CLegacyMemoryFileGetLength` -- unlike its sibling
`CLegacyMemoryFileGetCounter`, which tests `[ecx+8]` before reading `[ecx+0Ch]` --
is unguarded: `mov ecx,[ecx+8] / mov eax,[ecx] / mov edx,[eax+1Ch] / jmp edx`.
The original is byte-identical here and is protected only by the file being present.

**Fix.** engine/gamemain_banks.cpp `FileDataInputStreamCtor`: dispatch vt[9] only
when the legacy file actually has an inner handle, otherwise take the length as 0 --
which is exactly what the empty `CMemoryFile` the reconstruction's own comment
expects would return. Slot vt[7] needs no guard (it null-checks internally).

**Status:** the crash is fixed, but the underlying gap stays open: implementing
sub_18ABA60 / sub_18AB850 (the path-description singleton sub_18C4270, the 304-byte
CFileSystem sub_18A4670 and the wrapper builder) would give the wrapper a real root
path and let `data\...` opens succeed again.

**Verification.** run 34 (run_and_debug.bat cdb_cmds28.txt cdb_session34.log, BUILD OK, Fable3.exe pid 39920): the `CLegacyMemoryFileGetLength+0x3` fault is gone and the Permanent Bank Mounter now runs past `OpenDataStreamFile` into `WideLoadStream` -- exposing crash #12 below.


## Crash #12 -- eip = 0 in StreamBufferRead (the all-zero stream vtable)

**Symptom.** First-chance `c0000005` with **eip = 00000000** (a call through a null
function pointer) on the "Permanent Bank Mounter" thread, one step deeper than
crash #11.

**Stack.**
```
0x0
 <- Fable3!StreamBufferRead+0x5f
 <- Fable3!WideLoadStreamWork+0x64
 <- Fable3!WideLoadStream+0x7e
 <- Fable3!OpenDataStreamFile+0xd5
 <- Fable3!MountPermanentBanks+0x108
```

**Root cause.** `g_CFileDataInputStreamVtable` (engine/gamemain_banks.cpp, original
.rdata 0x1BF90CC) was declared `static void *[10] = { 0 }` -- a placeholder whose
comment read *"the stream object is discarded before anything dispatches through
it"*. That held only while the deep wide-load chain stayed dormant; once crash #11
let the mounter into `WideLoadStream` the chain became live and
`StreamBufferRead`'s very first dispatch -- `vt[8]`, the request-check slot --
called through a null slot.

The original vtable is:

```
[0] sub_5C6F50        [1] StreamWindowAdvance     (0x1891170, implemented)
[2] sub_502580        [3] FileDataInputStreamDtor (0x18917A0, implemented)
[4] sub_1893FB0       [5] sub_1893560             [6] sub_18938C0
[7] sub_1891260       [8] sub_1891040             [9] sub_1891230
```

**Fix.** engine/gamemain_banks.cpp now implements the four slots the stream
actually drives and fills the table in:

* `FileDataInputStreamCounter` (vt[2], sub_502580, 4 bytes) -- the +0x04 counter.
* `FileDataInputStreamRefill` (vt[7], sub_1891260) -- clamps the remaining window
  (`+0x08` minus the position) against the `+0x24` buffer size, hands the count
  back through the out-count param and the `+0x20` buffer through the out-data
  param, then seeks + reads through the legacy-file object at `+0x1C`
  (its vt[5] SetCounter / vt[3] ReadChunk).
* `FileDataInputStreamRequestFits` (vt[8], sub_1891040) -- `request < +0x24`.
* `FileDataInputStreamGiveUp` (vt[9], sub_1891230) -- seeks to the current
  position and reads straight into the caller's buffer, bypassing the window.

Slots 1 and 3 point at the already-implemented `StreamWindowAdvance` /
`FileDataInputStreamDtor`; slots 0 and 4-6 stay null (the deep stream-object
chain; its sub_1893DA0 member is implemented as PumpStreamChunksToMemoryOutput).

**Calling convention.** Every new slot takes the object as its first argument and
is `WINAPI` (stdcall), matching both the existing `Win32FileSystemOpen` slot in
engine/gamemain_filesys.cpp and the `int (WINAPI *)(void *)F3_VT(obj)[2]` dispatch
that `FileDataInputStreamDtor` already used -- *not* the original's `__thiscall`.
The three `vt[7]`/`vt[8]`/`vt[9]` casts in `StreamBufferRead`
(engine/gamemain_gui.cpp) were switched from `__thiscall` to `WINAPI` to match;
without that this would have been another crash-#2-class naked/ECX mismatch.

**Verification.** run 35 (run_and_debug.bat cdb_cmds28.txt cdb_session35.log,
BUILD OK, Fable3.exe pid 38596) and run 38 (cdb_cmds38.txt, pid 22684): the only
break in either run is the debugger-attach `int 3` -- no access violation, no heap
error, and the game stays alive in its message loop at ~40 MB (up from ~10 MB in
the earlier runs). First fully clean pass of the loop.

## The game closing after a while (two separate causes)

After crashes #1-#12 the crash-hunt loop ran clean but the game still shut itself
down a short while after starting. Two independent causes, both measured.

### A. The engine froze behind the bank-mounter join

**Symptom.** The window stayed up and the process lived, but nothing moved. Thread
dump of a living game (cdb_session49.log) showed 19 threads: the main thread
healthy in `RunGame -> PumpWorker -> NtUserWaitMessage`, the GameThread parked in
`WaitForSingleObject` at `GameThread+0x397` -- the Permanent Bank Mounter join
added for crash #9 -- and the mounter itself (thread 17) *running*, not waiting, at

    Fable3!StreamBufferRead+0xb2
      <- Fable3!WideLoadStreamWork <- Fable3!WideLoadStream
      <- Fable3!OpenDataStreamFile <- Fable3!MountPermanentBanks

**Root cause.** `StreamBufferRead` (engine/gamemain_gui.cpp) loops

    vt[7](o, &o[3], &o[5]);          // refill the window
    v10 = (o[5] >= v7) ? &a3 : &o[5];
    v11 = *v10;                       // bytes to consume
    ...
    result = a3 - v11;
    if (result <= 0) break;

`FileDataInputStreamRefill` (crash #12) clamps the refill to the bytes actually
available, and the available count comes from `+0x08`, the length
`CLegacyMemoryFileGetLength` reports. When the backing file has no content -- which
is every asset that fails to resolve: `particle_bank.bnk`,
`data\art\videos\microsoft_logo.bik`, `data\art\videos\lionhead_logo.bik`, plus the
`CreateFileSystemWrapper` stub leaving the wrapper root path empty so the `data\...`
opens compose a bad name -- `+0x08` is 0, the refill puts 0 bytes in the window,
`v11` is 0, `result = a3 - 0` stays positive, and the loop re-refills the same empty
window for ever. A burned core, invisible in the original binary because the
Permanent Bank Mounter is fire-and-forget there; fatal once crash #9 made GameThread
wait for it.

**Fix.** `if (v11 <= 0) break;` before the consume, with a comment explaining the
deviation. Nothing can be consumed, so stop.

### B. A 60 second debug-only startup wait that the launcher chain did not survive

**Measurement** (leftovers killed first, `tasklist` polled every 2 s; note
`tasklist /nh /fi` needs double slashes under MSYS):

    FABLE3_WAIT_DEBUGGER_MS=0      -> alive at 150 s, ~40 MB   (3 of 3 runs)
    FABLE3_WAIT_DEBUGGER_MS=2000   -> EXITED at t=6 s
    FABLE3_WAIT_DEBUGGER_MS=10000  -> EXITED at t=14 s
    FABLE3_WAIT_DEBUGGER_MS=30000  -> EXITED at t=30 s
    default 60000                  -> flat 10,488 K, whole chain gone between
                                      ~50 s and ~80 s (FableLauncher first)

`Debug/Win32/Fable3.exe` launched directly survived with either setting, so the
killer is the wait *together with* the `FableLauncher -> F3Secu -> Fable3` chain:
during a long idle at the top of `WinMain` the chain gives up and takes the game
with it. The crash-hunt loop never saw this because cdb is attached from the first
frame, `IsDebuggerPresent()` is true, and `WaitForDebuggerOrTimeout` returns at
once.

**Fix.** `WaitForDebuggerOrTimeout` in main.cpp defaults to 10000 ms instead of
60000 ms; `run_and_debug.bat` sets `if not defined FABLE3_WAIT_DEBUGGER_MS set
FABLE3_WAIT_DEBUGGER_MS=60000` before `call run_debug.bat`, so the crash-hunt loop
keeps its long budget while a plain launch starts promptly.

### What "alive" actually means

The thread dumps separate the states cleanly. A long-lived run is either the
GameThread parked in a modal `USER32!MessageBoxW` (`GameThread+0x32b`, reached via
`MessageBoxTimeoutW -> SoftModalMessageBox`) -- the SMS shared-memory blob is
missing when `Fable3.exe` is launched without `F3Secu`, and the shipping original
sits in exactly that box -- or the whole engine frozen behind the mounter join as in
section A. The healthy state is the main thread in `RunGame -> PumpWorker ->
NtUserWaitMessage` with the GameThread alive.

`RunGame` ends its pump loop when the GameThread finishes, and the original binary
has the identical structure, so once the front end completes the process closes in
the reconstruction exactly as it does in the original. The remaining gap that makes
the front end finish with nothing to show is still `CreateFileSystemWrapper` /
`sub_18AB850` being a stub (no root path), documented above under crash #11 --
now closed: both carry their real bodies, so the wrapper's root path is
CWD-resolved (see the "since fixed" note under crash #11).

**Verification.** BUILD OK, then `FABLE3_WAIT_DEBUGGER_MS=10000` through the chain
and a direct launch: the direct launch parks in the modal box on the GameThread
(cdb_session51.log -- 8 threads, main thread in `RunGame+0x112`, GameThread in
`USER32!MessageBoxW`, no mounter spinning), and the chain case no longer freezes.

## Crash #13 -- Unhandled c0000008 (invalid handle) in Win32FileDtor (2026-12-08)
- **Symptom:** `Invalid handle - code c0000008 (!!! second chance !!!)` in
  `ntdll!ZwClose` during `InitFrontendData`, killing the process right after
  the front end started (GameThread, `DataStreamingBnkExists` releasing the
  streaming.bnk `CWin32File`).
- **Stack:**
  ```
  ntdll!ZwClose+0xc
  Fable3!Win32FileDtor+0x20
  Fable3!Win32FileDeletingDtor+0xc
  Fable3!Win32FileRelease+0x24
  Fable3!DataStreamingBnkExists+0x12d
  Fable3!InitFrontendData+0x13c
  Fable3!RunFrontEnd+0x99c
  Fable3!GameThread+0x35a
  ```
- **Root cause:** a misreading baked into `Win32FileInit` in the
  reconstruction: the original ctor (0x18A3960, `retn 0Ch`) takes the write
  handle, the normalized-path hash (`GetWideStringHash`) and the open mode
  in its three stack args (`+0x0C` / `+0x38` / `+0x3C`). The reconstruction
  instead claimed a "caller return-address artifact" (0x18AB679) and stored
  the ctor caller's return address into `+0x0C` and `+0x3C`, and the relPath
  pointer into `+0x38`. At the one call site (0x18AB675) the original pushes
  `ebx = ebp = the CreateFileW handle` for read-write modes (0/2/5) and
  leaves it `-1` for read-only modes (1/3/4), so `Win32FileDtor`'s
  "close only a distinct handle" check skips the second close. With the
  return address in `+0x0C` the dtor `CloseHandle`'d a code address ->
  second-chance `c0000008` -> process death. The "dead branch" claims in
  `Win32FileRead` / `Win32FileWrite` / `Win32FileReadRequest` /
  `Win32FileCreateScatterRequest` (+0x3C "always >= 2") fell from the same
  misreading.
- **Fix:** `engine/gamemain_filesys.cpp` --
  - `Win32FileInit`: new signature `(obj, h, h2, pathDesc, fsSub, hash,
    mode)`; stores `o[3] = h2`, `o[14] = hash`, `o[15] = mode`; removed the
    `Win32FileCallerReturnAddress` naked helper.
  - `Win32FileSystemOpen`: passes `GetWideStringHash(&str)` (the normalized
    string, matching the original's 0x18AB666 hash) and `mode` to the ctor.
  - `Win32FileRead` (0x18A3871): the mode < 2 path now dispatches vt[4]
    (Win32FileReadRequest) with the original's constants (4 / 0 / a6) and
    requires the request's vt[4] result == 1, releasing it either way.
  - `Win32FileWrite` (0x18A3E03): implemented the chunked overlapped-write
    loop (CreateEventA event, 0x400000 chunks, ERROR_IO_PENDING /
    ERROR_MORE_DATA retry via GetOverlappedResult, per-chunk position and
    buffer advance, XApiErrorReport(vt[10](obj), err) on failure).
  - `Win32FileReadRequest` (0x18A3AEC): the mode 0/1 branch now runs the
    LHAlloc(408) + CWin32Request-ctor + AddRef / publish / keep-alive dance;
    new `Win32AsyncReadRequestCtor` (sub_189C0B0) is a documented remaining
    stub returning 0, per the Win32ScatterRequestCtor precedent.
  - Comment cleanups (the "+0x3C is always >= 2 / dead branch" claims).
- **Verification:** rebuild + cdb pass -- see the retry result below.

## Crash #14 -- eip = 0 returning from Win32FileRelease: DeletingDtor cdecl/stdcall stack imbalance (2026-12-09)
- **Symptom:** Access violation c0000005 with eip = 0x0 (a jump/call through
  NULL). GameThread, inside `DataStreamingBnkExists` releasing the opened
  streaming.bnk `CWin32File` (the same release chain as Crash #13, one level
  up). First seen in the pass right after Crash #13's fix removed the
  c0000008 invalid-handle stop; the process died there every pass until fixed.
- **Stack:** `eip=0`, frame-0 return address `DataStreamingBnkExists+0x12d`
  (the `call edx` that dispatches the file's vt[2] = Win32FileRelease), then
  `InitFrontendData+0x13c <- RunFrontEnd+0x99c <- GameThread+0x35a`.  AV
  registers: `eax=0, edi=<the file object>, esi=1, ecx/edx = stale`.  All the
  calls inside `Win32FileDtor` / `Win32FileDeletingDtor` were verified valid by
  a step-through pass (Win32DeviceRelease, CBasicRequestManagerRelease,
  f3_heap_free all resolved); the corruption only appeared when
  `Win32FileRelease` returned.
- **Root cause:** `Win32FileRelease` (0x5B5740) dispatches the deleting dtor as
  `((void (WINAPI *)(void *, int))F3_VT(obj)[11])(obj, 1)` -- two stack args,
  callee-pops (stdcall) convention.  But `Win32FileDeletingDtor` (0x5C1550) was
  declared **without** `WINAPI`, so MSVC compiled it cdecl with a bare `ret`:
  after the call the two pushed args (obj, flag = 8 bytes) were left on the
  stack.  `Win32FileRelease`'s epilogue (`pop edi; pop esi; ret 4`) then popped
  those leftovers into edi/esi (hence the AV's `edi=<object>, esi=1`) and
  `ret 4` jumped to `DataStreamingBnkExists`'s saved EDI (0) -> eip = 0.  The
  original is a thiscall + `retn 4` hybrid that balances its single stack arg;
  the two-arg free-function reconstruction must be stdcall to balance the two
  pushed args the same way.
- **Fix:** `engine/gamemain_filesys.cpp` -- added `WINAPI` to
  `Win32FileDeletingDtor` (line ~1079) and to `BasicFolderDeletingDtor` (line
  ~1912, the identical latent imbalance dispatched through
  `BasicFolderRelease`'s `(WINAPI *)(void *, int)` vt[8] cast); updated both
  block comments.  The compiled `ret 8` now matches the dispatch convention.
- **Verification:** rebuild + cdb attach pass -- see the result below.

## Crash #15 -- eip = 0 in NewBasicStream: the CBasicStream vftable was a fake hardcoded address (2026-12-09)
- **Symptom:** Access violation c0000005 with eip = 0x0, reached after Crash
  #14's fix let `InitFrontendData` advance from `DataStreamingBnkExists`
  (+0x13c) all the way to `ResolveDirManifest+0x85 -> NewBasicStream+0x3e`.
  GameThread.  `edx = 0` at the fault.
- **Stack:** `eip=0`, return address `NewBasicStream+0x3e`, then
  `ResolveDirManifest+0x85 <- InitFrontendData+0x3a0 <- RunFrontEnd+0x99c <-
  GameThread+0x35a`.  AV registers: `eax=033ee8c0, ecx=01bf79ac, edx=0,
  esi=033e8870, edi=034ed640`.
- **Root cause:** `NewBasicStream` (sub_18A6660) wraps the opened file in a
  72-byte `LHVFS::CBasicStream` built by `BuildReloadedObject`
  (engine/gamemain_gui.cpp), which installs the stream vftable with a **raw
  literal** `p[0] = 0x1BF79AC` -- the original binary's vftable address.  The
  rebuilt exe's image is only `0x400000-0x8F2000`, so `0x1BF79AC` is outside
  it and reads as zero at runtime (`ecx=01bf79ac`, `[ecx+4]=0`).  The very
  next statement, `F3_VT(s)[1](s)` (the AddRef dispatch), therefore did
  `call edx` with `edx = 0`.  The other vftables in the project are real
  linker-placed arrays referenced by address; only this one (and a few siblings
  still unreached) used a fake literal.
- **Fix:** `engine/gamemain_gui.cpp` -- defined a real
  `g_CBasicStreamVtable[10]` (mirroring the original 0x1BF79AC layout and the
  `g_CBasicFolderVtable` convention): `[1]` CBasicStreamAddRef
  (InterlockedIncrement), `[2]` CBasicStreamRelease (InterlockedDecrement),
  `[3]` CBasicStreamRead (size-clamped; the sub_18A64F0 -> sub_18A62D0
  payload-ring copy chain stays an inert stub), `[7]` CBasicStreamGetSize (the
  file's vt[7] = Win32FileGetFileSize), the rest 0.  `BuildReloadedObject` now
  stores `p[0] = (DWORD)g_CBasicStreamVtable` so the compiler emits a relocated
  pointer.  AddRef / Release / Read / GetSize are the four slots actually
  dispatched (NewBasicStream's AddRef; ResolveDirManifest's size / read /
  release).
- **Verification:** pass 15 -- the game loaded the audio / COM modules
  (MMDevApi, clbcatq) and stayed alive in the main loop with cdb attached; no
  access violation, cdb ran to the observation timeout (clean pass).  Pass 16
  then confirmed the steady state directly: a breakpoint on `PumpWorker` hit on
  the main thread with the chain `PumpWorker <- RunGame+0x10d <- WinMain+0x14d`,
  the front-end (which ran on GameThread in the crashing passes) completing
  cleanly -- the game now reaches and holds its message pump.  The remaining
  fake vftable literals (CManifestFileSystem 0x1BC8268, and the vfs / net /
  videos ones) are not dispatched on a front-end-complete run, so they stay
  open as future-work candidates rather than crashes.

## Crash #16 -- c0000005 in F3AudioNotifStateChanged: the IMMNotificationClient sub-struct was never initialised (2026-12-09)
- **Symptom:** Access violation c0000005 (first chance) on an MMDevApi worker
  thread (not GameThread), after the game had already reached its main loop --
  which is why the idle 600 s passes before this one missed it.  The crash fires
  when the audio system raises a device-state-changed notification.
- **Stack:** `Fable3!F3AudioNotifStateChanged+0x54` (`mov eax,[esi]` with
  `esi = 0x3`) <- `MMDevApi!Ordinal15` <- ... <- the audio notification thread.
  AV registers: `esi=00000003, ebx=02000000`.
- **Root cause:** `F3AudioNotifStateChanged` (the IMMNotificationClient
  "StateChanged" callback, engine/gamemain_vfs.cpp) walks the client's wide-slot
  array: `start = [self+0x14]`, `end = [self+0x18]`, and dereferences `[start]`
  when `start != end`.  The client object `g_off_1D6A768` was declared as a
  single `void *` (the vtable only), so the sub-struct at `self+8` -- the
  notification pointer (`self+8`) and the array triple `self+0x14` / `self+0x18`
  / `self+0x1C` (start / end / spare) -- was never initialised and held stale
  garbage (`start = 3`, `end = 0x02000000`).  `start != end`, so the walk
  dereferenced `[3]`.  The original's object at 0x1D6A768 starts **all zero**
  past the vtable (verified by dumping the shipped binary): `start == end == 0`
  is the empty-array state, which takes the ADDED path and `ResizeWideArray`
  allocates.
- **Fix:** `engine/gamemain_vfs.cpp` + `engine/gamemain_internal.h` -- turned
  `g_off_1D6A768` into a 10-word array (`void *g_off_1D6A768[10]`) initialised
  `{ F3AudioNotifVtable, 0,0,0,0,0,0,0,0,0 }`, so the refcount (self+4), the
  sub-struct notification pointer (self+8), the array triple (self+0x14/0x18/
  0x1C) and the DefaultFlow matched-element word (self+0x20) all start zeroed,
  matching the original.  `RegisterEndpointNotificationCallback` is still handed
  `&g_off_1D6A768` (the object address; pointer-to-array converts to `void *`).
  `F3AudioNotifDefaultFlow` walks the same sub-struct, so it is fixed too.
- **Verification:** passes 18 / 19 (run_and_debug.bat) ran the full 600 s with
  the game alive and no recurrence of the StateChanged crash.  Pass 20 confirmed
  the steady state directly: a `PumpWorker` breakpoint hit on the main thread
  with `PumpWorker <- RunGame+0x10d <- WinMain+0x14d` and the worker threads
  idle in `NtWaitForWorkViaWorkerFactory`; the continue-past `g` then ran to the
  600 s observation timeout with no further stop.  (The register block that
  ends the pass 18 / 19 logs is an idle worker thread shown at the timeout kill,
  not a crash.)

## Clean pass log -- pass 53 (2026-12-09)

No new crash; recorded because it is the longest observation window run so far
and post-#16 worker-thread faults only showed up on long idle passes.

- **Run:** `run_and_debug.bat cdb_cmds53.txt cdb_session53.log` -- full rebuild
  (`BUILD OK`), `Fable3.exe` pid 4248, x86 `cdb` attached while the game was
  parked in `WaitForDebuggerOrTimeout` (`[Fable3] Debugger attached;
  continuing.`), `FABLE3_WAIT_DEBUGGER_MS=60000`.
- **Result:** 1200 s of `g` with a single first-chance attach `int 3` and
  nothing else -- no `c0000005`, no `c0000008`, no `c0000374` heap error, no
  `===== STOPPED =====` block. cdb was still attached when the task timeout
  took it down, so the target never broke once.
- **Open (unchanged, not crashes):** the unreached fake-vftable literals noted
  under crash #15 (CManifestFileSystem `0x1BC8268`, plus the vfs / net / videos
  ones) stay as future-work candidates.

## Crash #17 -- CNetPacketCallbackDtor writes through an uninitialised DNameNode node pointer (0x21) (2026-12-09)
- **Symptom:** `0xC0000005: Access violation writing location 0x00000021`,
  unhandled, reported by the user's debugger at
  `CNetManagerDtorBody`'s `CNetPacketCallbackDtor((char *)obj + 0x3C);` line.
  Only on the **teardown** path -- `DisposeNetManager` -> the CNetManager's
  vtable[0] deleting dtor -> `CNetManagerDtorBody` -- which is why the 1200 s
  (pass 53) and 900 s (pass 54) cdb observation windows never reproduced it:
  the process had not reached the release.
- **Stack:** the faulting write is inside `CNetPacketCallbackDtor`
  (sub_1898510), `mov dword ptr [eax],0` with `eax` = the `+0x40` node pointer:
  ```
  Fable3!CNetPacketCallbackDtor      <- mov [eax],0, eax = 0x21
   <- Fable3!CNetManagerDtorBody     <- the +0x3C CNetPacketCallback teardown
   <- Fable3!CNetManagerDtor         <- vtable[0] deleting dtor (obj, 1)
   <- Fable3!DisposeNetManager       <- the net-manager SEH handler
  ```
- **Root cause:** `CNetManagerCtor` (engine/netinit.cpp, original `0x6A6C10`)
  never initialised the `DNameNode` **node** word. The original builds the
  `+0x3C` pair with a real base ctor and then clears the node:
  ```asm
  6a6c46  lea  edi,[esi+3Ch]
  6a6c51  call ??0DNameNode@@IAE@XZ_65   ; sub_18984B0: [this]=CBaseObject vftable, [this+4]=0
  6a6c56  mov  [edi+8],ebx               ; +0x40 = 0   <-- the node pointer
  6a6c59  mov  dword ptr [edi],??_7CNetPacketCallback@NPacketCallback@@6B@
  ```
  The reconstruction instead used a `memset` that stops one word short:
  ```c
  memset(&dw[1], 0, 14 * sizeof(DWORD));   // obj+0x04 .. obj+0x3B only
  dw[0x3C / 4] = g_CNetPacketCallbackVtable;
  dw[0x44 / 4] = 0;  dw[0x48 / 4] = 0;  dw[0x4C / 4] = 0;   // +0x40 skipped
  ```
  `InitNetworking` gets the block from `LHAlloc(80)`, which does not zero, so
  `+0x40` kept the previous allocation's leftover (`0x21` in the user's run) and
  `CNetPacketCallbackDtor` dereferenced it.
- **Fix:** `Fable 3/engine/netinit.cpp`, `CNetManagerCtor` -- added
  `dw[0x40 / 4] = 0;` (with a comment recording the original's
  `mov [edi+8],ebx`), so the pair is `{CNetPacketCallback vftable, 0}` exactly
  as the original leaves it. The other three `CNetPacketCallback`-embedding
  ctors were audited and are already correct: `CNetLuaEventManagerCtor` clears
  `+0x2C`, `CNetSaveGameCtor` clears `+0x2C4`, `PauseDebugInstanceCtor` clears
  `+0x8C`, and the `gamemain_gui.cpp` `+0x16C` block clears `+0x170`.
- **Verification:** pass 58 (run_and_debug.bat cdb_cmds58.txt cdb_session58.log,
  BUILD OK). `bu Fable3!SetNetManager` + `gu` -- the constructed `CNetManager`
  (in `EDI`, also reachable as `[SEHblock+8]`) now reads
  ```
  03738080  004f7544 00000000 00000000 00000000     <- +0x00 vtable, +0x04..
  03738090  00000000 00000000 00000000 00000000
  037380a0  00000000 00000000 00000000 00000000
  037380b0  00000000 00000000 00000000 0094700c     <- +0x3C packet-callback vtable
  037380c0  00000000 00000000 00000000 00000000
  dd $t1+3c L4 -> 0094700c  00000000  00000000  00000000
                        ^+0x40 = 0 (was 0x21)
  ```
  Pass 55 (the first post-fix build) also ran a clean 600 s with cdb attached
  and no access violation.
- **Note for future cdb scripts:** `SetNetManager`'s first stack slot is *not*
  the object -- the `CNetManager` travels in `EDI` and is published as
  `[SEHblock+8]` by `SetNetManager`'s return value. `poi(esp+4)` at that
  breakpoint yields a stack address from `InitNetworking`'s frame, which is what
  made the first two dump passes (56 / 57) look wrong.

## Crash #18 -- LookupBnk dispatches the device's NULL vt[4] slot (2026-12-09)
- **Symptom:** `0xC0000005: Attempt to execute non-executable address
  00000000`, first chance, faulting thread 1c2c, found in pass 59
  (`run_and_debug.bat cdb_cmds59.txt cdb_session59.log`).  The crash was new:
  the last commit ("More Functions") replaced the extern `LookupBnk` stub with
  the real implementation (sub_1806060), which dispatches the query object's
  vt[4] -- and at the `InitFrontendData` call site the query object is the
  `CWin32Device` singleton, whose vtable slot 4 was a NULL stub.
- **Stack:**
  ```
  Fable3!LookupBnk+0x23          <- call edx, edx = [g_Win32DeviceVtable+0x10] = 0
   <- Fable3!InitFrontendData+0x627
   <- Fable3!RunFrontEnd+0x99c
   <- Fable3!GameThread+0x35a
   <- Fable3!_callthreadstart
  ```
  Registers at the crash: `eax=00a1eba4` (= `g_Win32DeviceVtable`, live base
  0x970000 + 0xAEBA4), `edx=00000000`, `esi=0159ef10` (the device = queryObj).
- **Root cause:** `engine/gamemain_filesys.cpp` `g_Win32DeviceVtable` left
  slots [3], [4], [5], [7] NULL ("remaining stubs"), but the original
  `??_7CWin32Device@LHVFS@@6B@` (0x1BF75E0, 9 slots) has real functions
  there: [3] 0x18B1760 (device-name assign), [4] 0x18B1600 (handler detach),
  [5] 0x18B1520 (handler store), [7] 0x18B1510 (`return 1`).  The new
  `LookupBnk` (sub_1806060) dispatches vt[4] on the query object -- and the
  original `InitFrontendData` (0x61B090) really does pass the device from
  `GetWin32DeviceSlot` as queryObj to both `LookupBnk` calls (levels.bnk,
  streaming.bnk), so the fix is to populate the slot, not to pass a different
  object.
- **Fix:** `engine/gamemain_filesys.cpp` -- added `Win32DeviceHandlerDetach`
  for slot [4]: a documented stdcall-obj-first stub returning 0 and leaving
  the out slot untouched.  Faithful to the original: sub_18B1600 delegates to
  sub_5ACCC0 (the 0x5ACCC0-0x5ACFFD userpurge map merge, unimplemented with
  its helpers sub_5AD370 / sub_5ADB80 / sub_5AD210), which gates its whole
  body on `[outSlot+0x18] >= 2` and never writes `*outSlot` -- so at this call
  site the detach is a no-op and `LookupBnk` drives the bank open chain with
  the device as both queryObj and entry, exactly as the original does (its
  `v7 = a2` re-read is the untouched device).
- **Verification:** pass 60 (`run_and_debug.bat cdb_cmds60.txt
  cdb_session60.log`, BUILD OK).  The vt[4] dispatch now succeeds: the crash
  moved downstream to `BankFileSystemOpen+0x94` (crash #19), proving
  `LookupBnk+0x6f` reached the bank open chain with the device as entry.
- **Follow-up (sub_5ACCC0 implemented):** the vt[4] slot is no longer a stub.
  `Win32DeviceHandlerDetach` now delegates to `ReqBucketMergeAll` (0x5ACCC0)
  and the whole 0x5ACCC0 - 0x5ADD40 request-bucket list cluster is ported into
  `engine/gamemain_filesys.cpp` (`ReqListMerge` 0x5ADB90, `ReqListSplice`
  0x5AD380, `ReqBucketInit` 0x5AD220, `ReqBucketCountAdd` 0x5AD750), so the
  crash-#18 note's "unimplemented with its helpers" caveat is history.  See the
  `Win32DeviceHandlerDetach` row of `README.md`'s byte-identity table.

## Crash #19 -- BankEntrySize dispatches the device's NULL vt[7] slot (2026-12-10)
- **Symptom:** `0xC0000005: Attempt to execute non-executable address
  00000000`, first chance, found in pass 60
  (`run_and_debug.bat cdb_cmds60.txt cdb_session60.log`).  The crash #18 fix
  moved the fault one step downstream: `LookupBnk` now reached
  `BankFileSystemOpen`, whose entry-size guard dispatched a NULL slot.
- **Stack:**
  ```
  Fable3!BankFileSystemOpen+0x94   <- call ecx, ecx = [g_Win32DeviceVtable+0x1C] = 0
   <- Fable3!LookupBnk+0x6f
   <- Fable3!InitFrontendData+0x627
   <- Fable3!RunFrontEnd+0x99c
   <- Fable3!GameThread+0x35a
  ```
  Registers at the crash: `eax=00b1eba4` (= `g_Win32DeviceVtable`, live base
  0xA70000 + 0xAEBA4), return address 00a8cf44 = dump 0x41cf44 = the
  `cmp eax,0Ch` right after the inlined `BankEntrySize` vt[7] dispatch
  (`mov eax,[ecx]; push ecx; mov ecx,[eax+1Ch]; call ecx`).
- **Root cause:** the vt[4] detach (crash #18's fix) leaves the out slot
  holding the device, so `BankFileSystemOpen` receives the device as the
  entry and its guard `BankEntrySize(entry) < 0xC` dispatches the device's
  vt[7] -- `g_Win32DeviceVtable[7]` was a NULL stub, while the original's
  slot 7 is `sub_18B1510` (`mov al,1; retn`, the constant-1 query).
- **Fix:** `engine/gamemain_filesys.cpp` -- added `Win32DeviceAlwaysOne`
  for slot [7]: a documented stdcall-obj-first stub returning 1.  With it the
  guard reports 1 < 0xC and the bank open takes its fail path (`*out = 0`)
  exactly as the original does for the untouched device.
- **Verification:** pass 61 (`run_and_debug.bat cdb_cmds61.txt
  cdb_session61.log`, BUILD OK).  The guard now runs clean: the crash moved
  again, to `InitFrontendData+0x643` -- the `tmpHandle` vt[2] Release after
  the first `LookupBnk` (crash #20), proving the vt[7] guard and the
  `BankFileSystemOpen` fail path executed.

## Crash #20 -- LookupBnk call sites assigned the out-slot pointer instead of reading the handle (2026-12-10)
- **Symptom:** `0xC0000005: Attempt to execute non-executable address
  02cad434` -- a stack address being executed as code, first chance, found in
  pass 61 (`run_and_debug.bat cdb_cmds61.txt cdb_session61.log`).
- **Stack:**
  ```
  Fable3!InitFrontendData+0x643   <- the vt[2] Release dispatch
                                      (mov ecx,[eax]; mov edx,[ecx+8]; push eax; call edx)
   <- Fable3!RunFrontEnd+0x99c
   <- Fable3!GameThread+0x35a
  ```
  Registers at the crash: `eax=ecx=02cad3f4` with `[02cad3f4]=02cad3f4` -- a
  self-referential stack word -- and `edx=02cad434`, the "vtable slot" that
  was really stack garbage.
- **Root cause:** `LookupBnk` returns its **out-slot pointer**, not the
  handle (the documented contract at `gamemain_internal.h:437-440`; the
  callers read the handle back through the slot).  All six call sites
  assigned that return value back onto the slot variable --
  `tmpHandle = (F3SharedBuffer *)LookupBnk(&tmpHandle, ...)`,
  `bank1 = (DWORD)LookupBnk(&bank1, ...)`,
  `v2 = (DWORD)LookupBnk(&slotOut, ...)` -- so the variable became a
  self-pointer, and the following vt[2] Release dispatched through
  `[&variable]` as the vtable: stack garbage.  The original dereferences the
  returned slot at every site instead (0x61B3C9 / 0x61B76F / 0x719AAB /
  0x18EC50F: `mov reg,[eax]`) and uses the handle itself for the vt[10]
  register-entry argument and the AddRef/Release calls.
- **Fix:** all six call sites in `engine/gamemain_filesys.cpp` (InitFrontendData,
  levels.bnk + streaming.bnk), `engine/gamemain_banks.cpp` (SpeechCallback,
  bank1 + bank2) and `engine/gamemain_gui.cpp` (AnimsBankMount +
  SpeechBankMountCallback) now call `LookupBnk` without assigning the
  returned slot and use the slot variable as the handle; in InitFrontendData
  the vt[10] argument also changed from `tmpHandle->data` to `tmpHandle`
  (the original pushes the handle, not a field of it).
- **Verification:** pass 62 (`run_and_debug.bat cdb_cmds62.txt
  cdb_session62.log`, BUILD OK).  cdb attached to pid 21672 and the game ran
  the whole observation window with no stop -- no `STOPPED` marker in the
  log, the process was still alive when the 600 s task timeout killed it.
  Pass 61 had crashed within seconds at this exact point.

## Crash #21 -- CGameRendererInnerCtor init'd critical sections at scaled (wrong) offsets (2026-12-10)
- **Symptom:** `0xC0000005: Attempt to write to 0x0fbdf024` -- release build
  (`Release\Win32\F3Secu.exe` chain) died shortly after launch; the debug build
  and cdb-attached runs survived (heap-layout dependent).  Captured in the WER
  dump `Fable3.exe.11636.dmp` (09:23 test run).  With a debugger attached the
  same bug showed as a hang ("not responding") instead of a fault.
- **Stack:**
  ```
  ntdll!RtlInitializeCriticalSectionEx+0x5f   <- mov [esi+4],0FFFFFFFFh, esi=0x0fbdf020
   <- ntdll!RtlInitializeCriticalSection+0x12
   <- Fable3!CGameRendererInnerCtor (sub_4328F0+0x9E)  <- the THIRD InitializeCriticalSection
   <- Fable3!GameThread init (sub_4099E0)
  ```
  The renderer inner state object was at 0x0FBD EBA0; the faulting write was at
  object+0x484 -- past the end of the 776-byte (0x308) block.
- **Root cause:** in `CGameRendererInnerCtor` the three critical sections were
  initialised as `(CRITICAL_SECTION *)b + 0x00 / + 0x18 / + 0x30` -- pointer
  arithmetic scaled by `sizeof(CRITICAL_SECTION)` (24 = 0x18), giving byte
  offsets 0x00 / **0x240** / **0x480** instead of the documented 0x00 / 0x18 /
  0x30.  The block is 776 bytes, so the third `InitializeCriticalSection`
  wrote 24 bytes past the allocation: it corrupted the adjacent heap block
  (hang / "not responding" when that block mattered) or faulted outright when
  the following page was not yet committed (release, no debugger).  The debug
  build's 10 s debugger-wait changed the allocation timing enough to usually
  dodge the fault.
- **Fix:** `engine/gamemain_net.cpp` -- `CGameRendererInnerCtor` now casts
  after the byte offset: `(CRITICAL_SECTION *)(b + 0x00 / 0x18 / 0x30)`, with
  a comment warning against the scaled-pointer form.
- **Verification:** pass 67 (`run_release_debug.bat cdb_cmds65.txt
  cdb_session67.log`, release rebuild): cdb attached to pid 88fc and the game
  ran the whole 600 s window with no exception.  No-debugger survival probe
  (`release_survival_probe.bat`, `probe_timeline.log`): `SEEN=1 MISS=0` --
  Fable3.exe alive for the entire 5 m 22 s polling window, where the pre-fix
  build died within seconds (the 09:23 WER dump).

## Crash #22 -- StreamBufferRead's empty-window refill spin hangs the engine (2026-12-10)
- **Symptom:** no crash -- the release build (and the debug build) came up,
  showed a black window, and sat **not responding**: the window never pumped
  and nothing ever rendered.  Found after crash #21 via a thread dump of the
  frozen process (`attach_release_hang.bat`, `cdb_session68/69/70/71.log`).
- **Stack (the frozen threads):**
  ```
  Main thread:  RunGame (sub_402250) do { sub_407A30(); }
                  while (WaitForSingleObject(GameThread, 0) == WAIT_TIMEOUT)
                <- _WinMain@16 <- __tmainCRTStartup            (busy-spin pump)
  GameThread:   sub_4099E0 <- WaitForSingleObject(Block[32], INFINITE)
                <- __callthreadstart                            (join of the mounter)
  Permanent Bank Mounter (thread 17, RUNNING -- burning CPU):
                sub_414090 MountPermanentBanks
                 <- sub_411A80 OpenDataStreamFile (particle_bank.bnk step)
                 <- sub_427E10 WideLoadStream
                 <- sub_427CD0 WideLoadStreamWork
                 <- sub_4260E0 StreamBufferRead
                 <- memcpy_0 / the stream vt-dispatch (sub_411900)
  ```
- **Root cause:** `StreamBufferRead`'s refill loop had no exit for the empty
  window: when the backing stream has no content (this build's
  `CLegacyMemoryFileCtor` constructs an empty `CMemoryFile`, so
  `CLegacyMemoryFileGetLength` reports 0 and the refill clamps to 0 bytes),
  `v11 == 0`, `result = a3 - 0` stays positive, and the loop re-refills the
  same empty window for ever.  The original spins there too, harmlessly --
  its mounter is fire-and-forget.  But crash #9's fix made GameThread **join**
  the mounter, so the spin became a hang: the mounter never finished, the join
  never returned, GameThread never exited, and RunGame's pump loop spun with
  the framework state machine never advancing to the `WaitMessage` pump --
  window not responding, screen black.  The escape (`if (v11 <= 0) break;`)
  had been drafted in the source comment during the crash #9 investigation but
  was left commented out.
- **Fix:** `engine/gamemain_gui.cpp` -- `StreamBufferRead`: enabled the drafted
  deviation: on a zero-byte refill (`v11 <= 0`) set `+0x10 = +0x04`,
  `result = a3`, and break out of the refill loop.  Nothing can be consumed,
  so stop; the mounter proceeds through the remaining steps and finishes.
- **Verification:** pending (release rebuild + thread dump: mounter thread
  gone, main thread pumping, window responding).

## Crash #23 -- ReadMarkerFloat dispatched the stdcall vtable slots as thiscall (2026-12-10)
- **Symptom:** after crash #22's fix let the Permanent Bank Mounter progress
  past the empty-stream spin, the mounter thread faulted first-chance
  `c0000005` reading `0x00000004` (pass 72, `cdb_session72.log`, thread 15
  "Permanent Bank Mounter").  Main thread was already pumping
  (`NtUserWaitMessage`) -- the hang was gone, this was the next bug down.
- **Stack:**
  ```
  Fable3!FileDataInputStreamCounter-equivalent (sub_4118F0)
    <- mov eax,[esp+4]  (= 0, the caller's saved-EDI slot)
    <- mov eax,[eax+4]  <- fault at [0+4]
   <- ReadMarkerFloat (sub_4261E0) vt[2] dispatch
   <- WideLoadStreamWork (sub_427CD0)
   <- WideLoadStream (sub_427E10)
   <- OpenDataStreamFile (sub_411A80)  <- MountPermanentBanks step 3
  ```
- **Root cause:** calling-convention mismatch.  This build's
  `CFileDataInputStream` vtable slots are all **stdcall** (the object goes on
  the stack -- the documented convention; `StreamBufferRead` already dispatches
  slots 7/8/9 through stdcall pointers).  The original's slot 2 is a 4-byte
  **thiscall** (`mov eax,[ecx+4]; retn` at 0x502580), but the transcribed
  `FileDataInputStreamCounter` is `mov eax,[esp+4]; mov eax,[eax+4]; retn 4`.
  `ReadMarkerFloat` still cast vt[2]/vt[1] to `__thiscall` (the original's
  convention): the dispatch put the object in ECX and pushed nothing, so the
  stdcall callee read the caller's saved-EDI slot (0) and faulted on [0+4].
- **Fix:** `engine/gamemain_gui.cpp` -- `ReadMarkerFloat`: vt[2] and vt[1]
  dispatch casts changed from `__thiscall` to `__stdcall`, with a comment
  tying it to the vtable convention note.
- **Verification:** pending (rebuild + pass: mounter thread completes, no
  first-chance AV on the mount path).

## Crash #24 -- StreamWindowAdvance was cdecl behind a stdcall vtable slot: ReadMarkerFloat's vt[1] dispatch leaked 8 bytes and returned into the stack (2026-12-10)
- **Symptom:** after crash #23's fix let the vt[2] dispatch succeed, the
  Permanent Bank Mounter faulted again with `c0000005` **executing a stack
  address** (passes 78/79/82/83: eip = 0f13f93c / 0ec7f9e4 / 1054f7cc /
  0e9cf97c -- always `0000 add byte ptr [eax],al` on a zero-filled stack
  local, with eax a small negative-or-positive junk value and
  ebx=ecx=edi = the stream object).  The WER dump
  `%LOCALAPPDATA%\CrashDumps\Fable3.exe.32868.dmp` confirmed
  "Attempt to execute non-executable address" (Parameter[0]=8).
- **Stack (pass 83, cdb_session83.log):**
  ```
  [stack local]  0000 add [eax],al   <- eip
   <- ReadMarkerFloat (sub_426200) vt[1] dispatch, `retn` popped a LOCAL
   <- WideLoadStreamWork (sub_427CF0)   (return 0x427DAE on the stack)
   <- WideLoadStream (sub_427E30)       (return 0x427EAE)
   <- OpenDataStreamFile (sub_411A80)   (return 0x411B55)
   <- MountPermanentBanks (sub_414090)  <- CRT thread start
  ```
- **Root cause:** calling-convention mismatch, same family as crash #23.
  `ReadMarkerFloat`'s non-magic path dispatches vt[1] as stdcall with two
  pushed arguments (`push ebp; push esi; call eax`), but
  `StreamWindowAdvance` (sub_4119A0, engine/gamemain_banks.cpp) was
  transcribed **cdecl**: it reads both stack arguments yet ends in a bare
  `retn`, so the two pushed arguments were never popped.  Its epilogue
  (`pop edi/esi/ebp/ebx; add esp,0Ch; retn`) then ran 8 bytes low and the
  final `retn` consumed a stack local (observed value 0e9cf97c) as the
  return address -- jumping into the zero-filled stack and faulting on
  `add [eax],al` with eax = the `movsx eax,al`'d callee result.  The
  original's slot 1 (0x1891170) is thiscall with `retn 4`, i.e. balanced;
  this build's convention note makes every slot stdcall, so the callee was
  the odd one out.  Pass 80's single-step trace confirmed the whole chain:
  the vt[2] dispatch (crash #23's fix) now returns cleanly, and the fault
  happens after the vt[1] call inside ReadMarkerFloat.
- **Fix:** `engine/gamemain_banks.cpp` -- `StreamWindowAdvance` declaration
  and definition gain `__stdcall` (the compiled body ends `retn 8`, matching
  the stdcall dispatch casts in `ReadMarkerFloat`; the direct call in
  `FileDataInputStreamCtor` stays correct because the callee cleans up).
- **Verification:** pending (rebuild + fast_attach: the mounter's execute-AV
  must clear and the WER dumps must stop).

## Crash #25 -- OwnerListDestroy recursed into the sentinel-less self-referencing container: stack overflow (2026-12-10)
- **Symptom:** after crash #24's fix let the Permanent Bank Mounter get past
  ReadMarkerFloat, the next first-chance exception was **stack overflow
  c00000fd** (passes 85/86, `cdb_session85/86.log`, thread 0:016, eip = the
  sub_427C70 entry, esp at the thread-stack floor).  No WER dump -- the
  mounter thread simply exhausted its 0x40000 stack.
- **Stack (pass 86):** a repeating 24-byte recursion chain of
  `sub_427C70` frames (return 0x507C99 = the recursive `OwnerListDestroy(i[2])`
  call site) every one of them with **the same head argument 0x009B33A8** =
  &g_dword_1DB113C -- the container recursing into itself.
- **Root cause:** `WideLoadStreamWork` ends with
  `OwnerListDestroy(g_dword_1DB113C[1])`, and `WideLoadElementDispatch` had
  just re-armed that slot to the container's own address.  The walk stops at
  the +0x19 (byte 25) sentinel and otherwise recurses into the +8 child --
  which the re-arm points back at the container.  The original's containers
  are `LHAlloc(28)` blocks initialised self-referencing **with [+0x18] = 1 and
  [+0x19] = 1** (verified at 0x1A57CB0 for the Dispatch-1 container and at
  sub_1A57DA0 for the validation container), so the walk terminates at the
  container itself; the rebuild had modelled them as bare 12-byte zero arrays
  (`static DWORD g_dword_1DB113C[3]`), leaving the sentinel byte 0 and the
  recursion infinite.
- **Fix:** `engine/gamemain_gui.cpp` -- the three owner-list container arrays
  (`g_dword_1DB113C`, `g_dword_1DB11A8`, `g_dword_1DB1184`) become 28-byte
  shapes `static DWORD g_...[7] = { 0, 0, 0, 0, 0, 0, 0x0101 }`, i.e. the
  +0x18/+0x19 flag bytes set exactly like the original's container blocks;
  the sentinel stops `OwnerListDestroy` at the self-referencing container.
- **Verification:** pending (rebuild + fast_attach: the c00000fd must clear).

## Crash #26 -- FileDataInputStreamDtor's vt[10] dispatch leaked the pushed arg: the dtor's `retn` jumped to the caller's zeroed EBX (2026-12-10)
- **Symptom:** after crash #25's sentinel fix let the Permanent Bank Mounter
  past OwnerListDestroy, the next first-chance AV (passes 87-89,
  `cdb_session87/88/89.log`) was **execute at 0x00000000** with
  `[esp] = 0x411B68` -- the return address into OpenDataStreamFile right after
  its `call FileDataInputStreamDtor`.
- **Root cause:** calling-convention mismatch in the dtor family.
  `FileDataInputStreamDtor` dispatches the legacy file's vtable slot 10
  (offset 0x28) through a WINAPI cast that pushes the object
  (`push edi; call ecx`), but `CLegacyMemoryFileReleaseInnerStream`
  (sub_416C30) was a plain cdecl function ending in a bare `retn`, so the
  pushed argument was never popped.  With the inner handle null the callee
  returns 0 (path C), the dtor's epilogue then pops four "saved registers"
  of which one slot was actually the leftover argument, and its final `retn`
  consumed the caller's zeroed EBX as the return address -- jumping to 0
  with `[esp]` exactly at the dtor's return-address slot, matching the
  capture.  The original's slot 10 is thiscall with no stack args, so the
  original never had the leak.
- **Fix:** `engine/gamemain_filesys.cpp` + `engine/gamemain.h` --
  `CLegacyMemoryFileReleaseInnerStream` becomes `WINAPI` (compiled body ends
  `retn 4`, matching the dtor's stdcall cast; the two direct callers in
  gamemain_videos.cpp / luavm.cpp stay correct).  Same family, latent path:
  `engine/gamemain_gui.cpp` FileDataInputStreamDtor's vt[5] dispatch cast
  changed from WINAPI to `__thiscall` -- `CLegacyMemoryFileSetCounter` is the
  byte-identical thiscall + `retn 4` form (file in ECX, one stack arg), and
  the stdcall cast had fed it the vtable as `this` plus a second argument it
  never cleaned (path D never runs in this build because the inner handle is
  null, but the dispatch now matches the original).
- **Verification:** pending (rebuild + fast_attach: the execute-at-0 AV must
  clear and the mounter must progress past the dtor).

## Crash #27 -- the five CGui vtable slots were cdecl behind thiscall dispatch casts: RebuildGuiObject's slot-1 tail call fed CGuiActivate a stack slot instead of ECX (2026-12-10)
- **Symptom:** after crash #26's fix let the mounter past the dtor, pass 90
  (`cdb_session90.log`) broke on a new first-chance AV: write to read-only
  .text -- `mov byte ptr [esi+96h],1` with esi = 0x44AE0F, a **.text address
  used as the object**.  Pass 91 (`cdb_session91.log`) put the caller at IDA
  0x4225A6/0x4225B4 = the tail of sub_422570 (RebuildGuiObject), called from
  MountPermanentBanks at 0x41428A.
- **Root cause:** calling-convention mismatch.  `RebuildGuiObject`
  (engine/gamemain_gui.cpp, original 0x61A7C0) dispatches the fresh CGUI's
  vtable slot 1 as `int(__thiscall *)(void *)` -- the object in ECX, no stack
  args -- tail-calling it (`mov ecx,esi; jmp edx`).  But `CGuiActivate`
  (compiled sub_41D980) was declared cdecl, reading its object from the stack:
  it consumed the caller's stack slot (0x44AE0F, a .text code address) and
  faulted writing the +0x96 activation flag into read-only .text.  The
  original's CGuiActivate (0x6AE100) is `__thiscall` (mov esi, ecx) -- the
  source comments documented "thiscall: the this-object in ECX" on all five
  slots but the declarations were missing __thiscall.
- **Fix:** engine/gamemain_gui.cpp -- the five slot bodies stay plain cdecl
  free functions (MSVC 2008 rejects `__thiscall` on free functions with C3865)
  and RebuildGuiObject's four dispatch casts change from `__thiscall` to
  `__cdecl`, pushing the object as the first argument per the project
  convention.  Slots 0/4 were latently mismatched the same way but never run
  at start-up (the old +0xB8 object is null), which is why only slot 1
  faulted.
- **Verification:** pass 92 (`cdb_session92.log`) -- the .text-write AV is
  gone; the mounter now gets past CGuiActivate and into the lipsync-bank
  mount, where the next fault is the c0000374 heap critical error
  (crash #28 below).

## Crash #28 -- UpdateBankCacheEntry's second LHFree freed the hash integer instead of the node-init block: heap corruption c0000374 (2026-12-11)
- **Symptom:** after crash #27's fix let the mounter past CGuiActivate, pass 92
  (`cdb_session92.log`) broke on the heap's **critical error c0000374**
  (int 3 in the ntdll heap-debug path) on the Permanent Bank Mounter, with
  the detecting Fable3 frame at IDA 0x411D5A = the return address after the
  second `call off_492E64` (free) inside UpdateBankCacheEntry (sub_411C30),
  called from MountLipsyncBank (sub_412000, the two "language/lipsync/*.bnk"
  mounts).
- **Root cause:** in the rebuild's `UpdateBankCacheEntry`
  (engine/gamemain_banks.cpp, original 0x626D20) the second release-idiom
  free was `LHFree((void *)hashSlot)` with `hashSlot = (DWORD)hash` -- it
  passed the raw 32-bit wide-string hash to LHFree as if it were a heap
  pointer, so the heap manager read a garbage block header and flagged
  corruption on the next heap operation.  The original's second LHFree
  (0x626E26) frees the contents of var_2C -- the `LHAlloc(4)` self-ref block
  that BankCacheNodeInit stored into thisBlock[0] (this = &var_2C,
  src = &var_48 the owner wrapper) -- which the rebuild models as
  thisBlock[0].
- **Fix:** engine/gamemain_banks.cpp -- the free becomes
  `LHFree((void *)thisBlock[0])` and the unused hashSlot local is removed;
  the release sequence now matches the original's (guarded thisBlock[2]
  release+free, the node-init block free, the guarded owner-wrapper free).
- **Verification:** pass 93 (`cdb_session93.log`) -- c0000374 is gone; the
  mounter now gets past UpdateBankCacheEntry into UpdateBankCacheSlot, where
  the next fault is the AV reading a garbage vtable (crash #29 below).

## Crash #29 -- the +0xC8 sentinel block's uninitialised list words: BankCacheSlotReset released heap garbage after the stubbed node build (2026-12-11)
- **Symptom:** after crash #28's fix cleared c0000374, pass 93
  (`cdb_session93.log`, base 00780000) broke on a first-chance AV reading an
  unmapped odd address: `mov edx,[ecx+8]` (the vt[2] Release dispatch) with
  the element = 0x6C2E3339 -- ASCII "93.l", string data -- in
  BankCacheSlotReset's release loop (sub_411EB0), called from
  UpdateBankCacheSlot (sub_411EF0) on the MountLipsyncBank path.
- **Root cause:** CGameEngineSubCtor (engine/gameengine.cpp, original
  0x623360) allocates the 44-byte +0xC8 sentinel block and initialises only
  words 0/1/2 (self-links) and the +0x28/+0x29 flag bytes -- the original
  also leaves +0xC/+0x10 uninitialised, because its node build
  (sub_626A90) is implemented and fills real tree nodes before
  UpdateBankCacheSlot reads them.  In the rebuild sub_626AA0 is a stub, so
  UpdateBankCacheEntry returns sentinel+4 as the "node", and
  UpdateBankCacheSlot's empty-source path calls BankCacheSlotReset on it --
  whose release loop walks block+0x10..block+0x14 and hits the uninitialised
  heap garbage (0x6C2E3339) as an element.
- **Fix:** engine/gameengine.cpp -- CGameEngineSubCtor zeroes the sentinel's
  +0xC/+0x10 list words (the empty-range invariant the implemented original
  gets from its real node build), so BankCacheSlotReset sees an empty range.
- **Verification:** pending (rebuild + fast_attach: the garbage-vtable AV must
  clear).

## Crash #30 -- BankCacheSlotReset released the sentinel block's uninitialised tail words (2026-12-11)
- **Symptom:** first-chance `c0000005` *reading* an unmapped address at
  `Fable3!BankCacheSlotReset+0x26` (`mov ecx,dword ptr [eax]`, eax =
  `0x72657355` = ASCII "User"), on the "Permanent Bank Mounter" thread, in
  `MountLipsyncBank` (the `language/lipsync/*.bnk` mounts).
- **Stack:** (found with the **debug** build -- see the note below)
  ```
  Fable3!BankCacheSlotReset+0x26
   <- Fable3!UpdateBankCacheSlot+0x3a
   <- Fable3!MountLipsyncBank+0x144
   <- Fable3!MountPermanentBanks+0x254
   <- Fable3!_callthreadstart / _threadstart
  ```
- **Root cause:** the words `UpdateBankCacheSlot` reads through the node
  `UpdateBankCacheEntry` returned are never initialised in this build.
  `sub_626AA0` (the bank-cache node build) is a documented remaining stub that
  keeps the tree-walk node as the out node, so `UpdateBankCacheEntry` returns
  **the 44-byte sentinel block itself** at `+0x10`, and (update: `sub_626AA0`
  is now implemented as `BankCacheTreeInsertHinted` + the bank-cache tree
  cluster, so the out node is a real 44-byte tree node again)
  `UpdateBankCacheSlot` / `BankCacheSlotReset` then read the sentinel's *own*
  words:

  ```
  slot = sentinel + 0x10   ->   slot[0] = block+0x10
                                slot[3] = block+0x1C   (the range start)
                                slot[4] = block+0x20   (the range end)
  ```

  `CGameEngineSubCtor` (original 0x623360, byte-for-byte reproduced) initialises
  only words 0/1/2 (the self-linked head), the `+0x28`/`+0x29` flag bytes and
  crash #29's `+0x0C`/`+0x10` pair.  `LHAlloc(44)` does not zero, so words 5..9
  are whatever the previous allocation left there.  Measured at the fault the
  block was

  ```
  +0x00 02e11a40  +0x04 02e11a40  +0x08 02e11a40   (the self-links)
  +0x0C 00000000  +0x10 00000000                   (crash #29's zeroing)
  +0x14 8000015c  +0x18 ";C:\"  +0x1C "User"  +0x20 "s\Hi"  +0x24 "tzem" ...
  ```

  i.e. the tail of a `;C:\Users\Hitzeman\...` path string.  `BankCacheSlotReset`
  took the "range is non-empty" branch (`0x72657355 != 0`) and released the
  string bytes as an element -> fault on `[element]`.
  The original never sees this because its node build is implemented and fills
  real tree nodes; crash #29's fix had zeroed the *pair the doc named*
  (`+0xC`/`+0x10`) rather than the pair the stub actually exposes
  (`+0x1C`/`+0x20`).
- **Fix:** `engine/gameengine.cpp`, `CGameEngineSubCtor` -- zero the whole
  uninitialised tail (words 3..9 = bytes `0x0C`..`0x27`) so the block is a
  defined empty state and the range reads empty; the `+0x28`/`+0x29` flag bytes
  are past the zeroed span and stay 1.  A hardware write watchpoint
  (`ba w 4 block+0x1C`, set right after the ctor) confirms **nothing rewrites
  the tail** between `CGameEngineSubCtor` and the first `MountLipsyncBank`, so
  the zeroed state holds for the whole run.
- **Note for future passes -- use the DEBUG build for names.**  The release
  PDB (`Release/Win32/Fable3.pdb`, Nov 20) is stale against the Dec 11 exe, so
  in the release image this function had no symbol at all and cdb reported it as
  `Fable3!RunFrontEnd+0xd76` (nearest-symbol resolution), with ICF-folded STL
  names (`std::basic_string::assign`) on its caller.  `build_vs2008_debug.bat`
  + `run_and_debug.bat` gives real names (`BankCacheSlotReset`) and a full
  `k`.  Both configs were rebuilt for this pass.
- **Verification:** pass 111 (`run_and_debug.bat cdb_cmds111.txt
  cdb_session111.log`, BUILD OK) -- the `BankCacheSlotReset` fault is gone and
  the mounter runs on to the next stop (crash #31 below).

## Crash #31 -- the mounter join CloseHandle'd a handle the CRT had already released (2026-12-11)
- **Symptom:** `Invalid handle - code c0000008 (!!! second chance !!!)` in
  `ntdll!ZwClose`, unhandled, on the GameThread right after the front end
  finished -- the process died at the very end of `RunFrontEnd`'s teardown,
  which is also why earlier long idle passes never reached it.
- **Stack:**
  ```
  ntdll!ZwClose+0xc
   <- Fable3!GameThread+0x39c      (the CloseHandle of crash #9's mounter join)
   <- Fable3!_callthreadstart / _threadstart
  ```
- **Root cause:** the join added for crash #9 did
  `WaitForSingleObject(h); CloseHandle(h);` on the value `_beginthread` stored
  at engine `+0x80`.  Measured in the same run:

  ```
  before the wait:  !handle 0x5d4  ->  Handle 5d4   Type  Thread      (valid)
  WaitForSingleObject -> eax = 0   (WAIT_OBJECT_0, the join worked)
  after the wait:    !handle 0x5e8 ->  Could not duplicate handle 5e8, error 6
  ```

  The static CRT releases the `_beginthread` thread handle when the thread
  finishes, so by the time the wait returns the handle is already out of the
  process handle table.  `CloseHandle` on it raised `c0000008`; nothing in
  `GameThread` handles it, so it went second chance and took the process down.
  (The first-chance form of the same exception is benign and is why pass 111's
  run stopped there rather than dying earlier.)
- **Fix:** `engine/gamethread.cpp`, `GameThread` step 8b -- drop the
  `CloseHandle(bankThread)` from the join and keep the wait (plus the slot
  clear), with a comment recording the measured handle lifetime.  No leak: the
  CRT owns and closes the handle.
- **Verification:** pass 120 (`run_and_debug.bat cdb_cmds114.txt
  cdb_session120.log`, BUILD OK) -- the whole 600 s observation window ran with
  cdb attached and the only break was the debugger-attach `int 3`: no access
  violation, no heap error, no invalid handle.  Pass 121 confirmed the steady
  state directly: a `PumpWorker` breakpoint hit on the main thread with
  `PumpWorker <- RunGame+0x10d <- WinMain+0x14d <- __tmainCRTStartup`, i.e. the
  game holds its message pump.

## Crash #32 -- RELEASE only: a vtable-slot-2 release through a text-block "vtable" (open)
- **Symptom:** first-chance `c0000005` with **eip = 0x005f0053** executing
  `00 00` (`add byte ptr [eax],al`) -- a call into a zero-filled region -- on a
  short-lived early thread (only five threads in the process, ~25 s in), with
  MMDevApi on the stack.  Repeats: `g` returns to the same instruction over and
  over, and with `sxd c0000005` the process runs the whole 600 s window, so the
  exception is dispatched and survived rather than fatal.
  **Not seen in the debug build at all** (passes 111 / 120 / 121 are clean).
- **Stack** (release, `lm vm Fable3` shows the image at 0x4d0000, so file
  address = runtime - 0xD0000):
  ```
  005f0053  <- call edx, edx = [vtable+8] = 0x005f0053
   <- 00522f76  file 0x452f76: the `call edi` of the CRT-thread-init block
   <- 0052301f  file 0x45301f: the `f(x) { return g(x, 0, 0); }` forwarder
   <- 0051f64f  file 0x44f64f: CRT startup / TLS init region
   <- KERNEL32!BaseThreadInitThunk
  ```
  The releasing helper (file 0x416a20) is the project's usual idiom

  ```asm
  mov eax, [global]        ; file 0x6b0184
  test eax, eax
  je   ret
  mov  ecx, [eax]          ; the object's vtable
  mov  edx, [ecx+8]        ; vtable slot 2 (Release)
  push eax
  call edx
  ```

  Measured at the fault the object was

  ```
  0350e430  0350eb60 03508db0 00000000 ...   +0x20: "e 3 Decomp Project\F"
                                              +0x40: "se\Win32\"
  "vtable"  0350eb60  0e43e278 0350e430 005f0053 00450052 00530051 ...
            ^+0x00      ^+0x04     ^+0x08 = the "slot" = text pairs
  ```

  i.e. the object's `+0` word points into a block of UTF-16 text (and the object
  itself holds path strings), so `[vtable+8]` is a text pair, not a function.
- **Root cause:** not established.  The stale release PDB
  (`Release/Win32/Fable3.pdb`, Nov 20, against the Dec 11 exe) leaves this
  cluster unsymbolised -- cdb resolves it as `g_objPool+0x82153` /
  `_adj_fdiv_r+0x46f`, and `u` cannot even disassemble the target page offline.
  The debug build never reaches the same state, so this is a
  layout/timing-dependent release-only defect.
- **Status:** open.  Non-fatal (the process survives 600 s with it), release
  only.  Next step for whoever picks it up: rebuild with a fresh PDB (or trace
  it in the debug build with a forced release-like heap layout) to name the
  global at file `0x6b0184` and the object whose `+0` is a text pointer.

## Crash #33 -- InitFrontendData double-released the stale data handle: the CWin32Device singleton freed before its atexit release (2026-12-11)
- **Symptom:** first- then second-chance `c0000005` executing `005f0053`
  (non-executable, a reused heap block) on the GameThread at CRT shutdown:
  `exit -> doexit -> ReleaseLegacyFileSystem -> Win32FileSystemRelease ->
  Win32FileSystemDtor -> Win32DeviceRelease -> Win32DeviceDeletingDtor` --
  the device freed THERE -- and then `ReleaseWin32DeviceSingleton` (registered
  with atexit earlier, so it runs LAST under LIFO) dispatched `vt[2]` on the
  freed, reused block: `obj[0]` was a heap pointer and `[heap+8] = 0x005f0053`.
- **Root cause:** the rebuild's `InitFrontendData` step-8 tail released the
  data-handle slot twice.  The original `sub_61B090` reassigns the slot to the
  streaming manager at `0x61B53B` (`var_2C = var_24`, i.e.
  `dataHandle := streamMgr`) between the release of the old handle and the
  release of `streamMgr`; the rebuild had dropped the reassignment, so the
  already-freed 48-byte wrapper was released a second time.  Net effect on
  `streamMgr`: the original destroys it (-1), the rebuild left it at 0 -- one
  device reference short, so at atexit time `ReleaseLegacyFileSystem` took the
  CWin32Device refcount to 0 and freed the singleton while
  `ReleaseWin32DeviceSingleton` still owed it a release.
- **Fix:** `engine/gamemain_filesys.cpp` -- insert
  `dataHandle = (F3SharedBuffer *)streamMgr;` immediately after the data-handle
  release in the step-8 tail block, replicating `0x61B53B` (the explicit cast
  is required; VS2008 rejects the plain `void*` assignment with C2440).
- **Verification:** the exit-path AV is gone and the game now progresses far
  past the old failure point (into `RunFrontEnd`); the remaining crashes #34-
  #37 all sit downstream of this one.  The full atexit sequence
  (`ReleaseWin32DeviceSingleton` -> `Win32DeviceDeletingDtor` through it, no AV)
  is confirmed by the clean exit-path watch passes.

## Crash #34 -- ManifestFileSystemCtor stored the unmapped original-VA vtable tag 0x1BC8268 (2026-12-11)
- **Symptom:** first- then second-chance `c0000005` reading `ds:01bc826c`
  (`mov edx,[ecx+4]` with `ecx = 0x01BC8268`) at
  `Fable3!ResolveDirManifest+0x205`, immediately after the
  `call ManifestFileSystemCtor`.  The device global was alive at the crash.
- **Root cause:** `ManifestFileSystemCtor`
  (`engine/gamemain_filesys.cpp`) stored the raw original-image VA
  `0x1BC8268` (`??_7CManifestFileSystem@LHVFS@@6B@`) as the object's vtable
  pointer under a comment claiming stored original VAs are only ever stored and
  never dispatched through -- but `ResolveDirManifest` dispatches `vt[1]`
  (AddRef) through it: `mov ecx,[eax]; mov edx,[ecx+4]; call edx`.  The tag
  lives outside the rebuilt image (0x50000-0x55a000), so the read faulted.
  The bug stayed latent because `ResolveDirManifest` (sole caller
  `InitFrontendData` at `0x61B24A`) is only reached on the step-4 branch where
  `DataStreamingBnkExists` is nonzero and `fakeDVD` is false -- the pre-fix
  multi-minute runs never executed that branch.
- **Fix:** an 11-slot local `g_ManifestFileSystemVtable` (QueryInterface /
  AddRef / Release / HashResolve / Open / GetNull3 / GetManifest / GetNull2 /
  ResetName / AlwaysOne / DeletingDtor, all arity-matched to the originals)
  wired into `ManifestFileSystemCtor` in place of the raw tag.
- **Verification:** the fault is gone; startup proceeds past `InitFrontendData`
  into `RunFrontEnd`.

## Crash #35 -- F3VirtualFileSystemVtable slot 4 arity drift: the long-standing heap-nop AV (2026-12-11)
- **Symptom:** first- then second-chance `c0000005` executing a heap `nop`
  block (first word `75ee3690 KERNEL32!GetProcessHeap`) -- the mystery AV that
  had appeared in three earlier passes.  A `dps` stack walk identified the
  true chain: `RunFrontEnd+0xb28 -> FileSubsysLoadVfsConfig+0x28 ->
  FileSubsysLoadVfsConfigFile+0x35 -> VfsReloadFileEntry -> entry->vt[4]`
  dispatch -> jump into the freed block (`eip = 0x037ddaf0`).
- **Root cause:** after crash #33's fix the collection entry is the streaming
  manager (the VFS object), and `VfsReloadFileEntry` dispatches its `vt[4]`
  with three stack arguments (`out`, `key`, `1` -- four pushes, the callee
  expected to clean 16).  Slot 4 of `F3VirtualFileSystemVtable` was the
  zero-argument `F3VfsStub` (`retn 0`), so 12 bytes stayed on the stack, every
  later frame read drifted, and control jumped into a freed heap block.  This
  is exactly the arity trap the `F3VfsStub3` comment in
  `engine/gamemain_vfs.cpp` documents.
- **Fix:** `engine/gamemain_vfs.cpp` -- slot 4 now routes through
  `F3VfsStub3` (the object-first 4-param stub, `retn 16`).
- **Verification:** the heap-nop fault is gone; the run progresses into
  `VirtualFileSystemAddArchive` (crash #36).

## Crash #36 -- manifest FS slot 6 arity drift in VirtualFileSystemReindexArchives (2026-12-11)
- **Symptom:** `c0000005` executing `enter 2495h,10h` at `0x1044e318` --
  inside a freed `0xABABABAB`-filled heap block -- with the chain
  `InitFrontendData+0x474 -> VirtualFileSystemAddArchive(streamMgr,
  dataHandle, ...) -> reindex -> archive->vt[6] -> jump into the freed block`.
- **Root cause:** the original manifest `vt[6]` (`sub_180A020`) is thiscall +
  `retn 0Ch` (three stack arguments); the rebuilt
  `ManifestFileSystemGetManifest` was declared with only two parameters
  (`obj`, `out` -> `retn 8`).  `VirtualFileSystemReindexArchives` pushes 16
  bytes for the dispatch, the stub cleaned 8, and the 8 leftover bytes drifted
  every later frame read into the freed block.
- **Fix:** `engine/gamemain_filesys.cpp` -- `ManifestFileSystemGetManifest`
  takes the two extra (unused) parameters so the object-first form cleans the
  same 16 bytes as the original thiscall.
- **Verification:** the heap-jump fault is gone; the run progresses into
  `FileSubsysLoadVfsConfig`'s XML root check (crash #37).

## Crash #37 -- VfsLoadConfigRoot thiscall casts on the cdecl Xml slots: the "VFSConfig" string dereferenced as the stream (2026-12-11)
- **Symptom:** first- then second-chance `c0000005` reading `[0x6e756f55]`
  (`mov ecx,[eax]`, `eax = 0x6e756f55`) at `Fable3!ResolveXmlString+0x2b`.
  Chain: `RunFrontEnd+0xb28 -> FileSubsysLoadVfsConfig ->
  FileSubsysLoadVfsConfigFile+0x9c -> VfsLoadConfigRoot+0x1e ->
  XmlCheckRootSection+0x6e -> ResolveXmlString`.  At the fault `ebx =
  esi = 0x6e756f4d` -- the bytes `"Moun"`.
- **Root cause:** `VfsLoadConfigRoot` dispatched the stream's `vt[2]` /
  `vt[10]` through `__thiscall` casts (object in ECX), but
  `XmlCheckRootSection` / `XmlReadBoolAttr` are plain cdecl declarations (the
  object is the first STACK argument).  The callee read the pushed
  `"VFSConfig"` string pointer as its stream object: `["VFSConfig"+0xC]` =
  `"Auto"` (nonzero -> the sectionInfo walk) and `["VFSConfig"+0x10]` =
  `0x6E756F4D` = `"Moun"` -- the adjacent `"AutoMount"` .rdata bytes -- which
  flowed on as `sectionInfo`; `ResolveXmlString(0x6e756f55)` then faulted on
  the unmapped page.  (The vtable's convention is per-slot and documented at
  `XmlAdvance`: the naked `XmlAdvance` / `XmlReadBool` slots are thiscall,
  the C slots are cdecl; the `__thiscall` casts on those two are correct and
  were left alone.)
- **Fix:** `engine/gamemain_filesys.cpp` -- the `vt[2]` / `vt[10]` casts in
  `VfsLoadConfigRoot` become plain cdecl function pointers, matching the
  functions' declarations and the direct-call sites
  (`CPackageDataLoadOfferData`, the accessibility / video-options readers).
- **Verification:** the `ResolveXmlString` fault is gone; the run proceeds past
  the `startup.vfsconfig` root check into the bank-mount path
  (`AnimsBankMount` -> `LookupBnk` -> `BankFileSystemOpen`, crash #38).

## Crash #38 -- F3VirtualFileSystemVtable slot 7 arity drift: the bank-open guard's `*out = 0` through a null out (2026-12-11)
- **Symptom:** first- then second-chance `c0000005` at
  `Fable3!BankFileSystemOpen+0x9d` (`mov dword ptr [eax],ebx`, `eax = 0`) --
  the vt[7] size guard's `*out = 0` store through a null out pointer.  Chain:
  `MountPermanentBanks -> MountAnimsBank -> FileSubsysMountCollection ->
  AnimsBankMount -> LookupBnk -> BankFileSystemOpen` (and the
  `SpeechBankMountCallback` variant), with the VFS streaming manager as the
  bank-open entry (`ecx = esi =` the `CVirtualFileSystem` object).
- **Root cause:** the guard (`BankEntrySize(entry) < 0xC`) dispatches the
  entry's `vt[7]` size accessor by pushing the object as a single stdcall
  argument and expecting the callee to clean 4 (`retn 4`).  Slot 7 of
  `F3VirtualFileSystemVtable` was the zero-argument `F3VfsStub` (`retn 0`), so
  those 4 bytes stayed on the stack and the guard's next instruction --
  `mov eax,[esp+2Ch]`, re-reading its cached out pointer -- picked up the
  adjacent zeroed frame slot (`v51`) instead of the out pointer, and the
  `*out = 0` store faulted on address 0.  This is the same arity trap the
  `F3VfsStub3` comment in `engine/gamemain_vfs.cpp` documents (crashes #35/#36).
  The three `__thiscall` vt[7] dispatches (`gamemain_banks.cpp` CLegacyMemoryFile,
  `gamemain_filesys.cpp` the CWin32File scatter sub-object,
  `gamemain_gui.cpp` the bank-container entry) target their own vtables, not the
  VFS vtable, so a VFS-only slot-7 stub does not disturb them.
- **Fix:** `engine/gamemain_vfs.cpp` -- slot 7 now routes through a new
  `F3VfsStub1` (the object-first 1-parameter stub, `retn 4`), matching the
  one-push stdcall vt[7] dispatch convention `BankEntrySize` and the guard use.
- **Follow-up:** sub_18A9870 is implemented (`VirtualFileSystemClearOutSlot`,
  `engine/gamemain_vfs.cpp`) and owns slot 7 for real.  It is the original's
  13-byte body -- thiscall over ECX, two stack arguments, `retn 8`, storing 0
  into the first stack argument and returning it -- byte-identical to
  `Win32FileSystemClearOutSlot` (0x18AAB50) and sub_180A040.  Under the
  one-push dispatch the object itself plays the out slot the original zeroes,
  so the guard's frame reads stay balanced and the `*out = 0` store still
  completes; `F3VfsStub1` is gone.
- **Verification:** the `BankFileSystemOpen+0x9d` fault is gone; entry
  breakpoints on the `MountAnimsBank` / `SpeechBankMountCallback` paths show
  `BankFileSystemOpen` entered with a valid out slot (EDX) and the VFS as the
  entry, the guard's `*out = 0` store completing.  (A separate, heap-layout
  dependent `c0000005` executing a heap block -- `eip` in the `0e57xxxx` range --
  was seen once in an earlier pass and not in the confirming pass; it is not the
  slot-7 fault and remains to be re-observed.)

## Crash #39 -- SpeechCallback missing `__thiscall`: the data word used as the bank-lookup query object (2026-12-11)
- **Symptom:** first- then second-chance `c0000005` at `Fable3!LookupBnk+0x1d`
  (`mov edx,dword ptr [eax+10h]`, `eax = 0xFFFFFFFF` -> read of `0xF`).  Chain:
  `MountPermanentBanks -> RegisterSpeechCallback+0x5b ->
  FileSubsysInvokeCallback+0x2e -> SpeechCallback+0x185 -> LookupBnk+0x1d`.
  At the fault `esi = 0x0103D28C` (= `&g_dword_1DC27D4`, the walk's tag/data
  word) and `*(DWORD *)esi = 0xFFFFFFFF` -- the *value* of that DWORD global was
  being read as a vtable pointer.
- **Stack:** `LookupBnk+0x1d` / `SpeechCallback+0x185` /
  `FileSubsysInvokeCallback+0x2e` / `RegisterSpeechCallback+0x5b` /
  `MountPermanentBanks+0x2cb` / `_callthreadstart`.  Faulting instruction
  `00f9da5d 8b5010 mov edx,[eax+10h]` -- the `F3_VT(queryObj)[4]` open dispatch.
- **Root cause:** calling-convention drift on the collection callback, the same
  family as crashes #35/#36/#38.  `FileSubsysInvokeCallback` invokes the
  callback through a `char (__thiscall *)(void *, int, int)` slot and compiles
  that correctly -- `mov ecx,tag` (the walk's tag word), `push data`,
  `push element`, `call`, expecting the callee to clean the 2 stack words.
  `SpeechCallback`, however, was declared as a **plain** function
  (`static char SpeechCallback(void *this_, int a2, int a3)`), so it read its
  first parameter off the stack instead of out of ECX:
  * `this_` received the locked collection *entry*,
  * `a2` received the *data word* (`&g_dword_1DC27D4`),
  * `a3` a stale stack slot,
  * and its epilogue was a bare `ret` (cleans 0, not 8), leaking the two pushed
    words on every walk step.
  `SpeechCallback` passes `a2` straight to `LookupBnk` as the **query object**
  (`LookupBnk(&bank1, (void *)(DWORD)a2, &entry1, 0)`), whose `vt[4]` is the
  file-system open method -- so the data word `&g_dword_1DC27D4` (a `DWORD`
  global holding `0xFFFFFFFF`) was dereferenced as an object and its value read
  as a vtable pointer.
- **Fix:** `engine/gamemain_banks.cpp` -- `SpeechCallback` becomes
  `static char __thiscall SpeechCallback(void *this_, int a2, int a3)`, matching
  the `__thiscall` callback slot it is invoked through: `this_` = ECX = the tag
  word, `a2` = the locked collection entry (a real vtable-bearing provider
  object, which is what `LookupBnk`'s `vt[4]` open needs), `a3` = the data word,
  and the callee cleans the 2 stack words.  The comment block above the function
  now records the convention.  (The `this_`-consuming uses -- `v7[1]` /
  `GetArchiveSlot` / `RecordArrayWalk` -- all live on the `bank1 && bank2`
  success path, so they are unaffected by the re-mapping.)
- **Verification:** rebuild + cdb re-run; the `LookupBnk+0x1d` fault is gone.

## Crash #40 -- SpeechBankMount path: heap corruption (c0000374) then a smashed security cookie (2026-12-11)
- **Symptom:** two stops, same thread, same call, in this order:
  1. `Critical error detected c0000374` (`STATUS_HEAP_CORRUPTION`) raised by the
     ntdll heap manager from `ntdll!RtlFreeHeap` <- `Fable3!free` <-
     `Fable3!SharedBufferFree` <- `Fable3!SpeechBankMount+0x2a3` <-
     `Fable3!FileSubsysMountCollection+0x29` <- `Fable3!SpeechBankTablePass+0x72`
     <- `Fable3!MountPermanentBanks+0x376`.
  2. `STATUS_STACK_BUFFER_OVERRUN` -- `KERNELBASE!UnhandledExceptionFilter` <-
     `Fable3!__report_gsfailure` <- `Fable3!SpeechBankMount`'s epilogue (the
     `__security_check_cookie` call).  The process then exits.
  Zero `c0000005` in the whole session -- the crash #39 fault is gone.
- **Evidence gathered:** the reconstruction's `SpeechBankMount` frame is
  `sub esp,0x48` with the cookie at `esp+0x44`, and its locals exactly fill
  `esp+0x00..0x44` (`slot13` / `slotPath10` / `v11` / `slotPath` / `slotConcat`
  / `slotNorm` / `blockPair[2]` / `F3WString wstr`, the 36-byte `wstr` ending
  precisely on the cookie).  Nothing in the function's own instruction stream
  stores at or above that slot, so the smash comes from a callee writing through
  a pointer handed into the frame -- the same convention/arity family as
  crashes #35/#36/#38/#39.  Note the original `sub_61ACA0` is 0x1CB bytes and
  calls `sub_5AF180` for the wide-string build; the reconstruction inlines that
  (assign + separator pass) into `SpeechBankMount`, so an overrun that the
  original would have contained in `sub_5AF180`'s frame lands here instead.
- **Root cause (narrowed, not yet fixed):** a hardware write breakpoint on the
  cookie slot (`bp Fable3!SpeechBankMount+0xe`, then `ba w4 (esp+44h)` at the
  hit) caught the writer:
  `Fable3!SpeechBankMount+0x24c: mov dword ptr [esp+50h],ebx` -- the
  `F3WStringReset`/reset-idiom store of `wstr.e2`.  At that point
  `esp = esp0-0x0C`, but the instruction only lands on `wstr.e2`
  (`esp0+0x40`) when `esp = esp0-0x10` (the four callee-saved pushes
  `esi/ebx/ebp/edi`).  So **ESP is 4 bytes higher than the compiler assumes**
  by the time the function reaches its own `wstr` teardown, and every
  `wstr.*` store in that block lands one dword high -- the last one
  (`wstr.e2`) falling exactly on the cookie at `esp0+0x44`.
  The frame itself is correct and exactly full
  (`slot13` / `slotPath10` / `v11` / `slotPath` / `slotNorm` / `slotConcat`
  / `blockPair[2]` / the 36-byte `wstr` ending precisely on the cookie), and
  no instruction in the function stores at or above `esp0+0x44`, so the drift
  is a **call-cleanup (arity) mismatch**, not a buffer overrun: one callee or
  vtable slot reached from `SpeechBankMount` returns 4 bytes short of what the
  call site expects.  Candidates, in program order ahead of the teardown:
  `SharedSlotConcat` / `NormalizedCopySlot` / `NormalizeSpeechPath` /
  `RefSharedSlot` / `SubstringSharedSlot` / `CopySharedSlot` /
  `SharedSlotCloneWide` / `GetLocalizedString` / `F3WStringAssign` and the
  entry `vt[4]` mount dispatch -- the same convention family as crashes
  #35/#36/#38/#39.
  Note also that the original `sub_61ACA0` (0x1CB bytes) calls `sub_5AF180`
  for the wide-string build and `ReleaseSharedSlot` as a thiscall, whereas the
  reconstruction inlines both into `SpeechBankMount` -- so the reconstruction
  has more call sites whose cleanup it must get right than the original does.
- **Fix:** _none yet._
- **Verification:** the pass-6 probe above; the ESP-trace probe (pass 7)
  failed to hit its breakpoints (the run died before reaching those offsets),
  so the offending dispatch is still unnamed.
- **Status:** open
- **Follow-up (resolved by crash #42):** the unnamed dispatch is
  `SpeechBankMount`'s entry vtable slot 4 (the mount dispatch) -- the
  thiscall typedef pushed 3 arguments against the rebuild's 4-argument
  stdcall slot function, so the callee cleaned 16 bytes where the call site
  expected 12: the 4-byte ESP drift.  The typedef is now `__stdcall` with
  four arguments (crash #42); pass 128 confirms the cookie smash is gone.

## Crash #41 -- ReqBucketMergeAll: the thiscall element-init dispatch and the fake-bucket gate words (2026-12-13)
- **Symptom:** two forms, same cluster (`ReqBucketMergeAll`, 0x5ACCC0, reached
  through the CWin32Device vt[4] handler-detach from the `LookupBnk` vt[4]
  open dispatch):
  1. all 26 request-bucket "inits" wrote the same stale block and
     `slots[1..26]` kept null stack garbage -- the merge loop then
     dereferenced the null sentinel;
  2. a stale heap pointer passed the `count >= 2` gate and the merge body
     faulted writing through the VFS vtable as a list node.
- **Root cause (form 1):** `ReqBucketMergeAll` ran `sub_5AD220` over the 26
  array elements through `ElementDtorLoop`'s **thiscall** dispatch (the
  original's convention), but the rebuilt `ReqBucketInit` is a plain **cdecl**
  function reading its argument off the stack -- under the thiscall dispatch it
  read the loop's saved-ESI slot instead of the element pointer.
- **Root cause (form 2):** at the `LookupBnk` call sites the "bucket" is the
  `&queryObj` out-slot re-read as a 28-byte request bucket, so its gate words
  (+0x14 head / +0x18 count) are frame words, not a real list.  The local key
  block was built AFTER the vt[4] dispatch, so the gate read uninitialised
  stack words (a stale heap pointer passed the count gate).  The original
  builds the key block after the dispatch too -- but MSVC 2008 /O2
  materialises the out-slot local immediately below the key block in the
  rebuild, so the gate words land exactly on `key.u.ptr` / `key.len`.
- **Fix:** `engine/gamemain_filesys.cpp` -- (a) `ReqBucketMergeAll`'s element
  init becomes a plain loop (`for (i = 1; i < 27; i++) ReqBucketInit(&slots[i])`),
  which is what the dispatch meant; (b) a null-head guard stops the merge loop
  when the fake bucket has no list to drain (the real ReqBucketInit'd buckets
  always carry a self-looped sentinel, so the test never fires for them);
  (c) `LookupBnk` builds the key block BEFORE the vt[4] dispatch (documented
  deviation), so the gate sees `len == 0 < 2` and the detach is the no-op the
  original takes at this call site.  The dispatch now passes `&queryObj` as
  its own out-slot and the `BankFileSystemOpen` arg2 is the SAVED pre-dispatch
  query object (the original's v4 re-read idiom).
- **Verification:** pass 128 (`run_and_debug.bat cdb_cmds128.txt
  cdb_session128.log`, BUILD OK) -- neither form fires; the run proceeds
  through the bank mounts to the GameThread teardown, where the next crash is
  the SubNodeTreeDtor heap corruption (#43).

## Crash #42 -- SpeechBankMount's thiscall mount dispatch (crash #40's ESP drift) and the UpdateBankCacheEntry keySlot/thisBlock scattering (2026-12-13)
- **Symptom:** (a) first-chance AV at `cmp [esi+18h],8` with `esi = 1` -- the
  mount entry's vtable slot 4 received the flag as the name argument; (b) a
  huge element count reached `BankCacheNodeCopy` from the bank-cache node
  build.  (a) is also crash #40's unnamed 4-byte ESP drift: the smashed
  security cookie in `SpeechBankMount`'s `wstr` teardown.
- **Root cause (a):** the original's slot 4 is a thiscall with three stack
  arguments (`retn 0Ch`); the rebuild's slot function
  (`VirtualFileSystemOpen`) is a 4-argument **stdcall** under the project's
  "self is the first stdcall argument" vtable convention.  The old thiscall
  typedef pushed three and put the entry in ECX: the callee read the flag (1)
  as `name` and cleaned 16 bytes where the call site expected 12 -- the 4-byte
  ESP drift of crash #40 (every `wstr.*` store landed one dword high, the last
  on the cookie).
- **Root cause (b):** in `UpdateBankCacheEntry` the key slot (the disasm's
  var_30) and the 24-byte `BankCacheNodeInit` block (var_2C) are ONE
  contiguous pair in the original -- the node build's `keyp + 1` payload read
  must land on the block's range words.  Separate declarations let MSVC 2008
  /O2 scatter them: `keyp + 1` then read the wrapper pointer as a range start
  and a huge element count reached `BankCacheNodeCopy`.
- **Fix:** `engine/gamemain_banks.cpp` -- (a) `SpeechBankMount`'s
  `EntryMountFn` typedef becomes `__stdcall` with four arguments (self,
  outSlot, wide, flag), matching the rebuild's slot convention; (b) the
  keySlot/thisBlock pair becomes a union (`slotPair`) pinning the adjacency,
  with the block's range words zeroed (the empty-range state the node init
  expects).
- **Verification:** pass 128 (`cdb_session128.log`) -- the `esi = 1` AV and
  the cookie smash are gone; the SpeechBankMount path completes and the run
  reaches the GameThread teardown.

## Crash #43 -- SubNodeTreeDtor's walk double-advanced: freed nodes re-walked, payload blocks double-freed (2026-12-13)
- **Symptom:** `Critical error detected c0000374` (heap corruption) on the
  GameThread at process teardown -- `RtlFreeHeap` <- `free` <-
  `SubNodeTreeDtor+0x65` (the node's +0x10 payload-block free) <-
  `SubNodeTreeDtor+0x19` (x2 recursion) <- `CGameEngineDestroy+0x153`
  (step 5, the +0xC8 bank-cache tree destroy).  Passes 127-130.
- **Stack:**
  ```
  ntdll!RtlFreeHeap  <-  Fable3!free+0x6e
   <- Fable3!SubNodeTreeDtor+0x65   (LHFree(*(node+0x10)))
   <- Fable3!SubNodeTreeDtor+0x19   (the recursion into node->right)
   <- Fable3!SubNodeTreeDtor+0x19
   <- Fable3!CGameEngineDestroy+0x153
   <- Fable3!GameThread+0x3a4
  ```
  cdb breakpoint trace (passes 130-132): the tree is {A = root, B = A's right
  child, H = the 44-byte sentinel}.  ENTER/PAYLOADFREE sequence: frame1(A) ->
  frame2(B) -> frame3(H, sentinel, returns) -> PROCESS B (free #1 of B's
  payload block) -> frame2's walk then lands on H and **jumps to *H =
  H->left = the leftmost node A** -> re-recurses into B -> PROCESS B again ->
  free #2 of the same payload block -> c0000374.  Node A is never processed.
- **Root cause:** the walk advanced TWICE per iteration.  The body saved
  `next = *(node+0)` (the +0 left link) and assigned `node = next`, but the
  loop was written `for (;; node = *(void **)node)` -- the FOR INCREMENT
  dereferenced the already-advanced node a second time.  After destroying a
  subtree the walk reached the sentinel H and then jumped to `*H` =
  H->left = the leftmost node, re-walking freed nodes and double-freeing
  their payload blocks.  The original (0x625BD5) advances exactly once:
  `mov ebp,[ebp+0]`, used directly.  Any non-empty tree crashed; the path
  only became live when the bank-cache node build
  (`BankCacheTreeInsertHinted`) was implemented and the tree stopped being
  empty at destroy time.
- **Fix:** `engine/gamethread.cpp` -- `SubNodeTreeDtor`: the loop becomes
  `for (;;)` and the single bottom-of-body `node = next` is the only advance
  (matching the original's single dereference).  The other four
  `for (;; node = *(void **)node)` walks in the file (the list-reset loops at
  0x623xx / CGameEngineDestroy steps 3 and 12) keep the increment as their
  sole advance and are correct as-is.
- **Verification:** pass 133 (`run_and_debug.bat cdb_cmds128.txt
  cdb_session133.log`): see below.

## Crash #44 -- the VFS archive-collection record's +0x40 handle field: the rebuild's separate statics are not contiguous (2026-12-13)
- **Symptom:** first- then second-chance `c0000005` reading `0xFFFFFFFF` at
  `Fable3!VfsArchiveCollectionDtor+0x12` (`mov ecx,[eax]`, `eax =
  0xFFFFFFFF`) on the CRT shutdown path: `exit -> doexit ->
  VfsArchiveCollectionAtExit -> jmp VfsArchiveCollectionDtor`.  Reached for
  the first time after crash #43's fix let the GameThread teardown finish and
  the process reach `exit()`.  Pass 133.
- **Stack:**
  ```
  Fable3!VfsArchiveCollectionDtor+0x12   <- mov ecx,[eax], eax = 0xFFFFFFFF
   <- Fable3!doexit+0x94                 (the atexit handler call)
   <- Fable3!exit+0x11
   <- Fable3!__tmainCRTStartup+0x121
  ```
- **Root cause:** a static-layout assumption.  The original `sub_1810F50` is
  a thiscall over ONE contiguous 0x44-byte record at 0x1E2D870 (tree
  sub-object +0x00, vector sub-object +0x20, sentinel word +0x38, archive
  handle +0x40 = 0x1E2D8B0), and `sub_1AD39E0` passes the record in ECX.
  The rebuild models the record as SEPARATE statics (`g_unk_1E2D870[8]`,
  `g_unk_1E2D890[8]`, `g_dword_1E2D8B0`) and passes `g_unk_1E2D870` as `obj`.
  With the single AtExit call site, MSVC 2008 constant-propagated
  `obj = &g_unk_1E2D870` (AtExit compiled to a bare `jmp Dtor`) and compiled
  `obj[16]` as a direct read of the global at `record + 0x40`.  The vector
  and tree fields (+0x18/+0x20) happened to land contiguously, but the +0x40
  slot was filled by an unrelated static from another translation unit --
  `g_stru_2122E08`, the request-manager `CRITICAL_SECTION` (gamemain_vfs.cpp)
  whose debug-CRT first word is `-1`.  The handle read `0xFFFFFFFF`
  (non-null), so the vt[1] release dispatched off `-1` and faulted.  The
  handle global itself (`g_dword_1E2D8B0`) was 0 all along -- nobody writes
  anything but 0 while the archive framework is stubbed.
- **Fix:** `engine/gamemain_filesys.cpp` -- `VfsArchiveCollectionDtor` takes
  no argument and reads the real globals (`g_dword_1E2D8B0` for the handle,
  `g_unk_1E2D890[6]` / `g_unk_1E2D870[6]` for the two sentinel words, the
  record bases for the erase-range calls) instead of indexing the record;
  `VfsArchiveCollectionAtExit` calls it accordingly.  The deviation comment
  records the adjacency trap.
- **Verification:** pass 136 (`run_and_debug.bat cdb_cmds128.txt
  cdb_session136.log`): the `VfsArchiveCollectionDtor+0x12` access violation
  is gone; the process runs through the whole atexit chain and stops on the
  NEXT handler (`ReleaseWin32DeviceSingleton`, crash #45 below).

## Crash #45 -- ReleaseWin32DeviceSingleton dispatched through a freed, reused device block: the stubbed ArchiveMgrAddPath ate the singleton reference (2026-12-13)
- **Symptom:** access violation, `eip = 0x1C00001C` (garbage "vtable slot"),
  reached from `Fable3!ReleaseWin32DeviceSingleton+0x11` (the `mov edx,
  [ecx+8]` vtable-slot read) inside the atexit chain (`doexit+0x94 <-
  exit+0x11 <- __tmainCRTStartup`).  Found by pass 136 after the crash #44
  fix let the process reach `exit()` for the first time.
- **Stack:**
  ```
  0x1C00001C                        <- call [ecx+8], ecx = 0x032014E0 (heap junk)
   <- Fable3!ReleaseWin32DeviceSingleton+0x11
   <- Fable3!doexit+0x94
   <- Fable3!exit+0x11
   <- Fable3!__tmainCRTStartup+0x121
  ```
- **Root cause:** a lost device reference chain, three layers deep.
  (1) Passes 137/138 showed `g_Win32DeviceObject` is freed-and-reused by the
  time the singleton release runs: the block holds string data ("git-...-sock",
  "VALID_TARGET_HANDLE") instead of a vtable pointer, and the one release to
  zero comes from `Win32FileSystemDtor <- Win32FileSystemRelease <-
  ReleaseLegacyFileSystem <- doexit`.  (2) The full AddRef/Release trace
  (pass 139, 17 vs 17 events, device 0x02EE22D0) shows every cycle balanced
  (CFP/CFW/file/FS-A..F) and exactly three non-cycle device releases inside
  `InitFrontendData`: the two `LookupBnk` tail releases (the vt[4] detach is a
  no-op that never replaces the a2 slot, so each tail releases the DEVICE --
  the original's `sub_5ACCC0` behaves identically) plus the step-10 release of
  `var_1C`.  (3) The original's step-10 tail release (0x61B645) does NOT act on
  the device: the archive vt[4] dispatch at 0x61B4E5 (`archive->vt[4](&var_1C,
  &var_48, 1)`, the streaming manager's VirtualFileSystemOpen) WRITES its out
  slot -- the device slot -- with the resolved archive entry, so the tail
  releases the archive entry and the device's accessor reference survives.
  The rebuild's `ArchiveMgrAddPath` stub (`(void)` on every parameter) never
  wrote `deviceSlot`, so step 10 released the device: together with the two
  LookupBnk tails that consumed the singleton's creation reference, the device
  hit 0 inside `ReleaseLegacyFileSystem`'s atexit release, was freed, and the
  block was reused for string data before `ReleaseWin32DeviceSingleton`
  (registered first, runs LAST in LIFO order) dispatched through the garbage.
  The original survived its own equivalent free by heap luck (the freed block
  kept its swapped CAddRelQueryImp vtable); the rebuild's heap reused the block.
- **Fix:** `engine/gamemain_filesys.cpp` -- `ArchiveMgrAddPath` writes
  `*deviceSlot = 0` (the stubbed archive framework resolves no entry, so the
  out slot takes the null entry the original's VfsEntryAssign would store).
  Step 10's release then acts on 0, and the device's outstanding references
  (creation + accessor + the file-C stream-wrap reference, whose
  CBasicStream block is never deleted because the rebuild's
  `CBasicStreamRelease` lacks the original's vt[9] deleting-dtor dispatch)
  keep the count at 1 through the atexit FS releases -- `ReleaseWin32Device-
  Singleton` itself takes 1 -> 0 and frees the singleton, exactly like a
  healthy original run.  The deviation comment records the mechanism.
- **Verification:** pass 143 (`run_and_debug.bat cdb_cmds128.txt
  cdb_session143.log`): the `ReleaseWin32DeviceSingleton+0x11` access
  violation is gone -- `g` runs from attach to process exit with NO exception
  break; the only stop is the natural termination (`doexit+0x113 <-
  __crtExitProcess <- ExitProcess <- NtTerminateProcess`), i.e. the whole
  atexit chain (VfsArchiveCollection, the global/legacy file-system releases
  and the singleton release) completes, and the cdb observation window then
  times out (a clean pass).  Device count at the singleton release: 1 -> 0,
  the singleton frees itself.

## Crash #46 -- the request-manager COM base's vt[3] read one dword past the six-entry vtable array: the finalizer stub literal 0x005BBF20 taken as the call target (2026-12-14)
- **Symptom:** pass 144 (the first pass after the 8dd4898 "More Functions"
  commit wired `Win32FileReadRequest`'s async publish fallback) -- repeated
  first/second-chance `c0000005` with **eip = 0x005bbf20** executing
  `3f 3f 3f ...` (a low-memory region below the module's 0xA70000 base),
  called from `Fable3!Win32FileReadRequest+0x1ac` on the GameThread:
  `CBasicStreamRead <- CBasicStreamRefillPayload <- Win32FileRead <-
  Win32FileReadRequest <- ResolveDirManifest <- InitFrontendData <-
  RunFrontEnd`.  The process survived (the exception dispatched) but the
  fault repeated every `g`.
- **Stack:** the faulting instruction is the `call edx` of the publish
  fallback -- `mov ecx,[ebx+1Ch]` (the CWin32File's +0x1C member, the
  wrapper's +0x24 request-manager COM-base view), `mov edx,[ecx]`,
  `mov edx,[edx+0Ch]` (the view's vt[3]), `lea eax,[esi+4]`, `push eax`,
  `call edx` -- with the view at 0x02E8E03C (= the 304-byte
  CBasicRequestManager singleton + 0x14) and edx = 0x005bbf20.
- **Root cause:** a vtable-array over-read.  `GetRequestManagerSlot`
  stores the manager's +0x14 `IRequestOperationManager` COM-base view, whose
  vtable is `&g_CBasicRequestManagerVtable[3]` -- the tail of the 6-entry
  array (QI / AddRef / Release).  `Win32FileReadRequest`'s publish fallback
  (caller gave no request-out slot: `Win32FileRead` passes requestOut = 0)
  dispatches the view's **vt[3]**, which is array index [6] -- one dword
  PAST the array end.  The linker placed `g_CBasicRequestFinalizerVtable`
  immediately after it in .data, so [6] read the finalizer's slot-0 stub
  literal `(void *)0x005BBF20` -- an original-image VA with no meaning in
  the rebuilt image (below the 0xA70000 runtime base, a 0x3f-filled region)
  -- and jumped there.  The original's COM base vtable (0x1BF7AFC) has six
  slots: QI / AddRef / Release / **sub_18A4570** (the publish operation) /
  sub_18A42F0 (the constant guard) / sub_1C6E044 (stub); the rebuild only
  modelled the first three.
- **Fix:**
  - `engine/gamemain_vfs.cpp` -- `g_CBasicRequestManagerVtable` grows to 9
    entries: [6] the new `RequestManagerPublishOperation` (sub_18A4570:
    stop-byte guard, the operation's vt[8] manager-binding clear with the
    original's `(manager == 0) ? view : 0` argument idiom, the operation
    AddRef, and the push onto the +0x40 completion queue through
    `AudioQueueInsertLockFree`, Release + E_INVALIDARG on insert failure;
    naked thiscall shim + cdecl body per the project's no-free-thiscall
    rule), [7] `RequestManagerBaseSlot4` (sub_18A42F0: `n < 2 ? 0 :
    E_INVALIDARG`), [8] the 0x01C6E044 stub literal.
  - `engine/gamemain_filesys.cpp` -- the three IRequestOperation view
    vtables get their dispatched slots for real: [1] / [2] the
    `RequestOperationAddRefThunk` / `RequestOperationReleaseThunk`
    (sub_5C1310 / sub_5C1300: the `(view - 4)` thunks into the shared
    RequestAddRef / RequestRelease -- sub_18A4570 dispatches both), and [8]
    the manager-binding setter `RequestOperationSetManager` (sub_189BB20:
    AddRef the new manager, Release the previous view+0xDC word, store, 0)
    for the Win32/Win32Scatter views and `CBasicScatterOperationStub8`
    (sub_18A13C0: constant 0) for the CBasicScatter view -- sub_18A4570
    dispatches the vt[8] clear through all three.
  - `engine/gamemain_audio.cpp` + `engine/gamemain_internal.h` --
    `AudioQueueInsertLockFree` (sub_5BBFC0) becomes non-static and is
    declared in the internal header for the publish path.
- **Second fault (pass 145):** with the vtable fixed, the publish path now
  ran but faulted a second way -- **eip = 0** with `[esp]` = the publish
  Impl's vt[8]-call return address and EDX still holding the SetManager
  slot.  Root cause: the two new **naked thiscall shims** (`Request-
  ManagerPublishOperation` / `RequestOperationSetManager`) pushed the two
  cdecl-body arguments but their epilogue was `pop esi; retn 4` -- the
  `retn 4` popped the *pushed argument* (0) as the return address instead
  of the real one, jumping to 0.  Fix: `add esp, 8` before the
  `pop esi; retn 4` in both shims (the cdecl body cleans 0; the `retn 4`
  only cleans the thiscall argument).
- **Verification:** pending (pass 146: both the 0x5bbf20 fault and the
  eip-0 fault must clear).

## Crash #47 -- the CWin32File async read chain: the vt[4] cleanup mismatch and the null status/wait slots (2026-12-14)
- **Symptom:** after crash #46's fix let the request-manager publish path
  run, pass 146 broke on a first/second-chance `c0000005` at
  `Fable3!Win32FileRead+0x56` (`mov edx,[eax]` with **eax = 4**) -- the
  `F3_VT(request)` read after the vt[4] dispatch, on the GameThread:
  `CBasicStreamRead <- CBasicStreamRefillPayload <- Win32FileRead <-
  ResolveDirManifest <- InitFrontendData`.  The `request` local had read
  4 instead of the CWin32Request pointer.
- **Root cause (two layers, same call):**
  1. **Cleanup mismatch:** `Win32FileRead`'s async branch dispatches the
     file's vt[4] (`Win32FileReadRequest`) through a 9-argument `WINAPI`
     cast (the original's thiscall + `retn 0x20` cleans its 8 stack
     arguments), but the rebuilt body was a plain cdecl function ending
     in a bare `retn` -- 36 bytes stayed on the stack per call and every
     later esp-relative read in `Win32FileRead` ran 36 bytes low: the
     `request` local picked up an adjacent frame word (4) and the
     vtable read faulted.
  2. **Null slots:** with the drift fixed, the next fault would be the
     request's vt[4] `done` query -- `g_Win32RequestVtable[3..12]` were
     all null stubs.  The original's vt[3] (sub_189BA70) is the +0x18
     status getter and vt[4] (sub_189BBD0) is `WaitForCompletion`: poll
     the status, blocking on the +0x174 completion event until the
     manager pump completes the read.
- **Fix:** `engine/gamemain_filesys.cpp` --
  - `Win32FileReadRequest` becomes `WINAPI` (the body cleans the 36
    stack bytes the dispatch cast expects);
  - the `done` dispatch cast becomes `__thiscall` (the vt[4] slot is a
    thiscall + plain `retn`, the original's shape);
  - `Win32RequestGetStatus` (sub_189BA70: `mov eax,[ecx+18h]; retn`,
    byte-identical) into vt[3], and `Win32RequestWaitForCompletion`
    (sub_189BBD0) into vt[4] as a naked thiscall shim over the cdecl
    body.  The wait **degrades to a synchronous completion**: the pump
    (sub_18A47A0), the StartRead segment issuer (sub_189CF90) and the
    CompletionRoutine are remaining stubs, so nothing ever signals the
    event and a faithful INFINITE wait would hang the GameThread; the
    degraded body ReadFiles the request's [+0xE8, +0xF0) range from the
    owning file's +0x08 handle into the SetRange-stored destination word
    at view+0x94 (the CBasicStream payload-ring block) and stamps the
    +0x18 status with 1 (the original's completed value).
- **Follow-on fault (pass 147):** with the dispatch fixed, the vt[4]
  wait itself faulted at `eip = 0x02d0ef98` -- the owning **CWin32File
  object executing as code** (its vtable+refcount bytes decoding as
  `cmp byte ptr [3003Dh],cl` over an unmapped low address).  The single-
  step trace pinned it on the naked shim: `Win32RequestWaitForCompletion`
  pushed ESI and the request argument, called the cdecl impl, then did
  `pop esi; retn` -- the `pop esi` popped the *argument* slot and `retn`
  popped the saved ESI (the owning file pointer) as the return address.
  The same naked-shim cleanup family as crash #46's second fault: the
  shim needed `add esp, 4` to drop its one pushed argument (the impl
  cleans 0).  Fixed; `RequestManagerPublishOperation` and
  `RequestOperationSetManager` (crash #46) already carried their
  `add esp, 8` and were verified clean.
- **Noted, not yet fixed:** the mode >= 2 completed-request path
  (`Win32CompletedRequestCtor`) still installs the raw original-VA vtable
  literals (0x01BF7EB0 / 0x01BF7EEC), which land in the heap at runtime --
  any vt[3]/vt[4] dispatch through them reads heap garbage.  The original's
  completed-request vt[3]/vt[4] are both `mov eax,1; retn` (sub_5C13E0 /
  sub_5C13F0); no live caller dispatches them yet.
- **Verification:** complete -- pass 183 (after the crash #48 fix) ran the
  full dir.manifest read chain (530 lines, one 0x20000-byte span) through to
  `RunFrontEnd` and into teardown.

## Crash #48 -- the stream copy thunk's calling convention: stdcall thunk under a cdecl table, double-cleaning 12 bytes per loop iteration (2026-12-15)
- **Symptom:** pass 148 caught a first-chance `c0000005` "attempt to execute
  non-executable address" ending `0260` on the GameThread: the step-10 tail
  device release in `InitFrontendData` (engine/gamemain_filesys.cpp) jumped to
  a heap address.  The fault endpoint was stable across passes (eip ending
  0260, eax = the LHAlloc manifest-buffer pointer) and never needed re-tracing.
- **Investigation (passes 149-182):** the readings evolved three times --
  (1) an over-released CWin32Device singleton (pass 149: the device block was
  freed and reused), (2) an esp drift with `ResolveDirManifest` leaking its
  0x884-byte frame (passes 154-176: esp measured correctly at the vt[7]
  dispatch and identically at the fault, the epilogue breakpoints never hit),
  (3) finally the truth (passes 176-182): `CBasicStreamRead`'s normal loop-exit
  `retn 0Ch` fired at exactly `ResolveDirManifest` body_esp-0x10 -- the correct
  vt[3] return-address slot -- but the slot held `0x42AFEa` instead of
  `ResolveDirManifest+0x102` (0x424702).
- **Root cause:** `F3StreamMemcpyCopy` (engine/gamemain_gui.cpp:9327, the
  `_memcpy_s` wrapper installed into `g_F3StreamCopyFns` at indices 0/2/6/7/8)
  was declared `static void *WINAPI ...` -- stdcall, ending `retn 0Ch` -- while
  the table type is cdecl (`void *(*)(void *, const void *, unsigned int)`).
  All three call sites (gamemain_gui.cpp:9437 `CBasicStreamRead`, 9508/9519
  `CBasicStreamWrite`) push three arguments and clean them themselves
  (`add esp,0Ch`), so every copy-loop iteration double-cleaned 12 bytes.  In
  `CBasicStreamRead` the source's `dest += span` had compiled to
  `add dword ptr [esp+1Ch],edi`, and with the drifted esp that instruction
  wrote the **caller's return-address slot**: the slot accumulated the whole
  26856-byte dir.manifest span, 0x424702 + 26856 = 0x42AFEa =
  `InitFrontendData+0x8ca` (the instruction after the `FileSubsysRegisterDir`
  call -- a numerical coincidence that had briefly looked like a stale slot
  value).  The `retn 0Ch` then jumped into the middle of that call region, and
  `InitFrontendData` ran its tail with the dead `ResolveDirManifest` frame as
  its stack until the step-10 device release read the manifest-buffer pointer
  as the device and jumped to the non-executable heap address.
- **Fix:** drop `WINAPI` from `F3StreamMemcpyCopy` (now plain cdecl, matching
  the table type), with a CRASH #48 FIX comment.  The same fix repairs the
  write path (`CBasicStreamWrite` has the identical caller-cleans pattern).
  A rejected alternative was rewriting the loop to a register/offset
  accumulator -- the defect was the convention mismatch, not the
  stack-resident pointer.
- **Verification:** pass 183 (cdb_cmds183.txt / cdb_session183.log) -- the
  device-release AV is gone and the game runs all the way through
  `RunFrontEnd` into `CGameEngineCleanup -> DestroyLuaModuleBody ->
  KoreFinalizeVM`, where the next fault stops it (crash #49).

## Crash #49 -- KoreTableSet's found-row write at a negative row index: KoreFindGlobalRow's -4 free-block miss indexes rows[] in front of the array and lands on intern bucket 0xFFFD (2026-12-15)
- **Symptom:** pass 183's new stop: first/second-chance `c0000005` at
  `Fable3!KoreRehashAllocNode+0x97` (`mov ecx,[ebp+4]` reading address 9,
  ebp = 5 loaded from bucket 0xFFFD of the 65536-entry bucket array), stack
  `KoreFinalizeVM+0x2e <- DestroyLuaModuleBody+0x32 <- CGameEngineCleanup+0x9e
  <- GameThread`.  Passes 185/186: the walk cursor was vC = 0xFFFD and the
  bucket word `esi+0x3FFF4` held 5; a scan of the whole array found that
  single small value among otherwise-zero/pointer buckets.
- **Ruled out:** not a convention mismatch (`KoreFinalizeVM`'s call is
  stack-balanced and return-value-driven exactly like the original sub_5DA690);
  not a missing null check (the original sub_5D6C10's re-insertion loop also
  dereferences the bucket unguarded, so a 5 would fault there too); not a stale
  cached bucket array (pass 187 watchpointed `sub[0]` and `B[0xFFFD]` at the
  `KoreFinalizeVM` entry: neither fired before the fault, the 5 was already in
  place, and B was never reallocated during the walk).  Pass 190 showed the
  intern table is created with 65536 zeroed buckets and never grows
  (`KoreRehashInterned` never fires), so B is fixed for the whole run and the
  5 is a single stray write made after the creation-time memset.
- **Root cause:** a hardware watchpoint on `B[0xFFFD]` (passes 192-194) fired
  exactly once, on the `rows[row*5+3] = vp[1]` store in `KoreTableSet`'s
  found-row tail (engine/luavm.cpp, sub_5E7400).  For an integer key
  `KoreFindGlobalRow` forwards `KoreFindFreeBlock`'s `-4` (chain-exhausted
  miss) unchanged, and `KoreTableSet` only special-cased `row == -1`, so
  `row = -4` fell through to the found-row path and indexed `rows[]` with -4:
  `rows[-4*5+3] = rows[-17]`, 68 bytes *before* the row array.  That Lua
  table's row array (t[2]) had been heap-allocated immediately after the 64K
  intern bucket array (measured rows = B + 0x40038), so `rows[-17]` ==
  `B[0xFFFD]` and the store wrote the value's size word (5) into a live intern
  bucket; the VM-finalize walk (`KoreFinalizeVM -> KoreRehashAllocNode`)
  later dereferenced that bucket as a node pointer and faulted on `[5+4]`.  The
  original shares the same -4 pass-through and the same `row == -1`-only check;
  it merely gets lucky that its `rows[-17]` lands on harmless memory.
- **Fix:** in `KoreTableSet`, change `if (row == -1)` to `if (row < 0)` so
  every negative row -- including `KoreFindFreeBlock`'s -4 -- takes the
  `KoreTableEnsureRow` insert path instead of indexing `rows[]` negatively,
  with a CRASH #49 FIX comment.  The earlier `KoreInsertInterned` stale-chain
  re-read (also labelled CRASH #49) is kept: it matches the original sub_5D6A40
  and fixes a latent growth-insert bug, but pass 188 showed it is a no-op for
  this table, which never grows.
- **Verification:** pass 195/196 -- the KoreRehashAllocNode fault is gone.
  Pass 195 ran the game from attach straight to a clean `NtTerminateProcess`
  (CRT `exit`/`doexit`/`__crtExitProcess`) with zero access-violation breaks;
  pass 196 broke on `Fable3!CGameEngineCleanup` (reached via
  `GameThread+0x36d <- _callthreadstart`, the exact teardown frame that led to
  the old AV) and then the process exited cleanly -- no `KoreRehashAllocNode`
  and no `c0000005` anywhere in the log.  The original `KoreNextGlobalByKey`
  (sub_5DDBD0, 0x5DDBE3 `cmp eax,-1; jz`) was checked and likewise only
  special-cases -1, so the enumerator needed no change.

## Crash #50 -- GamefaceSubBlockInit's fill loop ran off a reused block: stale head/count UTF-16 words drove it ~270 KB past the sub-block (2026-12-19)
- **Symptom:** first/second-chance `c0000005` write to `0f0b4000` at
  `Fable3!GamefaceSubBlockInit+0x40` (`mov dword ptr [eax],0`, eax = the first
  uncommitted page), thread "Permanent Bank Mounter", stack
  `GamefaceSubBlockInit <- GuiEngineCoreRebuild <- GuiBundleRebuild <-
  InitGuiObject <- RebuildGuiObject <- MountPermanentBanks`.  A probe break at
  the function entry measured the sub-block `s = 0x10b32210`: head `*(s+32)` =
  0x004C005F and count `*(s+40)` = 0x004C0041 (4,980,801) -- both UTF-16 string
  words; the reused `LHAlloc(600)` block had held a GUI string
  ("HAVE_CROSSDOMA_IN_LOCALEMBER...").
- **Root cause:** a transcription shape mismatch.  The original sub_1_19E8390
  dereferences `head = *(s+32)` and zero-fills `[head, head + 4*count)` with
  `count = *(s+40)`; the reconstruction used the inline address `(s+32)` itself
  as the fill base (`lea eax,[esi+20h]`).  Neither CGamefaceCtor nor
  GamefaceSubBlockInit initialises the head/count words (the two memsets cover
  only s+48..s+0x120 and s+264..s+0x238) and LHAlloc does not zero, so the
  stale count of ~5 million ran the loop about 67.5k dwords (~270 KB) past the
  block into the first uncommitted page.  The original reloads head/count from
  [esi+20h]/[esi+28h] each iteration and its single caller (0x19faadc,
  CGamefaceCtor) only ever reaches the loop at construction with an empty array.
- **Fix:** zero the sub-block header words (s+32 head, s+36 capacity, s+40
  count) before the fill loop and use the faithful load
  `DWORD **head = (DWORD **)(*(DWORD *)(s + 32));` with `count = *(int *)(s +
  40)` (the earlier `*(DWORD **)(s + 32)` form is error C2440 'DWORD *' to
  'DWORD **').
- **Verification:** the verification pass no longer stops in
  GamefaceSubBlockInit; the next stop was crash #51 (SharedSlotAppendSlot).

## Crash #51 -- SharedSlotAppendSlot read the -1-filled path-key slot as an F3SharedBuffer*: &refcount = 0xFFFFFFFF + 0xC = 0xB (2026-12-19)
- **Symptom:** `c0000005` write to `0000000b` at `KERNEL32!InterlockedIncrement+0xb`
  (`lock xadd dword ptr [ecx],eax` with ecx = 0xB), thread "Permanent Bank
  Mounter", stack `InterlockedIncrement <- SharedSlotAppendSlot <-
  SlotElementLazyCreate <- CGuiUiPanelsRefresh <- CGuiActivate <-
  RebuildGuiObject <- MountPermanentBanks`.
- **Root cause:** SharedSlotAppendSlot (engine/gamemain_package.cpp:1449,
  original sub_1A01940) treats any non-null `*src` as an F3SharedBuffer* whose
  refcount lives at +0xC, and does `InterlockedIncrement(&b->refcount)`.  The
  path-key slot `g_unk_1DCA540` was declared `static int = (int)-1`, so
  `&b->refcount = 0xFFFFFFFF + 0xC = 0xB`.  The -1 is only the original's
  pre-ctor `.data` fill: the original's CRT static initializers sub_1A5D190
  (`SetSharedSlot(&0x1DBE2C4, "Data\Art\GUI\Gameface\")`) and sub_1A63ED0
  (`SetSharedSlot(&0x1DCA540, "HUD.bgf")`) overwrite the slots at startup, and
  neither was implemented in the reconstruction.
- **Fix:** redeclare `g_unk_1DCA540` as `static F3SharedBuffer *g_unk_1DCA540
  = 0;` and implement both missing static initializers in
  engine/gamemain_gui.cpp -- GamefacePathPrefixSlotInit (sub_1A5D190) assigning
  "Data\Art\GUI\Gameface\" to g_dword_1DBE2C4 and HudBgfKeySlotInit
  (sub_1A63ED0) assigning "HUD.bgf" to g_unk_1DCA540 -- each with its atexit
  ReleaseSharedSlot thunk, mirroring the existing VideoQueryBoxKeySlotInit /
  PauseLiteKeySlotInit pattern.
- **Verification:** the verification pass no longer stops in
  SharedSlotAppendSlot; it advances along the same CGuiActivate ->
  CGuiUiPanelsRefresh -> SlotElementLazyCreate path into CLegacyFileOpen ->
  Win32FileSystemReportOpenFailure -> XApiErrorReport.

## Crash #52 -- MiniGameBarButtonStringSet's sub_D30110 table argument double-dereffed ([[CGUI+8]+0x2C] = 0xA), and sub_D30110's MenuIndexTest branch read +0x28 instead of +0xA0 (2026-12-19)
- **Symptom:** `c0000005` read at `Fable3!MiniGameBarButtonStringSet+0x17`
  (`mov edi,dword ptr [ebx+4]` with ebx = 0xA), thread "Permanent Bank
  Mounter", stack `MiniGameBarButtonStringSet <- ManagerTickB_0 <-
  CGuiUiPanelsRefresh <- CGuiActivate <- RebuildGuiObject <-
  MountPermanentBanks`.  A probe measured eax = CGUI = 0e7cdc98, ecx = S =
  [CGUI+8] = 0e7cce10 (valid) and ebx = V = [S+0x2C] = 0xA.
- **Root cause:** two transcription errors.  (a) The sub_D30110 table argument
  was written `*(DWORD *)(*(DWORD *)(GetCGuiThisObject() + 8) + 0x2C)` -- a
  double deref that loads the +0x2C word of whatever [CGUI+8] points at (0xA
  here) -- where the original (`add eax,8` / `mov eax,[eax+2Ch]`) does the
  single load [CGUI+8+0x2C] == [CGUI+0x34]; the reconstruction's own
  sub_10152C0 already had this right (`*(DWORD *)(cgui + 8 + 0x2C)`), and a
  probe confirmed [CGUI+0x34] = 0x107b3428 (a valid table) vs [S+0x2C] = 0xA.
  (b) sub_D30110's MenuIndexTest != 0 branch read `[thisObj + 40]` (byte offset
  0x28) instead of the original's `mov esi,[esi+0A0h]` (0xA0 == 40*4 -- a
  byte/dword-index slip).
- **Fix:** V = `*(DWORD *)(GetCGuiThisObject() + 8 + 0x2C)`, and sub_D30110
  reads `*(DWORD *)(thisObj + 0xA0)` in the MenuIndexTest != 0 branch.
- **Verification:** the verification pass no longer stops in
  MiniGameBarButtonStringSet; the game advances -- the remaining intermittent
  stops are the XApiErrorReport name-map heap critical error and a CBasicStream
  vtable call (crashes #53+).

## Crash #53 -- GuiSubObjectHolderLatch's five vtable dispatches used single-`*` casts, jumping to the vtable SLOT ADDRESS (2026-12-19)
- **Symptom:** `c0000005` "Attempt to execute non-executable address" with eip =
  g_CBasicStreamVtable + 0x24 (a .data vtable slot), thread "Permanent Bank
  Mounter", via GuiSubObjectHolderLatch.
- **Root cause:** all five vtable dispatches in GuiSubObjectHolderLatch
  (engine/gamemain_gui.cpp, original sub_1_D2F880) were written with single-`*`
  casts (`(*(int (__thiscall *)(int))(*(int *)holder + 0x34))(holder)`), which
  compile to a call of the vtable slot ADDRESS (vtable + off) rather than the
  function pointer the slot holds.  The original's IDA output uses double-`*`
  casts (`int (__thiscall **)(...)`) so `*(cast)(vt + off)` reads the slot value.
  The vt[1] / vt[3] dispatches additionally dereferenced the element's vtable
  pointer one level too far (`*(int *)vt + 4` instead of `vt + 4`).
- **Fix:** cast all five dispatches to `int (__thiscall **)(...)` and index the
  element's vtable directly (`vt + 4` / `vt + 0xC`).
- **Verification:** the execute-AV is gone; the game advances to the unmapped
  0x1AF5B9C vtable-tag fault (crash #54).

## Crash #54 -- holder->vt[13] read past the one-slot g_CGamefaceVtable, and the gameface timer's vtable was a NULL tag (2026-12-19)
- **Symptom:** `c0000005` reading/executing the unmapped 0x1AF5B9C tag
  (CAddRelQueryImp<IFileStream,...>'s vftable) -- `mov eax,[edx+10h]` with edx =
  0x1AF5B9C, or eip = 0 -- via GuiSubObjectHolderLatch's holder vt[13] dispatch.
- **Root cause:** the holder at [CGUI+0x10] is a CGameface.  The reconstruction's
  g_CGamefaceVtable was a one-slot array (`{ CGamefaceRelease }`), so holder->vt[13]
  (offset 0x34) read 52 bytes past the array into adjacent .data.  Separately,
  CGamefaceCtor seeded the timer sub-object with `g_off_3_1BE064C`, declared
  `static void * = 0` -- a NULL timer vtable.
- **Fix:** added GamefaceTimerSubObject (CGameface vt[13], original 0x19FA8B0,
  returns this+8) and GamefaceTimerElapsed (timer vt[4], a QPC-based elapsed
  getter via F3Div128By64).  Expanded g_CGamefaceVtable to 16 slots with vt[13] =
  GamefaceTimerSubObject; added g_GamefaceTimerVtable[6] (vt[1] =
  GamefaceTimerStart, vt[4] = GamefaceTimerElapsed); CGamefaceCtor now stores
  g_GamefaceTimerVtable into the timer.
- **Verification:** the build succeeds and the 0x1AF5B9C fault is gone (advances
  to the cdecl/thiscall fault, crash #55).

## Crash #55 -- GamefaceTimerSubObject / GamefaceTimerElapsed declared cdecl but dispatched thiscall (2026-12-19)
- **Symptom:** `c0000005` at ManagerTickB_0+0x1b5 (`mov eax,[edx+10h]`, edx =
  [cur] = 0); cur was not holder+8.
- **Root cause:** GamefaceTimerSubObject and GamefaceTimerElapsed compiled as
  cdecl (`mov eax,[esp+4]`, reading the caller's stack word), but
  GuiSubObjectHolderLatch dispatches with thiscall casts (`mov ecx,holder; call
  eax`), passing the object in ECX.  So GamefaceTimerSubObject returned garbage
  from the stack instead of holder+8, and that object's vtable word was 0.
- **Fix:** declared both `__fastcall` (object in ECX), matching the thiscall
  dispatch (the WriteXmlStreamAdvance precedent).  GamefaceTimerStart was left
  cdecl (called directly; g_GamefaceTimerVtable[1] is never dispatched).
- **Verification:** the crash moves from +0x1b5 (cur->vt[4]) to +0x1ba (elem = 0)
  -- crash #56.

## Crash #56 -- panel[0] element is NULL (HUD.bgf asset absent) and GuiSubObjectHolderLatch read its vtable unguarded (2026-12-19)
- **Symptom:** `c0000005` read at 0 at ManagerTickB_0+0x1ba (`mov esi,[ebp]`, ebp
  = elem = 0), via the inlined GuiSubObjectHolderLatch.
- **Root cause:** elem is the panel's +0 element (ManagerTickB_0's a2 =
  *(int*)o).  SlotElementLazyCreate only fills it via the holder's vt[7] (the
  CGameface presentation loader) when the panel's "Data\Art\GUI\Gameface\HUD.bgf"
  path resolves.  That file is absent from this build's data set (no Gameface
  directory under data/Art/gui), CLegacyFileOpen's Win32FileSystemOpen CreateFileW
  fails, the file slot stays 0 and the element is never created, so a2 = 0.  The
  original reads *a2 unguarded (a full install always has HUD.bgf).
- **Fix:** guarded the element publish (elem vt[1], vt[3] and the returned
  back-pointer's vt[4]) in `if (elem != 0)` while still setting the +0xCC holder
  latch (element-independent, consumed by GuiSubObjectTick).  The sibling caller
  MenuIndexSelectElement already gates on `elem != 0`.  A deliberate
  reconstruction-side deviation forced by the missing asset.
- **Verification:** the game advances past the elem=0 AV (to
  CGuiUiPanelTargetPublishPair -- crash #57).

## Crash #57 -- four CGuiUiPanelsRefresh consumers wrote [obj+X] on null panel sub-fields left by the GuiPauseSubBlockCtor stub (2026-12-19)
- **Symptom:** `c0000005` write at CGuiUiPanelTargetPublishPair+0x28 (`mov dword
  ptr [esi+14h],eax`, esi = 0), via CGuiUiPanelsRefresh.
- **Root cause:** the panel (+0x1C pause sub-block) sub-object fields are built by
  GuiManagerBundleRebuild through GuiPauseSubBlockCtor -- still a [remaining stub]
  (`memset(obj, 0, 148)`).  So every sub-field is null and the implemented
  consumers write [obj+X] unguarded (the original's 2181-byte ctor fills each).
  A cdb probe confirmed esi = 0 (obj = [panel+0x40] = 0).
- **Fix:** guarded the four implemented consumers (CGuiUiPanelTargetPublishPair,
  CGuiUiPanelOpacityPublishPair, CGuiUiPanelSlotPublishQuad, CGuiUiPanelPauseDebugBind)
  with `if (obj == 0) return 0;` -- matching GuiPauseSubBlockRelease's per-member
  guards and MenuIndexSelectElement's elem gate.  The full GuiPauseSubBlockCtor
  remains a separate decompile target.
- **Verification:** the game advances past CGuiUiPanelTargetPublishPair (to the
  owner-resolve -- crash #58).

## Crash #58 -- CGuiUiPanelsRefresh's owner vt[27] dispatch double-dereferenced the vtable and read [0] for the null panel element (2026-12-19)
- **Symptom:** `c0000005` read at 0 at CGuiUiPanelsRefresh+0x53 (`mov ecx,[ebp]`,
  ebp = owner = 0), after the consumer chain.
- **Root cause:** two defects on the owner vt[27] dispatch
  (`*(int (__thiscall **)(int, int))(*(DWORD *)(*(DWORD *)owner) + 0x6C)`).  (1)
  The extra `*(DWORD *)` dereferenced the vtable one level too far, calling
  `[vtable[0] + 0x6C]` instead of the original's `[vtable + 0x6C]` = vt[27] (the
  single/double-* family from crash #53).  (2) owner is the panel's +0 element
  (panel[0]), 0 here because HUD.bgf is absent (crash #56's root cause), so
  `*(DWORD *)owner` faulted reading [0].
- **Fix:** guarded the dispatch with `if (owner != 0)` and removed the extra
  dereference (`*(DWORD *)owner + 0x6C`).
- **Verification:** the game advances past CGuiUiPanelsRefresh (to
  GuiSetDisplayMode -- crash #59).

## Crash #59 -- GuiSetDisplayMode's first-object UIContract vt[6] dispatch read [0] for the null panel element (2026-12-19)
- **Symptom:** `c0000005` read at 0 at GuiSetDisplayMode+0xbf (`mov edx,[esi]`,
  esi = first = 0), via CGuiActivate -> CGuiUiPanelsReset -> GuiSetDisplayMode.
- **Root cause:** first = *obj = [panel] = panel[0] = 0 (HUD.bgf absent -- crash
  #56's root cause).  The original reads `v5 = **this` (the first object's
  vtable) unguarded -- a full install always has HUD.bgf -- but the
  reconstruction's panel[0] is 0, so the vt[6] contract send faulted reading [0].
  The +0x44 paired-object block was already guarded (`if (second != 0)`).
- **Fix:** guarded the first object's UIContract block (sub_10152C0 +
  SimValueResolvePath + the vt[6] send) with `if (first != 0)`, mirroring the
  `second` guard.
- **Verification:** the game advances past the first vt[6] dispatch (to the
  pause-debug vector guard -- crash #60).

## Crash #60 -- GuiSetDisplayMode's pause-debug vector guard read [vec+0x2C] on the null panel +0x24 sub-object (2026-12-19)
- **Symptom:** `c0000005` read at 0x2C at GuiSetDisplayMode+0x13a (`mov eax,[edx+
  2Ch]`, edx = vec = 0), in the `a2 != 0` branch.
- **Root cause:** vec is the panel's +0x24 sub-object (word 9), which
  GuiManagerBundleRebuild builds through GuiPauseSubBlockCtor -- still a
  [remaining stub] (memset) -- so it is null here and `*(int *)(vec + 0x2C)`
  faulted reading [0x2C].  The original fills word 9 in its real ctor.
- **Fix:** guarded the vector capacity check (count + F3InvalidParam +
  CounterCollectionExpandReset) with `if (vec != 0)`, the same panel sub-field
  guard as crash #57.
- **Verification:** GuiSetDisplayMode completes and the game advances into the
  teardown path (CGameEngineDestroy -> CGuiRelease -> CGuiTeardown -- crash #61).

## Crash #61 -- the g_guiCallbackMapCritSec critical section was zero-filled, so EnterCriticalSection dereferenced a null DebugInfo (2026-12-19)
- **Symptom:** `c0000005` inside ntdll's EnterCriticalSection (`inc dword ptr
  [eax+14h]` with eax = 0) reached from CGuiTeardown+0x2b -> GuiCallbackMapRemove.
- **Root cause:** g_guiCallbackMapCritSec (engine/gamemain_gui.cpp:26011) is a
  plain `static CRITICAL_SECTION` (zero-filled).  The original's .data keeps the
  equivalent section 0xFFFFFFFF-filled (a pre-ctor sentinel), and ntdll's
  EnterCriticalSection reads its first word and -- finding -1 -- takes the "not
  yet initialised" fast path, so the section is effectively never locked.  The
  reconstruction's zero-filled word returned 0 and the following
  `inc dword ptr [0+0x14]` faulted.
- **Fix:** added a startup static-initializer struct (F3GuiCallbackMapCritSecInit)
  that `memset`s the section to 0xFF, mirroring the original's .data -- the same
  static-initializer shape the slot globals use.
- **Verification:** CGuiTeardown / EnterCriticalSection no longer faults; the game
  advances into the +0xC8 manager-player release (crash #62).

## Crash #62 -- GuiCallbackMapRemove's key-release called the CSoundPlayer vtable word instead of its slot 0, which is null (2026-12-19)
- **Symptom:** `c0000005` execute at eip = 0 (`call eax` with eax = 0) from
  CGuiTeardown+0x49 -> GuiCallbackMapRemove's erase branch.
- **Root cause:** on a key match (node[2] == a2) the original calls `(**a2)(1)` --
  the player's vftable slot 0 (the releasing destructor over
  &NSound::CSoundPlayer::vftable).  The reconstruction's erase branch used a
  single-`*` cast (`((F3StdCallRelease)*(int *)a2)(1)`), calling the vtable WORD
  itself, and CSoundPlayerCtor leaves that word null ("0 until NSound lands"), so
  this jumped to 0.  (RegisterManagerPlayer -- called from InitGuiObject -- populates
  the manager list, so the container is not empty and the erase branch runs.)
- **Fix:** read the slot through the vtable (`int *a2vt = *(int **)a2;` then
  `((F3StdCallRelease)a2vt[0])(1)`) and guard the null-vtable case the way the
  audio-stub releases in CSoundPlayerCtor are no-ops.
- **Verification:** the erase branch no longer jumps to 0; the game advances past
  CGuiTeardown's +0xC8 release into the next teardown step (the following stop is
  an ntdll-internal frame, RtlGetSystemTimeAndBias+0x1539).

## Crash #63 -- GuiPendingQueueBlockRelease read the container pair 0x18 past the block base (2026-12-20)
- **Symptom:** `Critical error detected c0000374` (heap corruption) inside
  `RtlFreeHeap` from `free`, on the GameThread, at
  `CGuiSubObjectTeardown+0x114` -- the `LHFree` of the +0x48 pending-queue
  block's container word (pass 63, cdb_session63.log).
- **Stack:**
  ```
  ntdll!RtlFreeHeap+0xca
  Fable3!free+0x6e
  Fable3!CGuiSubObjectTeardown+0x114
  Fable3!CGuiTeardown+0x197
  Fable3!CGuiRelease+0xc
  Fable3!CGameEngineDestroy+0x1cb
  Fable3!GameThread+0x3a4
  ```
- **Root cause:** the bank / hub / element container clears all take a
  `lea`-computed base (`lea edi,[ebp+0A4h]`, `lea esi,[edi+28h]`,
  `lea edi,[esi+0B8h]`) and read `{head, sentinel}` through it.  The
  pending-queue original does **not**: 0xD7A50D stages `mov ecx,esi` -- the
  block *is* the container -- so the head word is `[obj]`, the sentinel pair
  is `obj+0x18` / `obj+0x1C`, and the tail frees `*(obj+0x18)` (the 48-byte
  node `GuiPendingQueueHeadCtor` installed) and then `*(obj)`.  The
  reconstruction introduced `char *c = obj + 0x18` and read the pair through
  `c + 0x18` = `obj + 0x30`, a word `GuiPendingQueueBlockCtor` never writes
  (`LHAlloc` does not zero), so `LHFree` was handed uninitialised heap
  leftovers -- and the real node at `+0x18` leaked while `+0x30` / `+0x34`
  were cleared instead of `+0x18` / `+0x1C`.
- **Fix:** `engine/gamemain_gui.cpp`, `GuiPendingQueueBlockRelease` -- drop
  the `c` indirection: `GuiSlotTreeClear(obj, 0, *obj, *(*(obj+0x18)), *obj,
  *(obj+0x18))`, then `LHFree(*(obj+0x18))`, clear `obj+0x18` / `obj+0x1C`,
  `LHFree(*obj)` (a3 = `*node`, a5 = `node`, per 0xD7A4FA-0xD7A50F).
- **Same audit, second defect in the same function:** the +0x68 / +0x28
  inner-slot steps called `GuiInnerSlotRelease(p + 4)` where the original
  stages `lea ecx,[edi+10h]` (0x6B6681 / 0x6B6850) -- and
  `GuiManagerBundleRebuild`'s own rebuild-time copy of the same step already
  used `+0x10`.  Both now pass `p + 0x10`, and the two steps restore the
  original's `mov [esi+68h],ebx` / `mov [esi+28h],ebx` slot clears.
- **Verification:** pass 67 -- the `c0000374` break at
  `CGuiSubObjectTeardown+0x114` is gone; the teardown now runs past the +0x48
  step (the remaining `c0000374` reports move to the name-map free path, see
  the passes 66-72 notes).

## Crash #64 -- the +0x18 root-slot step passed the owner-box word, not the embedded container (2026-12-20)
- **Symptom:** `c0000005` *writing* to `00000001`-area inside
  `free` on the GameThread, at `CGuiSubObjectTeardown+0x281` (pass 68:
  `free+0x6e <- CGuiSubObjectTeardown+0x281 <- CGuiTeardown+0x197`), faulting
  on `cmp byte ptr [edi+7],5` with `edi = 0x800026f8` -- a text-block address,
  not a heap block.
- **Root cause:** 0x6B68A0 / 0x6B68B3 stage `lea ebp,[edi+28h]` /
  `lea ebp,[edi+10h]` and pass those **addresses** thiscall to
  `GuiRootSlotTextRelease` (sub_1_489540), which walks the holder's own
  `+0xC` / `+0x10` / `+0x14` words; only the follow-up `LHFree` takes the
  *word* at `+0x28` / `+0x10` (the 4-byte owner box
  `GuiRootSlotBlockCtor` allocated there, whose contents point back into the
  block).  The reconstruction passed the word to both, so the holder read the
  box pointer's target as its own `+0xC` buffer word and freed that.
- **Fix:** `engine/gamemain_gui.cpp`, `CGuiSubObjectTeardown` --
  `GuiRootSlotTextRelease((char *)p + 0x28)` /
  `GuiRootSlotTextRelease((char *)p + 0x10)`, keeping the two
  `LHFree(*(p + 0x28))` / `LHFree(*(p + 0x10))` box frees as they were.
- **Verification:** pass 70 -- the `free` AV at `CGuiSubObjectTeardown+0x281`
  is gone; the teardown advances to the four vtable-slot-0 releases at the
  foot of the function (crash #65).

## Crash #65 -- GuiVtableSlotRelease dispatched the cdecl vt[0] releases through a `__thiscall` cast (2026-12-20)
- **Symptom:** `c0000005` *writing* to address 1 at
  `Fable3!CGuiInputBlockRelease+0xa` (`mov dword ptr [esi],offset
  g_NUICGUIInputVtable` with `esi = 1`), reached from
  `CGuiSubObjectTeardown+0x365` (pass 70, cdb_session70.log).
- **Stack:**
  ```
  Fable3!CGuiInputBlockRelease+0xa
  Fable3!CGuiSubObjectTeardown+0x365
  Fable3!CGuiTeardown+0x197
  Fable3!CGuiRelease+0xc
  Fable3!CGameEngineDestroy+0x1cb
  Fable3!GameThread+0x3a4
  ```
- **Root cause:** the crash-#27 convention -- MSVC 2008 rejects `__thiscall`
  on free-function *definitions*, so every vtable-slot-0 body in this project
  (`CGuiInputBlockRelease`, `CF2RenderEngineRelease`, `CF2InputEngineRelease`,
  `CGamefaceRelease`) is a plain cdecl `(obj, freeIt)` free function and the
  dispatch sites cast to cdecl.  `GuiVtableSlotRelease` (and the two inline
  copies in `CGuiShutdown`) still used
  `void (__thiscall *)(void *, int)`, so the object was staged in `ECX` and
  the free flag was the only pushed argument; the callee then read its `obj`
  parameter from `[esp+4]` -- **the flag `1`** -- and wrote its vtable store
  through it (and left the argument uncleaned, which is also why the frames
  stopped unwinding in `k`).  Confirmed in the disassembly: the call site is
  `mov edx,[ecx] / mov eax,[edx] / push 1 / call eax` while the callee opens
  with `test byte ptr [esp+8],1` + `mov esi,[esp+8]`.
- **Fix:** `engine/gamemain_gui.cpp` -- `GuiVtableSlotRelease`, and the +0x10
  and +0x08 dispatch steps inside `CGuiShutdown`, now cast to
  `void (__cdecl *)(void *, int)` and pass the object as the first argument.
- **Verification:** pass 73 -- the AV is gone and the teardown frames unwind
  cleanly (`k` prints a full chain through `CGamefaceRelease`); the run
  advances to the next of the four vt[0] releases (crash #66).

## Crash #66 -- CSceneManagerCreate built the "SceneList" array over the vtable (2026-12-20)
- **Symptom:** `c0000005` *reading* `0x6e656353` at
  `Fable3!CGamefaceRelease+0x17` (`mov edx,dword ptr [ecx]`, `ecx =
  0x6e656353` = the ASCII "Scen"), from `CGuiSubObjectTeardown+0x37c`
  (pass 73, cdb_session73.log).
- **Stack:**
  ```
  Fable3!CGamefaceRelease+0x17        <- CGamefaceDtor's scene-manager vt[0]
  Fable3!CGuiSubObjectTeardown+0x37c
  Fable3!CGuiTeardown+0x197
  Fable3!CGuiRelease+0xc
  Fable3!CGameEngineDestroy+0x1cb
  Fable3!GameThread+0x3a4
  ```
- **Root cause:** the CSceneManager's embedded `CArray` starts at **+0x04**:
  0x19F2903 is `lea eax,[esi+4]` before the 0x19F290F `F3NamedArrayInit_1`
  call, with the vtable stored at `[esi]` at 0x19F2909 -- exactly the +4 skew
  `CGamefaceCtor` uses for its own array (0x19FAB27 `lea ebp,[edi+214h]` /
  0x19FAB2E `lea eax,[ebp+4]`, i.e. +0x218, already correct here).
  `F3NamedArrayInit` writes a 32-byte name at +0 of the array, so passing the
  object itself wrote "SceneList" over the vtable word and shifted the array
  by four; `CGamefaceDtor` then read the scene manager's vt[0] out of the
  name text.
- **Fix:** `engine/gamemain_gui.cpp`, `CSceneManagerCreate` --
  `F3NamedArrayInit((char *)obj + 4, 0.0f, "SceneList")`.
- **Verification:** pass 74 -- the `CGamefaceRelease+0x17` "Scen" read is gone
  and the whole four-release tail of `CGuiSubObjectTeardown` completes; the run
  stops later, at the intermittent `c0000374` (see the open section below).
  Pass 78 then showed the engine destroy running on past the GUI teardown into
  `DestroyBankContainer`, and pass 76 ran the process all the way to `exit`.

## Open after pass 78 -- the intermittent `c0000374`, and how far the run now gets

The four fixes above (#63 - #66) removed every *deterministic* stop of the
`CGuiSubObjectTeardown` chain.  What is left is the `Critical error detected
c0000374` heap complaint, which no longer has a stable detection site -- it
surfaces at whichever `free` first walks the damaged region, and the site moves
between runs:

| pass | detection site |
| ---- | -------------- |
| 63   | `CGuiSubObjectTeardown+0x114` (the +0x48 pending-queue free -- fixed by #63) |
| 66 / 67 / 72 / 74 / 77 / 79 | `NameMapFreeSubtree` <- `NameMapEraseRange` <- `XApiErrorReport` (the throw-away status-name tree) |
| 76   | no break at all -- the game ran to `exit` / `NtTerminateProcess` |
| 78   | `DestroyBankContainer+0x8b` <- `ReleaseBankObject` <- `CGameEngineDestroy+0x29f` |

Pass 78 is the furthest the process has ever got: the whole GUI teardown
(`CGuiRelease` / `CGuiTeardown` / all four vt[0] releases) now completes and
the engine destroy runs on into the bank-container release.

**Status:** open.  Next-step notes for whoever picks this up:

- Full page heap would pin the corrupting write down, but `gflags` needs
  elevation here (`gflags /p /enable Fable3.exe /full` -> "Access is denied",
  `_gflags.log`), so the HKLM Image-File-Execution-Options key is never written.
  Either run the loop elevated once, or set
  `HKLM\...\Image File Execution Options\Fable3.exe\GlobalFlag = 0x02020000`
  by hand.
- The break is timing-sensitive (pass 76's 13k-stop breakpoint trace changed the
  worker-thread interleaving enough to miss it), so treat a clean pass as
  "not reproduced", not "fixed".
- The pass-75 dump of the block at the complaint (`edi = 0x0FBF4FC0`) showed
  the payload text "ERRO..." -- i.e. the free being complained about was a wide
  string buffer, which points the investigation at the shared-slot / F3WString
  buffer family (`SpeechBankWideResize` / `FormatSharedSlotWide` /
  `SharedBufferAssignWideCopy`) rather than at the tree links.

## Crash #67 -- CLuaManagerImplCtor zeroed the +0xD8/+0xDC/+0xE0 words one slot high, so CLuaManagerImplDtor freed an uninitialised +0xD8 (the "ER.." text pointer) (2026-12-20)
- **Symptom:** `Critical error detected c0000374` (heap corruption) raised from
  inside `RtlFreeHeap`, breaking at `ntdll!RtlIsZeroMemory+0x98` (`int 3`), on
  the game thread during engine cleanup (passes 82 / 84 / 85,
  cdb_session82.log / cdb_session84.log / cdb_session85.log).
- **Stack:**
  ```
  ntdll!RtlFreeHeap+0xca
  Fable3!free+0x6e
  Fable3!CLuaManagerImplDtor+0xabe      <- LHFree(this8[54])   (+0xD8)
  Fable3!CLuaManagerDeletingDtor+0x11
  Fable3!CGameEngineCleanup+0x58
  Fable3!GameThread+0x36d
  ```
- **Evidence:** pass 85 attached with a symbol/disasm script.  `lm vm Fable3`
  put the module at `0x00970000`, so `CLuaManagerImplDtor+0xabe` = `0x009DDC8E`,
  the instruction after `call dword ptr [g_heapTable+0x10]` at `0x009DDC88`
  whose argument was loaded at `0x009DDC77` from `[edi+0D8h]` -- i.e. the
  `if (this8[54]) LHFree(this8[54])` free.  `dd @ebp` at the break showed
  free's own frame: **the pointer being freed was `0x00520045`**, not 4-byte
  aligned and reading as the UTF-16 pair `"ER"` (`45 00 52 00`) -- the same
  "ERRO..." payload the open section below had already suspected.
- **Root cause:** `CLuaManagerImplCtor` (`engine/luavm.cpp`) built the
  owner-wrapper cluster at +0xCC and then zeroed the *wrong three words*:
  ```c
  this8[51] = (DWORD)OwnerSlotWrapper((DWORD *)((char *)obj + 0xCC));
  this8[55] = 0; this8[56] = 0; this8[57] = 0;   // +0xDC / +0xE0 / +0xE4
  ```
  The original (`sub_6F7F60`, IDA `orig/Fable3.exe.i64`) stores the wrapper at
  `[esi+0CCh]` (0x6F80D3 `mov [edi],eax`) and then zeroes the three words
  *after* it: 0x6F80E1 / 0x6F80E4 / 0x6F80E7
  `mov [edi+0Ch|10h|14h],ebx` with `edi = esi+0CCh` = **+0D8h / +0DCh / +0E0h**.
  So +0D8h was never initialised, and the destructor's faithful
  `if (this8[54]) LHFree(this8[54])` (original 0x6F7E12-0x6F7E25) freed
  whatever `LHAlloc(708)` had left in that word.  Same one-word-high mistake as
  the two earlier wrapper fixes in the destructor (`this8[85]`->`this8[133]`,
  `this8[58]`->`this8[57]`), which is why c0000374 kept reappearing at
  different `free` sites.
- **Fix:** `engine/luavm.cpp`, `CLuaManagerImplCtor` --
  `this8[54] = 0; this8[55] = 0; this8[56] = 0;` (+0xD8/+0xDC/+0xE0).
  Dropping the `this8[57]` (+0xE4) zero is safe: `HandleMapEmptyInit(obj+0xE4,
  0x1C)` on the next line writes `d[0]` (the head node) itself, exactly as the
  original's `sub_708370` call at 0x6F80EA does.
- **Verification:** pass 86 -- the run reaches `exit` / `NtTerminateProcess`
  with **no c0000374 and no exception record at all** (cdb_session86.log); the
  `CLuaManagerImplDtor+0xabe` free is gone.  Two instrumented runs before the
  fix (82, 84) both broke at that exact free.
- **Toolchain note (kept for the next hunt):** page heap is *not* reachable from
  this loop -- `gflags` needs elevation (not elevated here), `heapapi.h` is
  absent from SDK v7.1's Include, and the build is `/MT /DNDEBUG` so there is no
  debug CRT for `_CrtSetDbgFlag(_CRTDBG_CHECK_ALWAYS_DF)`.  `main.cpp` therefore
  carries a debug-only `EnablePageHeapIfRequested()` (env `F3_PAGEHEAP`) that
  calls `HeapSetInformation(GetProcessHeap(), HeapDebuggingInfo, ...)`; it
  reports its own success through `OutputDebugStringA` so a future run can tell
  whether page heap actually took.

## Open after pass 105 -- the `c0000374` finally has instrumentation, and the damage is not in any block (2026-12-20)
The `F3_PAGEHEAP` hunt from crash #67's toolchain note is now wired up properly,
and it changed what the `c0000374` *is*.

**What was wrong with the old page-heap attempt.**  `EnablePageHeapIfRequested`
called `HeapSetInformation(GetProcessHeap(), HeapDebuggingInfo, ...)` -- but the
game heap is **not** the process heap: `LHAlloc` goes through `g_heapTable`,
whose two slots are `malloc` / `free` (common/common.cpp), i.e. the CRT heap.
Page heap was therefore enabled on a heap no game allocation ever came from,
which is why it never moved a single break.

**What the loop added (all gated behind `F3_PAGEHEAP`, so a normal run is
untouched):**

- `F3GameHeapUsePageHeap()` (common/common.cpp, declared in common.h, called
  from `EnablePageHeapIfRequested` in main.cpp): creates a dedicated heap,
  enables page heap on it and re-points `g_heapTable.alloc` / `.free` at it.
  `Flags` **must be 1** (`PAGE_HEAP_NO_USER_FAST_FAIL`): `Flags = 0` is refused
  with `ERROR_INVALID_PARAMETER` on both `GetProcessHeap()` and a fresh
  `HeapCreate()` heap -- measured with a standalone VS2008 probe
  (`%TEMP%\phtest\t.c`), not guessed.  The free slot stays tolerant so the
  plain-`malloc` blocks (XLip, the file loaders) still release through the CRT.
- A checked wrapper around every block: `raw+0` magic, `raw+4` size,
  `raw+8/12` a snapshot of the heap's own 8-byte entry header, the user pointer
  at `raw+16`, and a trailer magic at `raw+16+size`.  On free it reports
  `OVERRUN` / `DOUBLE FREE` / `BAD HEADER` / `HEADER CLOBBERED` /
  `HEAPVALIDATE-FAIL`, and walks the **whole** heap with `HeapValidate` every
  8192nd free.  (`HeapValidate` takes the `HeapAlloc` block base -- passing the
  wrapped user pointer fails for every block; that cost one pass.)

**What the instrumented runs then measured:**

| pass | result |
| ---- | ------ |
| 90 (plain) | the `c0000374` reproduced at `NameMapFreeSubtree+0x4e` <- `NameMapEraseRange` <- `XApiErrorReport` (the throw-away status-name tree), on the "Permanent Bank Mounter" thread -- the same open site as passes 66/67/72/74/77/79 |
| 92 (13 244-stop trace) | the name-map free walk is **exact**: the status-name table has **1204** entries and 1204 x 11 = **13 244** node frees were traced -- no double free, no missing node, every node's `len`/`cap` consistent |
| 98 / 101 / 102 | with the checked heap the game runs all the way to `exit()` / CRT `doexit`, and the `c0000374` now surfaces at the **last teardown free** (`SharedBufferFree` of the `HUD.bgf` path-key slot, from `HudBgfKeySlotAtExit` <- `doexit`).  **Every** in-block check passes for it and for every block before it: no overrun, no double free, no clobbered header, and `HeapValidate` (per block and whole-heap) clean -- yet `RtlFreeHeap` still calls the heap corrupt |
| 103 | 18 `ENTRY HEADER CHANGED` reports, all in the *second* word of the entry header (`0800EFBC` -> `0800EFB6` and friends) -- that word is heap-maintained, so the check is noisy by construction and needs refining before it can be trusted |
| 104 / 105 | 14 533 traced `NameMapTreeCopyNode` calls, every source node valid -- no fault |

**Conclusion:** the corruption is no longer in any *block* the engine owns -- it
is in the heap's own entry metadata (or in a write through a pointer to an
already-freed block, which no in-block check can see).  Page heap with
`PAGE_HEAP_NO_USER_FAST_FAIL` cannot catch that either: its guard page sits
after the page-rounded size, so a few bytes past a 48-byte node fault on
nothing.  The next lever is a use-after-free detector (poison freed blocks and
re-check them, or decommit them), not more block-level checks.

**Status:** open.  Pass 106 (plain, default configuration, no `F3_PAGEHEAP`)
reproduced it again at a **new** site -- `free` <- `CGuiSubObjectTeardown+0x62`
<- `CGuiTeardown` <- `CGuiRelease` <- `CGameEngineDestroy+0x1cb` <-
`GameThread` (`cdb_session106.log`) -- i.e. the same moving-detection-site
behaviour the table above has recorded since pass 63, now on the late teardown
path rather than in the front end.

> Log-numbering note: today's passes reused `cdb_session93.log` ..
> `cdb_session106.log`, which earlier passes had already used, so those files
> now hold today's runs and the older references (e.g. crash #28's "pass 93")
> point at overwritten logs.

## Crash #68 -- `NameMapTreeCopyNode` dereferenced a source child pointer of `1` (intermittent) (2026-12-20)
- **Symptom:** `Access violation c0000005` reading `0x0000002E` --
  `cmp byte ptr [ebx+2Dh],0` with `ebx = 00000001` -- at
  `NameMapTreeCopyNode+0x5` (pass 103, `cdb_session103.log`), on the
  "Permanent Bank Mounter" thread.  The stack is a deep recursion, so the bad
  pointer is a *child* link of a node in the device's `+0x44` status-name map,
  not the map's root:
  ```
  Fable3!NameMapTreeCopyNode+0x5      <- ebx (srcNode) = 1, reads [1+0x2D]
  Fable3!NameMapTreeCopyNode+0x56     (x2, the left-child recursion)
  Fable3!NameMapTreeCopyNode+0x63     (x11, the right-child recursion)
  Fable3!NameMapTreeCopy+0x17
  Fable3!XApiErrorReport+0xac
  Fable3!Win32DeviceReportHandler+0x2b
  Fable3!Win32FileSystemReportOpenFailure+0x91
  Fable3!Win32FileSystemOpen+0x302
  Fable3!CLegacyFileOpen+0x1ca
  Fable3!SlotElementLazyCreate+0x77
  Fable3!CGuiUiPanelsRefresh+0xe
  Fable3!CGuiActivate+0xa2
  Fable3!RebuildGuiObject+0x72
  Fable3!MountPermanentBanks+0x1c2
  Fable3!_callthreadstart+0x1b
  ```
- **Root cause:** not established.  `NameMapTreeCopyNode` only ever receives a
  child word from a source node (`*(char **)srcNode` / `*(char **)(srcNode+8)`),
  so the device's status-name map held a node whose left or right child was
  `1`.  Nothing in `namemap.cpp` writes a small integer into a link, so the
  leading suspects are (a) the map being mutated concurrently --
  `Win32DeviceStatusNameFor` calls the *inserting* `NameMapTreeFindOrInsert` on
  the device's own `+0x44` tree, and the installed error handlers run outside
  `Win32DeviceReportHandler`'s `+0x0C` critical section -- or (b) the same heap
  damage the open `c0000374` section describes showing up as a bogus link.
- **Status:** open (intermittent).  Passes 104 / 105 traced 14 533
  `NameMapTreeCopyNode` calls with every source node valid, so the fault did not
  reproduce there; treat a clean pass as "not reproduced", not "fixed".
- **Files touched while hunting it (no behaviour change without `F3_PAGEHEAP`):**
  `common/common.cpp` (`F3GameHeapUsePageHeap` + the checked block wrapper),
  `common/common.h` (its declaration), `main.cpp` (calls it from
  `EnablePageHeapIfRequested`).

## Open after pass 112 -- the Release PDB, the UAF detector, the NameMap validator, and the still-moving `c0000374` site (2026-12-20)
- **Toolchain fix (prerequisite):** `build_vs2008.bat` never emitted a usable
  Release PDB -- `CLFLAGS` had `/GL /Z7 /Fds` (with `/GL` LTCG, `/Z7` silently
  drops the PDB at link time) and `LNKFLAGS` had no `/DEBUG` (the VS2008 linker
  then strips all debug info and ignores `/pdb:`), so `Release/Win32/Fable3.pdb`
  stayed a month stale and every Release frame name was a nearest-symbol guess.
  Fixed: `set "VCINSTALLDIR=%V90%\VC\"`, main `CLFLAGS` `/GL /Zi` (dropped
  `/Fds`), `/DEBUG` added to `LNKFLAGS` (`CLFLAGS_NOGL` deliberately left on
  `/Z7` -- objdiff reads the objs directly).  Rebuild produced a fresh PDB; from
  there on the Release stacks below are trustworthy.
- **`ReqBucketMergeAll` fake-bucket AV (fixed):** with the checked heap on, the
  Release run broke `c0000005` reading `0x2E` at `ReqBucketMergeAll+0x16f`
  (`mov esi,[eax]`, eax=0x2E): the device vtable slot `Win32DeviceHandlerDetach`
  passes its outSlot argument straight to `ReqBucketMergeAll` as the "bucket",
  and that outSlot is `&LookupBnk::a2` re-read as a 28-byte `F3ReqBucket`, so
  `bucket+0x14` (head) is a caller frame word -- here the small integer `0x2A`.
  The drain loop read `[0x2A+4]` and faulted.  Guard extended from
  `if (ph == 0) break;` to `if (ph == 0 || (unsigned int)ph < 0x10000u) break;`
  (a real `ReqBucketInit`'d bucket always carries a 12-byte LHAlloc sentinel --
  a heap address, never a sub-page integer).  Third form of the crash-#41
  fake-bucket family.
- **Use-after-free detector (the new lever):** the block-level checks (trailer
  magic, header snapshot, `HeapValidate`) all stayed clean while `c0000374`
  persisted, because page heap with `PAGE_HEAP_NO_USER_FAST_FAIL` fills freed
  blocks with `0xFD` and never faults -- a dangling-pointer write lands silently
  in the fill.  `common/common.cpp` now poisons each freed block's user area
  with `0xDD` (ring of 8192 `{raw,size}` slots, spin-locked -- the game heap is
  used by several threads and an unlocked `g_f3UafPos++` tore entries, which
  was the first run's 629-report noise) and re-reads every still-freed entry's
  user area every 1024th allocation, reporting any word that is neither the
  `0xDD` poison nor page heap's `0xFD`.  The magic word (raw+0) is no longer
  checked: after `HeapFree` the heap's own free-list bookkeeping legitimately
  rewrites it (the second run's 629 "UAF WRITE (magic)" reports were free-list
  links, string fragments and code addresses, not engine writes).
- **What the detector found (rel4 / rel6 / rel8 logs):** genuine dangling writes
  into freed blocks -- 16-byte `F3SharedBuffer` control blocks (a 2-byte `0x0000`
  write to the `data` field, i.e. a wide-string NUL through a dangling pointer),
  48/64/80-byte blocks holding wide-string fragments (`"T_ENOUGH_S..."` -- a
  status-name tail), consecutive small integers (22/23), heap pointers and code
  addresses.  So the `c0000374` corruption mechanism is confirmed: **use-after-
  free writes into freed blocks** (plus whatever lands in the heap's own entry
  metadata).  The exact writer is not yet pinned down.
- **`c0000374` reproduces and keeps moving:** plain Release (no `F3_PAGEHEAP`)
  broke at `NameMapFreeSubtree+0x4e <- free` on the Permanent Bank Mounter
  thread (rel5, `MountPermanentBanks -> RebuildGuiObject -> CGuiActivate ->
  CGuiUiPanelsRefresh -> SlotElementLazyCreate -> CLegacyFileOpen ->
  Win32FileSystemOpen -> ...ReportOpenFailure -> XApiErrorReport ->
  NameMapEraseRange -> NameMapFreeSubtree`); the final-teardown free
  (`SharedBufferFree <- HudBgfKeySlotAtExit <- doexit`, the "HUD.bgf" path-key
  slot) broke in rel7 / rel8 and matches the 16:49 rel2 run.  Same moving-site
  behaviour as every prior pass -- the corruption happens earlier, the detection
  site is wherever the next free lands.
- **Crash #68 REPRODUCED (rel6):** with the checked heap + UAF detector the
  run broke exactly as #68 describes -- `NameMapTreeCopyNode+0x5`,
  `cmp byte ptr [ebx+2Dh],0`, ebx=1, the same deep left/right recursion -- so
  the intermittent `1` child link is back on the table under instrumentation.
- **NameMap validator (added, `engine/namemap.cpp`):** `NameMapTreeCopy` now
  walks the source tree before cloning and reports any node whose left/parent/
  right link is below `0x10000` (the "1" family) with the node's key and full
  contents.  It found **0 bad links** in rel7 / rel8 -- the device's `+0x44`
  status-name map was clean for every clone those runs made -- confirming the
  `1` link is intermittent heap damage, not a standing corruption.  (The device
  map is filled once by `Win32DeviceFillStatusNames` and never mutated:
  `Win32DeviceStatusNameFor` and both error handlers only search / clone it.)
- **The free-site capture named the family (rel9).**  `f3_heap_free_page` now
  records each freed block's caller (the `LHFree`/`LHFreeCore` 11-byte
  `jmp [heaptable+10h]` tail thunks make `[ebp+4]` inside the free the original
  caller; VS2008 has no `_ReturnAddress`, so it is read with `__asm mov`).  With
  the stale-size guard (a block reallocated at a different size drops its ring
  entry -- it had produced phantom `46334348` "clobbers" from reading past the
  now-smaller block) the reports fell from 7378 to 3000, and **2951 of the 3000
  name `NameMapFreeSubtree+0x30` / `+0x4e`** -- the two `LHFree`s of the name-map
  free (the in-tree wide-string buffer at +0x30, the node at +0x4e).  So the
  dominant use-after-free is **the name-map node / wide-string-buffer free**:
  size=48 node blocks (1764) and size=64/80 buffer blocks (~1190) are freed by
  `NameMapFreeSubtree` and then written through a dangling pointer -- clobber
  values are `0x76xxxxxx` pointers, an `0x8000xxDD` pattern and small integers
  (31/23/39, string lengths / caps).  That ties the `c0000374` / #68 name-map
  family to one mechanism: the throw-away status-name tree the error handlers
  clone-and-destroy on every file-open failure (`XApiErrorReport` /
  `Win32DeviceLogErrorHandler` -> `NameMapClearStatusTree` ->
  `NameMapEraseRange` fast path -> `NameMapFreeSubtree`), whose freed nodes and
  buffers are later reached through a stale pointer.
- **Status:** the `c0000374` / #68 family is still open.  Mechanism confirmed
  (use-after-free) and the free family named (`NameMapFreeSubtree`); the exact
  dangling *writer* is not yet pinned.  Next lever: a write watchpoint or an
  alloc-site ring on the name-map blocks to name the owner that writes through
  the stale node / buffer pointer after the throw-away tree is destroyed.
- **Files touched:** `build_vs2008.bat` (PDB flags), `engine/gamemain_filesys.cpp`
  (`ReqBucketMergeAll` guard), `common/common.cpp` (UAF detector: ring + lock +
  rich report), `engine/namemap.cpp` (`NameMapValidateTree` + the `NameMapTreeCopy`
  call), `main.cpp` (`ReportHeapState` / `EnablePageHeapIfRequested` moved out of
  the `FABLE3_WAIT_FOR_DEBUGGER` ifdef so the checked heap + detector are in both
  configurations, gated only by `F3_PAGEHEAP`).

## Open after the 2026-12-23 debug session -- the `c0000374` reproduces at the NameMapFreeSubtree site again, and the rel9 clobber values decode to capacity-family words (2026-12-23)
- **Symptom:** the session's first plain pass (`cdb_session.log`, attach-by-PID
  under cdb) broke exactly where passes 66/67/72/74/77/79/90 broke:
  `Critical error detected c0000374` (heap corruption) raised from inside
  `RtlFreeHeap`, on the "Permanent Bank Mounter" thread:
  ```
  ntdll!RtlFreeHeap+0xca
  Fable3!free+0x6e
  Fable3!NameMapFreeSubtree+0x4e      <- the node LHFree
  Fable3!NameMapFreeSubtree+0x1d
  Fable3!NameMapEraseRange+0xa6       <- the fast path
  Fable3!XApiErrorReport+0x14b        <- NameMapClearStatusTree
  Fable3!Win32DeviceReportHandler+0x2b
  Fable3!Win32FileSystemReportOpenFailure+0x91
  Fable3!Win32FileSystemOpen+0x302
  Fable3!CLegacyFileOpen+0x1ca
  ... <- MountPermanentBanks <- _callthreadstart
  ```
  Same moving-detection-site family as every prior pass; no new crash class.
- **New evidence (rel9 re-analysis, `cdb_session_rel9.log`):** the 3000 UAF
  WRITE reports split 1671 / 1280 between the two `NameMapFreeSubtree` LHFree
  sites (0x003EFF70 / 0x003EFF8E) and 46 at 0x0037B65A/0x0037B663 (the
  16-byte F3SharedBuffer control-block frees).  Decoding the dominant clobber
  pattern on the 48/64/80-byte blocks:
  - the first clobbered word at `+0` is `0xF / 0x17 / 0x1F / 0x27 / 0x2F`
    (15/23/31/39/47) -- exactly the `newLen | 7` **capacity family** of
    `SpeechBankWideResize`;
  - for the buffer blocks the value equals the block's OWN capacity
    (64 B = 2*(31+1) -> clobber 0x1F; 80 B = 2*(39+1) -> 0x27;
    48 B = 2*(23+1) -> 0x17), i.e. a capacity/length word is written through
    a dangling pointer INTO the freed buffer itself;
  - `+4` reads `0xDDDD0001` on the 48-byte blocks -- a WORD write of 0x0001
    landing on top of the 0xDD poison (a 2-byte write through the stale
    pointer, the same signature as crash #67's "ER" pair and the rel4/6/8
    2-byte-0x0000 data-field writes);
  - the 16-byte control-block clobbers (`0x8000xxDD` family) are the same
    partial-overwrite signature on the `data`/`capacity` words.
  So the dangling writer is doing wide-string bookkeeping (capacity / length /
  a 2-byte field) into blocks the throw-away status-name tree already freed --
  consistent with the open section's conclusion, and it narrows the writer to
  the `SpeechBankWideResize` / `F3WString` assign family operating through a
  stale `F3WString *` (most likely one aliasing a freed tree node's +0x10
  payload or its +0x14 buffer).
- **Status:** open.  The exact writer is still not pinned; the next levers
  remain the alloc-site ring / write watchpoint on a freed node's payload.

## Crash #69 -- `CGuiUiPanelBindingListAppend` read the null pause-debug sub's +0x24 vector block (`c0000005` at [0x2C]) (2026-12-23)
- **Symptom:** `Access violation c0000005` reading `0x0000002C` --
  `mov eax,dword ptr [edx+2Ch]` with `edx = 0` -- at
  `CGuiUiPanelsRefresh+0x47` (inlined `CGuiUiPanelBindingListAppend`,
  `engine/gamemain_gui.cpp:3324`), on the "Permanent Bank Mounter" thread
  (retry pass, `cdb_session.log`):
  ```
  Fable3!CGuiUiPanelsRefresh+0x47      <- mov eax,[edx+2Ch], edx = 0
  Fable3!CGuiActivate+0xe1
  Fable3!RebuildGuiObject+0x72
  Fable3!MountPermanentBanks+0x1c2
  Fable3!_callthreadstart+0x1b
  ```
- **Root cause:** `vec = *(int *)(GetCGuiPauseDebugSub() + 0x24)` -- the
  pause-debug sub's +0x24 vector block, which `GuiManagerBundleRebuild`
  builds through `GuiPauseSubBlockCtor`, still a [remaining stub] (memset) --
  so `vec` is null and the unguarded `*(vec + 0x2C)` / `*(vec + 0x30)` reads
  fault. The `count <= 7` guard before them is folded away (F3InvalidParam is
  a no-op), so the +0x2C read is the first touch. Same null-sub-field family
  as crashes #57 / #60 (the #60 site at the `CounterCollectionExpandReset`
  chain carries the identical `[0x2C]` fault and the identical guard).
- **Fix:** `engine/gamemain_gui.cpp` -- `if (vec == 0) return 0;` guards in
  `CGuiUiPanelBindingListAppend` and in `CGuiUiPanelTargetPublishPair` (the
  sibling with the same unguarded `vec` reads two lines later in the same
  `CGuiUiPanelsRefresh` chain; its second `vec` re-read is covered by the
  first bail). Bail-with-0 matches the #57/#60 convention until
  `GuiPauseSubBlockCtor` fills the block.
- **Verification:** retry pass after the rebuild (see the next section).

## Crash #70 -- `GdbRecordSlotFromName` dereferenced the -1 GDB-reader seed (`c0000005` reading [0xFFFFFFFF]) (2026-12-23)
- **Symptom:** `Access violation c0000005` reading `0xFFFFFFFF` --
  `mov eax,dword ptr ds:[FFFFFFFFh]` -- at `Fable3!GdbRecordTableFind+0x1`
  (pass 4, `cdb_session.log`), on the "Permanent Bank Mounter" thread:
  ```
  Fable3!GdbRecordTableFind+0x1        <- mov eax,[0xFFFFFFFF]
  Fable3!GdbRecordIdFromName+0x28
  Fable3!PauseDebugEntryTableCtor+0xf6
  Fable3!GuiPauseSubBlockCtor+0x31c
  Fable3!GuiManagerBundleRebuild+0x196
  Fable3!InitGuiObject+0x506
  Fable3!RebuildGuiObject+0x48
  Fable3!MountPermanentBanks+0x1c2
  ```
- **Root cause:** the user's newly implemented `GuiPauseSubBlockCtor` runs its
  `+0x38` rebuild step, `PauseDebugEntryTableCtor`, whose CJK-font selection
  calls `GdbRecordSlotFromName(slot, "CharactersPerWord")`. `g_dword_2075E6C`
  (the GDB reader slot) is `-1`-filled in the original's `.data` and only set at
  runtime; nothing in this build ever writes it, so it stays the `-1` seed. The
  gate `if (g_dword_2075E6C != 0)` let `-1` through, and `GdbRecordTableFind`
  then did `int *reader = *slot` = `*(int **)(-1)` = read `[0xFFFFFFFF]` -> fault.
  The earlier notes assumed the `-1` seed was "never dereferenced" because the
  only implemented call site (CGuiEntityMapFill) bailed on the empty-name gate;
  `PauseDebugEntryTableCtor` is the first non-empty-name call site, so that
  assumption no longer held.
- **Fix:** `engine/gamemain_gui.cpp` -- `GdbRecordSlotFromName`'s gate now
  rejects the `-1` seed: `if (g_dword_2075E6C != 0 && g_dword_2075E6C != (int **)-1)`.
  The function returns the `{0, 0}` pair, so `RecordSlotValueWord` -> 0 and
  `RecordChainHashValue(0, …)` -> `SplitChainFindChar(0, …)` returns 0 (the
  empty-record-chain path), giving `id = 0` -- exactly the "0 in this build --
  the record chain is empty" outcome `PauseDebugEntryTableCtor`'s own comment
  documents. The stale "the -1 seed is never dereferenced" comment was corrected.
- **Verification:** rebuild + cdb pass (see the next section).

## Crash #71 -- `CultureCodePairCmp` read the null culture-code pointer (`c0000005` reading [0]) (2026-12-23)
- **Symptom:** `Access violation c0000005` reading `0x00000000` --
  `mov cl,byte ptr [eax]` with `eax = 0` -- at
  `Fable3!PauseDebugEntryTableCtor+0x10f` (the inlined `CultureCodePairCmp`),
  same `PauseDebugEntryTableCtor <- GuiPauseSubBlockCtor+0x31a <-
  GuiManagerBundleRebuild` chain as crash #70, on the Permanent Bank Mounter
  thread (pass 5, after the #70 guard landed).
- **Root cause:** with the culture table empty (`g_dword_1DC27F0 == 0`),
  `CultureCodePtr(CultureEntryPtr(0))` returns 0, and the original's inlined
  two-byte compare loop reads `s1[0]` off that null pointer. The original's
  null page reads as 0, so an absent culture code compares as the empty string
  (not equal to "ja-jp"/"zh-cht", falling through to the "Other" font). This
  build does not map the null page, so the read faulted. The earlier comment
  ("the compare reads the null page like the original") assumed the read was
  safe; it is not here.
- **Fix:** `engine/gamemain_gui.cpp` -- `CultureCodePairCmp` now treats a null
  `s1` as the empty string: `if (s1 == 0) return s2[0] != 0;` (s2 is always a
  non-null literal). This reproduces the original's null-page result, so
  `PauseDebugEntryTableCtor` falls through to the "Other" branch and stores
  `id = 0` (the empty-record-chain value), completing the ctor.
- **Verification:** rebuild + cdb pass (see the next section).

## Crash #72 -- `CGuiUiPanelBindingListAppend` / `CGuiUiPanelTargetPublishPair` read the null vector begin (`c0000005` reading [0x1C]) (2026-12-24)
- **Symptom:** `Access violation c0000005` reading `0x0000001c` --
  `mov esi,dword ptr [edx+1Ch]` with `edx = 0` -- at
  `Fable3!CGuiUiPanelBindingListAppend+0x14`, stack
  `CGuiUiPanelBindingListAppend <- CGuiUiPanelsRefresh+0x42 <- CGuiActivate+0xeb
  <- RebuildGuiObject+0x72 <- MountPermanentBanks+0x1c2`, on the Permanent Bank
  Mounter thread (the run carrying the full c0000374 write-site probe, after the
  #69/#70/#71 fixes).
- **Root cause:** the inlined holder read
  `int holder = *(int *)(*(int *)(vec + 0x2C) + 0x1C);`, where `vec` is the
  pause-debug-sub `+0x24` vector block. `vec + 0x2C` is that vector's `begin`
  pointer, and `PauseDebugSubVectorBlockCtor` builds an empty vector with a null
  `begin`/`end` pair (an element only appears once something pushes into it), so
  `*(vec + 0x2C)` is 0 and the original's unguarded `*(begin + 0x1C)` reads
  `[0x1C]` off the null page. This is exactly the "next fault candidate" the
  crash #69 guard comment in `CGuiUiPanelBindingListAppend` predicted: #69
  guarded `vec == 0` (the null-sub / failed-LHAlloc path) and left this
  empty-vector begin read as the next fault.
- **Fix:** `engine/gamemain_gui.cpp` -- both `CGuiUiPanelBindingListAppend` and
  `CGuiUiPanelTargetPublishPair` now bail with 0 when the vector begin is null:
  `int begin = *(int *)(vec + 0x2C); if (begin == 0) return 0;` placed before the
  `*(begin + 0x1C)` holder read. `CGuiUiPanelsRefresh` discards the return value
  (`(void)CGuiUiPanelBindingListAppend()`), and `TargetPublishPair`'s second
  holder read re-reads the same non-null begin, so the single bail covers it.
  Follows the #57/#60/#69 bail-with-0 convention.
- **Verification:** rebuild + cdb pass (2026-12-24 01:04) -- `CGuiUiPanelBinding-
  ListAppend` no longer faults; the game advances past the #69/#70/#71/#72 chain
  and breaks at the long-standing open crash #68 (`NameMapTreeCopyNode+0x5`, the
  `L = 1` bad-link family) instead. Per the timing-dependent convention this is
  "#72 not reproduced", and the #68 / c0000374 name-map corruption is the current
  blocker.

## Crash #68 update -- `NameMapTreeCopyNode` "1"-link guard (2026-12-24)
- **Update (guard, not a root-cause fix):** the intermittent `c0000005` at
  `NameMapTreeCopyNode+0x5` (reading `[1+0x2D]`, the "1" child-link family) is
  now guarded.  `NameMapTreeCopyNode` returns the destination sentinel for any
  source child link below `0x10000` -- the same threshold `NameMapValidateTree`
  already uses to skip the "1" family -- so a corrupt link is treated as a null
  child instead of faulting on the unmapped low page (the original maps the null
  page; this build does not).  This also covers a null (`0`) child link.
- **Still open:** the "1" link is intermittent heap damage -- the device's
  `+0x44` status-name map is filled once and never mutated -- and the dangling
  *writer* is still unidentified.  The write-site probe added to the seven
  `SpeechBankWideResize` / `SpeechBankWideAssign` / `WideStringAppendSlice` /
  `F3WStringAssign` copies stayed silent on the instrumented run (0 `UAF-WRITER`
  lines against 1238 `UAF WRITE` clobbers), so the writer is **not** an
  `F3WString` assign/resize through a stale `F3WString*`.  See the `c0000374` /
  #68 status above for the free-family evidence.
- **Verification (2026-12-24):** the guard works -- `NameMapTreeCopyNode` no
  longer faults on the `1` link (the bad-link node is still reported but the
  copy skips it); the game advanced past it to `GuiSetDisplayMode` (crash #73)
  and on to `CGameEngineDestroy` teardown (see the milestone note below).

## Crash #73 -- `GuiSetDisplayMode` reads the null vector begin (`c0000005` reading [0x14]) (2026-12-24)
- **Symptom:** `Access violation c0000005` reading `0x00000014` --
  `mov eax,dword ptr [edx+14h]` with `edx = 0` -- at
  `Fable3!GuiSetDisplayMode+0x141`, stack `GuiSetDisplayMode <-
  CGuiUiPanelsReset+0xd <- CGuiActivate+0x102 <- RebuildGuiObject+0x72 <-
  MountPermanentBanks+0x1c2`, Permanent Bank Mounter thread (the pass after the
  crash #68 guard landed).
- **Root cause:** the same empty-vector begin-null family as crash #72.
  `GuiSetDisplayMode`'s force-republish path (`a2 != 0`) runs
  `CounterCollectionExpandReset(*(int *)(*(int *)(vec + 0x2C) + 0x14))` where
  `vec` is the pause-debug-sub `+0x24` vector block.  The existing `[CRASH #60
  guard]` only checks `vec != 0`; it does not check the vector's `begin`
  (`vec + 0x2C`), which `PauseDebugSubVectorBlockCtor` leaves null while the
  vector is empty, so `*(begin + 0x14)` reads `[0x14]` off the null page.
- **Fix:** `engine/gamemain_gui.cpp` -- guard the begin before the reset:
  `int begin = *(int *)(vec + 0x2C); if (begin != 0)
  CounterCollectionExpandReset(*(int *)(begin + 0x14));`, skipping the reset
  when there is no holder yet.  Follows the #60/#72 bail-with-default
  convention.
- **Sibling sites left for later passes (minimal-fix discipline):** the same
  `*(begin + 0xNN)` begin-null pattern remains at gamemain_gui.cpp lines 27620 /
  27720 / 27744 / 27780 / 31951 / 36804 / 36873 / 36885 / 37469 (the
  CounterEntryRepublish / CounterRepublishAll / CounterCollectionMode3Probe /
  sub_D9AA70 / counter-getter readers) -- each a separate reader to guard when a
  pass reaches it.  (`CGuiUiPanelTargetPublishPair`'s second holder read at 2310
  is already covered by the crash #72 bail.)
- **Verification (2026-12-24):** the guard works -- `GuiSetDisplayMode` no
  longer faults; the game advanced to `CGameEngineDestroy` (teardown), where the
  long-standing `c0000374` surfaces (see the milestone note below).

## Milestone (2026-12-24) -- the Permanent Bank Mounter chain runs to teardown
- With the crash #68 (`NameMapTreeCopyNode` "1"-link skip), #72
  (`CGuiUiPanelBindingListAppend` / `CGuiUiPanelTargetPublishPair`) and #73
  (`GuiSetDisplayMode`) empty-vector begin-null guards in place, the
  `MountPermanentBanks -> RebuildGuiObject -> CGuiActivate ->
  CGuiUiPanelsReset` chain no longer faults, and the game reaches
  `CGameEngineDestroy -> CGuiRelease -> CGuiTeardown -> CGuiSubObjectTeardown ->
  GuiPauseSubBlockRelease` on the GameThread -- past `MountPermanentBanks` for
  the first time.  Each guard is verified by the crash moving to the next site.
- The long-standing `c0000374` heap corruption now surfaces during that teardown
  (`GuiNetPacketBlockRelease -> f3_heap_free_page -> HeapValidate`, "Critical
  error detected c0000374", breaking at `ntdll!RtlIsZeroMemory+0x98`) -- the same
  moving detection site as every prior pass: the corruption is written earlier by
  the still-unidentified dangling writer, and the free that notices it lands
  wherever the next free happens to fall.  The write-site probe on the seven
  `SpeechBankWide*` / `WideStringAppendSlice` / `F3WStringAssign` copies stayed
  silent, so the writer is not an `F3WString` assign/resize through a stale
  `F3WString*`.
- Remaining open item: the `c0000374` dangling writer.
