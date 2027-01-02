# Fable 3 — functions still to implement, for the game to render something accurate

**Symptom.** The reconstruction shows a window, renders all black, then closes a
couple of seconds later.

**Diagnosis.** The renderer is *not* missing. `RunGameLoop` (original `0x619D70`,
`engine/gamemain.cpp`) and every step of its frame — `PresentFrame` (0x18F1060),
`BeginFrame` (0x18F0B60), `XLiveRender` (a real import from the bundled
`xlive.dll`, ordinal 5002), `EndFrame` (0x18F0100), `FlushRenderFrame`
(0x18F1F60) — are implemented, and 97 of the 102 named VFS / file-subsystem
functions in the original already exist in the reconstruction. Black means
**nothing reaches the renderer**: the asset pipeline upstream of it is stubbed.

Sizes below are the original function sizes read out of the IDA database of
`D:\projects\hacking\Windows\Fable 3\Fable3.exe` (179,864 functions).

**Status legend**

| marker | meaning |
| --- | --- |
| `stub` | the reconstruction has the function but its body returns a constant / does nothing |
| `partial` | implemented, but only the parts that do not need the missing layer |
| `flesh out` | allocated and vtable-filled correctly, but member fields left zeroed |
| `absent` | no reconstruction at all |

---

## Group 1 — `CreateFileSystemWrapper`: the root cause

`engine/gamemain_filesys.cpp` (`CreateFileSystemWrapper`, original sub_18ABA60).
**Group 1 is now complete** — the function was a `flesh out` stub (`LHAlloc(48)`,
the `g_Win32FileSystemVtable` pointer and a refcount, the other ten member words
zeroed) and now carries the real body: it sets the vtable, the **root-path
`F3WString` at +8** (cap 7, len 0, CWD-resolved), the two singleton references at
+0x24 / +0x28, and the 32-byte `CFileManifest` block. The seven sub-functions it
depends on below are all implemented too; see the byte-identity table rows
`Win32FileSystemCtor` / `GetWin32DeviceSlot` / `GetRequestManagerSlot` in
`README.md`.

Measured consequence: `Win32FileSystemOpen` (0x18AB470) fired only **4 times in an
entire run**, every one with a *relative* path that failed — `build_version.txt`,
`data\art\videos\microsoft_logo.bik`, `data\art\videos\lionhead_logo.bik`,
`particle_bank.bnk` — and `OpenMemoryFile` was never reached.

- [x] **`sub_18AB850`** — 0x18AB850, 187 B — builds the wrapper: the
      `CWin32FileSystem` vtable, the root-path `F3WString` at +8, the two singleton
      refs at +0x24/+0x28, and the 32-byte block. **implemented** as
      `Win32FileSystemCtor` (engine/gamemain_filesys.cpp; the two singleton refs
      stay null until the getters land).
- [x] **`sub_18C4270`** — 0x18C4270, 74 B — the `dword_212304C` path-description
      singleton getter, with lazy init. **implemented** as `GetWin32DeviceSlot`
      (engine/gamemain_filesys.cpp) over the 100-byte `LHVFS::CWin32Device`
      singleton (`g_Win32DeviceObject` / `g_Win32DeviceFlags`).
- [x] **`sub_18C41B0`** — 0x18C41B0, 190 B — that singleton's lazy initializer plus
      its `atexit` registration. **implemented** as
      `CreateWin32DeviceSingleton` + `Win32DeviceCtor` (0x18C4130) +
      `ReleaseWin32DeviceSingleton` (0x1AC1C00) + `InitSmallNameMapSentinel`
      (0x5AB0B0) + the COM base (`Win32DeviceQueryInterface` 0x5A9F40 /
      `Win32DeviceAddRef` 0x5A9EA0 / `Win32DeviceRelease` 0x5A9EE0 /
      `Win32DeviceDeletingDtor` 0x5A9D50). The 75858-byte status-name fill
      sub_18B17E0 is now implemented as `Win32DeviceFillStatusNames` (a
      1204-entry `g_Win32DeviceStatusNames` table loop) over the new name-map
      `NameMapTreeFindOrInsert` (sub_5AA1A0) + `NameMapTreeHintSearch`
      (sub_5AAB20), so the device's +0x44 status map is filled; the
      sub_5A9FE0 find-or-insert chain (sub_5AA660) behind the +0x24 handler
      map is implemented too (`NameMapSmallFindOrInsert` 0x5A9FE0 +
      `NameMapSmallInsertHinted` / `NameMapSmallLowerBound`), and
      `CreateWin32DeviceSingleton` now installs the three default per-level
      handlers (levels 0 / 1 -> `Win32DeviceLogErrorHandler` 0x18B1620,
      level 2 -> `Win32DeviceHandlerReturnOne` 0x18B15B0) that the vt[6]
      `Win32DeviceReportHandler` 0x18C4460 dispatch resolves.
- [x] **`sub_18A4670`** — 0x18A4670, 194 B — the 304-byte `CFileSystem` singleton
      (`dword_20B5FB4`) behind critical section `stru_2122E08`; calls
      `VfsWorkerSpawnThread` and returns its +0x14 COM base sub-object. **implemented**
      as `GetRequestManagerSlot`, together with the whole cluster it needs:
      `RequestManagerCtor` sub_18A45D0, `RequestFinalizerCtor` sub_18A4500,
      `RequestManagerJoinThread` sub_18A4370, `ShutdownRequestManagerSingleton`
      sub_18A43E0 (the original's `Func`, registered through `_onexit`),
      `RequestListInit` sub_5BD1D0, `AudioQueueInit` sub_5BBF50, the COM base
      (`CBasicRequestManagerQueryInterface` sub_5BC380 / `...AddRef` sub_5BC360 /
      `...Release` sub_5BC370 / `CBasicRequestManagerDeletingDtor` sub_5BBD20) and the
      two `[remaining stub]` thiscall worker bodies `CBasicRequestManagerThread`
      sub_18A47A0 / `CBasicRequestFinalizerThread` sub_18A4420.
- [x] **`sub_5AF470`** — 0x5AF470, 316 B — the 32-byte block builder. **implemented**
      as `Win32FileSystemBuildRootPath` (with its helper chain `WideStringConcat`
      sub_5B12A0 / `WideStringAppendSlice` sub_436610 / `WideStringJoinNormalize`
      sub_5AF2E0 and the real `F3DescInitSource` sub_5AF290 body).
- [x] **`sub_5AF390`** — 0x5AF390, 60 B — its helper. **implemented** as
      `FileManifestCtor` (with the CFileManifest vtable: `FileManifestQueryInterface`
      sub_5AFA70 / `FileManifestAddRef` sub_5AF9D0 / `FileManifestRelease` sub_5AFA10 /
      `FileManifestDeletingDtor` sub_5AF400 + `FileManifestOwnerReset` sub_5B0350).
- [x] **`CreateFileSystemWrapper`** — 0x18ABA60, 229 B — the real body. **implemented**
      as `CreateFileSystemWrapper` (engine/gamemain_filesys.cpp): zero the two
      singleton slots, `LHAlloc(48)`, set the original's unwind guard byte to 7,
      reference the two singletons (`GetWin32DeviceSlot` sub_18C4270 and
      `GetRequestManagerSlot` sub_18A4670, each read back through the out pointer
      the accessor returns), pre-init the empty 28-byte source-path `F3WString`
      local and run `Win32FileSystemCtor` over it (the request-manager sub-object
      is arg_4 → the wrapper's +0x24, the device arg_8 → +0x28, the original's
      push order -- which is what `Win32FileSystemReportOpenFailure` 0x18AB350
      dispatches its vt[6] error report through, now the real
      `Win32DeviceReportHandler` 0x18C4460), store the wrapper into the caller's
      out slot + AddRef it (vt[1]), then unwind the guard byte highest bit first
      (the source-path SSO free, the request-manager vt[2] release, the device
      vt[2] release). No stub body remains in it; the +0x2C CFileManifest is built
      for real and the root path resolves against the CWD.

Group total: **1,250 B / 7 functions**.

---

## Group 2 — the archive and path-resolve layer

Every function in this group currently returns `0` with the comment *"until the
archive framework is implemented"*. This is what bridges the name mismatch between
what the engine asks for and what is on disk: `data/startup.vfsconfig` requests
`art/gui/gui_models.bnk` while the file is `art\gui\gui_models.bnk.dat`, and
`MountAnimsBank` opens `fable2_anims.bnk` while only `fable2_anims.bnk.dat`
(48 MB) exists. The `.dat` archive layer is what resolves those.

- [x] **`sub_180A240`** — 0x180A240, 978 B — resolve a dir-handle's
      `dir.manifest` directory listing. The manifest exists: `data/dir.manifest`,
      530 lines. Reconstruction name `ResolveDirManifest` — **implemented**
      together with the record-vector machinery (the 36-byte F3WString record
      family: `FileManifestPushRecord` / `FileManifestInsertAtEnd` /
      `FileManifestReserveInsert` / `VectorFillRecords` /
      `VectorCopyRecordRange` / `VectorAssignRecordRange` / `VectorIterAdvance`
      / `FileManifestRecordInit`, plus `NewFileManifest` /
      `NewBasicStream` / `ManifestFileSystemCtor`). The open still fails
      today (`ResolveArchivePath` is a stub, so the data handle is null), but
      the streaming path is faithful. Dead end until the archive layer lands.
- [x] **`sub_18A9440`** — 0x18A9440, 679 B — build the `CMemoryFile` over an
      opened source `IFile`: the ctor block, the whole-image `LHAlloc`, then the
      source `vt[4]` read (one whole-image read when `flag`, the 1 MB chunked
      `CCompositeRequest` path when `!flag`), with the ALLOC log or the buffer
      free as the tail. Reconstruction name `MemoryFileReadFromSource`; returns
      the object. Pulls in `CompositeRequestCtor` (0x18A2610),
      `CompositeRequestAppendRequest` (0x18A26C0), `Win32FileReadRequest`
      (0x18A39D0, `CWin32File` `vt[4]`) and `Win32CompletedRequestCtor`
      (0x5C1380). **done**
- [x] **`sub_18AB910`** — 0x18AB910, 325 B — the caller-supplied source-path
      CWin32FileSystem factory: (void **out, F3WString *srcPath, void *reqMgr,
      void *device), returns the out pointer; resolves the two singletons when
      the overrides are null (slot refs dropped via vt[2]) or AddRefs the passed
      ones (vt[1]), LHAlloc(48), Win32FileSystemBuildRootPath +
      Win32FileSystemCtor over the pre-built root block, stores + AddRefs the
      wrapper into *out, frees the root block's heap buffer, then releases
      device then reqMgr (the guard-bit unwind). Reconstruction name
      `CreateFileSystemFromPath`. **done** (replaced the `ResolveArchivePath`
      placeholder stub; the four call sites -- `DataStreamingBnkExists` and the
      three `InitFrontendData` sites -- rewired to read the wrapper through the
      out slot, and `FileSubsysRegisterDir` gained a `provider != 0` guard on
      its provider dispatches while the archive slot is still null)
- [ ] **`sub_1803F80`** — 0x1803F80, 175 B — grow the file-subsystem dir-handle
      vector and append the new handle. Only reachable once the archive framework
      lands. Reconstruction name `FileSubsysVecGrow`, no-op. **stub**
- [x] **`sub_1806060`** — 0x1806060, 171 B — look up / register the Bink bank named
      by the `levels.bnk` / `streaming.bnk` rdata wide string. Reconstruction name
      `LookupBnk` — **implemented** in `engine/gamemain_filesys.cpp`: the vt[4]
      (file-system open) dispatch over the query object — with the original's
      "the out slot is my own a2 argument slot" idiom — then the key wide string
      built from the empty literal at `word_1BDFD50`, the bank open chain,
      the cap >= 8 key free + SSO reset, the entry release (vt[2]) and the
      out-slot return. Its callee `sub_1805950` is reconstructed as
      `BankFileSystemOpen` (IDA-renamed) and is **implemented** too (its 1.8 KB
      body, the `sub_1804D50` -> `BankFileSystemClone` CBankFileSystem clone ctor
      and the ~15 leaves `BankEntrySize` / `BankRangeAlloc` / `OpenMemoryFile` /
      `BankStreamAlloc` / `SelfWrapperInit` / `ObjectFlagCodec` /
      `BankFlagRecheck` / `BankHeaderBlockFree` / `SelfRefCollectionIterate` /
      `VfsEntryAssign` / `VfsEntrySet` / `VfsEntryTake` / `VfsEntryMove` /
      `GetWideStringHash` / the `F3WString` wide-string trio), so the success
      path stores the constructed `LHVFS::CBankFileSystem` block into `*out`
      instead of 0. **done** (chain implemented)
- [ ] **`sub_180F350`** — 0x180F350, 116 B — initialise the 0x20-byte
      VFS archive-collection object's 44-byte red-black-tree sentinel.
      Reconstruction name `VfsCollectionTreeInit` — **partial**: the sentinel is
      built correctly but nothing ever inserts a node.
- [ ] **`sub_180F3D0`** — 0x180F3D0, 116 B — the vector sibling (24-byte sentinel,
      20/21 flag bytes). Reconstruction name `VfsCollectionVecInit` — **partial**,
      same reason.
      Its two remaining callers were the orphan blocks at 0x180D970 / 0x1810F30,
      now reconstructed as `VfsArchiveCollectionInitHandle` (the pair-init +
      handle-adopt helper: tree at +0x00, vector at +0x20, handle to +0x40 with a
      vtable-slot-1 AddRef) and `VfsArchiveCollectionTreeReinit` (tree only).
      Both have no xref and no vtable slot in the binary, so they stay dead code;
      the "nothing ever inserts a node" gap is the archive framework, not these.
- [x] **`sub_18A9970`** — 0x18A9970, 48 B — the 84-byte streaming manager
      (`LHAlloc(0x54)` + `VirtualFileSystemCtor` 0x18A98F0 + the vt[1] AddRef).
      Reconstruction name `CreateStreamingManager84` in
      `engine/gamemain_filesys.cpp`; the `InitFrontendData` path keeps a
      page-sized `CreateStreamingManager` wrapper (LHAlloc(0x300) + memset +
      the real ctor + the vt[1] AddRef) so the original's `manager+0x161`
      flag write stays inside the allocation.
- [x] **`VirtualFileSystemAddArchive`** — 0x18AA190, 318 B — the streaming
      manager's vtable slot 10 (offset 0x28), the `LHVFS::CVirtualFileSystem`
      "add archive" method. Nine parameters was over-guessed: the original is a
      thiscall + `retn 10h`, so exactly four stack arguments `(archive, name,
      flags, reindex)` and the call site at 0x61B2CE pushes only
      `(dataHandle, &dataPath, 2, 1)`. Reconstruction name
      `VirtualFileSystemAddArchive` in `engine/gamemain_vfs.cpp`, now installed
      for real as `F3VirtualFileSystemVtable[10]`; it drags in the 36-byte
      archive-vector cluster (0x18A9B10 / 0x5B2360 / 0x5B3DE0 / 0x5B25F0 /
      0x5B3C20 / 0x5B4680 / 0x5B2D20 / 0x5B5510 / 0x5B4620 / 0x5B4810 /
      0x5B5310 / 0x5B3B40 / 0x5B2BF0 / 0x5B3480 / 0x5B4180 / 0x5B3700) and
      `VirtualFileSystemReindexArchives` (0x18A9C60).
      Covered by the `AddArchiveProbe` in `test_engine.cpp` (GameThread never
      reaches `InitFrontendData`). **done**
- [x] **`VirtualFileSystemReindexArchives`** — 0x18A9C60, 1313 B — the
      `LHVFS::CVirtualFileSystem` +0x38 name-index rebuild the AddArchive
      reindex flag dispatches. Fully ported in `engine/gamemain_vfs.cpp`:
      the name join (`VfsArchiveNameJoin` 0x5B20E0) + `GetWideStringHash` per
      manifest record, the sorted-index lower bound (`VfsNameKeyLowerBound`
      0x5B42E0) with the flags-priority in-place overwrite rule, the scratch
      push (`VfsNameKeyAppend` 0x5B2890) and the sort + reserve + merge + swap
      tail (`VfsNameKeySort` 0x5B43B0 / `VfsNameKeyEnsureRoom` 0x5B2F30 /
      `VfsNameKeyMerge` 0x5B4490 / `VfsEntryVectorSwap` 0x5B2940) over the
      8-byte {hash, key} name index. Covered by the `NameIndexProbe` in
      `test_engine.cpp`. **done**

Group total: **2,608 B / 8 IDA functions** plus the slot-10 method (now real).

---

## Group 3 — the LHVFS request machinery

- [ ] **`sub_18AB010`** — 0x18AB010, 823 B — `g_Win32FileSystemVtable` slot [6].
      **absent** (the vtable entry is `0`)
- [x] **`sub_18A39D0`** — 0x18A39D0, 463 B — `LHVFS::CWin32File` `IFile` vtable
      slot [4]: the offset+size range check against `GetFileSize`, then the
      synchronous `vt[3]` read, then a 28-byte `CWin32CompletedRequest` built
      over the destination descriptor / size / extra and published as its
      `IRequestOperation` view (`request + 4`) into the request-out slot, with the
      new position recorded at +0x30 / +0x34. **implemented** as
      `Win32FileReadRequest` (engine/gamemain_filesys.cpp), now installed for real
      as `g_Win32FileVtable[4]`; the only remaining consequence of it is the
      `E_INVALIDARG` (0x80004005) `Win32FileRead` returns from its own dead mode
      branch. The mode 0/1 async branch (`LHAlloc(408)` + `sub_189C0B0`) is
      **implemented** as `Win32AsyncReadRequestCtor` (with its `sub_189BD00`
      range splitter `Win32RequestSetRange` and its `sub_5C4CB0` deleting dtor);
      the branch itself stays unreachable in this build because +0x3C holds the
      ctor caller's return address, so the selector is always >= 2.
- [x] **`Win32FileCreateScatterRequest`** — 0x18A3BA0, 386 B — `IFile` vtable slot [5]. **implemented** (`engine/gamemain_filesys.cpp`; the two scatter-request ctors sub_189C2F0 / sub_18A18F0 remain documented stubs)
- [x] **`Win32FileSystemCreateDirectory`** — 0x18AB770, 190 B —
      `g_Win32FileSystemVtable` slot [5]. **implemented** as
      `Win32FileSystemCreateDirectory` (engine/gamemain_filesys.cpp), now
      installed as `g_Win32FileSystemVtable[5]`: it joins the wrapper's +0x08
      root path with the caller's relative path (`WideStringJoinNormalize`,
      0x5AF2E0), `CreateDirectoryW`s the joined disk path for the
      write-capable open modes 0 / 2 / 5 (tolerating `ERROR_ALREADY_EXISTS`),
      and builds the 40-byte `LHVFS::CBasicFolder` over the *relative* path
      (`BasicFolderCreate` 0x1A03850 / `BasicFolderInit` 0x1A03800). The folder
      object's own `CBasicFolder` chain (`BasicFolderAddRef` 0x5C1960 /
      `BasicFolderRelease` 0x5C19A0 / `BasicFolderDeletingDtor` 0x5C1890) is
      implemented; the IFolder `QueryInterface` 0x5C1A00 and the vtable's
      [3..7] leaves (the three out-slot clears + the two owner-dispatched
      request builders) stay documented stubs.
- [x] **`sub_5C1550`** — 0x5C1550 - 0x5C1573, 35 B — the `CWin32File`
      releasing-deleting dtor (`g_Win32FileVtable` slot [11]; the original slot
      sits at 0x1BF7EA8 and is dispatched only by `Win32FileRelease` 0x5B5740 at
      refcount 0 with the free flag 1). Reconstruction name
      `Win32FileDeletingDtor` — **implemented** (engine/gamemain_filesys.cpp):
      run the `Win32FileDtor` body (0x18A38F0), then `LHFree` the object **only
      when the free flag's bit 0 is set** (the original's
      `[dword_2075B24+0x10]` indirect free, gated by `test arg_0, 1` / `jz`), and
      return the object pointer. The original is a thiscall + `retn 4` hybrid;
      the project uses a plain two-arg free function, as for the sibling
      `BasicFolderDeletingDtor` 0x5C1890. `[NOT byte-identical]` (the relative
      `E8` call to `Win32FileDtor`, the short `jz`, and the high-VA heap-table
      global via `LHFree`). The IFile-side descriptor entry (vtable slot [12])
      stays a stub.

Group total: **1,901 B / 5 functions** -- 688 B of that (`sub_18A39D0` 463 B +
`sub_18AB770` 190 B + `sub_5C1550` 35 B) is now implemented.

---

## Group 4 — the Lua engine bindings

`CLuaManagerImplRunSerialiseScript` (`sub_6F9790`) is implemented and calls these;
each is a deliberate documented no-op, so the Lua side currently has no engine
bindings at all.

- [x] **`sub_6F0BF0`** — `CLuaManagerImplInitialisePermanents` — implemented
      (`engine/luavm.cpp`); its VM-internal callees remain stubs
- [x] **`sub_6F9690`** — `CLuaManagerImplInitialiseSerialise` — implemented as
      the call-graph dispatcher over the 30 documented no-op stub leaves
      (`engine/luavm.cpp`)
- [x] **`sub_6F87C0`** — `CLuaManagerImplRegisterWorld` — implemented as the
      registration pass over the 110 Lua builtin closures (the 43 registration
      helpers + the 7 closure makers collapsed into one shared
      `RegisterWorldBuiltin`; the builtin targets + upvalue marshallers are
      documented no-op stubs) (`engine/luavm.cpp`)
- [x] **`sub_E60EB0`** — `CLuaManagerImplRegisterGdb` — implemented as the
      "GDB" table registration pass (the global pair + the "GDB" subtable +
      the four builtin registrations; `EngineLuaRegisterFn` sub_67C6E0 and
      `EngineLuaRegisterHashFn` sub_E62660 collapsed into one shared
      `RegisterFnBuiltin`; `GdbGetHashFromString` implemented, the three
      record builtins + the two upvalue marshallers are documented no-op
      stubs) (`engine/luavm.cpp`)
- [x] `CLuaManagerImplRegisterVector2` (original `sub_62CD50`) — **implemented**
      (the five CTypes metatable / persist / constructor groups; the 29
      byte-shape registration helpers collapsed into `RegisterFnBuiltin`, the 66
      builtin targets + 28 closure makers as documented no-op stubs; the
      `EngineLuaSelectSerialiseType` sub_628820 /
      `CGameEngineGetSerialiseTypesOwner` sub_61A2A0 /
      `SerialiseTypesOwnerTableRef` sub_6F0230 / `EngineLuaSerialiseTypePush`
      sub_6EF3E0 / `EngineLuaRegisterPersistFunctions` sub_67BF50 chain and
      `KoreRegisterBuiltinName2` sub_407760 implemented)
      (`engine/luavm.cpp`)
- [x] **`sub_629910`** — `CLuaManagerImplRegisterPlatform` — implemented
      (`engine/luavm.cpp`): the module global pair + the "Platform" subtable,
      the three enum constants (`Unknown` / `Xbox360` / `Win32`) through the
      shared `RegisterPlatformConstant` body, and the `GetPlatform`
      (byte-identical `PlatformGetPlatform` sub_6282F0) + `GetMemoryStats`
      (`PlatformGetMemoryStats` sub_629860) module globals; the memory-stats
      formatter `PlatformFormatMemoryStats` sub_628850 remains a documented
      no-op stub
- [x] `EngineLuaGlobalTable` (original `sub_67C390`) — **implemented**; the
      arity mismatch noted there is resolved: the reconstruction's
      `KoreIndexOp` keeps the 7-param signature but its body is now faithful to
      `sub_5E4360` (the extra `keyType` word is dead — the original's three
      call sites all push six words). The gettable event (`KoreGettableEvent`
      sub_5E4E10) and the struct gettable resolver (`KoreStructGettable`
      sub_5E43C0) are implemented alongside it, and the Permanents pair
      assemblers (`EngineLuaPermanentsSaveTable` sub_67C3E0 /
      `EngineLuaPermanentsLoadTable` sub_67C490) over the same event.

Roughly 30 further per-component serialise initialisers follow the same pattern.

---

## Group 5 — the net / packet / GUI-manager chain

40 `_stub` functions, all in `engine/gamemain_gui.cpp`, totalling **13,466 B** of
original code — the "~90-call VM / packet-callback chain" that gates the XLive
sign-in phase `RunFrontEnd` waits in. Listed largest first. **34 remain**
(8,446 B) since `sub_7D67F0` became `CGuiPauseStatusGate`, `sub_D71DD0`
became `InteractionMenuClose`, `sub_D7A690` became `GamerpicCacheUpdate`,
`sub_D72EC0` became `InteractionMenuUpdate`, `sub_C0F9C0` became
`CloseCountdownUpdate` and `nullsub_3626` became `GuiRootSlotFrameNoop`.

- [x] **`CGuiPauseStatusGate`** (original `sub_7D67F0`) — 0x7D67F0, 1,635 B —
      **implemented** (`engine/gamemain_gui.cpp`): the per-player full-pause-menu
      status gate (the cdecl 7-arg chain — the player index plus five "skip this
      gate" flags). The whole gate ladder is ported in the original's order (the
      VM-core vt[6] flag, `CGuiGateCheckFull` sub_B80300, `LockGuardedFlag`
      sub_732230, `NameTableCounterGate` (sub_C13F60 -- implemented) /
      `ElementProgressGate` (sub_BA83B0 -- implemented),
      the +0x44 block's field-37 gate,
      `PauseDebugSubGate` sub_D7EB60, `PauseDebugPairGate` sub_BBD3A0,
      sub_BB1420, `GuiSlotByPlayer` sub_B9C660 + `ReleaseGateObjectCheck`
      sub_B9AC50 + the vt[8] 9/30 test, `EitherPlayerField37Gate` (sub_7D5FA0 --
      implemented), then the player entity's own
      gates down to the `sub_D49520` net-manager name-map tail). It is built on
      six newly implemented helpers — `GetPlayerEntity` (sub_6AC7B0) over
      `ListEntryFind` (sub_6B7290) / `ListEntryGetRelease` (sub_BBE910) /
      `VmCoreSlot40` (sub_673F80), the `EntityFieldAt` field lookup factored out
      of the six inlined `FieldArray8LowerBound` (sub_69BE50) sites, plus
      `FieldArray12LowerBound` (sub_6BA3D0), `GetCGuiPauseDebugSub` (sub_7D4650),
      `FieldFlag49` / `FieldFlag112` / `Bit28Flag` / `Field264Empty` /
      `EntityPairOut` / `VtSlot8` / `Type3OutGate` / `VectorCopyOut` /
      `NetManagerSlot48` / `VmEntitySubFlag` (sub_BBE5B0) / `EntityReleaseView`
      (sub_913510). `sub_BB1420` / `sub_BBE490` / `sub_D49520`
      remain documented [remaining stubs] (`sub_C13F60` is now the real
      `NameTableCounterGate` over `NameTableLastEntry` -- see the README
      byte-identity table; `sub_BA83B0` is now the real
      `ElementProgressGate` over `Flag49Byte` -- see the README byte-identity
      table; `sub_7D5FA0` is now the
      real `EitherPlayerField37Gate` over the `Field37Gate` / `Field312FlagByte` /
      `ByteAt0D` chain -- see its own row; `sub_8AF220` is now the real
      `ExpressionPerforming` plus its field-57 handle cluster
      (`Field57HandleTarget` sub_F32B40 / `Field57HandleReady` sub_F32D20 /
      `Field57HandleNotify` sub_F32C20 / `Field57TargetNotify` sub_F47400 /
      `FieldArray12Has` sub_1_F47430 at 0xF47440), so the ladder's field-177
      gate runs for real -- see its own row). The `CGuiPauseStatusRefresh` caller now runs the
      real gate pair, and the duplicated `CGuiFrameUpdate` field-37 lookup was
      replaced by `EntityFieldAt`. IDA renamed sub_7D67F0 -> CGuiPauseStatusGate
      plus the 23 helpers listed above.
- [x] `sub_D71DD0` — 0xD71DD0, 1,221 B — implemented as `InteractionMenuClose` (engine/gamemain_gui.cpp); IDA renamed sub_D71DD0 -> InteractionMenuClose
- [x] `sub_D7A690` — 0xD7A690, 1,087 B — implemented as `GamerpicCacheUpdate` (engine/gamemain_gui.cpp); IDA renamed sub_D7A690 -> GamerpicCacheUpdate
- [x] `sub_D7C8B0` — 0xD7C8B0, 953 B — implemented as `RelationshipBarUpdate` (engine/gamemain_gui.cpp); IDA renamed sub_D7C8B0 -> RelationshipBarUpdate plus the 10 helpers (CanvasPairAcquire/CanvasPairRelease/CanvasScaleGet/CanvasProject/ResolutionGet/SimValueResolve/SimValueNumberSet/SimValueLevelSet/SimValueAnchorGet/CoreTimeScaleGet)
- [x] `sub_D72EC0` — 0xD72EC0, 880 B — implemented as `InteractionMenuUpdate` (engine/gamemain_gui.cpp); IDA renamed sub_D72EC0 -> InteractionMenuUpdate
- [x] `sub_729210` — 0x729210, 806 B — implemented as `CursorTreeEraseNode` (engine/gamemain_gui.cpp); IDA renamed sub_729210 -> CursorTreeEraseNode plus the helpers sub_722BC0 -> CursorTreeLeftmost / sub_722BA0 -> CursorTreeRightmost / sub_724170 -> CursorTreeRotateLeft / sub_722A50 -> CursorTreeRotateRight
- [ ] `sub_84A090` — 0x84A090, 761 B
- [x] `sub_D7DC40` — 0xD7DC40, 686 B — implemented as `EdgeCueUpdate` (engine/gamemain_gui.cpp); IDA renamed sub_D7DC40 -> EdgeCueUpdate plus the helpers sub_13A0C30 -> CueTrigger / sub_1014740 -> AttributePublishAndClear
- [x] `sub_BB17C0` — 0xBB17C0, 516 B — implemented as `GuiInputManagerUpdate` (engine/gamemain_gui.cpp); IDA renamed sub_BB17C0 -> GuiInputManagerUpdate plus the helpers sub_BB0FE0 -> GuiInputRefreshGate / sub_BB0E60 -> GuiInputResetThumbsticks / sub_BBD0A0 -> PauseDebugPairTick / sub_BBD070 -> PauseDebugPairTick2 / sub_D7EB30 -> FloatTimerDecrement / sub_D80E60 -> PadSubTick40 / sub_D300E0 -> MenuIndexSelect / sub_B6CAD0 -> GuiEntitySource / sub_673F60 -> VmCoreField2C / sub_71C4F0 -> StartupField1C / sub_BB3610 -> MapLowerBound / sub_BB1420 -> GuiMapLookup (was sub_BB1420_stub) / sub_BB3EE0 -> GuiMapFindOrInsert / sub_D2FF40 -> MenuIndexTest / sub_DA6780 -> PauseDebugSubTick / sub_13A65E0 -> PadSubTick40Inner / sub_B9B240 -> ThumbstickLeftStore / sub_B9B380 -> ThumbstickRightStore / sub_D30170 -> ManagerTickA / sub_D2FB10 -> ManagerTickB / sub_D89260 -> GuiElementTick / sub_1346E60 -> ManagerSubTick. Replaces the sub_BB17C0_stub; the FrameNetManagerSend __uncaught_exception call site now runs the real update.
- [x] `sub_5AA950` — 0x5AA950, 450 B — implemented as `NameMapInsertHinted` (engine/namemap.cpp); IDA renamed sub_5AA950 -> NameMapInsertHinted plus the helpers sub_5AB750 -> NameMapInsertNode / sub_5AB4F0 -> NameMapInsertKeyValue / sub_5ACBB0 -> NameMapNodeConstruct / sub_5AC7C0 -> NameMapIterPrev / sub_5AAD40 -> NameMapIterEqual. Replaces the sub_5AA950_stub in engine/gamemain_gui.cpp.
- [ ] `sub_72AD70` — 0x72AD70, 429 B
- [x] `sub_72D520` — 0x72D520, 405 B — implemented as `SubNodeInsertHinted` (engine/subnode.cpp); IDA renamed sub_72D520 -> SubNodeInsertHinted plus the helpers sub_72D190 -> SubNodeInsertKeyValue / sub_72C940 -> SubNodeInsertNode / sub_7224F0 -> SubNodeIterPrev / sub_61E720 -> SubNodeIterEqual / sub_72A780 -> SubNodeVectorCopy / sub_448670 -> SubNodeVectorReserve. Replaces the sub_72D520_stub in engine/gamemain_gui.cpp.
- [x] `sub_6AF270` — 0x6AF270, 375 B — implemented as `CGuiSlotContainerFlush` (engine/gamemain_gui.cpp); IDA renamed sub_6AF270 -> CGuiSlotContainerFlush plus the helpers sub_6B1B40 -> SlotNodeAdvance / sub_6B4C70 -> SlotContainerTailFree / sub_D6FE10 -> SlotElementPublish. Replaces the sub_6AF270_stub; both CGuiFrameUpdate ReleaseGateByte call sites now run the real flush.
- [ ] `sub_91A200` — 0x91A200, 317 B
- [x] `sub_72B660` — 0x72B660, 322 B — implemented as `BankEntryFindOrInsert` (engine/gamemain_videos.cpp); IDA renamed sub_72B660 -> BankEntryFindOrInsert plus the helpers sub_725D10 -> BankEntrySearchFirst / sub_72AC30 -> BankEntryFindOrInsertSlot / sub_729D30 -> BankEntryInsertSlot / sub_725660 -> BankEntryOutIterator / sub_727F50 -> BankEntryShiftRange / sub_727500 -> BankEntryFillN / sub_725A10 -> BankEntryFillRange / sub_724B90 -> BankEntryRemoveBack / sub_722EA0 -> BankEntryAllocSlots / sub_729130 -> BankEntryTooLongThrow. Replaces the sub_72B660_stub in engine/gamemain_gui.cpp.
- [x] `sub_849E30` — 0x849E30, 296 B — implemented as `GuiSetDisplayMode` (engine/gamemain_gui.cpp); IDA renamed sub_849E30 -> GuiSetDisplayMode plus the aspect helper sub_18F1120 -> GuiIsWidescreen
- [ ] `sub_DA8DB0` — 0xDA8DB0, 226 B
- [ ] `sub_7536B0` — 0x7536B0, 229 B
- [x] `sub_6AC8F0` — 0x6AC8F0, 207 B — implemented as `PauseDebugRecv3Worker` (engine/gamemain_gui.cpp); IDA renamed sub_6AC8F0 -> PauseDebugRecv3Worker plus the helpers sub_6BC790 -> ScriptObjAssignHeroUniqueID / sub_C1E7C0 -> HeroIdEnsureTagString / sub_6A68E0 -> NetManagerSlot18 / sub_D56C80 -> KeyedEntrySetString / sub_9EDDB0 -> VmCoreSwitchEnter / sub_9EDE10 -> VmCoreSwitchLeave / sub_9EDDA0 -> VmCoreSwitchGuardInit / sub_673E50 -> SetCurrentVmCore / sub_673E00 -> CoreStateByteOf. Replaces the sub_6AC8F0_stub; sub_D63530 / sub_61ABB0 remain [remaining stubs] (sub_7D40C0 is now the implemented BankStringForId, and its sub_720310 bank-string lookup is now the implemented BankStringLookupAssign -- see the sub_7D40C0 entry below).
- [x] `sub_6AD7C0` — 0x6AD7C0, 202 B — implemented as `PauseDebugPlaySound` (engine/gamemain_gui.cpp); IDA renamed sub_6AD7C0 -> PauseDebugPlaySound plus the helpers sub_14600B0 -> PauseDebugRecordInit / sub_145FDA0 -> PauseDebugRecordInitFields / sub_14600D0 -> PauseDebugRecordFill / sub_1473A60 -> PauseDebugRecordHashUppercase / sub_145FE80 -> PauseDebugRecordSetKind / sub_145FD90 -> PauseDebugRecordRelease / sub_18FA0F0 -> SoundPlayerDispatch / sub_55C680 -> SoundListNodeAlloc / sub_55C6E0 -> SoundListCountBump. Replaces the sub_6AD7C0_stub; CGuiPauseDebugRecv2 (0x6B2770) gains its real second (obj) argument and now runs the real worker.
- [x] `sub_C0F9C0` — 0xC0F9C0, 197 B — implemented as `CloseCountdownUpdate` (engine/gamemain_gui.cpp): the per-frame countdown step of the CGUI +0x3C close-transition manager (the +0 counter / +4 prev-frame closing flag / +5 closing flag / +0x24 screen-id state machine; the settled teardown releases the CGUI +0x40 handle, stage 3 resets the [CGUI+8+0x38] screen slot, stage 2 runs the wait-poll follow with the busy hold, stage 1 re-validates the pause-debug owner attribute and copies flag5 -> flag4). IDA renamed sub_C0F9C0 -> CloseCountdownUpdate plus the helpers sub_D9AEE0 -> ScreenSlotReset / sub_849720 -> PauseDebugAttrReset. Replaces the sub_C0F9C0_stub; CGuiFrameUpdate's VMState release-gate call site now runs the real countdown.
- [x] `sub_6ACF00` — 0x6ACF00, 171 B — implemented as `GuiDeferredFlush` (engine/gamemain_gui.cpp): the deferred GUI flush that runs when the CGUI +0x118 countdown expires; flushes the +0x48 / +0x4C / +0x58 / +0x1C sub-manager state and resets both player objects (the `sub_849D10` +0x30 / +0x34 slots). All eight callees stay documented [remaining stubs] (`sub_C14180` / `sub_C28C00` / `sub_C7BDA0` / `sub_D827F0` / `sub_D82AC0` / `sub_D82670`; `sub_849D10` was already implemented, and `sub_D87380` is now the real `CounterCollectionInvalidate` over the new `CounterEntryClearAll` sub_D86F90 -- see its own README row). Replaces the `sub_6ACF00_stub`; the `CGuiFrameUpdate` +0x118 countdown call site now runs the real flush. IDA renamed sub_6ACF00 -> GuiDeferredFlush
- [x] `sub_D727E0` — 0xD727E0, 470 B — implemented as `InteractionMenuPendingUpdate` (engine/gamemain_gui.cpp); IDA renamed sub_D727E0 -> InteractionMenuPendingUpdate plus the helpers sub_D726B0 -> InteractionMenuValuePublish / sub_CBA800 -> ValuePublish. Replaces the sub_D727E0_stub; the CGuiFrameUpdate +0x44 call site now runs the real drain. sub_CBA750 / sub_CBA220 / sub_CC4B70 are implemented now (the last as
`InteractionMenuValueOwnerWrite`); sub_CC6F60 and its four write leaves
(sub_CBD4C0 / sub_CC3A30 / sub_CBB390 / sub_CC1FB0) remain [remaining stubs]. `SaveGameValueAppend` 0x753EB0 (the 12-byte constant-argument thiscall thunk -- `push 0/1/1` then the relative call into sub_753A80, registered by the 0x754880 binder as the Lua "DoHeroSaveOnly" binding) is now implemented over the new `sub_753A80_stub` [remaining stub] (0x753A80 - 0x753DB0, the Lua "SaveGame" publish body).
- [x] `sub_6AC9C0` — 0x6AC9C0, 133 B — implemented as `SendFullPauseMenuStatusPacket` (engine/gamemain_gui.cpp): the full-pause-menu status-packet send (the (VM-live + core vt[6]==0) || byte_1C9B959 gate; the 7-byte CGUIFullPauseMenuStatusPacket build with the this+0x10C/+0x10D status bytes, the `NetManagerSendPacket` net send [remaining stub] and the `CApplicationPacketDtor` vftable reset). IDA renamed sub_6AC9C0 -> SendFullPauseMenuStatusPacket. Replaces the sub_6AC9C0_stub; both call sites (PauseDebugRecvGate / CGuiPauseStatusRefresh) now run the real send.
- [x] `sub_BBDAE0` — 0xBBDAE0, 71 B — implemented as `PausePairDropOrRegister` (engine/gamemain_gui.cpp): the pause-debug pair's named-entry drop / register (the [CGui+0x18]+0x34 pair object; drops the key from the +0x04 and +0x34 sub containers, else find-or-inserts it into the +0x68 option-key set). IDA renamed sub_BBDAE0 -> PausePairDropOrRegister plus the helpers sub_DA6320 -> PauseDebugSubDropKey / sub_DA81F0 -> PauseSubUnlinkEntry / sub_4542A0 -> OptionMapFindOrInsert / sub_C141D0 -> NameTableBucketTouch (the name-table bucket touch is real now, with its whole helper chain -- see the README byte-identity table). Replaces the `sub_BBDAE0_stub`; `g_unk_1DD35D4` is retyped as the pair's name-key slot.
- [x] `sub_7D40C0` — 0x7D40C0, 76 B — implemented as `BankStringForId` (engine/gamemain_gui.cpp, exported through engine/gamemain_internal.h): the engine-level bank-string build (cdecl, returns its out pointer) — stages the name id into a seed word (`unknown_libname_451`), resolves the engine's +0xA0 bank-container slot (`GetGameEngine` -> `EngineSlotA0`) and forwards to `sub_720310`. IDA renamed sub_7D40C0 -> BankStringForId plus the helper sub_61A280 -> EngineSlotA0. Replaces the sub_7D40C0_stub; `HeroIdEnsureTagString` and the `CGuiFrameUpdate` +0x130 time-packet build now call the real helper. `sub_720310` (the 950 B bank-string lookup / assign over the 240-byte bank container) is now **implemented** as `BankStringLookupAssign` (engine/gamemain_gui.cpp) together with its whole chain: `BankEntryFind` (sub_727170 -- the find-only sibling of BankEntryFindOrInsert) / `BankEntrySearchFirst_1` (sub_725D80 -- byte-identical naked-asm duplicate of the sub_725D10 lower-bound) / `BankEntryTextFill` (sub_72D4B0, formerly SubNodeInsertHinted_0) / `BankTextRecordRender` (sub_72D290) / `BankEntryTextFillInit` (sub_72D8F0) / `BankEntrySlotPairCopy` (sub_724FA0) / `BankRecordMaterialize` (sub_722690 -- over the now-exported ZlibCompressorInit / ZlibCompressorCopy / ZlibCompressorReset trio) / `BankMemoryStreamSync` (sub_72CBA0) / `BankStreamRefNoop` (sub_724EA0) / `BankStreamReleaseStub` (sub_724EB0). The out slot is null-constructed on a collection miss (`InitSharedSlotWide`); the string stays empty in this build because the bank container's string collection is empty until the bank load runs (and the deep ObjectFlagCodec / PayloadWrite codec chain remains the documented inert [remaining stub]).
- [x] `sub_849900` — 0x849900, 77 B — implemented as `GuiSubManagerTick` (engine/gamemain_gui.cpp): the CGUI +0x1C sub-manager's per-frame tick (the FrameNetManagerSend tail, ungated by the +0x1C block's +4 byte) — the VM-flag-gated `sub_AA1510(sub_658E80(VmCoreSlot1C(KoreGetVMCore())), 0, 0x8000000)` split around the persistent GUI render-target sprite refresh over the +0x3C holder, then the +0x24 node list's time-driven tick. IDA renamed sub_849900 -> GuiSubManagerTick plus the helpers sub_10D63F0 -> GuiPersistentTargetRefresh / sub_8513A0 -> GuiNodeListTimeTick; `sub_10A9EA0` is now implemented as `CounterCollectionTimeTick` (the counter collection's frame-time tick over the tag map at [node+4], dispatching every value-block entry to `sub_10DE7D0` / vt[3] -- its callee `sub_10DE7D0` stays a documented [remaining stub]); `sub_1015190` is now
implemented as `SimValueOpacityScaleSet` (with the `SimValueOpacityIsRaw` /
`SimValueOpacityRawGet` helpers). Replaces the `sub_849900_stub`; the three `CGuiFrameUpdate` +0x1C call sites now run the real tick.
- [x] `sub_10D6160` — 0x10D6160, 525 B — implemented as `GuiPersistentTargetSpriteUpdate` (engine/gamemain_gui.cpp): one persistent GUI render-target sprite entry's update (thiscall + `retn 8`; the entry in ECX, the handle-slot index in a2 — 0 at both call sites, and an unread float a3). Live entry: build the "Art\GUI\Persistant\target" [+ "A" for kinds 0/1/2] + ".tex" path in a shared slot (PI/4 rotation on kinds 1 and 2 only), hash it (`GuiSpriteTextureHash`, the module copy of luavm.cpp's static KorePushString), and stage the 64-byte NEngineInterface::CEnginePrimitive2DSprite descriptor — the rect is the entry's (int)(+4) / (int)(-(+8)) centre pair pushed out by half the resolution (`Point2DAdd`, sub_1896550) ± 12, with the entry's +0x10..+0x1C words copied to +0x30..+0x3C — then create (dead handle, through the VM core's vt[5] / KoreEngineStateQuery chain) or refresh it and reinstall the descriptor vftable (KoreCommitRecordBuffer). Dead entry: CGuiMaybeReleaseStep the live handle and zero the +0x28 counter. The mist-instance chain (`GuiMistSpriteCreate` / `GuiMistSpriteRefresh`, sub_19E2610 / sub_19D19C0 / sub_19E25B0) now posts its real commands -- command 3 over pool entry 1 (`WorkerChannelPostPooledSlot`, exported through luavm.h) and command 5 with the live handle (`WorkerChannelPostUpdate`, sub_19D0D50) -- but a dead handle still stays -1, because `KoreHandlePoolRefill` (sub_1A38600) is a [remaining stub] and this build never creates the worker channels. Replaces the `sub_10D6160_stub`; the GuiPersistentTargetRefresh call sites now run the real refresh. IDA renamed sub_10D6160 -> GuiPersistentTargetSpriteUpdate and sub_1896550 -> Point2DAdd.
- [x] `sub_72D0B0` — 0x72D0B0, 84 B — implemented as `SubNodePayloadSyncChecked` (engine/gamemain_gui.cpp): the +0x74 object-flag codec cousin — when the flag byte at [object + 4] is non-zero, re-checks it via the container-decode codec (`ContainerDecodeCodec` — [remaining stub] vt[3] slot) and, on success, via `SubNodePayloadSync` (sub_72BD10 — implemented together with its whole 4-byte-slot myvector helper chain: `VecFrontCompact` / `VecResize` / `VecCursorRange` / `VecCursorBump` / `VecInsertFill` / `VecCopySpan` / `VecFillSpan` (byte-identical) / `VecPushBack` / `VecPushBackGrow`), and returns the flag byte. IDA renamed sub_72D0B0 -> SubNodePayloadSyncChecked plus the helpers sub_72BD10 -> SubNodePayloadSync / sub_473510 -> VecFrontCompact / sub_473460 -> VecResize / sub_473B80 -> VecCursorRange / sub_474080 -> VecCursorBump / sub_473CC0 -> VecInsertFill / sub_474AE0 -> VecCopySpan / sub_4486D0 -> VecFillSpan / sub_4EE0A0 -> VecPushBack / sub_4EE590 -> VecPushBackGrow / sub_448710 -> VecTooLongThrow. Replaces the sub_72D0B0_stub; `DecodeSubNodeFlagBuffer` now runs the real re-check.
- [x] `sub_BBD6E0` — 0xBBD6E0, 34 B — implemented as `PauseDebugPairHasEntry` (engine/gamemain_gui.cpp): the pause-debug pair's "live named entry" gate (thiscall over the [CGui+0x18]+0x34 pair object — 1 when the pair's +0x04 name-key container both holds a current entry and is not empty). IDA renamed sub_BBD6E0 -> PauseDebugPairHasEntry plus the two container leaves sub_DA5D90 -> PauseSubHasCurrent / sub_DA5D50 -> PauseSubIsEmpty, and the pre-existing `PauseDebugPairGate` (sub_BBD3A0) body is corrected to keep the original's `setz` negation of PauseSubIsEmpty. Replaces the `sub_BBD6E0_stub`; the `CGuiPauseStatusGate` / `InteractionMenuUpdate` / `CGuiFrameUpdate` +0x120 call sites now run the real gate.
- [x] `sub_AA1510` — 0xAA1510, 30 B — implemented as `FlagWordGate` (engine/gamemain_gui.cpp): the VM script-object flag-word gate (thiscall + `retn 8`; the sub-object in ECX, the query object + the mask on the stack) — `FlagEntryResolve` (sub_AA1140) resolves the query through the sub-object's +0xA4 8-byte-keyed entry map (null / unflagged queries fall through to the sub-object's own +0 flag word) and `FlagWordGate` masks the resolved entry's flag word. IDA renamed sub_AA1510 -> FlagWordGate plus the helpers sub_AA1140 -> FlagEntryResolve / sub_AA97E0 -> EntryTreeFindExact / sub_AA7D60 -> EntryTreeLowerBound / sub_77DCD0 -> EntryKeyLess. Replaces the `sub_AA1510_stub`; the six stub call sites now run the real gate, including the CGuiFrameUpdate VMState-path gate corrected to its original (sub_658E80(...), o, 0x40404) arguments.
- [x] `sub_D78F60` — 0xD78F60, 27 B — implemented as `InputCallbackManagerUpdate` (engine/gamemain_gui.cpp): the +0x48 GUI input-callback manager frame step — the sub_BA0860 capture-state eval pass over CGuiThisObject+0x4C ([remaining stub], the dead `add eax, 8` preserved as the dropped load), then the +0x14 callback-list prune through `InputCallbackListPrune` (sub_D78DD0 — the dead-entry walk over the circular doubly-linked {next, prev, key, holder, cell} node list) + `InputCallbackListPopNode` (sub_D79180 — the node unlink / holder finalize / LHFree / count-decrement pop with the {+0x00 record, saved next} cursor out pair). The remove-by-key sibling sub_D78D30 is implemented as `InputCallbackListRemoveKey` (0xD78D30 - 0xD78DC9 -- walk the +0x14 list and pop the first node whose +0x08 key matches through InputCallbackListPopNode). The insert sibling sub_D78F80 stays [remaining stub], so the list is never seeded and the prune always takes the empty-list fast path. Replaces the sub_D78F60_stub; both CGuiFrameUpdate +0x48 call sites now run the real update. IDA renamed sub_D78F60 -> InputCallbackManagerUpdate / sub_D78DD0 -> InputCallbackListPrune / sub_D79180 -> InputCallbackListPopNode / sub_D78D30 -> InputCallbackListRemoveKey.
- [ ] `sub_BBD4D0` — 0xBBD4D0, 23 B
- [x] `sub_6AE200` — 0x6AE200, 41 B — implemented as `CGuiQueueDeferredRelease` (engine/gamemain_gui.cpp): the CGUI deferred-release queue push (thiscall + `retn 4`; handle == -1 is the already-released sentinel and returns the object, otherwise the handle is pushed onto the CGUI's embedded 12-byte-node list — the head block at +0xE4, the count at +0xE8 — which `CGuiContainerWalk` (sub_6ADDF0) drains and `CGuiSelfRefBlockRelease` (sub_664860) frees). The callee sub_66D4F0 is a duplicate instantiation of gamethread.cpp's `ListPushFront` (0x624BF0) with sub_66BE40 (the duplicate of `ListCountInc`, 0x624360) as the count step; both are inlined and the dead +0xD0 owner argument is dropped. IDA renamed sub_6AE200 -> CGuiQueueDeferredRelease. Replaces the `sub_6AE200_stub`; `CGuiMaybeReleaseHandle` (sub_D9AFA0) now passes the published this-object store with the handle.
- [x] `sub_71C520` — 0x71C520, 7 B — implemented as `StartupWorldFrame` (engine/gamemain_gui.cpp): the startup gate's second half — the thiscall world-frame getter over the published CStartupComponent wrapper (the wrapper's +0x0C impl pointer's +4 frame counter, the 60-fps pacing counter incremented per `CStartupComponentUpdate` tick by sub_71EA00). BYTE-IDENTICAL via naked asm. Replaces the `sub_71C520_stub`; `CGuiMaybeCoreValue` / `PendingEntityCount` now run the real startup path. IDA renamed sub_71C520 -> StartupWorldFrame.
- [x] `sub_71C3F0` — 0x71C3F0, 6 B — implemented as `GetStartupComponent` (engine/gamemain_gui.cpp): the startup gate's first half — returns the published CStartupComponent wrapper (dword_1DC2868). Replaces the `sub_71C3F0_stub` (and folds the duplicate mid-file `sub_71C3F0` definition into the new top-of-module helper; `GuiEntitySource` / sub_659A60-family / `PendingEntityCount` call sites follow the rename). IDA renamed sub_71C3F0 -> GetStartupComponent.
- [ ] `sub_673BD0` — 0x673BD0, 8 B
- [x] `sub_BBD2F0` — 0xBBD2F0, 8 B — implemented as `AttachVideoQueryBox` (engine/gamemain_gui.cpp): the +0x130 video-query-box build (the `add ecx, 4; jmp` thunk over the 0xDA75E0 body; ECX = the GUI sub-object's +0x34 box-container host) — LHAlloc(64) a NUI::CQueryBoxWithCountdownTimer over `VideoQueryBoxCtor` (sub_1017530, over `DisplayBoxBaseCtor` sub_1359B80), the 12-byte {1, `NuiBoxNodeRelease` sub_693AF0, object} ref-node wrap, and the `NuiBoxAttach` (sub_DA6840) container push (vt[10] type-tag gate `NuiBoxTypeQuery` sub_10197F0, "PauseLite" key match / replace branch, the `NuiNodeListPushFront` sub_DA84B0 / `NuiNodeListSizeAdd` sub_DA8390 intrusive-list push, the InterlockedDecrement-to-zero release through `VideoQueryBoxRelease` sub_1019B40). `NuiBoxKeySearch` (sub_DA60B0) is now implemented (the name-keyed container key search); it still stays behind the type-2 short-circuit. IDA renamed sub_BBD2F0 -> AttachVideoQueryBox / sub_DA6840 -> NuiBoxAttach / sub_1017530 -> VideoQueryBoxCtor / sub_1359B80 -> DisplayBoxBaseCtor / sub_693AF0 -> NuiBoxNodeRelease / sub_DA84B0 -> NuiNodeListPushFront / sub_DA8390 -> NuiNodeListSizeAdd / sub_1019B40 -> VideoQueryBoxRelease / sub_10197F0 -> NuiBoxTypeQuery / sub_DA60B0 -> NuiBoxKeySearch. Replaces the `sub_BBD2F0_stub`; the `CGuiFrameUpdate` +0x120 block now runs the real build + the ReleaseSharedSlotWide release pair.
- [x] `sub_19D0C00` — 0x19D0C00, 100 B — implemented as `WorkerChannelPostRelease` (engine/luavm.cpp): post the worker command 4 ("release table entry N") onto the worker command channel at `dword_20B6BB8[N]` — the ring-buffer word sequence { opcode 4, command word, index } plus the `+0x38` record-cursor / `+0x3C` command-word stamps. The channel executor's opcode-4 case (0x19D67DC) then runs the same step as `CGuiMaybeReleaseStep`'s `a2 <= 0` path (dispatch `vtable[0](dword_20B685C[N], 1)`). `index == -1` is the already-released sentinel and posts nothing; it is the same emitter shape as the whole `sub_19D0620`..`sub_19D1150` opcode family. Replaces the `sub_19D0C00_stub`; `CGuiMaybeReleaseStep` (sub_19E2430) now posts command 4 on its `a2 > 0` path. The channel handle is null-guarded (this build never creates the channels). Also implemented its two callees: `sub_19BFD20` -> `WorkerChannelSync` (the cursor publish under the `+0x58` critical section) and `sub_19C0020` -> `WorkerChannelAlloc` (the ring-buffer slot allocator with the drain / straddle spin waits).
      IDA renamed sub_19D0C00 -> WorkerChannelPostRelease / sub_19C0020 -> WorkerChannelAlloc / sub_19BFD20 -> WorkerChannelSync.
- [x] `nullsub_3626` — 0xD9B600, 1 B — implemented as `GuiRootSlotFrameNoop` (engine/gamemain_gui.cpp): the empty per-frame step of the CGUI +0x20 slot-root sub-object (thiscall, the sub-object in ECX, no stack args, no result). The +0x20 sub-object is the 64-byte shared-slot container `sub_B9C760`'s CGUI+8 chain builds with `sub_D9B6A0` (`SetSharedSlot` "Root" at +0x00, an empty slot at +0x04, the +0x08 counter / +0x0C flag, and the two self-referencing 4-byte container boxes at +0x10 / +0x28); it installs no vtable, so this and its sibling `nullsub_3625` (0xD9B5F0, the `CGuiTick` tail step over the same object, still a [remaining stub]) are direct calls to plain non-virtual members. **BYTE-IDENTICAL** via naked asm (a single `retn`, matching the original 1 byte). Replaces the `nullsub_3626_stub` no-op; both `CGuiFrameUpdate` ReleaseGateByte call sites (0x6AF922 / 0x6AF9F6) now pass the real +0x20 sub-object into the ECX-argument method through the `GuiRootSlotFrameNoopFn` cast. IDA renamed nullsub_3626 -> GuiRootSlotFrameNoop.
- [x] `nullsub_3628` — 0xDAA660, 1 B — implemented as `GuiSlot28FrameNoop` (engine/gamemain_gui.cpp): the empty per-frame step of the CGUI +0x28 sub-object (thiscall, the sub-object in ECX, no stack args, no result). The +0x28 sub-object is the 128-byte block `sub_1_B9C750`'s CGUI+8 sub-object chain builds at `(CGUI + 0x08) + 0x20` with `sub_DAA6A0` (the channel-masked value-ramp init: three 32-byte sub-records at +0x10 / +0x30 / +0x50 seeded through `sub_1_19DA210`, the per-channel mask words 0x1BD1670 / 0x1BD1710 / 0x1BD1720 / 0x1BD1730 / 0x1BD1740 blended over the +0x04 .. +0x58 vectors, the +0x74 zero / +0x78 = 100 word pair); it installs no vtable, so this empty member -- the sibling of `GuiRootSlotFrameNoop` (nullsub_3626, the +0x20 slot root's step) -- is a plain non-virtual member call, not a vtable slot. **BYTE-IDENTICAL** via naked asm (a single `retn`, verified as `C3` in `gamemain_gui_objdiff.obj`). Replaces the `nullsub_3628_stub` no-op; the `CGuiFrameUpdate` shared tail (`FrameUpdateTail`) now runs the real step through the `GuiSlot28FrameNoopFn` cast, matching the original's `mov ecx,[this+0x28]` / `mov byte [this+0x94],0` / call order. IDA renamed nullsub_3628 -> GuiSlot28FrameNoop.

---

## Group 6 — the package / XML deep chains

`engine/gamemain_package.cpp`. The package entry point
`XContentEnumeratePackageCollections` (`sub_762EB0`, 257 B) is implemented; the
deep chains below are not.

- [x] **`sub_EECE70`** — 0xEECE70, 1,251 B — the deep parse validator. Implemented
      as `CPackageDataParseCollectionXml` (gamemain_package.cpp; its helper
      sub_17DC1C0 as `XmlInternElementValue`, gamemain_xml.cpp), with the nested
      sub_EECA60 "package" parser left as a documented stub.
- [ ] **`sub_76DEF0`** — 0x76DEF0, 856 B — the list erase-range helper used by the
      `SortedMapEraseRange` / `PackageEntryAdvance` walk. **absent**
- [ ] **`sub_76E8A0`** — 0x76E8A0, 216 B — `PackageEntryAdvance`, the tree walk.
      **absent**
- [x] **`sub_EEC9F0`** — 0xEEC9F0, 111 B — the deep sub-object destructor. Implemented
      as `CPackageDataSubObjectDtor` (gamemain_package.cpp): folds the `+0x18`
      `F3ListTree28` work list back together (`F3ListRangeMovePair`) and frees its
      head + node, releases the `+0x14` entry through its vtable slot 2, then drops the
      three shared slots (`+0x08` / `+0x04` / `+0x00`). `CPackageDataSubObjectRelease`
      (sub_7692F0) now calls it before LHFreed the 60-byte block, so the previous
      no-op stand-in is gone. [NOT byte-identical] placement-dependent (relative `E8`
      calls).

Group total: **2,434 B / 4 functions**.

---

## Suggested order

1. **Group 1** — gives the file-system wrapper its root path, so `data\...` opens
   resolve instead of failing relatively.
2. **Group 2** — in particular `sub_18A9440` (the memory-file read, **done**) and
   `sub_180A240` (the manifest), which are what turn a resolved name into actual
   bank bytes.
3. **Group 3** — completes the `IFile` / wrapper vtables so the request machinery
   has somewhere to go.
4. **Group 4** — the Lua bindings, so the front end has a UI to draw.
5. **Group 5** — the sign-in / GUI-manager chain.
6. **Group 6** — last; the package chains only matter once content is flowing.

Steps 1–3 are ~5,759 B of original code across 20 functions and are the shortest
path to "something on screen".

---

## Caveats — data that is missing regardless

- `data/art/videos/` contains only `shipwreck.bik`; the `microsoft_logo.bik` and
  `lionhead_logo.bik` the front end asks for are absent from the tree entirely.
- `particle_bank.bnk` does not exist anywhere under `Debug/Win32`.
- `run_and_debug.bat` does `pushd %~dp0`, so the CWD is the `Fable 3` folder rather
  than `Debug/Win32` — worth confirming before blaming the path layer for a miss.

The rest of the data is present and large: `Debug/Win32/data` is 11 GB / 574 files
(111 `.bnk`, 413 `.dat`, 19 `.bik`, 8 `.babel`, 8 `.adb`, 6 `.bft`, 2
`.vfsconfig`), including `data/globals` (1.8 GB), `data/levels.bnk.dat` (2.0 GB),
`data/streaming.bnk.dat` (1.9 GB), `data/art/gui/gui_models.bnk.dat` and
`data/art/gui/gui_textures.bnk.dat`.

---

## Cross-references

- `Documents/FoundCrashes.md` — crashes #1–#12 plus the "game closing after a
  while" analysis (the `StreamBufferRead` zero-refill loop and the 60 s debug-only
  startup wait).
- `PLAN_window_crash.md` — the earlier "window never shows" crash and the stock
  `IDirect3D9` vtable-slot gap (slots 14 and 8) in `engine/worker.cpp`.
- `engine/gamemain_filesys.cpp:1125` — the stubbed `CreateFileSystemWrapper`.
- `engine/gamemain_filesys.cpp` — `ResolveArchivePath` (the `ResolveDirManifest`
  next to it is implemented; see the byte-identity table).
- `engine/gamemain_gui.cpp` — the 40 `_stub` functions of Group 5.
