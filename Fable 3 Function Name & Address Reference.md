# Fable 3 — Function Name & Expected Address Reference



Generated 2026-11-28 from the Fable 3 Decomp Project source tree.



## Purpose



This is the reference list used to verify, function-by-function, what has been

named in the IDA database and what has not. Every function implemented by the code

appears below with the address range it is supposed to live at in the original

binary — either as a decompiled, named function or as an unnamed `sub_`-block

stub. The two binaries are listed separately:



- **Fable3.exe** (`./Fable 3`) — the main engine binary. The decompilation target.

- **FableLauncher.exe** (`./Fable 3 Launcher`) — the launcher stub binary. Smaller,

  self-contained; functions are listed mostly unnamed.



## How to use



1. Open the IDA database for the target binary.

2. For each row, go to the expected address and check the function there.

3. Record the result: **renamed** (IDA already shows the project name),

   **not renamed** (still the raw `sub_*` name), or **missing** (no such function at

   the address in this build).

4. Use the `Source` column to jump to where the function is implemented.



## Columns



| Column | Meaning |

| --- | --- |

| **Project name** | The name the codebase assigns to the function. `—` if the code does not name it. |

| **IDA name** | The original IDA name (`sub_*`/`nullsub_*`/`unknown_libname_*`) stated in the source, or *not stated* when the source only documents the start address (the likely original name is `sub_<address>`). |

| **Expected address** | The original address range the function is supposed to live at. |

| **Source** | File:line where the function is implemented / documented. |



## Headline stats



- **Fable3.exe** — Section A (named): 1105, Section B (unnamed): 11 — total 1116

- **FableLauncher.exe** — Section A (named): 1, Section B (unnamed): 96 — total 97

- **Grand total**: 1213 documented functions

- With a full address range: 1129

- `start only` (no end address): 57



> Note: `start only` means the source comment gives the function start address but

> no end. `not stated` means the source documents the address but no original IDA name;

> the likely original name is `sub_<address>` per the project’s `sub_` convention.



---



## Fable3.exe — Section A: Functions with a project name



Functions the code has named (the project’s own decompilation names). Sorted by expected address.



| Project name | IDA name | Expected address | Source |

| --- | --- | --- | --- |

| `ReleaseDebugHandlerPair` | not stated — likely `sub_401700` | `0x401700 – 0x401742` | `Fable 3/engine/gamethread.cpp:1823` |

| `ReleaseGlobalObject` | not stated — likely `sub_4017B0` | `0x4017B0 – 0x4017F7` | `Fable 3/framework/framework.cpp:88` |

| `LHFreeHandler` | not stated — likely `sub_401D20` | `0x401D20 – 0x401D2B` | `Fable 3/engine/gamethread.cpp:41` |

| `F3AStringAssign` | `sub_402F00` | `0x402F00 – 0x402F70` | `Fable 3/engine/XLip.cpp:126`<br>`Fable 3/engine/xlip.h:35` |

| `ReleaseObjectPair` | not stated — likely `sub_403220` | `0x403220 – 0x403262` | `Fable 3/engine/object_registry.cpp:29`<br>`Fable 3/engine/object_registry.h:35` |

| `SharedBufferFree` | not stated — likely `sub_403820` | `0x403820 – 0x40385A` | `Fable 3/common/common.cpp:339`<br>`Fable 3/common/common.h:76` |

| `TruncateSharedBlockTo` | `sub_403A70` | `0x403A70 – 0x403AE6` | `Fable 3/engine/gamemain.cpp:10292` |

| `SharedBufferBlocksEqual` | `sub_403AF0` | `0x403AF0 – 0x403B17` | `Fable 3/engine/XLip.cpp:3665`<br>`Fable 3/engine/gamemain.cpp:9173` |

| `SharedBufferAppend` | `sub_403D10` | `0x403D10 – 0x403D63` | `Fable 3/engine/gamemain.cpp:1728` |

| `EnsureBufferCapacity` | `sub_403DB0` | `0x403DB0 – 0x403E50` | `Fable 3/engine/gamemain.cpp:1684` |

| `SharedBufferAssign` | not stated — likely `sub_403FE0` | `0x403FE0 – 0x404053` | `Fable 3/common/common.cpp:265`<br>`Fable 3/common/common.h:63` |

| `CompareWideStrings` | `sub_404A40` | `0x404A40 – 0x404A65` | `Fable 3/engine/gamemain.cpp:11377` |

| `SharedBufferAssignWide` | not stated — likely `sub_404CC0` | `0x404CC0 – 0x404D59` | `Fable 3/common/common.cpp:293`<br>`Fable 3/common/common.h:68` |

| `KoreGetArgSlot` | `sub_4072D0` | `0x4072D0` (start only) | `Fable 3/engine/luavm.cpp:12038` |

| `KoreGetArgStringBytes` | `sub_407370` | `0x407370` (start only) | `Fable 3/engine/luavm.cpp:11990` |
| `KoreRegisterBuiltinName2` | `sub_407760` | `0x407760 – 0x4077D8` | `Fable 3/engine/luavm.cpp:518` |


| `KoreSlotPush` | `sub_407970` | `0x407970 – 0x4079FB` | `Fable 3/engine/luavm.cpp:11452`<br>`Fable 3/engine/luavm.cpp:11480` |

| `KoreSlotSet` | `sub_407A90` | `0x407A90 – 0x407BB3` | `Fable 3/engine/luavm.cpp:11500` |

| `KoreGetNumberArg` | `sub_408200` | `0x408200` (start only) | `Fable 3/engine/luavm.cpp:11982` |

| `ResetCsurfaceRecord` | `ResetCsurfaceRecord` (renamed from `sub_414F40`) | `0x414F40 – 0x414F81` | `Fable 3/engine/gamemain.cpp:4471` |

| `ResetCsurfaceRecordCTextureBase` | `ResetCsurfaceRecordCTextureBase` (renamed from `sub_415120`) | `0x415120 – 0x41515A` | `Fable 3/engine/gamemain.cpp:4561` |

| `ResetCsurfaceRecordCTexture` | `ResetCsurfaceRecordCTexture` (renamed from `sub_415190`) | `0x415190 – 0x4151E6` | `Fable 3/engine/gamemain.cpp:4495` |

| `CSurfaceReturnZero` | `CSurfaceReturnZero` (renamed from `sub_4151F0`) | `0x4151F0 – 0x4151F3` | `Fable 3/engine/gamemain.cpp:4514` |

| `CSurfaceVt2PlusFour` | `CSurfaceVt2PlusFour` (renamed from `sub_415200`) | `0x415200 – 0x41520B` | `Fable 3/engine/gamemain.cpp:4541` |

| `Vec4Set` | not stated — likely `sub_415350` | `0x415350 – 0x41537C` | `Fable 3/engine/gamemain.cpp:14393` |

| `F3Vector4Init` | `sub_4171A0` | `0x4171A0 – 0x417277` | `Fable 3/engine/luavm.cpp:12420` (call site: luavm.cpp:12561) |

| `SpeechBankRecordMountReloadDispatch` | `sub_42D3D0` (renamed) | `0x42D3D0 – 0x42D366` | `Fable 3/engine/gamemain_banks.cpp` |

| `SpeechBankVectorInsert` | `sub_42E790` (renamed) | `0x42E790 – 0x42E803` | `Fable 3/engine/gamemain_banks.cpp` |

| `SpeechBankVectorGrow` | `sub_42FD30` (renamed) | `0x42FD30 – 0x42FEF5` | `Fable 3/engine/gamemain_banks.cpp` |

| `SpeechBankThrowVectorTooLong` | `sub_430EE0` (renamed) | `0x430EE0 – 0x430F6A` | `Fable 3/engine/gamemain_banks.cpp` |

| `SpeechBankCopyRange` | `sub_432E10` (renamed) | `0x432E10 – 0x432E44` | `Fable 3/engine/gamemain_banks.cpp` |

| `SpeechBankShiftRange` | `sub_432E70` (renamed) | `0x432E70 – 0x432EA3` | `Fable 3/engine/gamemain_banks.cpp` |

| `SpeechBankFillRange` | `sub_432E50` (renamed) | `0x432E50 – 0x432E6E` | `Fable 3/engine/gamemain_banks.cpp` |

| `SpeechBankFillN` | `sub_42E850` (renamed) | `0x42E850 – 0x42E87C` | `Fable 3/engine/gamemain_banks.cpp` |

| `AudioBankVecAlloc` | not stated — likely `sub_4330B0` | `0x4330B0 – 0x4330BA` | `Fable 3/engine/luavm.cpp:10760` |

| `F3WStringFromAnsi` | `sub_4358A0` | `0x4358A0 – 0x43593D` | `Fable 3/engine/gamemain.cpp:20687`<br>`Fable 3/engine/gamemain.h:87` |

| `SpeechBankWideAssign` | `sub_435B20` | `0x435B20 – 0x435C0D` | `Fable 3/engine/gamemain.cpp:10698` |

| `SpeechBankWideResize` | `sub_436730` | `0x436730 – 0x4367E8` | `Fable 3/engine/gamemain_banks.cpp:3460`<br>`Fable 3/engine/gamemain_filesys.cpp:3584`<br>`Fable 3/engine/gamemain_gui.cpp:10355` |

| `WcharArrayAlloc` | `sub_405560` (renamed) | `0x405560 – 0x4055D9` | the `new wchar_t[n]` helper (`LHAlloc(2*n)` + `stdext::bad_alloc` overflow throw); called by `SpeechBankWideResize` 0x436730, `WcharVectorInsertGrow` 0x404E40, sub_5AEC70. Now also a file-local static function in `Fable 3/engine/gamemain_filesys.cpp` (the wide scratch-vector family below) |
| `WcharVectorResize` | `sub_1_404A80` (renamed) | `0x404A90 – 0x404AF0` | `Fable 3/engine/gamemain_filesys.cpp:7141` — the wide scratch-vector resize dispatch (the 2-byte twin of the DWORD `SpeechBankVectorGrow` family) |
| `WcharVectorInsertGrow` | `sub_1_404E30` (renamed) | `0x404E40 – 0x404FCB` | `Fable 3/engine/gamemain_filesys.cpp:7052` — the wide vector grow core (copy-back / grow-in-place / deep-grow arms) |
| `WcharVectorTruncate` | `sub_1_404DA0` (renamed) | `0x404DB0 – 0x404DFF` | `Fable 3/engine/gamemain_filesys.cpp:7006` — the resize erase arm (tail move-down + fill re-point + the `{a3, dest}` out pair) |
| `WcharFillN` | `sub_1_405120` (renamed) | `0x405130 – 0x405150` | `Fable 3/engine/gamemain_filesys.cpp:6954` — the count-fill leaf |
| `WcharThrowVectorTooLong` | `sub_1_405150` (renamed) | `0x405160 – 0x4051C3` | `Fable 3/engine/gamemain_filesys.cpp:6913` — the `"myvector<T> too long"` throw (noreturn) |
| `WcharCopyRange` | `sub_1_4054B0` (renamed) | `0x4054C0 – 0x4054EF` | `Fable 3/engine/gamemain_filesys.cpp:6937` — the memmove_s range leaf |
| `WcharFillRange` | `sub_1_4054E0` (renamed) | `0x4054F0 – 0x405510` | `Fable 3/engine/gamemain_filesys.cpp:6971` — the range-fill leaf |
| `WcharShiftRange` | `sub_1_405500` (renamed) | `0x405510 – 0x40552F` | `Fable 3/engine/gamemain_filesys.cpp:6989` — the memmove_s shift-back leaf |

| `SubNodeVectorReserve` | `sub_448670` | `0x448670 – 0x4486BF` | `Fable 3/engine/subnode.cpp:644` |

| `SetFadeRate` | `SetFadeRate` (already IDA-named) | `0x469ED0 – 0x469EED` | `Fable 3/engine/gamemain.cpp:18570` |

| `SharedSlotVecPush` | `sub_488910` | `0x488910 – 0x48896E` | `Fable 3/engine/XLip.cpp:3424` |

| `QwordLessThan` | `sub_4BA910` (renamed) | `0x4BA910 – 0x4BA934` | `Fable 3/engine/gamemain_package.cpp` |

| `GdbHashGrow` | not stated — likely `sub_50A160` | `0x50A160 – 0x50A213` | `Fable 3/engine/gamemain.cpp:7507` |

| `GdbFileReaderCtor` | not stated — likely `sub_50A540` | `0x50A540 – 0x50A5EB` | `Fable 3/engine/gamemain.cpp:7601` |

| `GdbReaderPublishSelfRefBlock` | `GdbReaderPublishSelfRefBlock` (renamed from `sub_50AA60`) | `0x50AA60 – 0x50AABF` | `Fable 3/engine/gamemain.cpp:8352` |

| `GdbReaderStateCtor` | not stated — likely `sub_50C740` | `0x50C740 – 0x50C781` | `Fable 3/engine/gamemain.cpp:7571` |

| `GdbStateEntryInsert` | `GdbStateEntryInsert` (renamed from `sub_50C9F0`) | `0x50C9F0 – 0x50CA47` | `Fable 3/engine/gamemain.cpp:8680` |

| `GdbStateEntryInsertWorker` | `GdbStateEntryInsertWorker` (renamed from `sub_50C8D0`) | `0x50C8D0 – 0x50C9E4` | `Fable 3/engine/gamemain.cpp:8626` |

| `GdbStateEntryRebase` | `GdbStateEntryRebase` (renamed from `sub_1_50C8A0`) | `0x50C8B0 – 0x50C8CB` | `Fable 3/engine/gamemain_videos.cpp:1096` |

| `SpanVectorResize` | `SpanVectorResize` (renamed from `sub_1_4F2410`) | `0x4F2420 – 0x4F24E4` | `Fable 3/engine/gamemain_videos.cpp:1073` |

| `SpanVectorReserve` | `SpanVectorReserve` (renamed from `sub_1_4F2640`) | `0x4F2650 – 0x4F2828` | `Fable 3/engine/gamemain_videos.cpp:1000` |

| `SpanVectorFill` | `SpanVectorFill` (renamed from `sub_1_4F2DF0`) | `0x4F2E00 – 0x4F2E2A` | `Fable 3/engine/gamemain_videos.cpp:950` |

| `SpanVectorMoveSpan` | `SpanVectorMoveSpan` (renamed from `sub_1_4F30B0`) | `0x4F30C0 – 0x4F30DE` | `Fable 3/engine/gamemain_videos.cpp:961` |

| `SpanVectorThrowTooLong` | `SpanVectorThrowTooLong` (renamed from `sub_1_480490`) | `0x4804A0 – 0x480529` | `Fable 3/engine/gamemain_videos.cpp:926` |

| `SpanVectorRangeCheck` | `SpanVectorRangeCheck` (renamed from `sub_1_4F2C60`; folded into `SpanVectorResize` in the code) | `0x4F2C70 – 0x4F2CD2` | `Fable 3/engine/gamemain_videos.cpp:1073` |

| `SpanVectorTailInsert` | `SpanVectorTailInsert` (renamed from `sub_1_4831C0`; folded into `SpanVectorResize` in the code) | `0x4831D0 – 0x48324B` | `Fable 3/engine/gamemain_videos.cpp:1073` |

| `NetSaveMapCtor11` | `sub_533920` | `0x533920 – 0x533950` | `Fable 3/engine/gamethread.cpp:1097` |

| `ManagerListCtor` | not stated — likely `sub_55B4F0` | `0x55B4F0 – 0x55B53A` | `Fable 3/engine/gamemain.cpp:14348` |

| `CManagerBase_NoOpRet0` | not stated — likely `sub_55D590` | `0x55D590 – 0x55D595` | `Fable 3/engine/manager.cpp:509` |

| `CManagerWin32_DtorBody` | not stated — likely `sub_55D5F0` | `0x55D5F0 – 0x55D63E` | `Fable 3/engine/manager.cpp:12` |

| `ReleaseManagerPair` | not stated — likely `sub_55D7C0` | `0x55D7C0 – 0x55D818` | `Fable 3/engine/manager.cpp:612` |

| `CManagerWin32_Dtor` | not stated — likely `sub_55D8B0` | `0x55D8B0 – 0x55D8D6` | `Fable 3/engine/manager.cpp:39` |

| `CWorkerWin32_Dtor` | not stated — likely `sub_55D8F0` | `0x55D8F0 – 0x55D913` | `Fable 3/engine/worker.cpp:57` |

| `CWorkerWin32_DtorBody` | not stated — likely `sub_55D930` | `0x55D930 – 0x55D9B3` | `Fable 3/engine/worker.cpp:22` |

| `SetInputManagerPair` | not stated — likely `sub_55D9C0` | `0x55D9C0 – 0x55DA27` | `Fable 3/engine/manager.cpp:162` |

| `DisposeInputManager` | not stated — likely `sub_55DAF0` | `0x55DAF0 – 0x55DB01` | `Fable 3/engine/manager.cpp:142` |

| `ReleaseWorkerPair` | not stated — likely `sub_55DB10` | `0x55DB10 – 0x55DB52` | `Fable 3/engine/worker.cpp:203` |

| `F3ListAppend` | `sub_55EAF0` | `0x55EAF0 – 0x55EF2A` | `Fable 3/engine/luavm.cpp:10693` |

| `ClearOptionalStartupScriptList` | `sub_55F120` | `0x55F120 – 0x55F192` | `Fable 3/engine/luavm.cpp:11113` |

| `F3ListBump` | `sub_55F1E0` | `0x55F1E0 – 0x55F2F2` | `Fable 3/engine/luavm.cpp:10669` |

| `F3InitXloCapsDefaults` | `sub_563700` | `0x563700 – 0x563732` | `Fable 3/engine/worker.cpp:3687` |

| `FreeDeviceFlushRequest` | not stated — likely `sub_5639E0` | `0x5639E0 – 0x563A08` | `Fable 3/engine/worker.cpp:5259` |

| `F3ReserveModeList` | not stated — likely `sub_563AE0` | `0x563AE0 – 0x563BED` | `Fable 3/engine/worker.cpp:2951` |

| `F3FnvHash` | not stated — likely `sub_56DFA0` | `0x56DFA0 – 0x56DFC5` | `Fable 3/engine/gamemain.cpp:20707` |

| `GetWideStringHash` | `sub_56DFD0` | `0x56DFD0 – 0x56E023` | `Fable 3/engine/gamemain.cpp:5919`<br>`Fable 3/engine/gamemain.cpp:20722`<br>`Fable 3/engine/gamemain.h:99` |

| `SpeechBankRecordBuild` | `sub_56E2A0` | `0x56E2A0 – 0x56E323` | `Fable 3/engine/gamemain.cpp:8938` |

| `RecordArrayAppend` | `RecordArrayAppend` | `0x56FB30 – 0x56FBA8` | `Fable 3/engine/gamemain_gui.cpp:944` |

| `BankCacheSlotReinit` | not stated — likely `sub_571BB0` | `0x571BB0 – 0x571BFF` | `Fable 3/engine/gamemain.cpp:9812` |

| `BankCacheRangeRelease` | not stated — likely `sub_573390` | `0x573390 – 0x5733BA` | `Fable 3/engine/gamemain.cpp:9709` |

| `BankCacheAllocElements` | not stated — likely `sub_575A00` | `0x575A00 – 0x575A6E` | `Fable 3/engine/gamemain.cpp:9793` |

| `BankCacheAppendRange` | not stated — likely `sub_5772D0` | `0x5772D0 – 0x57730E` | `Fable 3/engine/gamemain.cpp:9758` |

| `SortedMapNodeErase` | `sub_577D00` | `0x577D00` (start only) | `Fable 3/engine/gamemain.cpp:14919` |

| `SortedMapNodeTreeDestroy` | not stated — likely `sub_578660` | `0x578660 – 0x5786EE` | `Fable 3/engine/gamemain.cpp:14818` |

| `SortedMapTreeDestroy` | not stated — likely `sub_578A40` | `0x578A40 – 0x578A7D` | `Fable 3/engine/gamemain.cpp:15001` |

| `SortedMapEraseRange` | not stated — likely `sub_579190` | `0x579190 – 0x579275` | `Fable 3/engine/gamemain.cpp:14931` |

| `SortedMapHeadInit` | not stated — likely `sub_579280` | `0x579280 – 0x5792C4` | `Fable 3/engine/gamemain.cpp:14716` |

| `SortedMapIterFixup` | not stated — likely `sub_579A70` | `0x579A70 – 0x579AD1` | `Fable 3/engine/gamemain.cpp:14859` |

| `PoisonFirstFrameRegion` | not stated — likely `sub_590030` | `0x590030 – 0x5900EA` | `Fable 3/engine/gamemain.cpp:5106` |

| `QueryCsurfaceFormat` | not stated — likely `sub_5A2EF0` | `0x5A2EF0 – 0x5A2F60` | `Fable 3/engine/gamemain.cpp:4124` |

| `SetGraphicsProperty` | `sub_5A3080` | `0x5A3080 – 0x5A30C6` | `Fable 3/engine/gamemain.cpp:4861` |

| `F3ListRemoveTail` | not stated — likely `sub_5A4740` | `0x5A4740` (start only) | `Fable 3/engine/worker.cpp:5048` |

| `F3ObjectListAddNode` | not stated — likely `sub_5A47D0` | `0x5A47D0` (start only) | `Fable 3/engine/worker.cpp:5007` |

| `F3ListRemoveNode` | not stated — likely `sub_5A4840` | `0x5A4840 – 0x5A48C3` | `Fable 3/engine/worker.cpp:4921` |

| `F3ObjectListSizeAdd` | not stated — likely `sub_5A4A80` | `0x5A4A80` (start only) | `Fable 3/engine/worker.cpp:4986` |

| `InitNameMapTree` | `sub_5AA8F0` | `0x5AA8F0 – 0x5AA923` | `Fable 3/engine/namemap.cpp:598`<br>`Fable 3/engine/namemap.h:61` |

| `InitNameMapSentinel` | not stated — likely `sub_5AABE0` | `0x5AABE0 – 0x5AAC3C` | `Fable 3/engine/namemap.cpp:561` |

| `NameMapEraseRange` | `sub_5AB5F0` | `0x5AB5F0 – 0x5AB6BF` | `Fable 3/engine/namemap.cpp:475`<br>`Fable 3/engine/namemap.h:34` |

| `NameMapClearStatusTree` | `NameMapClearStatusTree` (renamed from `sub_5AA320`) | `0x5AA320 – 0x5AA36F` | `Fable 3/engine/namemap.cpp:1631`<br>`Fable 3/engine/namemap.h:141` |

| `NameMapClearHandlerTree` | `NameMapClearHandlerTree` (renamed from `sub_5AA080`) | `0x5AA080 – 0x5AA0CB` | `Fable 3/engine/namemap.cpp:1659`<br>`Fable 3/engine/namemap.h:151` |

| `Win32DeviceClearTrees` | no single address — the `Win32DeviceDeletingDtor` (0x5A9D50) pair (`NameMapClearStatusTree` + `NameMapClearHandlerTree`) | `0x5A9D50 – 0x5A9D8E` | `Fable 3/engine/gamemain_filesys.cpp:3774` |

| `Win32DeviceReportHandler` | `Win32DeviceReportHandler` (renamed from `sub_18C4460`; implemented) | `0x18C4460 – 0x18C450F` | `Fable 3/engine/gamemain_filesys.cpp:3849` |

| `NameMapSmallLowerBound` | `NameMapSmallLowerBound` (renamed from `sub_5AA0E0`; implemented) | `0x5AA0E0 – 0x5AA16A` | `Fable 3/engine/namemap.cpp:2094`<br>`Fable 3/engine/namemap.h:178` |

| `NameMapSmallFindOrInsert` | `NameMapSmallFindOrInsert` (renamed from `sub_5A9FE0`; implemented) | `0x5A9FE0 – 0x5AA07E` | `Fable 3/engine/namemap.cpp:2148`<br>`Fable 3/engine/namemap.h:166` |

| `NameMapRightmost` | `sub_5ABA20` | `0x5ABA20 – 0x5ABA3C` | `Fable 3/engine/namemap.cpp:84` |

| `NameMapLeftmost` | `sub_5ABA40` | `0x5ABA40 – 0x5ABA5B` | `Fable 3/engine/namemap.cpp:65` |

| `NameMapInsertHinted` | `sub_5AA950` | `0x5AA950 – 0x5AAB12` | `Fable 3/engine/namemap.cpp:987`<br>`Fable 3/engine/namemap.h:94` |

| `NameMapInsertNode` | `sub_5AB750` | `0x5AB750 – 0x5AB9D8` | `Fable 3/engine/namemap.cpp:677` |

| `NameMapInsertKeyValue` | `sub_5AB4F0` | `0x5AB4F0 – 0x5AB5E3` | `Fable 3/engine/namemap.cpp:867` |

| `NameMapNodeConstruct` | `sub_5ACBB0` | `0x5ACBB0 – 0x5ACC01` | `Fable 3/engine/namemap.cpp:630` |

| `NameMapLinkAtNode` | not stated — the `0x5AAA36` / `0x5AAAB4` tails of `sub_5AA950` | `0x5AAA36 – 0x5AAAE9` | `Fable 3/engine/namemap.cpp:949` |

| `NameMapIterPrev` | `sub_5AC7C0` | `0x5AC7C0 – 0x5AC848` | `Fable 3/engine/namemap.cpp:776` |

| `NameMapIterEqual` | `sub_5AAD40` | `0x5AAD40 – 0x5AAD68` | `Fable 3/engine/namemap.cpp:836` |

| `NameMapEraseNode` | `sub_5AC210` | `0x5AC210 – 0x5AC58F` | `Fable 3/engine/namemap.cpp:228` |

| `NameMapFreeSubtree` | `sub_5AC5C0` | `0x5AC5C0 – 0x5AC627` | `Fable 3/engine/namemap.cpp:218`<br>`Fable 3/engine/namemap.h:71` |

| `NameMapRotateLeft` | `sub_5AC630` | `0x5AC630 – 0x5AC67E` | `Fable 3/engine/namemap.cpp:88` |

| `NameMapRotateRight` | `sub_5AC680` | `0x5AC680 – 0x5AC6D1` | `Fable 3/engine/namemap.cpp:122` |

| `NameMapIterNext` | `sub_5AC850` | `0x5AC850 – 0x5AC8B3` | `Fable 3/engine/namemap.cpp:174`<br>`Fable 3/engine/namemap.h:46` |

| `NameMapAllocBlock` | not stated — likely `sub_5AD050` | `0x5AD050 – 0x5AD0CF` | `Fable 3/engine/namemap.cpp:515` |

| `F3DescInitSource` | `sub_5AF290` | `0x5AF290 – 0x5AF2D7` | `Fable 3/engine/gamemain.cpp:22185` |

| `Win32FileSystemGetPath` | `Win32FileSystemGetPath` (renamed from `sub_5AF5E0`) | `0x5AF5E0 – 0x5AF62F` | `Fable 3/engine/gamemain.cpp:5929` |

| `Win32FileSystemDeletingDtor` | `Win32FileSystemDeletingDtor` (renamed from `sub_5AF660`) | `0x5AF660` (start only) | `Fable 3/engine/gamemain.cpp:6366` |

| `ReleaseRecordRange` | `sub_5B17B0` | `0x5B17B0 – 0x5B17F5` | `Fable 3/engine/gamemain.cpp:21362` |
| `MemoryFileDeletingDtor` | `sub_5B5660` | `0x5B5670 – 0x5B5693` | IDA only — no C++ counterpart: the LHVFS::CMemoryFile vt[11] deleting dtor (`call` the sub_18A8D70 body, then the heap free on the flag), folded into `MemoryFileRelease` (`engine/gamemain_filesys.cpp:736`) in this build |

| `SharedRefAssign_0` | `sub_5B56A0` | `0x05B56A0 – 0x05B56CB` | `Fable 3/engine/gamemain_filesys.cpp:159` |


| `Win32FileAddRef` | `Win32FileAddRef` (renamed from `sub_5B5700`) | `0x5B5700` (start only) | `Fable 3/engine/gamemain.cpp:6032` |

| `Win32FileRelease` | `Win32FileRelease` (renamed from `sub_5B5740`) | `0x5B5740` (start only) | `Fable 3/engine/gamemain.cpp:6038` |

| `Win32FileQueryInterface` | `Win32FileQueryInterface` (renamed from `sub_5B57A0`) | `0x5B57A0 – 0x5B580C` | `Fable 3/engine/gamemain.cpp:6698` |
| `RequestAddRef` | `sub_5BE5F0` | `0x05BE5F0 – 0x05BE62E` | `Fable 3/engine/gamemain_filesys.cpp:212` |

| `RequestRelease` | `sub_5BE630` | `0x05BE630 – 0x05BE687` | `Fable 3/engine/gamemain_filesys.cpp:218` |

| `RequestQueryInterface` | `sub_5BE690` | `0x05BE690 – 0x05BE723` | `Fable 3/engine/IDA only (no C++ counterpart yet)` |

| `Win32CompletedRequestCtor` | `sub_5C1380` | `0x05C1380 – 0x05C13C4` | `Fable 3/engine/gamemain_filesys.cpp:568` |

| `Win32CompletedRequestIsReady` | `sub_5C13E0` | `0x5C13F0 – 0x5C13F6` | `Fable 3/engine/gamemain_filesys.cpp:423` |

| `Win32CompletedRequestGetSize` | `sub_5C1420` | `0x05C1420 – 0x05C1424` | `Fable 3/engine/gamemain_filesys.cpp:404` |

| `RequestUnsupported` | `sub_5C1440` | `0x5C1450 – 0x5C1456` | `Fable 3/engine/gamemain_filesys.cpp:367` |

| `Win32CompletedRequestDeletingDtor` | `sub_5C1520` | `0x05C1520 – 0x05C154B` | `Fable 3/engine/gamemain_filesys.cpp:434` |

| `RequestPublishOperation` | `sub_5C1670` | `0x05C1670 – 0x05C1695` | `Fable 3/engine/gamemain_filesys.cpp:235` |

| `RequestPublishOperationDup` | `sub_5C16A0` | `0x05C16A0 – 0x05C16C5` | `Fable 3/engine/IDA only (a byte-identical duplicate)` |

| `CompositeRequestDeletingDtor` | `sub_5C1B00` | `0x05C1B00 – 0x05C1B51` | `Fable 3/engine/gamemain_filesys.cpp:451` |

| `VectorReserveFiveSlots` | `sub_5C1C00` | `0x05C1C00 – 0x05C1CA7` | `Fable 3/engine/gamemain_filesys.cpp:302` |

| `VectorPushBackElement` | `sub_5C1D30` | `0x05C1D30 – 0x05C1DA9` | `Fable 3/engine/gamemain_filesys.cpp:328` |

| `VectorDestroyElements` | `sub_5C2850` | `0x05C2850 – 0x05C287D` | `Fable 3/engine/gamemain_filesys.cpp:279` |

| `VectorCopyElements` | `sub_5C2C50` | `0x05C2C50 – 0x05C2C96` | `Fable 3/engine/gamemain_filesys.cpp:259` |


| `Win32FileDeletingDtor` | `Win32FileDeletingDtor` (renamed from `sub_5C1550`) | `0x05C1550 – 0x05C1573` | `Fable 3/engine/gamemain_filesys.cpp:1075` |

| `WinMain` | not stated — likely `sub_5CF170` | `0x5CF170 – 0x5CF2E1` | `Fable 3/main.cpp:93` |

| `KoreReleaseAllocRecords` | `sub_5D2950` | `0x5D2950 – 0x5D29C0` | `Fable 3/engine/luavm.cpp:3909` |

| `KoreProfileIntegerKey` | `sub_5D2FB0` | `0x5D2FB0 – 0x5D301A` | `Fable 3/engine/luavm.cpp:4495` |

| `KoreGlobalRowHash` | `sub_5D30B0` | `0x5D30B0 – 0x5D3115` | `Fable 3/engine/luavm.cpp:4027` |

| `KoreRowRelocateHash` | `sub_5D3120` | `0x5D3120 – 0x5D3188` | `Fable 3/engine/luavm.cpp:4477` |

| `KoreInitHashTable` | `sub_5D3190` | `0x5D3190 – 0x5D3206` | `Fable 3/engine/luavm.cpp:1922` |

| `KoreArraySet` | `sub_5D3210` | `0x5D3210 – 0x5D3278` | `Fable 3/engine/luavm.cpp:2028` |

| `KoreLookupStringTable` | `sub_5D3370` | `0x5D3370 – 0x5D33DD` | `Fable 3/engine/luavm.cpp:755` |

| `KoreNextHashGlobal` | `sub_5D34E0` | `0x5D34E0 – 0x5D3587` | `Fable 3/engine/luavm.cpp:4844` |

| `KoreNextDenseGlobal` | `sub_5D3590` | `0x5D3590 – 0x5D363E` | `Fable 3/engine/luavm.cpp:4880` |

| `KoreFindEmptyRow` | `sub_5D3640` | `0x5D3640 – 0x5D3676` | `Fable 3/engine/luavm.cpp:4455` |

| `KoreFindFreeBlock` | `sub_5D3680` | `0x5D3680 – 0x5D372D` | `Fable 3/engine/luavm.cpp:608` |

| `KoreFindGlobalStringRow` | `sub_5D3730` | `0x5D3730 – 0x5D37AA` | `Fable 3/engine/luavm.cpp:4045` |

| `KoreScanResizeProfile` | `sub_5D37B0` | `0x5D37B0 – 0x5D3806` | `Fable 3/engine/luavm.cpp:4525` |

| `KoreHeapPanic` | `sub_5D56D0` | `0x5D56D0 – 0x5D5704` | `Fable 3/engine/luavm.cpp:2520` |

| `KoreMarkNodeRefs` | `sub_5D5840` | `0x5D5840 – 0x5D5971` | `Fable 3/engine/luavm.cpp:3264` |

| `KoreSweepAllocNodes` | `sub_5D5980` | `0x5D5980 – 0x5D59D5` | `Fable 3/engine/luavm.cpp:3965` |

| `KoreMarkAllocTree` | `sub_5D59E0` | `0x5D59E0 – 0x5D5A1D` | `Fable 3/engine/luavm.cpp:3859` |

| `KoreDeallocAllocNode` | `sub_5D5B20` | `0x5D5B20 – 0x5D5D1E` | `Fable 3/engine/luavm.cpp:2546` |

| `KoreDrainFreeList` | `sub_5D5D30` | `0x5D5D30 – 0x5D5DCD` | `Fable 3/engine/luavm.cpp:2643` |

| `KoreRehashAllocNode` | `sub_5D6C10` | `0x5D6C10 – 0x5D6DD2` | `Fable 3/engine/luavm.cpp:5146` |

| `KoreVmAllocFreeAligned` | `sub_5D7970` | `0x5D7970 – 0x5D79B2` | `Fable 3/engine/luavm.cpp:136` |

| `KoreReturnsOne` | `sub_5D7A10` | `0x5D7A10 – 0x5D7A16` | `Fable 3/engine/luavm.cpp:158` |

| `KoreSetupContinuation` | `sub_5D7F50` | `0x5D7F50 – 0x5D7FC5` | `Fable 3/engine/luavm.cpp:353` |

| `KorePopNumberValue` | `sub_5D93D0` | `0x5D93D0` (start only) | `Fable 3/engine/luavm.cpp:12055` |

| `KoreFindFirstFreeAlloc` | `sub_5D97E0` | `0x5D97E0 – 0x5D9937` | `Fable 3/engine/luavm.cpp:639` |

| `KoreFindGlobalRow` | `sub_5D9940` | `0x5D9940 – 0x5D9A86` | `Fable 3/engine/luavm.cpp:4077` |

| `KoreFlagAllocRefs` | `sub_5D9F80` | `0x5D9F80 – 0x5D9FBE` | `Fable 3/engine/luavm.cpp:2702` |

| `KoreRehashAllocTable` | `sub_5D9FC0` | `0x5D9FC0 – 0x5DA09C` | `Fable 3/engine/luavm.cpp:5242` |

| `KoreSwapTableContext` | `sub_5DA0A0` | `0x5DA0A0 – 0x5DA14F` | `Fable 3/engine/luavm.cpp:926` |

| `KoreDetachHeap` | `sub_5DA150` | `0x5DA150 – 0x5DA1C0` | `Fable 3/engine/luavm.cpp:9009` |

| `KoreHeapBlockAlloc` | `sub_5DA1C0` | `0x5DA1C0 – 0x5DA238` | `Fable 3/engine/luavm.cpp:5523` |

| `KoreAllocTableParts` | `sub_5DA240` | `0x5DA240 – 0x5DA40A` | `Fable 3/engine/luavm.cpp:1827` |

| `KoreVmAlloc` | `sub_5DA4F0` | `0x5DA4F0 – 0x5DA5B5` | `Fable 3/engine/luavm.cpp:5579` |

| `KoreFinalizeVM` | `sub_5DA690` | `0x5DA690 – 0x5DA6D2` | `Fable 3/engine/luavm.cpp:8979` |

| `KoreMinExpandSize` | `sub_5DBFC0` | `0x5DBFC0 – 0x5DBFD7` | `Fable 3/engine/luavm.cpp:163` |

| `KoreValueArraySlot` | `sub_5DC450` | `0x5DC450 – 0x5DC49E` | `Fable 3/engine/luavm.cpp:11650` |

| `KoreForEachAllocNode` | `sub_5DC610` | `0x5DC610 – 0x5DC721` | `Fable 3/engine/luavm.cpp:3832` |

| `KoreReallocValueStack` | `sub_5DD730` | `0x5DD730 – 0x5DD87F` | `Fable 3/engine/luavm.cpp:1749` |

| `KoreNextGlobalByKey` | `sub_5DDBD0` | `0x5DDBD0 – 0x5DDE1A` | `Fable 3/engine/luavm.cpp:4914` |

| `KoreAllocHashTable` | `sub_5DDC90` | `0x5DDC90 – 0x5DDD6E` | `Fable 3/engine/luavm.cpp:1957` |

| `KoreAppendAllocRecord` | `sub_5DDDD0` | `0x5DDDD0 – 0x5DDE1A` | `Fable 3/engine/luavm.cpp:2993` |

| `KoreLookupInternedString` | `sub_5DDE20` | `0x5DDE20 – 0x5DDE86` | `Fable 3/engine/luavm.cpp:904` |

| `KoreRegisterBuiltinTable` | `sub_5DE9D0` | `0x5DE9D0 – 0x5DEA6A` | `Fable 3/engine/luavm.cpp:359` |

| `KoreSetupRecordTableBuffers` | `sub_5DEA70` | `0x5DEA70 – 0x5DEAC6` | `Fable 3/engine/luavm.cpp:5682` |

| `KoreBuildRecordTable` | `sub_5DEAD0` | `0x5DEAD0 – 0x5DEB6D` | `Fable 3/engine/luavm.cpp:5708` |

| `KoreDumpVMStats` | `sub_5DEB70` | `0x5DEB70 – 0x5DEC12` | `Fable 3/engine/luavm.cpp:725` |

| `KorePushEmptyTable` | not stated — likely `sub_5DEC20` | `0x5DEC20 – 0x5DEC4D` | `Fable 3/engine/luavm.cpp:11265` |

| `KoreGlobalGetByIntPair` | `sub_5DF650` | `0x5DF650` (start only) | `Fable 3/engine/luavm.cpp:11646` |

| `KoreNextGlobal` | `sub_5DF6B0` | `0x5DF6B0 – 0x5DF73A` | `Fable 3/engine/luavm.cpp:4935` |

| `KoreInitAllocNode8` | `sub_5DF740` | `0x5DF740 – 0x5DF9C6` | `Fable 3/engine/luavm.cpp:2718` |

| `KoreInitAllocNode9` | `sub_5DF9F0` | `0x5DF9F0 – 0x5DFB80` | `Fable 3/engine/luavm.cpp:3363` |

| `KoreInitAllocNode10` | `sub_5DFB80` | `0x5DFB80 – 0x5DFCD7` | `Fable 3/engine/luavm.cpp:3498` |

| `KoreInitAllocNode12` | `sub_5DFCE0` | `0x5DFCE0 – 0x5DFE81` | `Fable 3/engine/luavm.cpp:3594` |

| `KoreAllocRecordTable` | `sub_5DFE90` | `0x5DFE90 – 0x5DFEB9` | `Fable 3/engine/luavm.cpp:5746` |

| `KoreAdoptAllocNode` | `sub_5E0A00` | `0x5E0A00 – 0x5E0ACE` | `Fable 3/engine/luavm.cpp:2894` |

| `KoreReadoptAllocEntry` | `sub_5E0B00` | `0x5E0B00 – 0x5E0C27` | `Fable 3/engine/luavm.cpp:2933` |

| `KoreInitAllocNode5` | `sub_5E0C30` | `0x5E0C30 – 0x5E0ED8` | `Fable 3/engine/luavm.cpp:3015` |

| `KoreInitAllocNode7` | `sub_5E1770` | `0x5E1770 – 0x5E189B` | `Fable 3/engine/luavm.cpp:3187` |

| `KoreLookupSlotByIndex` | `sub_5E18A0` | `0x5E18A0 – 0x5E1957` | `Fable 3/engine/luavm.cpp:11526` |

| `KoreBuiltinValueMetaSlotWrite` | `sub_5E1960` | `0x5E1960 – 0x5E196B` | `Fable 3/engine/luavm.cpp:11695` |

| `KoreInitAllocNode` | `sub_5E21E0` | `0x5E21E0 – 0x5E229F` | `Fable 3/engine/luavm.cpp:3716` |

| `KoreInitAllocList` | `sub_5E22D0` | `0x5E22D0 – 0x5E2331` | `Fable 3/engine/luavm.cpp:3760` |

| `KoreInitAllocTable` | `sub_5E2340` | `0x5E2340 – 0x5E23B6` | `Fable 3/engine/luavm.cpp:3796` |

| `KoreTableResize` | `sub_5E3F20` | `0x5E3F20 – 0x5E406F` | `Fable 3/engine/luavm.cpp:4568` |

| `KoreTableEnsureRow` | `sub_5E5040` | `0x5E5040 – 0x5E52AB` | `Fable 3/engine/luavm.cpp:4680` |

| `KoreTableSet` | `sub_5E7400` | `0x5E7400 – 0x5E7521` | `Fable 3/engine/luavm.cpp:4780` |

| `KoreRebindAllocNodes` | `sub_5E8220` | `0x5E8220 – 0x5E83D9` | `Fable 3/engine/luavm.cpp:4962` |

| `KoreReturnFromClosure` | `sub_5E8FA0` | `0x5E8FA0 – 0x5E9142` | `Fable 3/engine/luavm.cpp:6980` |

| `KoreReleaseAllocNode` | `sub_5ED860` | `0x5ED860 – 0x5ED90E` | `Fable 3/engine/luavm.cpp:8888` |

| `KoreFreeAllocList` | `sub_5ED910` | `0x5ED910 – 0x5ED97E` | `Fable 3/engine/luavm.cpp:8943` |

| `KoreReassignAllocHeap` | `sub_5ED980` | `0x5ED980 – 0x5EDAB2` | `Fable 3/engine/luavm.cpp:5042` |

| `KoreHeapInitGrow` | `sub_5EDAC0` | `0x5EDAC0 – 0x5EDDB7` | `Fable 3/engine/luavm.cpp:5312` |

| `DestroyLuaModuleBody` | `sub_5EDFE0` | `0x5EDFE0 – 0x5EE03C` | `Fable 3/engine/luavm.cpp:9051` |

| `KoreGrowRegistry` | `sub_5EE150` | `0x5EE150 – 0x5EE196` | `Fable 3/engine/luavm.cpp:5552` |

| `KoreModuleSetParam` | `sub_5EE1A0` | `0x5EE1A0 – 0x5EE2D4` | `Fable 3/engine/luavm.cpp:384` |

| `KoreVmHeapAlloc` | `sub_5EEAE0` | `0x5EEAE0 – 0x5EEBA3` | `Fable 3/engine/luavm.cpp:5628` |

| `KoreInternStateName` | `sub_5EF690` | `0x5EF690 – 0x5EF8A3` | `Fable 3/engine/luavm.cpp:366` |

| `KoreInitModuleConfig` | `sub_5F1BB0` | `0x5F1BB0 – 0x5F1C2E` | `Fable 3/engine/luavm.cpp:211` |

| `KoreVmAllocExpand` | `sub_5F6420` | `0x5F6420 – 0x5F64A5` | `Fable 3/engine/luavm.cpp:5487` |

| `KoreBuildValueStack` | `sub_5F7CB0` | `0x5F7CB0 – 0x5F7D0F` | `Fable 3/engine/luavm.cpp:243` |

| `KoreDebugTrackAppend` | `sub_5F7D80` | `0x5F7D80 – 0x5F7E0F` | `Fable 3/engine/luavm.cpp:2062` |

| `KoreDebugMarkDirty` | `sub_5F7E10` | `0x5F7E10 – 0x5F7E6F` | `Fable 3/engine/luavm.cpp:4651` |

| `KoreCreateLuaModule` | `sub_5F7FA0` | `0x5F7FA0 – 0x5F81C5` | `Fable 3/engine/luavm.cpp:267` |

| `KorePushClosureValue` | `sub_5FA400` | `0x5FA400 – 0x5FA507` | `Fable 3/engine/luavm.cpp:377` |

| `KoreValueArraySet` | `sub_5FC530` | `0x5FC530 – 0x5FC54A` | `Fable 3/engine/luavm.cpp:11442` |

| `KoreRegisterLuaCallback` | `sub_5FD2D0` | `0x5FD2D0 – 0x5FD30B` | `Fable 3/engine/luavm.cpp:439` |

| `KoreStructFindSlot` | `sub_606AE0` | `0x606AE0 – 0x606B10` | `Fable 3/engine/luavm.cpp:6439` |

| `KoreRegistryLookup` | `sub_60C5E0` | `0x60C5E0 – 0x60C689` | `Fable 3/engine/luavm.cpp:791` |

| `KoreEnsureBackingTable` | `sub_610CA0` | `0x610CA0 – 0x610D1E` | `Fable 3/engine/luavm.cpp:1995` |

| `KoreStructEnsureBackingTable` | `sub_6112D0` | `0x6112D0 – 0x611353` | `Fable 3/engine/luavm.cpp:6749` |

| `KoreStructSetFloat` | `sub_612A80` | `0x612A80 – 0x612AB0` | `Fable 3/engine/luavm.cpp:6786` |

| `KoreSetInstanceField` | `sub_6146A0` | `0x6146A0 – 0x6146E4` | `Fable 3/engine/luavm.cpp:6824` |

| `OnCreateDevice` | not stated — likely `sub_6152F0` | `0x6152F0 – 0x615336` | `Fable 3/engine/xlo_device.cpp:27` |

| `OnResetDevice` | not stated — likely `sub_615340` | `0x615340 – 0x61537D` | `Fable 3/engine/xlo_device.cpp:51` |

| `GameThread` | not stated — likely `sub_615380` | `0x615380 – 0x615740` | `Fable 3/engine/gamethread.cpp:1876` |

| `RunGame` | not stated — likely `sub_615740` | `0x615740 – 0x6157F9` | `Fable 3/engine/engine.cpp:38` |

| `JmpLHFree` | not stated — likely `sub_615870` | `0x615870 – 0x615875` | `Fable 3/engine/gamethread.cpp:59` |

| `SetApplicationName` | `sub_615B30` | `0x615B30 – 0x615B40` | `Fable 3/engine/luavm.cpp:10266` |

| `SetInitialWorldName` | `sub_615B80` | `0x615B80 – 0x615B90` | `Fable 3/engine/luavm.cpp:10268` |

| `SetInitialLevelName` | `sub_615B90` | `0x615B90 – 0x615BA0` | `Fable 3/engine/luavm.cpp:10270` |

| `SetInitialScenarioName` | `sub_615BA0` | `0x615BA0 – 0x615BB0` | `Fable 3/engine/luavm.cpp:10272` |

| `SetInitialStartPointName` | `sub_615BB0` | `0x615BB0 – 0x615BC0` | `Fable 3/engine/luavm.cpp:10274` |

| `SetInitialSaveGameName` | `sub_615BC0` | `0x615BC0 – 0x615BD0` | `Fable 3/engine/luavm.cpp:10276` |

| `SetInitialClientSaveGameName` | `sub_615BD0` | `0x615BD0 – 0x615BE0` | `Fable 3/engine/luavm.cpp:10278` |

| `SetGameflowScriptEnum` | `sub_615BE0` | `0x615BE0 – 0x615BF0` | `Fable 3/engine/luavm.cpp:10280` |

| `SetGameflowScriptState` | `sub_615BF0` | `0x615BF0 – 0x615C00` | `Fable 3/engine/luavm.cpp:10282` |

| `SetGUIWorldName` | `sub_615C00` | `0x615C00 – 0x615C10` | `Fable 3/engine/luavm.cpp:10284` |

| `SetGUILevelName` | `sub_615C10` | `0x615C10 – 0x615C20` | `Fable 3/engine/luavm.cpp:10286` |

| `SetGUIScenarioName` | `sub_615C20` | `0x615C20 – 0x615C30` | `Fable 3/engine/luavm.cpp:10288` |

| `SetGUIStartPointName` | `sub_615C30` | `0x615C30 – 0x615C40` | `Fable 3/engine/luavm.cpp:10290` |

| `SetPVPWorldName` | `sub_615C40` | `0x615C40 – 0x615C50` | `Fable 3/engine/luavm.cpp:10292` |

| `SetPVPLevelName` | `sub_615C50` | `0x615C50 – 0x615C60` | `Fable 3/engine/luavm.cpp:10294` |

| `SetPVPScenarioName` | `sub_615C60` | `0x615C60 – 0x615C70` | `Fable 3/engine/luavm.cpp:10296` |

| `SetPVPStartPointName` | `sub_615C70` | `0x615C70 – 0x615C80` | `Fable 3/engine/luavm.cpp:10298` |

| `SetFrontEndWorldName` | `sub_615C80` | `0x615C80 – 0x615C90` | `Fable 3/engine/luavm.cpp:10300` |

| `SetFrontEndLevelName` | `sub_615C90` | `0x615C90 – 0x615CA0` | `Fable 3/engine/luavm.cpp:10302` |

| `SetFrontEndScenarioName` | `sub_615CA0` | `0x615CA0 – 0x615CB0` | `Fable 3/engine/luavm.cpp:10304` |

| `SetFrontEndStartPointName` | `sub_615CB0` | `0x615CB0 – 0x615CC0` | `Fable 3/engine/luavm.cpp:10306` |

| `IsToStartGameflow` | `sub_615D60` | `0x615D60 – 0x615D65` | `Fable 3/engine/luavm.cpp:10330` |

| `IsToStartPVPMode` | `sub_615D70` | `0x615D70 – 0x615D75` | `Fable 3/engine/luavm.cpp:10332` |

| `GetDemoMode` | `sub_615D90` | `0x615D90 – 0x615D95` | `Fable 3/engine/luavm.cpp:10334` |

| `EngineLuaNoop_615DA0` | `nullsub_4` | `0x615DA0 – 0x615DA1` | `Fable 3/engine/luavm.cpp:10466` |

| `SetRunFromDVD` | `sub_615DE0` | `0x615DE0 – 0x615DE9` | `Fable 3/engine/luavm.cpp:10434` |

| `SetIgnoreCheckLocalDLCVersionFile` | `sub_615DF0` | `0x615DF0 – 0x615DF9` | `Fable 3/engine/luavm.cpp:10436` |

| `EngineLuaNoop_615F30` | `nullsub_5` | `0x615F30 – 0x615F31` | `Fable 3/engine/luavm.cpp:10464` |

| `SetInitialHeroEntityName` | `sub_615FC0` | `0x615FC0 – 0x615FD0` | `Fable 3/engine/luavm.cpp:10308` |

| `SetInitialHenchmanEntityName` | `sub_615FD0` | `0x615FD0 – 0x615FE0` | `Fable 3/engine/luavm.cpp:10310` |

| `SetInitialHeroMeleeWeapon` | `sub_615FE0` | `0x615FE0 – 0x615FF0` | `Fable 3/engine/luavm.cpp:10312` |

| `SetInitialHeroRangedWeapon` | `sub_615FF0` | `0x615FF0 – 0x616000` | `Fable 3/engine/luavm.cpp:10314` |

| `SetInitialHenchmanMeleeWeapon` | `sub_616000` | `0x616000 – 0x616010` | `Fable 3/engine/luavm.cpp:10316` |

| `SetInitialHenchmanRangedWeapon` | `sub_616010` | `0x616010 – 0x616020` | `Fable 3/engine/luavm.cpp:10318` |

| `SetInitialHeroScriptTypeIdentifier` | `sub_616020` | `0x616020 – 0x616030` | `Fable 3/engine/luavm.cpp:10320` |

| `SetOverriddenDogCharacterRecordName` | `sub_616030` | `0x616030 – 0x616040` | `Fable 3/engine/luavm.cpp:10322` |

| `SetOverriddenClientDogCharacterRecordName` | `sub_616040` | `0x616040 – 0x616050` | `Fable 3/engine/luavm.cpp:10324` |

| `GetApplicationName` | `sub_616070` | `0x616070 – 0x616075` | `Fable 3/engine/luavm.cpp:10336` |

| `GetScreenResolution` | `sub_616080` | `0x616080 – 0x616085` | `Fable 3/engine/luavm.cpp:10338` |

| `GetAIScriptName` | `sub_6160A0` | `0x6160A0 – 0x6160A5` | `Fable 3/engine/luavm.cpp:10340` |

| `GetCameraScriptName` | `sub_6160B0` | `0x6160B0 – 0x6160B5` | `Fable 3/engine/luavm.cpp:10342` |

| `GetQuestScriptName` | `sub_6160C0` | `0x6160C0 – 0x6160C5` | `Fable 3/engine/luavm.cpp:10344` |

| `GetGeneralSetupScriptName` | `sub_6160D0` | `0x6160D0 – 0x6160D5` | `Fable 3/engine/luavm.cpp:10346` |

| `GetInitialWorldName` | `sub_6160E0` | `0x6160E0 – 0x6160E5` | `Fable 3/engine/luavm.cpp:10348` |

| `GetInitialLevelName` | `sub_6160F0` | `0x6160F0 – 0x6160F5` | `Fable 3/engine/luavm.cpp:10350` |

| `GetInitialScenarioName` | `sub_616100` | `0x616100 – 0x616105` | `Fable 3/engine/luavm.cpp:10352` |

| `GetInitialStartPointName` | `sub_616110` | `0x616110 – 0x616115` | `Fable 3/engine/luavm.cpp:10354` |

| `GetInitialSaveGameName` | `sub_616120` | `0x616120 – 0x616125` | `Fable 3/engine/luavm.cpp:10356` |

| `GetInitialClientSaveGameName` | `sub_616130` | `0x616130 – 0x616135` | `Fable 3/engine/luavm.cpp:10358` |

| `GetGameflowScriptEnum` | `sub_616140` | `0x616140 – 0x616145` | `Fable 3/engine/luavm.cpp:10360` |

| `GetGameflowScriptState` | `sub_616150` | `0x616150 – 0x616155` | `Fable 3/engine/luavm.cpp:10362` |

| `GetGUIWorldName` | `sub_616160` | `0x616160 – 0x616165` | `Fable 3/engine/luavm.cpp:10364` |

| `GetGUILevelName` | `sub_616170` | `0x616170 – 0x616175` | `Fable 3/engine/luavm.cpp:10366` |

| `GetGUIScenarioName` | `sub_616180` | `0x616180 – 0x616185` | `Fable 3/engine/luavm.cpp:10368` |

| `GetGUIStartPointName` | `sub_616190` | `0x616190 – 0x616195` | `Fable 3/engine/luavm.cpp:10370` |

| `GetPVPWorldName` | `sub_6161A0` | `0x6161A0 – 0x6161A5` | `Fable 3/engine/luavm.cpp:10372` |

| `GetPVPLevelName` | `sub_6161B0` | `0x6161B0 – 0x6161B5` | `Fable 3/engine/luavm.cpp:10374` |

| `GetPVPScenarioName` | `sub_6161C0` | `0x6161C0 – 0x6161C5` | `Fable 3/engine/luavm.cpp:10376` |

| `GetPVPStartPointName` | `sub_6161D0` | `0x6161D0 – 0x6161D5` | `Fable 3/engine/luavm.cpp:10378` |

| `GetFrontEndWorldName` | `sub_6161E0` | `0x6161E0 – 0x6161E5` | `Fable 3/engine/luavm.cpp:10380` |

| `GetFrontEndLevelName` | `sub_6161F0` | `0x6161F0 – 0x6161F5` | `Fable 3/engine/luavm.cpp:10382` |

| `GetFrontEndScenarioName` | `sub_616200` | `0x616200 – 0x616205` | `Fable 3/engine/luavm.cpp:10384` |

| `GetFrontEndStartPointName` | `sub_616210` | `0x616210 – 0x616215` | `Fable 3/engine/luavm.cpp:10386` |

| `GetControlSystemRecordName` | `sub_616230` | `0x616230 – 0x616235` | `Fable 3/engine/luavm.cpp:10388` |

| `GetInitialHeroEntityName` | `sub_616240` | `0x616240 – 0x616245` | `Fable 3/engine/luavm.cpp:10390` |

| `GetInitialHenchmanEntityName` | `sub_616250` | `0x616250 – 0x616255` | `Fable 3/engine/luavm.cpp:10392` |

| `GetInitialHeroMeleeWeapon` | `sub_616260` | `0x616260 – 0x616265` | `Fable 3/engine/luavm.cpp:10394` |

| `GetInitialHeroRangedWeapon` | `sub_616270` | `0x616270 – 0x616275` | `Fable 3/engine/luavm.cpp:10396` |

| `GetInitialHenchmanMeleeWeapon` | `sub_616280` | `0x616280 – 0x616285` | `Fable 3/engine/luavm.cpp:10398` |

| `GetInitialHenchmanRangedWeapon` | `sub_616290` | `0x616290 – 0x616295` | `Fable 3/engine/luavm.cpp:10400` |

| `GetInitialHeroScriptTypeIdentifier` | `sub_6162A0` | `0x6162A0 – 0x6162A5` | `Fable 3/engine/luavm.cpp:10402` |

| `GetOverriddenDogCharacterRecordName` | `sub_6162B0` | `0x6162B0 – 0x6162B5` | `Fable 3/engine/luavm.cpp:10404` |

| `GetOverriddenClientDogCharacterRecordName` | `sub_6162C0` | `0x6162C0 – 0x6162C5` | `Fable 3/engine/luavm.cpp:10406` |

| `GetMillisecondsToWaitForLuaDebugger` | `sub_6162D0` | `0x6162D0 – 0x6162D5` | `Fable 3/engine/luavm.cpp:10408` |

| `IsReleaseBuild` | `sub_6162E0` | `0x6162E0 – 0x6162E5` | `Fable 3/engine/luavm.cpp:10410` |

| `GetUseRetailFrontEnd` | `sub_6162F0` | `0x6162F0 – 0x6162F5` | `Fable 3/engine/luavm.cpp:10412` |

| `SetStartMusicAndAtmosOnLevelLoad` | `sub_616300` | `0x616300 – 0x616309` | `Fable 3/engine/luavm.cpp:10444` |

| `SetOpeningLoadingScreen` | `sub_616320` | `0x616320 – 0x616329` | `Fable 3/engine/luavm.cpp:10440` |

| `EngineLuaNoop_616380` | `nullsub_6` | `0x616380 – 0x616381` | `Fable 3/engine/luavm.cpp:10462` |

| `SetAllowAllSkipStates` | `sub_616390` | `0x616390 – 0x616399` | `Fable 3/engine/luavm.cpp:10442` |

| `SetVSync` | `sub_616400` | `0x616400 – 0x616409` | `Fable 3/engine/luavm.cpp:10446` |

| `SetVSyncThreshold` | `sub_616410` | `0x616410 – 0x616415` | `Fable 3/engine/luavm.cpp:10454` |

| `SetMSToShowLegalScreen` | `sub_616440` | `0x616440 – 0x616445` | `Fable 3/engine/luavm.cpp:10456` |

| `SetPresentationInterval` | `sub_616450` | `0x616450 – 0x616455` | `Fable 3/engine/luavm.cpp:10458` |

| `SpotCheckSuccessful_1` | `sub_616470` | `0x616470 – 0x616482` | `Fable 3/engine/luavm.cpp:10420` |

| `SpotCheckSuccessful_2` | `sub_616490` | `0x616490 – 0x6164A2` | `Fable 3/engine/luavm.cpp:10422` |

| `SpotCheckSuccessful_3` | `sub_6164B0` | `0x6164B0 – 0x6164C2` | `Fable 3/engine/luavm.cpp:10424` |

| `SpotCheckSuccessful_4` | `sub_6164D0` | `0x6164D0 – 0x6164E2` | `Fable 3/engine/luavm.cpp:10426` |

| `SpotCheckSuccessful_5` | `sub_6164F0` | `0x6164F0 – 0x616502` | `Fable 3/engine/luavm.cpp:10428` |

| `SpotCheckSuccessful_6` | `sub_616510` | `0x616510 – 0x616522` | `Fable 3/engine/luavm.cpp:10430` |

| `GetDifficultySetToHard` | `sub_616550` | `0x616550 – 0x616555` | `Fable 3/engine/luavm.cpp:10416` |

| `SetDoFinalMarketplaceOfferCheck` | `sub_616590` | `0x616590 – 0x616599` | `Fable 3/engine/luavm.cpp:10438` |

| `SetDevFrontendSignin` | `sub_616610` | `0x616610 – 0x616619` | `Fable 3/engine/luavm.cpp:10448` |

| `SetAllowMultiplayerJoining` | `sub_616620` | `0x616620 – 0x616629` | `Fable 3/engine/luavm.cpp:10450` |

| `SetDisableLiveFunctionality` | `sub_616630` | `0x616630 – 0x616639` | `Fable 3/engine/luavm.cpp:10452` |

| `IsLiveFunctionalityDisabled` | `sub_616640` | `0x616640 – 0x616645` | `Fable 3/engine/luavm.cpp:10414` |

| `SpeechBankMountReportError` | `sub_616660` | `0x616660 – 0x61669A` | `Fable 3/engine/gamemain_banks.cpp:3271` |

| `SetScreenResolution` | `sub_6166A0` | `0x6166A0 – 0x6166B5` | `Fable 3/engine/luavm.cpp:10326` |

| `SetLevelNameStartsWithACS` | `sub_6166C0` | `0x6166C0 – 0x6166FB` | `Fable 3/engine/luavm.cpp:10610` |

| `RunLuaStartupScripts` | `sub_616710` | `0x616710 – 0x616894` | `Fable 3/engine/luavm.cpp:11156` |

| `AddOptionalStartupScript` | `sub_6168A0` | `0x6168A0 – 0x616904` | `Fable 3/engine/luavm.cpp:10712` |

| `AddAudioBank` | `sub_616910` | `0x616910 – 0x6169C0` | `Fable 3/engine/luavm.cpp:10957` |

| `RegisterEngineLuaFunctions` | not stated — likely `sub_6169D0` | `0x6169D0 – 0x6171A5` | `Fable 3/engine/luavm.cpp:10988` |

| `KoreReleaseLookupPair` | `sub_6179D0` | `0x6179D0` (start only) | `Fable 3/engine/luavm.cpp:11879` |

| `F3ListProbe` | `sub_618960` | `0x618960 – 0x6189AC` | `Fable 3/engine/luavm.cpp:10630` |

| `AudioBankSlotDestroy` | not stated — likely `sub_618C10` | `0x618C10 – 0x618C59` | `Fable 3/engine/luavm.cpp:10850` |

| `AudioBankSlotCopyRange` | not stated — likely `sub_618F50` | `0x618F50 – 0x618F82` | `Fable 3/engine/luavm.cpp:10817` |

| `AudioBankSlotAppend` | not stated — likely `sub_619180` | `0x619180 – 0x6191A5` | `Fable 3/engine/luavm.cpp:10836` |

| `AudioBankRegistryAdd` | not stated — likely `sub_619520` | `0x619520 – 0x6195A2` | `Fable 3/engine/luavm.cpp:10932` |

| `GetLocaleEntry` | not stated — likely `sub_6195C0` | `0x6195C0 – 0x619850` | `Fable 3/common/common.cpp:871` |

| `JmpLHAllocAligned` | not stated — likely `sub_619990` | `0x619990 – 0x619995` | `Fable 3/common/common.cpp:171`<br>`Fable 3/common/common.h:51` |

| `JmpLHFreeAligned` | not stated — likely `sub_6199A0` | `0x6199A0 – 0x6199A5` | `Fable 3/common/common.cpp:229`<br>`Fable 3/common/common.h:57` |

| `ArmedPauseOnVMState` | `sub_6199C0` | `0x6199C0 – 0x619A61` | `Fable 3/engine/gamemain.cpp:19337` |

| `NetHeldCoopFailed` | `sub_619A70` | `0x619A70 – 0x619A8F` | `Fable 3/engine/gamemain.cpp:19414` |

| `GetGameEngine` | `sub_619A90` | `0x619A90 – 0x619A96` | `Fable 3/engine/gameengine.cpp:138`<br>`Fable 3/engine/gameengine.h:135` |

| `GetGameBuffer` | not stated — likely `sub_619AA0` | `0x619AA0 – 0x619AA6` | `Fable 3/engine/gamethread.cpp:77` |

| `RunGameLoop` | not stated — likely `sub_619D70` | `0x619D70 – 0x619DD3` | `Fable 3/engine/gamemain.cpp:5312` |

| `MultiplayerPauseOnVMState` | `sub_619DE0` | `0x619DE0 – 0x619FF1` | `Fable 3/engine/gamemain.cpp:19073` |
| `CGameEngineGetSerialiseTypesOwner` | `sub_61A2A0` | `0x61A2A0 – 0x61A2A7` | `Fable 3/engine/luavm.cpp:11067` |


| `GetDefaultResolution` | not stated — likely `sub_61A000` | `0x61A000 – 0x61A100` | `Fable 3/engine/gamemain.cpp:425`<br>`Fable 3/engine/gamemain.cpp:453` |

| `LoadGlobalGdbFiles` | not stated — likely `sub_61A100` | `0x61A100 – 0x61A211` | `Fable 3/engine/gamemain.cpp:7883` |

| `PauseGameOnVMState` | not stated — likely `sub_61A330` | `0x61A330 – 0x61A407` | `Fable 3/engine/gamemain.cpp:17656` |

| `ReinitEngineLua` | not stated — likely `sub_61A470` | `0x61A470 – 0x61A5D1` | `Fable 3/engine/luavm.cpp:38` |

| `InitParticleSystem` | `sub_61A5E0` | `0x61A5E0 – 0x61A7B6` | `Fable 3/engine/gamemain.cpp:19962`<br>`Fable 3/engine/gamemain.cpp:20229` |

| `RebuildGuiObject` | not stated — likely `sub_61A7C0` | `0x61A7C0 – 0x61A832` | `Fable 3/engine/gamemain.cpp:8342` |

| `SpeechBankRecordReload` | not stated — likely `sub_61A9B0` | `0x61A9B0 – 0x61AA1E` | `Fable 3/engine/gamemain.cpp:11015` |

| `DestroyComponentsExcept` | not stated — likely `sub_61AA90` | `0x61AA90 – 0x61ABA3` | `Fable 3/engine/gamethread.cpp:547` |

| `SpeechBankMount` | not stated — likely `sub_61ACA0` | `0x61ACA0 – 0x61AE6B` | `Fable 3/engine/gamemain.cpp:10550` |

| `CGameEngineCleanup` | not stated — likely `sub_61AE70` | `0x61AE70 – 0x61AF33` | `Fable 3/engine/gamethread.cpp:774` |

| `InitFrontendData` | not stated — likely `sub_61B090` | `0x61B090 – 0x61B66E` | `Fable 3/engine/gamemain.cpp:22412` |

| `AnimsBankMount` | `sub_61B730` | `0x61B730 – 0x61B851` | `Fable 3/engine/gamemain.cpp:8756` |

| `SpeechBankMountCallback` | `SpeechBankMountCallback` | `0x18EC4D0 – 0x18EC5C7` | `Fable 3/engine/gamemain_gui.cpp:1286` |

| `MountAnimsBank` | not stated — likely `sub_61B860` | `0x61B860 – 0x61B91A` | `Fable 3/engine/gamemain.cpp:9095` |

| `SpeechBankRecordMountCallback` | `sub_61B920` | `0x61B920 – 0x61B981` | `Fable 3/engine/gamemain.cpp:10647` |

| `SpeechBankRecordMount` | not stated — likely `sub_61B990` | `0x61B990 – 0x61BCB4` | `Fable 3/engine/gamemain.cpp:10791` |

| `CGameEngineShutdown` | not stated — likely `sub_61BE00` | `0x61BE00 – 0x61BFD6` | `Fable 3/engine/gamethread.cpp:610` |

| `MountVideoFile` | not stated — likely `sub_61BFE0` | `0x61BFE0 – 0x61C079` | `Fable 3/engine/gamemain.cpp:7460` |

| `SpeechBankTablePass` | not stated — likely `sub_61C080` | `0x61C080 – 0x61C119` | `Fable 3/engine/gamemain.cpp:11053` |

| `MountLipsyncBank` | not stated — likely `sub_61C170` | `0x61C170 – 0x61C236` | `Fable 3/engine/gamemain.cpp:9919` |

| `MountPermanentBanks` | not stated — likely `sub_61C320` | `0x61C320 – 0x61C521` | `Fable 3/engine/gamemain.cpp:11104` |

| `CGameEngineCtor` | not stated — likely `sub_61C530` | `0x61C530 – 0x61C66C` | `Fable 3/engine/gameengine.cpp:152`<br>`Fable 3/engine/gameengine.h:127` |

| `CGameEngineDestroy` | not stated — likely `sub_61C670` | `0x61C670 – 0x61CB62` | `Fable 3/engine/gamethread.cpp:1593` |

| `RunFrontEnd` | not stated — likely `sub_61CB70` | `0x61CB70 – 0x61D7D6` | `Fable 3/engine/gamemain.cpp:22638` |

| `ReleaseVideoFile` | not stated — likely `sub_61E230` | `0x61E230 – 0x61E241` | `Fable 3/engine/gamemain.cpp:7447` |

| `SubNodeIterEqual` | `sub_61E720` | `0x61E720 – 0x61E749` | `Fable 3/engine/subnode.cpp:911` |

| `SubNodeRightmost` | not stated — likely `sub_61E850` | `0x61E850 – 0x61E86C` | `Fable 3/engine/subnode.cpp:85` |

| `SubNodeLeftmost` | not stated — likely `sub_61E870` | `0x61E870 – 0x61E88B` | `Fable 3/engine/subnode.cpp:62` |

| `SubNodeRotateRight` | not stated — likely `sub_61E8B0` | `0x61E8B0 – 0x61E902` | `Fable 3/engine/subnode.cpp:190` |

| `BankTreeRightmost` | not stated — likely `sub_61E930` | `0x61E930 – 0x61E94B` | `Fable 3/engine/banktree.cpp:67` |

| `BankTreeLeftmost` | not stated — likely `sub_61E950` | `0x61E950 – 0x61E96A` | `Fable 3/engine/banktree.cpp:43` |

| `BankTreeRotateRight` | not stated — likely `sub_61E990` | `0x61E990 – 0x61E9DF` | `Fable 3/engine/banktree.cpp:129` |

| `SubNodeIterNext` | not stated — likely `sub_61EBC0` | `0x61EBC0 – 0x61EC23` | `Fable 3/engine/subnode.cpp:113` |

| `BankTreeIterNext` | not stated — likely `sub_61EC30` | `0x61EC30 – 0x61EC92` | `Fable 3/engine/banktree.cpp:167` |

| `BankCacheCopyRange` | not stated — likely `sub_61F940` | `0x61F940 – 0x61F98A` | `Fable 3/engine/gamemain.cpp:9723` |

| `SlotPairSet` | not stated — likely `sub_61FDE0` | `0x61FDE0 – 0x61FE34` | `Fable 3/engine/gamemain.cpp:5401` |

| `PauseDebugThunk` | `sub_61FEC0` | `0x61FEC0 – 0x61FF0B` | `Fable 3/engine/gamemain.cpp:18697` |

| `PauseDebugThunkRelease` | `sub_61FF10` | `0x61FF10 – 0x61FF4B` | `Fable 3/engine/gamemain.cpp:18841` |

| `SubNodeRotateLeft` | not stated — likely `sub_6208C0` | `0x6208C0 – 0x62090E` | `Fable 3/engine/subnode.cpp:151` |

| `BankTreeRotateLeft` | not stated — likely `sub_620910` | `0x620910 – 0x62095B` | `Fable 3/engine/banktree.cpp:90` |

| `CGameEngineClearNodeList` | not stated — likely `sub_620F30` | `0x620F30 – 0x620F65` | `Fable 3/engine/gamemain.cpp:14687` |

| `BankTreeFreeSubtree` | not stated — likely `sub_621630` | `0x621630 – 0x621662` | `Fable 3/engine/banktree.cpp:216` |

| `BankCacheCopyRangeEnd` | not stated — likely `sub_621870` | `0x621870 – 0x6218B5` | `Fable 3/engine/gamemain.cpp:9747` |

| `BankCacheAppendBlock` | not stated — likely `sub_622A10` | `0x622A10 – 0x622A3C` | `Fable 3/engine/gamemain.cpp:9785` |

| `SehBlockArrayDtor` | not stated — likely `sub_622C00` | `0x622C00 – 0x622C53` | `Fable 3/engine/gamethread.cpp:1530` |

| `ListErase` | not stated — likely `sub_622D20` | `0x622D20 – 0x622DA0` | `Fable 3/engine/gamethread.cpp:517` |

| `FindBankCacheEntry` | not stated — likely `sub_622E70` | `0x622E70 – 0x622F16` | `Fable 3/engine/gamemain.cpp:9542` |

| `CGameEngineSubCtor` | not stated — likely `sub_623360` | `0x623360 – 0x6233D4` | `Fable 3/engine/gameengine.cpp:84` |

| `BankCacheSlotReset` | not stated — likely `sub_623420` | `0x623420 – 0x62345F` | `Fable 3/engine/gamemain.cpp:9836` |

| `CVersionTableDtor` | `sub_6234A0` | `0x6234A0 – 0x623573` | `Fable 3/engine/gameengine.h:51` |

| `BankTreeEraseNode` | not stated — likely `sub_623630` | `0x623630 – 0x623953` | `Fable 3/engine/banktree.cpp:243` |

| `OutBlockDtor` | not stated — likely `sub_6240F0` | `0x6240F0 – 0x624153` | `Fable 3/engine/gamemain.cpp:9057` |

| `ListCountInc` | not stated — likely `sub_624360` | `0x624360 – 0x62446F` | `Fable 3/engine/gamethread.cpp:464` |

| `BankTreeEraseRange` | `sub_624560` | `0x624560 – 0x624643` | `Fable 3/engine/banktree.cpp:471`<br>`Fable 3/engine/banktree.h:14` |

| `SpeechBankRecordMountFinalize` | `sub_624A10` | `0x624A10 – 0x624A72` | `Fable 3/engine/gamemain.cpp:10749` |

| `BankStringsDtor` | not stated — likely `sub_624B10` | `0x624B10 – 0x624BEC` | `Fable 3/engine/gamemain.cpp:5436` |

| `ListPushFront` | not stated — likely `sub_624BF0` | `0x624BF0 – 0x624C45` | `Fable 3/engine/gamethread.cpp:484` |

| `UpdateBankCacheSlot` | not stated — likely `sub_6254B0` | `0x6254B0 – 0x6255B4` | `Fable 3/engine/gamemain.cpp:9857` |

| `SubNodeEraseNode` | not stated — likely `sub_625860` | `0x625860 – 0x625BA9` | `Fable 3/engine/subnode.cpp:252` |

| `SubNodeTreeDtor` | not stated — likely `sub_625BB0` | `0x625BB0 – 0x625C2F` | `Fable 3/engine/gamethread.cpp:1454` |

| `SubNodeFreeSubtree` | not stated — likely `sub_625C40` | `0x625C40 – 0x625C99` | `Fable 3/engine/subnode.cpp:216` |

| `OutBlockInit` | not stated — likely `sub_625D10` | `0x625D10 – 0x625D82` | `Fable 3/engine/gamemain.cpp:8846` |

| `SubListDtor` | not stated — likely `sub_626420` | `0x626420 – 0x6266A3` | `Fable 3/engine/gamethread.cpp:1499` |

| `SubNodeEraseRange` | `sub_626770` | `0x626770 – 0x626853` | `Fable 3/engine/subnode.cpp:480`<br>`Fable 3/engine/subnode.h:17` |

| `UpdateBankCacheEntry` | not stated — likely `sub_626D20` | `0x626D20 – 0x626EB2` | `Fable 3/engine/gamemain.cpp:9613` |

| `DestroyBankContainer` | not stated — likely `sub_626EF0` | `0x626EF0 – 0x62700C` | `Fable 3/engine/gamemain.cpp:5524` |

| `ReleaseBankObject` | not stated — likely `sub_627060` | `0x627060 – 0x62707B` | `Fable 3/engine/gamemain.cpp:5593` |

| `CNetSaveGameDtor` | not stated — likely `sub_627690` | `0x627690 – 0x62791B` | `Fable 3/engine/gamethread.cpp:1234`<br>`Fable 3/engine/gamethread.h:34` |

| `KoreModulePacing` | not stated — likely `sub_627FC0` | `0x627FC0 – 0x6280FA` | `Fable 3/engine/luavm.cpp:9974` |

| `DestroyLuaModule` | not stated — likely `sub_6281B0` | `0x6281B0 – 0x6281B5` | `Fable 3/engine/luavm.cpp:590` |

| `ReportLuaScriptError` | `sub_6281C0` (was `Sub6281C0`) | `0x6281C0 – 0x6282E7` | `Fable 3/engine/luavm.cpp:10123` |
| `KoreValueStackSetDepth` | `sub_407440` | `0x407440 – 0x407481` | `Fable 3/engine/luavm.cpp:10088` |
| `Sub604CF0` | `sub_604CF0` | `0x604CF0 – 0x604D16` | `Fable 3/engine/luavm.cpp:10117` |
| `PlatformGetPlatform` | `sub_6282F0` | `0x6282F0 – 0x6282F5` | `Fable 3/engine/luavm.cpp:11685` |
| `EngineLuaSelectSerialiseType` | `sub_628820` | `0x628820 – 0x62883E` | `Fable 3/engine/luavm.cpp:11126` |
| `PlatformFormatMemoryStats` | `sub_628850` | `0x628850 – 0x628CE1` | `Fable 3/engine/luavm.cpp:11707` |


| `KoreLuaAlloc` | `sub_628DB0` | `0x628DB0 – 0x628E49` | `Fable 3/engine/luavm.cpp:526` |

| `KoreRegisterBuiltins` | `sub_629460` | `0x629460 – 0x629563` | `Fable 3/engine/luavm.cpp:463` |

| `CreateLuaModule` | `sub_629570` | `0x629570 – 0x629655` | `Fable 3/engine/luavm.cpp:544` |

| `LogScriptError` | `sub_629660` | `0x629660 – 0x629732` | `Fable 3/engine/luavm.cpp:9721` |

| `PlatformGetMemoryStats` | `sub_629860` | `0x629860 – 0x62990D` | `Fable 3/engine/luavm.cpp:11727` |

| `CLuaManagerImplRegisterPlatform` | `sub_629910` | `0x629910 – 0x629ACD` | `Fable 3/engine/luavm.cpp:11824` |

| `CLuaManagerImplRegisterGarbageCollector` | `sub_629AD0` | `0x629AD0 – 0x629B65` | `Fable 3/engine/luavm.cpp:9797` |

| `KoreSlotToValue` | `sub_62AF90` | `0x62AF90` (start only) | `Fable 3/engine/luavm.cpp:12152` |

| `KoreSlotToInt` | `sub_62AFF0` | `0x62AFF0 – 0x62AFF3` | `Fable 3/engine/luavm.cpp:12168` |

| `CLuaManagerImplRegisterVector2` | `sub_62CD50` | `0x62CD50 – 0x62D471` | `Fable 3/engine/luavm.cpp:11507` |

| `EngineLuaDebugTable` | `sub_633E70` | `0x633E70 – 0x633EE8` | `Fable 3/engine/luavm.cpp:12408` |

| `CLuaManagerImplRegisterConsoleScripts` | `sub_637B20` | `0x637B20 – 0x63A3C1` | `Fable 3/engine/luavm.cpp:9802` |

| `EngineTestSetSelectedPrimitiveUpvalue` | `sub_63E1F0` | `0x63E1F0 – 0x63E26A` | `Fable 3/engine/luavm.cpp:12338` |

| `VmStringSlotConcatHash` | `sub_643BB0` | `0x643BB0 – 0x643E0A` | `Fable 3/engine/luavm.cpp:10507` |

| `VmStringGlobalProbe` | `sub_646560` | `0x646560 – 0x64666B` | `Fable 3/engine/luavm.cpp:10533` |

| `VmStringProbeThunk` | `sub_6477E0` | `0x6477E0 – 0x6477E8` | `Fable 3/engine/luavm.cpp:10526` |

| `VmStringGlobalLookup` | `sub_651860` | `0x651860 – 0x651904` | `Fable 3/engine/luavm.cpp:10494` |

| `PauseDebugSer519UpperSearch` | `sub_651F00` | `0x651F00 – 0x651F6E` | `Fable 3/engine/gamemain.cpp:18154` |

| `PauseDebugSer519LowerSearch` | `sub_651F70` | `0x651F70 – 0x651FC3` | `Fable 3/engine/gamemain.cpp:18121` |

| `InitBankTree` | `sub_6527D0` | `0x6527D0 – 0x652841` | `Fable 3/engine/banktree.cpp:549`<br>`Fable 3/engine/banktree.h:28` |

| `VmStringTableRelease` | `sub_655710` | `0x655710 – 0x6557A8` | `Fable 3/engine/luavm.cpp:10516` |

| `SubObjSlot4` | `sub_658E40` | `0x658E40 – 0x658E47` | `Fable 3/engine/gamemain.cpp:18896` |

| `TopologyObjectGetId` | `sub_658EA0` | `0x658EA0 – 0x658EA7` | `Fable 3/engine/luavm.cpp:10478` |

| `j_GetNetManager_1` | `j_GetNetManager_1` | `0x673C30 – 0x673C38` | `Fable 3/engine/gamemain.cpp:18864` |

| `KoreGetVMCore` | `sub_673C50` | `0x673C50` (start only) | `Fable 3/engine/luavm.cpp:12038` |

| `GetTickRate` | `sub_1_673C60` | `0x673C70 – 0x673C77` | `Fable 3/engine/gamemain_gui.cpp:120` |

| `VmCoreSlot1C` | `sub_673E80` | `0x673E80 – 0x673E87` | `Fable 3/engine/gamemain.cpp:18887`<br>`Fable 3/engine/luavm.cpp:10471` |

| `VMEntityOfCore` | `sub_673F70` | `0x673F70 – 0x673F77` | `Fable 3/engine/gamemain.cpp:17686` |

| `VmCoreSlot40` | `sub_673F80` | `0x673F80 – 0x673F87` | `Fable 3/engine/gamemain.cpp:18903` |

| `VMStateByte` | `sub_674320` | `0x674320 – 0x674336` | `Fable 3/engine/gamemain.cpp:17676` |

| `VMPauseCoreStep` | `VMPauseCoreStep` | `0x674660 – 0x674765` | `Fable 3/engine/gamemain_gui.cpp:73277` |

| `KoreBuiltinValueNewBlock` | `sub_67B9E0` | `0x67B9E0 – 0x67BA19` | `Fable 3/engine/luavm.cpp:11719` |
| `EngineLuaRegisterPersistFunctions` | `sub_67BF50` | `0x67BF50 – 0x67C073` | `Fable 3/engine/luavm.cpp:11151` |


| `KoreBuiltinValueCtrlBlock` | `sub_67C090` | `0x67C090 – 0x67C104` | `Fable 3/engine/luavm.cpp:11768` |

| `KoreLookupBuiltinValue` | `sub_67C180` | `0x67C180 – 0x67C2AD` | `Fable 3/engine/luavm.cpp:11789` |

| `EngineLuaEnsureTable` | `sub_67C2B0` | `0x67C2B0 – 0x67C381` | `Fable 3/engine/luavm.cpp:12368` |

| `EngineLuaPermanentsSaveTable` | `sub_67C3E0` | `0x67C3E0 – 0x67C467` | `Fable 3/engine/luavm.cpp:11960` |

| `EngineLuaPermanentsLoadTable` | `sub_67C490` | `0x67C490 – 0x67C517` | `Fable 3/engine/luavm.cpp:11972` |

| `EngineLuaStoreGlobalName` | `sub_67C540` | `0x67C540 – 0x67C6DC` | `Fable 3/engine/luavm.cpp:11903` |

| `KoreBuiltinValueCtrlBlockRelease` | `sub_67C7B0` | `0x67C7B0 – 0x67C7E5` | `Fable 3/engine/luavm.cpp:11704` |

| `KoreBuiltinValueWriteCtrlBlock` | `sub_67C7F0` | `0x67C7F0 – 0x67C85B` | `Fable 3/engine/luavm.cpp:11737` |

| `MakeAbnormalShutdownPath` | not stated — likely `sub_67C930` | `0x67C930 – 0x67C94C` | `Fable 3/engine/gamemain.cpp:1864` |

| `PauseDebugSetStopState` | `sub_67CF30` | `0x67CF30 – 0x67CF72` | `Fable 3/engine/gamemain.cpp:18295` |

| `PauseDebugGetStopState` | `sub_67CF80` | `0x67CF80 – 0x67CFBE` | `Fable 3/engine/gamemain.cpp:18308` |

| `TurnOnPauseArmed` | `sub_67D070` | `0x67D070 – 0x67D078` | `Fable 3/engine/gamemain.cpp:18640` |

| `PauseDebugArmedSet` | `sub_67D090` | `0x67D090 – 0x67D097` | `Fable 3/engine/gamemain.cpp:19328` |

| `PauseDebugStopFmvReceive` | `sub_67D310` | `0x67D310 – 0x67D3A9` | `Fable 3/engine/gamemain.cpp:18322` |

| `FmvPacketStateLoad` | `sub_67E030` | `0x67E030 – 0x67E2CE` | `Fable 3/engine/gamemain.cpp:18066` |

| `PauseDebugInstanceCtor` | not stated — likely `sub_67E310` | `0x67E310 – 0x67E45C` | `Fable 3/engine/gamemain.cpp:18468` |

| `GetPauseDebugInstance` | not stated — likely `sub_67E460` | `0x67E460 – 0x67E48F` | `Fable 3/engine/gamemain.cpp:18618` |

| `PauseDebugRecv520` | `sub_67F4B0` | `0x67F4B0 – 0x67F4B9` | `Fable 3/engine/gamemain.cpp:18361` |

| `PauseDebugLinkedChainRelease` | `sub_67F4D0` | `0x67F4D0 – 0x67F50D` | `Fable 3/engine/gamemain.cpp:18553` |

| `PauseDebugSer519` | not stated — likely `sub_67F940` | `0x67F940 – 0x67FA4B` | `Fable 3/engine/gamemain.cpp:18188` |

| `PauseDebugSer520` | `sub_67FA50` | `0x67FA50 – 0x67FB27` | `Fable 3/engine/gamemain.cpp:18379` |

| `PauseDebugRecv519` | not stated — likely `sub_6805B0` | `0x6805B0 – 0x6805DC` | `Fable 3/engine/gamemain.cpp:18093` |

| `NetHeldGate` | `sub_683770` | `0x683770 – 0x68378E` | `Fable 3/engine/gamemain.cpp:18910` |

| `NetOtherPlayerUIPause` | `sub_684710` | `0x684710 – 0x68499E` | `Fable 3/engine/gamemain.cpp:19030` |

| `SendPausedState` | `sub_685520` | `0x685520 – 0x685534` | `Fable 3/engine/gamemain.cpp:18659`<br>`Fable 3/engine/gamemain_net.cpp:2224` (the implementation) |

| `SendPausedStateSendA` | `sub_6850A0` | `0x6850A0 – 0x685235` | `Fable 3/engine/gamemain_net.cpp:2204` |

| `SendPausedStateSendB` | `sub_684F10` | `0x684F10 – 0x685093` | `Fable 3/engine/gamemain_net.cpp:2318` |

| `SendPauseGamePacket` | `sub_687D90` | `0x687D90 – 0x687DD5` | `Fable 3/engine/gamemain.cpp:18654` |

| `NetCoopFailedScreen` | `sub_6904F0` | `0x6904F0 – 0x690819` | `Fable 3/engine/gamemain_net.cpp:4135` |

| `FieldCountPairSum` | `sub_86BDB0` | `0x86BDC0 – 0x86BDCC` | `Fable 3/engine/gamemain_net.cpp:3643` |

| `FieldMirrorCountSum` | `sub_687040` | `0x687050 – 0x687148` | `Fable 3/engine/gamemain_net.cpp:3660` |

| `CNetLiveSystemGet` | `sub_675C90` | `0x675CA0 – 0x675CCF` | `Fable 3/engine/gamemain_net.cpp:3692` |

| `CNetLiveSystemStatusText` | `sub_1_B73350` | `0xB73360 – 0xB73390` | `Fable 3/engine/gamemain_net.cpp:3704` |

| `OnlineNatTypeMapped` | `sub_1_C1A140` | `0xC1A150 – 0xC1A172` | `Fable 3/engine/gamemain_net.cpp:3720` |

| `ColorRampEntityGate` | `sub_1_ABCB80` | `0xABCB90 – 0xABCBA4` | `Fable 3/engine/gamemain_net.cpp:3741` |

| `ColorRampStep` | `sub_1_B80570` | `0xB80580 – 0xB806C0` | `Fable 3/engine/gamemain_net.cpp:3760` |

| `CNetFadeScreenSend` | `sub_1_B80340` | `0xB80350 – 0xB8040E` | `Fable 3/engine/gamemain_net.cpp:3799` |

| `FadeRampScreenStep` | `sub_1_B809F0` | `0xB80A00 – 0xB80A53` | `Fable 3/engine/gamemain_net.cpp:3836` |

| `VMCoreQuitStep` | `sub_1_674390` | `0x6743A0 – 0x6743A3` | `Fable 3/engine/gamemain_net.cpp:3854` |

| `VersionTableCopyLocalFrom` | `sub_1_761100` | `0x761110 – 0x761113` | `Fable 3/engine/gamemain_net.cpp:3864` |

| `NetCoreFullResume` | `sub_1_68EF60` | `0x68EF70 – 0x68F524` | `Fable 3/engine/gamemain_net.cpp:3893` |

| `NetStateResumeWithCount` | `sub_1_68F6A0` | `0x68F6B0 – 0x68F6F1` | `Fable 3/engine/gamemain_net.cpp:3904` |

| `CGameVersionSectionsFree` | `sub_1_623270` | `0x623280 – 0x6232C5` | `Fable 3/engine/gamemain_net.cpp:3926` |

| `NetCoreResumeCheck` | `sub_1_683E00` | `0x683E10 – 0x683E48` | `Fable 3/engine/gamemain_net.cpp:3943` |

| `ScriptHandleManagerReset` | `sub_1_753790` | `0x7537A0 – 0x7539DC` | `Fable 3/engine/gamemain_net.cpp:3961` |

| `ScriptManagerDetailFlagSet` | `sub_1_ED0D00` | `0xED0D10 – 0xED0D59` | `Fable 3/engine/gamemain_net.cpp:3973` |

| `StartupComponentScriptReset` | `sub_1_71C480` | `0x71C490 – 0x71C4B8` | `Fable 3/engine/gamemain_net.cpp:3990` |

| `NetSessionScreenBody` | `sub_1_68F6F0` | `0x68F700 – 0x68F942` | `Fable 3/engine/gamemain_net.cpp:4024` |

| `NetSendQueueEraseEntry` | `sub_1_69CCC0` | `0x69CCD0 – 0x69CD59` | `Fable 3/engine/gamemain_net.cpp:2096` |

| `NetSendQueueClear` | `sub_1_69BBB0` | `0x69BBC0 – 0x69BBFD` | `Fable 3/engine/gamemain_net.cpp:2140` |

| `NetManagerTeardown` | `sub_6A66D0` | `0x6A66D0 – 0x6A67B2` | `Fable 3/engine/gamemain.cpp:18936` |

| `CNetManagerGetPacketManager` | `sub_6A6820` | `0x6A6820 – 0x6A6824` | `Fable 3/engine/gamethread.cpp:931` |

| `NetManagerSlot10` | `sub_6A68A0` | `0x6A68A0 – 0x6A68A4` | `Fable 3/engine/gamemain.cpp:18648` |

| `CNetManagerSlot1C` | not stated — likely `sub_6A6900` | `0x6A6900 – 0x6A6904` | `Fable 3/engine/luavm.cpp:9085` |

| `CNetManagerGetUserManager` | not stated — likely `sub_6A6960` | `0x6A6960 – 0x6A6964` | `Fable 3/engine/netinit.cpp:736` |

| `CNetManagerGetVoiceManager` | not stated — likely `sub_6A69A0` | `0x6A69A0 – 0x6A69A4` | `Fable 3/engine/netinit.cpp:765` |

| `CNetManagerCtor` | not stated — likely `sub_6A6C10` | `0x6A6C10 – 0x6A6C6B` | `Fable 3/engine/netinit.cpp:165` |

| `CNetManagerDtorBody` | not stated — likely `sub_6A6C70` | `0x6A6C70 – 0x6A6DAA` | `Fable 3/engine/netinit.cpp:600` |

| `CNetManagerStart` | not stated — likely `sub_6A6DB0` | `0x6A6DB0 – 0x6A70E3` | `Fable 3/engine/netinit.cpp:454` |

| `CNetManagerShutdown` | not stated — likely `sub_6A70F0` | `0x6A70F0 – 0x6A720C` | `Fable 3/engine/netinit.cpp:498` |

| `InitNetworking` | not stated — likely `sub_6A7210` | `0x6A7210 – 0x6A72EF` | `Fable 3/engine/netinit.cpp:673` |

| `DisposeNetManager` | not stated — likely `sub_6A76C0` | `0x6A76C0 – 0x6A76D1` | `Fable 3/engine/netinit.cpp:184` |

| `SetNetManager` | not stated — likely `sub_6A7A30` | `0x6A7A30 – 0x6A7A9E` | `Fable 3/engine/netinit.cpp:207` |

| `CNetManagerDtor` | not stated — likely `sub_6A8600` | `0x6A8600 – 0x6A861B` | `Fable 3/engine/netinit.cpp:654` |

| `NetManagerHeld` | `sub_6A87A0` | `0x6A87A0 – 0x6A87B3` | `Fable 3/engine/gamemain.cpp:18925` |

| `CNetLuaEventManagerListReset` | not stated — likely `sub_6AA2C0` | `0x6AA2C0 – 0x6AA2EC` | `Fable 3/engine/luavm.cpp:9081`<br>`Fable 3/engine/netinit.cpp:365` |

| `CNetLuaEventManagerCtor` | `sub_6AA3C0` | `0x6AA3C0 – 0x6AA438` | `Fable 3/engine/netinit.cpp:427` |

| `SehBlockListClear` | not stated — likely `sub_6AAA50` | `0x6AAA50 – 0x6AAAB7` | `Fable 3/engine/netinit.cpp:281` |

| `NetLuaEventListCtor` | `sub_6AAC00` | `0x6AAC00 – 0x6AAC72` | `Fable 3/engine/netinit.cpp:391` |

| `NetLuaEventNodeDtor` | not stated — likely `sub_6AB810` | `0x6AB810 – 0x6AB87A` | `Fable 3/engine/netinit.cpp:327` |

| `NetClientWaitForPause` | `sub_6AEE30` | `0x6AEE30 – 0x6AF266` | `Fable 3/engine/gamemain.cpp:19059`<br>`Fable 3/engine/gamemain_gui.cpp:107715` (the implementation) |

| `InitGuiObject` | `InitGuiObject` | `0x6AFD50 – 0x6AFFD0` | `Fable 3/engine/gamemain.cpp:8065`<br>`Fable 3/engine/gamemain.cpp:8179` |

| `SubObjListMatch` | `sub_6B6EC0` | `0x6B6EC0 – 0x6B6F5A` | `Fable 3/engine/gamemain.cpp:18999` |

| `SubObjSlotGetRelease` | `sub_6BCB80` | `0x6BCB80 – 0x6BCBA0` | `Fable 3/engine/gamemain.cpp:18966` |

| `CLuaManagerImplRegisterEntityManager` | `sub_6C5D60` | `0x6C5D60 – 0x6C6006` | `Fable 3/engine/luavm.cpp:9854` |

| `EntitySubObject` | `sub_6E2BB0` | `0x6E2BB0 – 0x6E2BF2` | `Fable 3/engine/gamemain.cpp:17692` |

| `EntityInstanceRelease` | `sub_6E2F20` | `0x6E2F20 – 0x6E2F28` | `Fable 3/engine/gamemain.cpp:18954` |

| `EntityInstanceTeardown` | `sub_6E32C0` | `0x6E32C0 – 0x6E32FC` | `Fable 3/engine/gamemain.cpp:18808` |

| `EntityInstanceSubPtr` | `sub_6E3E20` | `0x6E3E20 – 0x6E3E60` | `Fable 3/engine/gamemain.cpp:18746` |

| `EntityInstanceSizeAdd` | `sub_6E4220` | `0x6E4220 – 0x6E4332` | `Fable 3/engine/gamemain.cpp:18724` |

| `EntityInstanceReleaseBlock` | `sub_6E4370` | `0x6E4370 – 0x6E43D6` | `Fable 3/engine/gamemain.cpp:18773` |

| `PauseDebugCtor` | `sub_6E4720` | `0x6E4720 – 0x6E4739` | `Fable 3/engine/gamemain.cpp:18663` |

| `CEntityScriptHandleManagerCtor` | `sub_6E9620` | `0x6E9620 – 0x6E96DF` | `Fable 3/engine/luavm.cpp:11565` |

| `CLuaManagerImplRegisterEntityMeta` | `sub_6E9A10` | `0x6E9A10 – 0x6E9DA5` | `Fable 3/engine/luavm.cpp:9808` |
| `EngineLuaSerialiseTypePush` | `sub_6EF3E0` | `0x6EF3E0 – 0x6F022E` | `Fable 3/engine/luavm.cpp:11084` |

| `SerialiseTypesOwnerTableRef` | `sub_6F0230` | `0x6F0230 – 0x6F0238` | `Fable 3/engine/luavm.cpp:11117` |


| `CLuaManagerImplInitialisePermanents` | `sub_6F0BF0` | `0x6F0BF0 – 0x6F0D12` | `Fable 3/engine/luavm.cpp:9761` |

| `CLuaManagerImplDtor` | `sub_6F7680` | `0x6F7680 – 0x6F7F60` | `Fable 3/engine/luavm.cpp:9386` |

| `CLuaManagerImplCtor` | `sub_6F7F60` | `0x6F7F60 – 0x6F844A` | `Fable 3/engine/luavm.cpp:9107` |

| `CLuaManagerImplRegisterWorld` | `sub_6F87C0` | `0x6F87C0 – 0x6F9682` | `Fable 3/engine/luavm.cpp:10645` |

| `CLuaManagerImplInitialiseSerialise` | `sub_6F9690` | `0x6F9690 – 0x6F978B` | `Fable 3/engine/luavm.cpp:10979` |

| `CLuaManagerImplRunSerialiseScript` | `sub_6F9790` | `0x6F9790 – 0x6F9875` | `Fable 3/engine/luavm.cpp:10032` |

| `CLuaManagerRunSerialiseScript` | `sub_6F9880` | `0x6F9880 – 0x6F9888` | `Fable 3/engine/luavm.cpp:10099` |

| `CLuaManagerCtor` | not stated — likely `sub_6F9890` | `0x6F9890 – 0x6F98F2` | `Fable 3/engine/luavm.cpp:9635` |

| `CLuaManagerDeletingDtor` | `sub_70DB40` | `0x70DB40 – 0x70DB7E` | `Fable 3/engine/luavm.cpp:9602` |

| `EngineTestSetSelectedPrimitive` | `sub_70DB80` | `0x70DB80 – 0x70DB84` | `Fable 3/engine/luavm.cpp:12185` |

| `ResetEngineTest` | `nullsub_28` | `0x70DBB0 – 0x70DBB1` | `Fable 3/engine/luavm.cpp:12454` |

| `EngineTestUpdateMaterialParameterFloat` | `sub_70DBD0` | `0x70DBD0 – 0x70DD28` | `Fable 3/engine/luavm.cpp:12154` |

| `EngineTestUpdateMaterialParameterVec4` | `sub_70DC30` | `0x70DC30 – 0x70DC87` | `Fable 3/engine/luavm.cpp:12164` |

| `EngineTestGetSelectedPrimitiveResourceID` | `sub_70DC90` | `0x70DC90 – 0x70DCDD` | `Fable 3/engine/luavm.cpp:12174` |

| `EngineTestAddMistInstance` | `sub_70DCE0` | `0x70DCE0 – 0x70DDAE` | `Fable 3/engine/luavm.cpp:12128` |

| `RegisterEngineTest` | `sub_70DDB0` | `0x70DDB0 – 0x70DEBA` | `Fable 3/engine/luavm.cpp:11612`<br>`Fable 3/engine/luavm.cpp:12465` |

| `EngineTestDispatchSlotString` | `sub_70DEC0` | `0x70DEC0 – 0x70DE4F` | `Fable 3/engine/luavm.cpp:12198` |

| `EngineTestDispatchFloatStrings` | `sub_70DF40` | `0x70DF40 – 0x70DFF0` | `Fable 3/engine/luavm.cpp:12229` |

| `EngineTestDispatchIntStrings` | `sub_70DFF0` | `0x70DFF0 – 0x70E0CF` | `Fable 3/engine/luavm.cpp:12260` |

| `EngineTestAddMistInstanceUpvalue` | `sub_70E0D0` | `0x70E0D0 – 0x70E11F` | `Fable 3/engine/luavm.cpp:12214` |

| `EngineTestUpdateMaterialParameterFloatUpvalue` | `sub_70E120` | `0x70E120 – 0x70E16F` | `Fable 3/engine/luavm.cpp:12246` |

| `EngineTestUpdateMaterialParameterVec4Upvalue` | `sub_70E170` | `0x70E170 – 0x70E1BF` | `Fable 3/engine/luavm.cpp:12278` |

| `EngineTestDispatchReturnString` | `sub_70E1C0` | `0x70E1C0 – 0x70E251` | `Fable 3/engine/luavm.cpp:12292` |

| `EngineTestGetSelectedPrimitiveResourceIDUpvalue` | `sub_70E4A0` | `0x70E4A0 – 0x70E4EF` | `Fable 3/engine/luavm.cpp:12324` |

| `GameImplTeardown` | `sub_711DD0` | `0x711DD0 – 0x711EAF` | `Fable 3/engine/gamemain.cpp:20418` |

| `GameImplCtor` | `sub_712120` | `0x712120 – 0x7121DA` | `Fable 3/engine/gamemain.cpp:20544` |

| `GameImplWrapperCtor` | `sub_712430` | `0x712430 – 0x71246F` | `Fable 3/engine/gamemain.cpp:20582` |

| `JmpLHFree2` | not stated — likely `sub_712AE0` | `0x712AE0 – 0x712AE5` | `Fable 3/engine/gamemain.cpp:20319` |

| `RegisterFloatBlockSeh` | `sub_7136D0` | `0x7136D0 – 0x71374A` | `Fable 3/engine/gamemain.cpp:20474` |

| `ReleaseGameImpl` | `sub_7172B0` | `0x7172B0 – 0x7172CB` | `Fable 3/engine/gamemain.cpp:20460` |

| `RegisterWrapperSeh` | `sub_7172D0` | `0x7172D0 – 0x717343` | `Fable 3/engine/gamemain.cpp:20509` |

| `KoreLuaHeapObjectCtor` | `sub_717370` | `0x717370 – 0x717414` | `Fable 3/engine/luavm.cpp:192` |

| `KoreEnsureLuaHeapObject` | `sub_717A80` | `0x717A80 – 0x717AAF` | `Fable 3/engine/luavm.cpp:199` |

| `ResolveLipComponentSlotPath` | `sub_717D60` | `0x717D60 – 0x717DF2` | `Fable 3/engine/XLip.cpp:3034` |

| `ReleaseLipCultures` | `sub_718140` | `0x718140 – 0x7181EC` | `Fable 3/engine/XLip.cpp:288` |

| `ReleaseLipSystem` | `sub_718C50` | `0x718C50 – 0x718C5A` | `Fable 3/engine/gamethread.cpp:1182` |

| `RegisterStandardAssets` | not stated — likely `sub_718690` | `0x718690 – 0x718BCC` | `Fable 3/engine/XLip.cpp:3357`<br>`Fable 3/engine/gamemain.cpp:20757` |

| `RegisterAssetLanguages` | `sub_718250` | `0x718250 – 0x718686` | `Fable 3/engine/gamemain.cpp:20746` |

| `XLipCollectComponentLanguages` | `sub_7194A0` | `0x7194A0 – 0x719540` | `Fable 3/engine/XLip.cpp:3485` |

| `XLipBringUpCultures` | `sub_719540` | `0x719540 – 0x719765` | `Fable 3/engine/XLip.cpp:3363` |

| `InitLipCultures` | `sub_719770` | `0x719770 – 0x7199FB` | `Fable 3/engine/XLip.cpp:29` |

| `SpeechCallback` | not stated — likely `sub_719A00` | `0x719A00 – 0x719C7D` | `Fable 3/engine/gamemain.cpp:10019` |

| `RegisterSpeechCallback` | not stated — likely `sub_719C80` | `0x719C80 – 0x719C9C` | `Fable 3/engine/gamemain.cpp:10208` |

| `ReloadTextBookBank` | `ReloadTextBookBank` | `0x719CA0 – 0x719D64` | `Fable 3/engine/gamemain_gui.cpp:870` |

| `RegisterBankContainer` | not stated — likely `sub_719D70` | `0x719D70 – 0x719D9D` | `Fable 3/engine/gamemain.cpp:8704` |

| `FileSubsysInvokeCallback` | not stated — likely `sub_71B6A0` | `0x71B6A0 – 0x71B78B` | `Fable 3/engine/gamemain.cpp:10154` |

| `RecordArrayWalk` | `RecordArrayWalk` (renamed from `sub_71BDF0`) | `0x71BDF0 – 0x71BE64` | `Fable 3/engine/gamemain.cpp:11936` |

| `CStartupComponentCtor` | not stated — likely `sub_71C630` | `0x71C630 – 0x71C686` | `Fable 3/engine/gamethread.cpp:430` |

| `CStartupComponentDtor` | not stated — likely `sub_71D150` | `0x71D150 – 0x71D1A9` | `Fable 3/engine/gamethread.cpp:328` |

| `CStartupComponentImplCtor` | not stated — likely `sub_71E2F0` | `0x71E2F0 – 0x71F31F` | `Fable 3/engine/gamethread.cpp:385` |

| `CStartupComponentImplDtorBody` | not stated — likely `sub_71E910` | `0x71E910 – 0x71E9C7` | `Fable 3/engine/gamethread.cpp:214` |

| `CStartupComponentImplDtor` | not stated — likely `sub_71F320` | `0x71F320 – 0x71F33B` | `Fable 3/engine/gamethread.cpp:261` |

| `InitBankContainer` | not stated — likely `sub_7201B0` | `0x7201B0 – 0x720248` | `Fable 3/engine/gamemain.cpp:8030` |

| `SyncImplWithBankContainer` | `SyncImplWithBankContainer` | `0x7217B0 – 0x721833` | `Fable 3/engine/gamemain_gui.cpp:30210` |

| `SyncReloadedEntryObject` | `SyncReloadedEntryObject` | `0x721840 – 0x7218E1` | `Fable 3/engine/gamemain_gui.cpp:599` |

| `ReloadBankContainerEntry` | not stated — likely `sub_721F60` | `0x721F60 – 0x72202A` | `Fable 3/engine/gamemain.cpp:8558` |

| `SubNodeIterPrev` | `sub_7224F0` | `0x7224F0 – 0x722579` | `Fable 3/engine/subnode.cpp:854` |

| `InitSubNodeTree` | `sub_7281F0` | `0x7281F0 – 0x728264` | `Fable 3/engine/subnode.cpp:580`<br>`Fable 3/engine/subnode.h:86` |

| `CreateBankStringElement` | not stated — likely `sub_72BF00` | `0x72BF00 – 0x72BF64` | `Fable 3/engine/gamemain.cpp:7940` |

| `InitBankStringCollection` | not stated — likely `sub_72C220` | `0x72C220 – 0x72C2FE` | `Fable 3/engine/gamemain.cpp:7967` |

| `SubNodeVectorCopy` | `sub_72A780` | `0x72A780 – 0x72A7FD` | `Fable 3/engine/subnode.cpp:682` |

| `SubNodeInsertNode` | `sub_72C940` | `0x72C940 – 0x72CB9F` | `Fable 3/engine/subnode.cpp:742` |

| `SubNodeInsertKeyValue` | `sub_72D190` | `0x72D190 – 0x72D268` | `Fable 3/engine/subnode.cpp:942` |

| `SubNodeInsertHinted` | `sub_72D520` | `0x72D520 – 0x72D6B5` | `Fable 3/engine/subnode.cpp:1053`<br>`Fable 3/engine/subnode.h:72` |

| `CGameVersionReset` | not stated — likely `sub_72DC80` | `0x72DC80 – 0x72DD06` | `Fable 3/engine/gameengine.cpp:13` |

| `CGameVersionCtor` | not stated — likely `sub_72DD10` | `0x72DD10 – 0x72DDDA` | `Fable 3/engine/gameengine.cpp:47` |

| `MakeVideoOptionsPath` | not stated — likely `sub_72F7B0` | `0x72F7B0 – 0x72F7CC` | `Fable 3/engine/gamemain.cpp:1848` |

| `StartWorkerThread` | not stated — likely `sub_72FAE0` | `0x72FAE0 – 0x72FAE8` | `Fable 3/engine/gamemain.cpp:19947` |

| `CGameRendererApplySavedOptions` | `sub_72FB10` | `0x72FB10 – 0x72FB2B` | `Fable 3/engine/gamemain.cpp:19916` |

| `CGameRendererCtor` | `sub_72FB30` | `0x72FB30 – 0x72FB85` | `Fable 3/engine/gamemain.cpp:19865` |

| `CGameRendererInnerCtor` | `sub_731330` | `0x731330 – 0x731484` | `Fable 3/engine/gamemain.cpp:19788` |

| `CFullScreenMoviePlayerCtor` | `sub_731B80` | `0x731B80 – 0x731B99` | `Fable 3/engine/gamemain.cpp:20293` |

| `CLoadingScreenCtor` | not stated — likely `sub_7330F0` | `0x7330F0 – 0x733158` | `Fable 3/engine/gamemain.cpp:19747` |

| `NetSaveScreenParamsCtor` | `sub_747510` | `0x747510 – 0x74760B` | `Fable 3/engine/gamethread.cpp:1119` |

| `NetSaveVecPairCtor` | `sub_74CBB0` | `0x74CBB0 – 0x74CC92` | `Fable 3/engine/gamethread.cpp:1009` |

| `CNetSaveGameCtor` | not stated — likely `sub_754DE0` | `0x754DE0 – 0x7550B2` | `Fable 3/engine/gamethread.cpp:878`<br>`Fable 3/engine/gamethread.h:22` |

| `NetSaveMapCtor19` | `sub_75C690` | `0x75C690 – 0x75C70F` | `Fable 3/engine/gamethread.cpp:1103` |

| `NetSaveMapCtor21` | `sub_75C710` | `0x75C710 – 0x75C78F` | `Fable 3/engine/gamethread.cpp:1108` |

| `NetSaveAppDataMapCtor` | `sub_75C790` | `0x75C790 – 0x75C82F` | `Fable 3/engine/gamethread.cpp:1113` |

| `CVersionTableGetVersion1` | not stated — likely `sub_760FA0` | `0x760FA0 – 0x760FA4` | `Fable 3/engine/gamemain.cpp:17309` |

| `CVersionTable` | `sub_762490` | `0x762490 – 0x76252E` | `Fable 3/engine/gamemain.cpp:15316` |

| `CPackageDataStateReset` | `sub_764930` | `0x764930 – 0x7649A4` | `Fable 3/engine/gamemain.cpp:15127` |

| `CPackageDataCtor` | `sub_766430` | `0x766430 – 0x7664EE` | `Fable 3/engine/gamemain.cpp:15161` |

| `CPackageManagerCtor` | `sub_767360` | `0x767360 – 0x76746E` | `Fable 3/engine/gamemain.cpp:15249` |

| `F3ListSizeAdd` | `sub_76CE80` | `0x76CE80 – 0x76CF90` | `Fable 3/engine/gamemain.cpp:15219` |

| `NodeBoundsMatch` | `sub_767A00` (renamed) | `0x767A00 – 0x767A1E` | `Fable 3/engine/gamemain_package.cpp` |

| `SpliceRelinkParent` | `sub_768140` (renamed) | `0x768140 – 0x76817E` | `Fable 3/engine/gamemain_package.cpp` |

| `FindSpliceNode` | `sub_7696A0` (renamed) | `0x7696A0 – 0x7696D8` | `Fable 3/engine/gamemain_package.cpp` |

| `SpliceRelinkSister` | `sub_769920` (renamed) | `0x769920 – 0x76995C` | `Fable 3/engine/gamemain_package.cpp` |

| `AdvanceTypeSlot` | `sub_769A40` (renamed) | `0x769A40 – 0x769AC8` | `Fable 3/engine/gamemain_package.cpp` |

| `AdvanceRightSlot` | `sub_769AD0` (renamed) | `0x769AD0 – 0x769B18` | `Fable 3/engine/gamemain_package.cpp` |

| `InsertTreeNode` | `sub_76D7E0` (renamed) | `0x76D7E0 – 0x76DA68` | `Fable 3/engine/gamemain_package.cpp` |

| `SpliceHeadNode` | `sub_76EB50` (renamed) | `0x76EB50 – 0x76EC64` | `Fable 3/engine/gamemain_package.cpp` |

| `SpliceRecordIntoTree` | `sub_76F380` (renamed) | `0x76F380 – 0x76F56A` | `Fable 3/engine/gamemain_package.cpp` |

| `XmlEncodedDateSplice` | `sub_76F9E0` (renamed) | `0x76F9E0 – 0x76FADC` | `Fable 3/engine/gamemain_package.cpp` |

| `F3RbRotateLeft` | not stated — likely `sub_76FEC0` | `0x76FEC0 – 0x770020` | `Fable 3/engine/netinit.cpp:1297` |

| `F3RbRotateRight` | not stated — likely `sub_76FF50` | `0x76FF50 – 0x76FFB6` | `Fable 3/engine/netinit.cpp:1326` |

| `F3NetStateMapIteratorDec` | not stated — likely `sub_770300` | `0x770300 – 0x770390` | `Fable 3/engine/netinit.cpp:1470` |

| `RegisterNetStateFactoryRegs` | not stated — likely `sub_770960` | `0x770960 – 0x7709F3` | `Fable 3/engine/netinit.cpp:1676` |

| `F3NetStateMapInsert` | not stated — likely `sub_770D60` | `0x770D60 – 0x771210` | `Fable 3/engine/netinit.cpp:1356` |

| `F3NetStateMapCtor` | not stated — likely `sub_770FB0` | `0x770FB0 – 0x77101F` | `Fable 3/engine/netinit.cpp:1273` |

| `F3NetStateMapFindOrInsert` | not stated — likely `sub_771120` | `0x771120 – 0x771210` | `Fable 3/engine/netinit.cpp:1510` |

| `CNetUserManagerRefreshSignin` | not stated — likely `sub_772190` | `0x772190 – 0x772421` | `Fable 3/engine/netinit.cpp:797` |

| `ReadVideoOptionsValues` | not stated — likely `sub_775A60` | `0x775A60 – 0x775D04` | `Fable 3/engine/gamemain.cpp:2270` |

| `LoadVideoOptionsValues` | not stated — likely `sub_775D10` | `0x775D10 – 0x775D9B` | `Fable 3/engine/gamemain.cpp:2362` |

| `SaveVideoOptionsFile` | not stated — likely `sub_775DA0` | `0x775DA0 – 0x775E09` | `Fable 3/engine/gamemain.cpp:2395` |

| `LoadVideoOptions` | not stated — likely `sub_775EE0` | `0x775EE0 – 0x776012` | `Fable 3/engine/gamemain.cpp:2163` |

| `CLuaManagerImplRegisterSearchHandle` | `sub_7787A0` | `0x7787A0 – 0x77891E` | `Fable 3/engine/luavm.cpp:9821` |

| `F3ReaderWriterLockCtor` | `sub_77DB70` | `0x77DB70 – 0x77DB78` | `Fable 3/engine/gamemain.cpp:17757`<br>`Fable 3/engine/gamethread.cpp:944` |

| `PauseDebugCompare` | not stated — likely `sub_77DD10` | `0x77DD10 – 0x77DD2C` | `Fable 3/engine/gamemain.cpp:17883` |

| `KoreEngineStateQuery` | `sub_7E2470` | `0x7E2470` (start only) | `Fable 3/engine/luavm.cpp:12042` |

| `CLuaManagerImplRegisterDebugEntityNames` | `sub_825E60` | `0x825E60 – 0x825F41` | `Fable 3/engine/luavm.cpp:9884` |

| `CLuaManagerImplRegisterDebugFreeCamera` | `sub_85B360` | `0x85B360 – 0x85B6C2` | `Fable 3/engine/luavm.cpp:9892` |

| `FindModeEntry` | `sub_1_860360` | `0x860370 – 0x86043C` | `Fable 3/engine/gamemain_gui.cpp:4329` |

| `HasMode` | `sub_1_860690` | `0x8606A0 – 0x8606DD` | `Fable 3/engine/gamemain_gui.cpp:4370` |

| `FindModeEntryChecked` | `sub_1_860290` | `0x8602A0 – 0x860370` | `Fable 3/engine/gamemain_gui.cpp:97249` |

| `FindModeEntrySecondList` | `sub_1_860430` | `0x860440 – 0x860563` | `Fable 3/engine/gamemain_gui.cpp:97290` |

| `ModePairDiffer` | `sub_1_8641C0` | `0x8641D0 – 0x8641F9` | `Fable 3/engine/gamemain_gui.cpp:97324` |

| `ModeEntryModeSlot` | `sub_1_865CC0` | `0x865CD0 – 0x865CFF` | `Fable 3/engine/gamemain_gui.cpp:97337` |

| `ModeFieldInteractionGate` | `sub_1_C30AD0` | `0xC30AE0 – 0xC30AE8` | `Fable 3/engine/gamemain_gui.cpp:97348` |

| `ModeManagerRemoveMode` | `sub_1_863500` | `0x863510 – 0x86385B` | `Fable 3/engine/gamemain_gui.cpp:97426` |

| `TopologyObjectSlotD0` | `sub_9BE4A0` | `0x9BE4A0 – 0x9BE4AA` | `Fable 3/engine/luavm.cpp:10486` |

| `CLuaManagerImplRegisterDebugNav` | `sub_9C02F0` | `0x9C02F0 – 0x9C0385` | `Fable 3/engine/luavm.cpp:9880` |

| `CLuaManagerImplRegisterMessageEvent` | `sub_9F8230` | `0x9F8230 – 0x9F83A9` | `Fable 3/engine/luavm.cpp:9829` |

| `CLuaManagerImplRegisterMessageEvents` | `sub_9FA4E0` | `0x9FA4E0 – 0x9FA675` | `Fable 3/engine/luavm.cpp:9825` |

| `CLuaManagerImplRegisterWorldMap` | `sub_A13350` | `0xA13350 – 0xA1361D` | `Fable 3/engine/luavm.cpp:11130` |

| `PauseDebugA1A530` | not stated — likely `sub_A1A530` | `0xA1A530` (start only) | `Fable 3/engine/gamemain.cpp:17939` |

| `PauseDebugRegisterPacket` | not stated — likely `sub_A1AA30` | `0xA1AA30 – 0xA1AB5B` | `Fable 3/engine/gamemain.cpp:17950` |

| `PauseDebugRegisterCopy` | not stated — likely `sub_A1D080` | `0xA1D080 – 0xA1D0E1` | `Fable 3/engine/gamemain.cpp:17891` |

| `PauseDebugA1FE30` | not stated — likely `sub_A1FE30` | `0xA1FE30` (start only) | `Fable 3/engine/gamemain.cpp:17928` |

| `CLuaManagerImplRegisterVisibility` | `sub_ABCF30` | `0xABCF30 – 0xABD024` | `Fable 3/engine/luavm.cpp:9870` |

| `CLuaManagerImplRegisterDebugNavPaths` | `sub_AC2730` | `0xAC2730 – 0xAC27B2` | `Fable 3/engine/luavm.cpp:9897` |

| `CLuaManagerImplRegisterMusic` | `sub_B6BF80` | `0xB6BF80 – 0xB6C13B` | `Fable 3/engine/luavm.cpp:9866` |

| `CNetLiveSystemNotifyInit` | not stated — likely `sub_B73150` | `0xB73150 – 0xB73171` | `Fable 3/engine/netinit.cpp:147` |

| `CNetLiveSystemDtor` | not stated — likely `sub_B76AD0` | `0xB76AD0 – 0xB76C35` | `Fable 3/engine/netinit.cpp:126` |

| `CNetLiveSystemCtor` | not stated — likely `sub_B76DF0` | `0xB76DF0 – 0xB77072` | `Fable 3/engine/netinit.cpp:108` |

| `ListEntryGetRelease` | `sub_BBE910` | `0xBBE910 – 0xBBE92A` | `Fable 3/engine/gamemain.cpp:18983` |

| `CLuaManagerImplRegisterSleepMenu` | `sub_BC2CD0` | `0xBC2CD0 – 0xBC2DA2` | `Fable 3/engine/luavm.cpp:9876` |

| `CGameComponentCtor` | not stated — likely `sub_BF86E0` | `0xBF86E0 – 0xBF8700` | `Fable 3/engine/gamethread.cpp:368` |

| `CGameComponentDtor` | not stated — likely `sub_BF8730` | `0xBF8730 – 0xBF874B` | `Fable 3/engine/gamethread.cpp:178` |

| `CHeroUniqueIDCtor` | not stated — likely `sub_C1E6A0` | `0xC1E6A0 – 0xC1E6CB` | `Fable 3/engine/gamemain.cpp:19721` |

| `CLuaManagerImplRegisterSoundTools` | `sub_D48870` | `0xD48870 – 0xD48B35` | `Fable 3/engine/luavm.cpp:9845` |

| `CLuaManagerImplRegisterCreature` | `sub_D519C0` | `0xD519C0 – 0xD51ADF` | `Fable 3/engine/luavm.cpp:9858` |

| `CLuaManagerImplRegisterGdb` | `sub_E60EB0` | `0xE60EB0 – 0xE60FA8` | `Fable 3/engine/luavm.cpp:10975` |

| `CLuaManagerImplRegisterRecord` | `sub_E60FB0` | `0xE60FB0 – 0xE611D4` | `Fable 3/engine/luavm.cpp:9834` |

| `CLuaManagerImplRegisterDebugLoco` | `sub_E9AAA0` | `0xE9AAA0 – 0xE9AB0F` | `Fable 3/engine/luavm.cpp:9901` |

| `CLuaManagerImplRegisterDebugLookAt` | `sub_EAA780` | `0xEAA780 – 0xEAA7EF` | `Fable 3/engine/luavm.cpp:9889` |

| `CLuaManagerImplRegisterZoomer` | `sub_EB1810` | `0xEB1810 – 0xEB196B` | `Fable 3/engine/luavm.cpp:9862` |

| `CLuaManagerImplRegisterLookAtHandle` | `sub_EB27A0` | `0xEB27A0 – 0xEB2915` | `Fable 3/engine/luavm.cpp:9850` |

| `CLuaManagerImplRegisterGui` | `sub_EBD600` | `0xEBD600 – 0xEBECE9` | `Fable 3/engine/luavm.cpp:9841` |

| `CLuaManagerImplRegisterDummyObjects` | `sub_EC20D0` | `0xEC20D0 – 0xEC2331` | `Fable 3/engine/luavm.cpp:9838` |

| `CLuaManagerImplRegisterAnimControl` | `sub_EC2D50` | `0xEC2D50 – 0xEC3045` | `Fable 3/engine/luavm.cpp:9816` |

| `CLuaManagerImplRegisterInventoryItem` | `sub_EC4800` | `0xEC4800 – 0xEC49D9` | `Fable 3/engine/luavm.cpp:9812` |

| `SoundByteCtor` | not stated — likely `sub_145D500` | `0x145D500 – 0x145D503` | `Fable 3/engine/gamemain.cpp:14376` |

| `SoundSetChannelLevel` | not stated — likely `sub_145D810` | `0x145D810 – 0x145D828` | `Fable 3/engine/gamemain.cpp:14572` |

| `LoadMasteringProfiles` | not stated — likely `sub_145D870` | `0x145D870 – 0x145D88B` | `Fable 3/engine/gamemain.cpp:17400` |

| `ApplyMasteringProfile` | not stated — likely `sub_145D890` | `0x145D890 – 0x145D8C9` | `Fable 3/engine/gamemain.cpp:17524` |

| `GetVfsDesc` | not stated — likely `sub_145DAF0` | `0x145DAF0 – 0x145DAF5` | `Fable 3/engine/gamemain.cpp:12056` |

| `F3AudioNotifAdded` | not stated — likely `sub_145DB00` | `0x145DB00 – 0x145DB1E` | `Fable 3/engine/gamemain.cpp:11655` |

| `F3AudioNotifRemoved` | not stated — likely `sub_145DB20` | `0x145DB20 – 0x145DB3E` | `Fable 3/engine/gamemain.cpp:11782` |

| `F3AudioNotifDefaultRole` | not stated — likely `sub_145DB40` | `0x145DB40 – 0x145DB5F` | `Fable 3/engine/gamemain.cpp:11825` |

| `F3AudioNotifQI` | not stated — likely `sub_145DB60` | `0x145DB60 – 0x145DBC0` | `Fable 3/engine/gamemain.cpp:11580` |

| `F3AudioNotifAddRef` | not stated — likely `sub_145DBC0` | `0x145DBC0 – 0x145DBD5` | `Fable 3/engine/gamemain.cpp:11600` |

| `VfsDescDefaultCtor` | not stated — likely `sub_145DC20` | `0x145DC20 – 0x145DC8A` | `Fable 3/engine/gamemain.cpp:11256` |

| `QuerySoundSystem` | not stated — likely `sub_145DD40` | `0x145DD40 – 0x145DD54` | `Fable 3/engine/gamemain.cpp:14404` |

| `CreateVirtualFilesystem` | not stated — likely `sub_145DD80` | `0x145DD80 – 0x145DECE` | `Fable 3/engine/gamemain.cpp:11303`<br>`Fable 3/engine/gamemain.cpp:14300` |

| `F3AudioNotifDefaultFlow` | not stated — likely `sub_145E040` | `0x145E040 – 0x145E21B` | `Fable 3/engine/gamemain.cpp:12296` |

| `F3AudioNotifRelease` | not stated — likely `sub_145E400` | `0x145E400 – 0x145E43C` | `Fable 3/engine/gamemain.cpp:11636` |

| `WideArrayAlloc` | `sub_145E9F0` | `0x145E9F0 – 0x145E98E` | `Fable 3/engine/gamemain.cpp:11395` |

| `VfsDescAssign` | not stated — likely `sub_145EC90` | `0x145EC90 – 0x145ED25` | `Fable 3/engine/gamemain.cpp:11906` |

| `CreateFallbackVfs` | not stated — likely `sub_145EF80` | `0x145EF80 – 0x145EFC8` | `Fable 3/engine/gamemain.cpp:11951` |

| `WideSlotCopy` | `sub_145F320` | `0x145F320 – 0x145F358` | `Fable 3/engine/gamemain.cpp:11422` |

| `WideSlotFill` | `sub_145F4F0` | `0x145F4F0 – 0x145F52A` | `Fable 3/engine/gamemain.cpp:11404` |

| `ReleaseWideSlots` | `sub_145F710` | `0x145F710 – 0x145F735` | `Fable 3/engine/gamemain.cpp:11441` |

| `F3AudioNotifSubStructDtor` | not stated — likely `sub_145F770` | `0x145F770 – 0x145F7B6` | `Fable 3/engine/gamemain.cpp:11612` |

| `ResizeWideArray` | `sub_145F940` | `0x145F940 – 0x145FBA4` | `Fable 3/engine/gamemain.cpp:11451` |

| `ResizeWideArrayWrap` | `sub_145FC60` | `0x145FC60 – 0x145FC98` | `Fable 3/engine/gamemain.cpp:11499` |

| `WideArrayInsert` | `sub_145FD10` | `0x145FD10 – 0x145FD77` | `Fable 3/engine/gamemain.cpp:11546` |

| `GetProcessDelegate` | not stated — likely `sub_14601D0` | `0x14601D0 – 0x14601D2` | `Fable 3/engine/gamemain.cpp:13283` |

| `VfsGetQueryTable` | not stated — likely `sub_1460210` | `0x1460210 – 0x1474011` | `Fable 3/engine/gamemain.cpp:13919` |

| `CLoadAudioBankAtExitInit` | `CLoadAudioBankAtExitInit` | `0x14602D0 – 0x14602F5` | `Fable 3/engine/gamemain.cpp:13015` |

| `InitVirtualFileSystem` | not stated — likely `sub_1460650` | `0x1460650 – 0x1460701` | `Fable 3/engine/gamemain.cpp:11988`<br>`Fable 3/engine/gamemain.cpp:13942` |

| `F3AudioNotifShutdownXAudio2System` | not stated — likely `sub_14609E0` | `0x14609E0 – 0x1460A04` | `Fable 3/engine/gamemain.cpp:12284` |

| `StageLoadMasteringProfiles` | not stated — likely `sub_14611B0` | `0x14611B0 – 0x14611EA` | `Fable 3/engine/gamemain.cpp:17336` |

| `StageApplyMasteringProfile` | not stated — likely `sub_14611F0` | `0x14611F0 – 0x146122F` | `Fable 3/engine/gamemain.cpp:17499` |

| `F3AudioNotifInitXAudio2System` | not stated — likely `sub_1461BF0` | `0x1461BF0 – 0x1461C14` | `Fable 3/engine/gamemain.cpp:12239` |

| `F3AudioNotifXAudio2SystemAtExitInit` | `F3AudioNotifXAudio2SystemAtExitInit` | `0x14601F0 – 0x14601FF` | `Fable 3/engine/gamemain.cpp:14452` |

| `F3AudioNotifXAudio2SystemAtExitShutdown` | `F3AudioNotifXAudio2SystemAtExitShutdown` | `0x1460200 – 0x1460210` | `Fable 3/engine/gamemain.cpp:14489` |

| `F3AudioNotifXAudio2SystemSize` | `F3AudioNotifXAudio2SystemSize` / `F3AudioNotifXAudio2SystemSize_0` | `0x1462740 – 0x1462746` / `0x1462120 – 0x1462126` | `Fable 3/engine/gamemain.cpp:14440` |

| `CLoadAudioBankSize` | `sub_14621A0` | `0x14621A0 – 0x14621A7` | `Fable 3/engine/gamemain.cpp:10945` |

| `CLoadAudioBankDtor` | `sub_14634F0` | `0x14634F0 – 0x1463514` | `Fable 3/engine/gamemain.cpp:10931` |

| `VfsAllocCacheIdentity` | not stated — likely `sub_146D870` | `0x146D870 – 0x146D872` | `Fable 3/engine/gamemain.cpp:12140` |

| `VfsCacheQueryInit` | not stated — likely `sub_146D8E0` | `0x146D8E0 – 0x146D8E7` | `Fable 3/engine/gamemain.cpp:12409` |

| `AudioTickEnterStep` | not stated — likely `sub_146D930` | `0x146D930 – 0x146D93C` | `Fable 3/engine/gamemain.cpp:12939` |

| `AudioTickExitStep` | not stated — likely `sub_146D9D0` | `0x146D9D0 – 0x146D9DC` | `Fable 3/engine/gamemain.cpp:13752` |

| `VfsRefCountCtor` | not stated — likely `sub_146DEC0` | `0x146DEC0 – 0x146DEEC` | `Fable 3/engine/gamemain.cpp:11975` |

| `ProcessDelegateDtor` | not stated — likely `sub_146DFA0` | `0x146DFA0 – 0x146DFA7` | `Fable 3/engine/gamemain.cpp:12741` |

| `CProcessDelegateThiscallCtor` | not stated — likely `sub_146E220` | `0x146E220 – 0x146E275` | `Fable 3/engine/gamemain.cpp:12750` |

| `RegisterVfsGroup1` | not stated — likely `sub_146F130` | `0x146F130 – 0x146F1FA` | `Fable 3/engine/gamemain.cpp:14066` |

| `RegisterVfsGroup2` | not stated — likely `sub_146F200` | `0x146F200 – 0x146F23B` | `Fable 3/engine/gamemain.cpp:14155` |

| `RegisterVfsGroup3` | not stated — likely `sub_146F240` | `0x146F240 – 0x146F24D` | `Fable 3/engine/gamemain.cpp:14186` |

| `RegisterVfsGroup4` | not stated — likely `sub_146F250` | `0x146F250 – 0x146F279` | `Fable 3/engine/gamemain.cpp:14280` |

| `HashSlotContent` | not stated — likely `sub_1473AB0` | `0x1473AB0 – 0x1473AF3` | `Fable 3/engine/gamemain.cpp:17477` |

| `VfsAllocCacheCtor` | not stated — likely `sub_1473CF0` | `0x1473CF0 – 0x1473D64` | `Fable 3/engine/gamemain.cpp:12103` |

| `VfsAllocCacheAlloc` | not stated — likely `sub_1473D70` | `0x1473D70 – 0x1473E12` | `Fable 3/engine/gamemain.cpp:12143` |

| `VfsAllocCacheFinalize` | not stated — likely `sub_1473E20` | `0x1473E20 – 0x1473E5F` | `Fable 3/engine/gamemain.cpp:12206` |

| `VfsQueryTableBuild` | not stated — likely `sub_1473E70` | `0x1473E70 – 0x1473F30` | `Fable 3/engine/gamemain.cpp:13843` |

| `VfsAllocCacheBlockCtor` | confirmed | `0x14741A0 – 0x147421F` | `Fable 3/engine/gamemain.cpp:14245` |

| `VfsAllocCacheFree` | not stated — likely `sub_1474240` | `0x1474240 – 0x14742AF` | `Fable 3/engine/gamemain.cpp:12185` |

| `VfsQueryTableDrain` | not stated — likely `sub_1474320` | `0x1474320 – 0x147439F` | `Fable 3/engine/gamemain.cpp:13892` |

| `VfsAllocCacheInit` | not stated — likely `sub_14743F0` | `0x14743F0 – 0x1474418` | `Fable 3/engine/gamemain.cpp:12127` |

| `CCharStringTripleCtor` | not stated — likely `sub_1474D30` | `0x1474D30` (start only) | `Fable 3/engine/gamemain.cpp:12587` |

| `VfsWorkerPoolInit` | not stated — likely `sub_1476B50` | `0x1476B50 – 0x1476BA8` | `Fable 3/engine/gamemain.cpp:12078` |

| `VfsWorkerCallbackRegister` | not stated — likely `sub_1476D00` | `0x1476D00 – 0x1476D5D` | `Fable 3/engine/gamemain.cpp:12540` |

| `VfsWorkerAddCallback` | `VfsWorkerAddCallback` (renamed from `sub_1477840`) | `0x1477840 – 0x1477898` | `Fable 3/engine/gamemain.cpp:14791` |

| `VfsProviderQueryCtor` | not stated — likely `sub_14778E0` | `0x14778E0 – 0x147794A` | `Fable 3/engine/gamemain.cpp:12501` |

| `VfsQueryProviderPair` | not stated — likely `sub_1477990` | `0x1477990 – 0x14779C8` | `Fable 3/engine/gamemain.cpp:12523` |

| `VfsProviderAlloc` | not stated — likely `sub_1477DA0` | `0x1477DA0 – 0x1477E55` | `Fable 3/engine/gamemain.cpp:12450` |

| `AudioEngineChainSelect` | not stated — likely `sub_1478260` | `0x1478260 – 0x14782A0` | `Fable 3/engine/gamemain.cpp:13266` |

| `AudioDelegateNodeAudioStep` | not stated — likely `sub_1478600` | `0x1478600 – 0x1478680` | `Fable 3/engine/gamemain.cpp:13234` |

| `AudioQueueItemProcess` | not stated — likely `sub_1478820` | `0x1478820 – 0x1478977` | `Fable 3/engine/gamemain.cpp:13069` |

| `AudioTickFairnessPass` | not stated — likely `sub_1478B30` | `0x1478B30 – 0x1478B9A` | `Fable 3/engine/gamemain.cpp:13177` |

| `AudioDelegateQueueDrain` | not stated — likely `sub_1478BA0` | `0x1478BA0 – 0x1478D16` | `Fable 3/engine/gamemain.cpp:13575` |
| `AudioQueueInsert` | `AudioQueueInsert` (renamed from `sub_1478D20`) | `0x1478D20 – 0x1478E23` | `Fable 3/engine/gamemain.cpp:16182` |
| `ProviderBlockInRange` | `ProviderBlockInRange` (renamed from `sub_1477CE0`) | `0x1477CE0 – 0x1477D01` | `Fable 3/engine/gamemain.cpp:16095` |
| `ProviderBlockConsume` | `ProviderBlockConsume` (renamed from `sub_1477EA0`) | `0x1477EA0 – 0x1477F02` | `Fable 3/engine/gamemain.cpp:16113` |
| `AudioQueueInsertTail` | `AudioQueueInsertTail` (renamed from `sub_147C9B0`) | `0x147C9B0 – 0x147CA3F` | `Fable 3/engine/gamemain.cpp:16146` |

| `AudioDelegateTickStep` | not stated — likely `sub_1478F20` | `0x1478F20 – 0x1478FE1` | `Fable 3/engine/gamemain.cpp:12952` |

| `AudioEngineCtor` | not stated — likely `sub_1479440` | `0x1479440 – 0x14795A0` | `Fable 3/engine/gamemain.cpp:12771` |

| `AudioDelegateNodeProcess` | not stated — likely `sub_1479800` | `0x1479800 – 0x1479A57` | `Fable 3/engine/gamemain.cpp:13320` |

| `AudioDelegateNodeListPass` | not stated — likely `sub_1479A90` | `0x1479A90` (start only) | `Fable 3/engine/gamemain.cpp:13519` |

| `AudioProcessDelegateTick` | not stated — likely `sub_147A740` | `0x147A740 – 0x147A74B` | `Fable 3/engine/gamemain.cpp:13772` |

| `AudioProcessDelegateInit` | not stated — likely `sub_147A750` | `0x147A750 – 0x147A7AC` | `Fable 3/engine/gamemain.cpp:13825` |

| `AudioQueueBlockRelease` | not stated — likely `sub_147AA20` | `0x147AA20 – 0x147AA86` | `Fable 3/engine/gamemain.cpp:13011` |

| `AudioNodeConsumedWalk` | not stated — likely `sub_147AF40` | `0x147AF40` (start only) | `Fable 3/engine/gamemain.cpp:13470` |

| `VfsRegisterCodecComponent` | not stated — likely `sub_147E880` | `0x147E880` (start only) | `Fable 3/engine/gamemain.cpp:14237` |

| `SIMDVectorInit3` | not stated — likely `sub_147F6B0` | `0x147F6B0` (start only) | `Fable 3/engine/gamemain.cpp:12675` |

| `AudioEngineFaderDtor` | `sub_14833E0` | `0x14833E0 – 0x1483612` | `Fable 3/engine/gamemain.cpp:12726` |

| `AudioEngineFaderCtor` | not stated — likely `sub_14843C0` | `0x14843C0 – 0x14844FD` | `Fable 3/engine/gamemain.cpp:12687` |

| `GetRwLockCriticalSection` | not stated — likely `sub_148D350` | `0x148D350 – 0x148D35C` | `Fable 3/engine/gamemain.cpp:12819` |

| `SetProcessedCommitNumber` | not stated — likely `sub_148E290` | `0x148E290 – 0x148E2C0` | `Fable 3/engine/gamemain.cpp:13710` |

| `CommitCommand` | not stated — likely `sub_148E500` | `0x148E500 – 0x148E534` | `Fable 3/engine/gamemain.cpp:13735` |

| `SyncLockedStateChains` | not stated — likely `sub_1496FA0` | `0x1496FA0 – 0x1497122` | `Fable 3/engine/gamemain.cpp:12830` |

| `VfsCacheQueryImpl` | not stated — likely `sub_14972C0` | `0x14972C0 – 0x149731C` | `Fable 3/engine/gamemain.cpp:12394` |

| `VfsComponentMapCtor` | not stated — likely `sub_14B2460` | `0x14B2460` (start only) | `Fable 3/engine/gamemain.cpp:11970` |

| `VfsAllocTestFilterComponent` | not stated — likely `sub_15091F0` | `0x15091F0 – 0x1509207` | `Fable 3/engine/gamemain.cpp:14175` |

| `VfsAllocCodecXwmaComponent` | `VfsAllocCodecXwmaComponent` | `0x150AFF0` (start only) | `Fable 3/engine/gamemain_audio.cpp` |

| `CodecXwmaWorkerCallback` | `sub_150B110` (renamed) | `0x150B110 – 0x150B14F` | `Fable 3/engine/gamemain_audio.cpp` |

| `CMapBaseCtor` | not stated — likely `sub_150C5A0` | `0x150C5A0` (start only) | `Fable 3/engine/gamemain.cpp:12601` |

| `AudioFrameworkInit` | not stated — likely `sub_150D180` | `0x150D180 – 0x150D1D8` | `Fable 3/engine/gamemain.cpp:13800` |

| `AudioQueuePoll` | not stated — likely `sub_150D380` | `0x150D380 – 0x150D399` | `Fable 3/engine/gamemain.cpp:12997` |

| `AudioFloatBlockInit` | not stated — likely `sub_150E180` | `0x150E180` (start only) | `Fable 3/engine/gamemain.cpp:12627` |

| `XLipApplyComponentSettings` | `sub_17B2C30` | `0x17B2C30 – 0x17B2DDD` | `Fable 3/engine/XLip.cpp:3593` |

| `XLipAddLanguage` | `sub_17B3570` | `0x17B3570 – 0x17B3688` | `Fable 3/engine/XLip.cpp:2499` |

| `XLipRegisterThreadUILanguages` | `sub_17B3690` | `0x17B3690 – 0x17B3950` | `Fable 3/engine/XLip.cpp:2566` |

| `XLipRegisterUserUILanguages` | `sub_17B3950` | `0x17B3950 – 0x17B3A50` | `Fable 3/engine/XLip.cpp:2607` |

| `XLipInitUILanguages` | `sub_17B3A50` | `0x17B3A50 – 0x17B3BB6` | `Fable 3/engine/XLip.cpp:2625` |

| `XLipUpdateComponentCultureList` | `sub_17B3B00` | `0x17B3B00 – 0x17B3CC0` | `Fable 3/engine/XLip.cpp:2650` |

| `XLipUpdateComponentCultureLists` | `sub_17B3CC0` | `0x17B3CC0 – 0x17B3D18` | `Fable 3/engine/XLip.cpp:2677` |

| `XLipSettingsMapFind` | `sub_17B4270` | `0x17B4270 – 0x17B43B6` | `Fable 3/engine/XLip.cpp:3551` |

| `XLipStrReset` | `sub_17B8EC0` | `0x17B8EC0 – 0x17B8EF0` | `Fable 3/engine/XLip.cpp:651` |

| `XLipStrAssign` | `sub_17B8EF0` | `0x17B8EF0 – 0x17B906E` | `Fable 3/engine/XLip.cpp:1726` |

| `XLipStrDtor` | `sub_17B8F30` | `0x17B8F30 – 0x17B8F47` | `Fable 3/engine/XLip.cpp:640` |

| `XLipClearLanguageList` | `sub_17B9760` | `0x17B9760 – 0x17B97B8` | `Fable 3/engine/XLip.cpp:2547` |

| `XLipMapClear` | `sub_17BE8F0` | `0x17BE8F0 – 0x17BE948` | `Fable 3/engine/XLip.cpp:847` |

| `CreateLipFSRoot` | `sub_17BEE80` | `0x17BEE80 – 0x17BF102` | `Fable 3/engine/XLip.cpp:1576` |

| `InitLipFSRoot` | `sub_17BF110` | `0x17BF110 – 0x17BF32D` | `Fable 3/engine/XLip.cpp:1570`<br>`Fable 3/engine/XLip.cpp:2245` |

| `RegisterLipComponent` | `sub_17BF400` | `0x17BF400 – 0x17BF76A` | `Fable 3/engine/XLip.cpp:1836` |

| `XLipBringUpComponents` | `sub_17BF770` | `0x17BF770 – 0x17BFC20` | `Fable 3/engine/XLip.cpp:2703` |

| `XLipGetComponentLanguage` | `sub_17BFC20` | `0x17BFC20 – 0x17BFF58` | `Fable 3/engine/XLip.cpp:3059` |

| `XLipGetCultureCount` | `sub_17C0610` | `0x17C0610 – 0x17C0674` | `Fable 3/engine/XLip.cpp:3141` |

| `XLipGetCultureName` | `sub_17C0680` | `0x17C0680 – 0x17C08D0` | `Fable 3/engine/XLip.cpp:3176` |

| `NormalizeLipPath` | `sub_17C08D0` | `0x17C08D0 – 0x17C0A0C` | `Fable 3/engine/XLip.cpp:1441` |

| `XLipFindRoot` | `sub_17C0A10` | `0x17C0A10 – 0x17C0A3F` | `Fable 3/engine/XLip.cpp:2137` |

| `FindLipComponentByName` | `sub_17C0B00` | `0x17C0B00 – 0x17C0C0A` | `Fable 3/engine/XLip.cpp:1766` |

| `FindLipComponentByPath` | `sub_17C0BB0` | `0x17C0BB0 – 0x17C0C59` | `Fable 3/engine/XLip.cpp:1786` |

| `XLipGetCultureId` | `sub_17C0C60` | `0x17C0C60 – 0x17C0DAF` | `Fable 3/engine/XLip.cpp:2459` |

| `XLipFindRegisteredCulture` | `sub_17C0D90` | `0x17C0D90 – 0x17C0E08` | `Fable 3/engine/XLip.cpp:2353` |

| `XLipStrAppendStr` | `sub_17C1190` | `0x17C1190 – 0x17C11A8` | `Fable 3/engine/XLip.cpp:2182` |

| `XLipStrRFind` | `sub_17C11E0` | `0x17C11E0 – 0x17C11F8` | `Fable 3/engine/XLip.cpp:2231` |

| `XLipStrSubstr` | `sub_17C1200` | `0x17C1200 – 0x17C1240` | `Fable 3/engine/XLip.cpp:2194` |

| `XLipVecCap4` | `sub_17C13C0` | `0x17C13C0 – 0x17C13E8` | `Fable 3/engine/XLip.cpp:2131` |

| `LipCompRegReserve` | `sub_17C1A60` | `0x17C1A60 – 0x17C1B3B` | `Fable 3/engine/XLip.cpp:1680` |

| `LipCompRegCap` | `sub_17C1BD0` | `0x17C1BD0 – 0x17C1BFA` | `Fable 3/engine/XLip.cpp:1672` |

| `LipCompRegPush` | `sub_17C1C10` | `0x17C1C10 – 0x17C1C7C` | `Fable 3/engine/XLip.cpp:1697` |

| `LipDwordVecAt` | `sub_17C1D70` | `0x17C1D70 – 0x17C1D9F` | `Fable 3/engine/XLip.cpp:461` |

| `LipDwordVecSize` | `sub_17C2B10` | `0x17C2B10 – 0x17C2B2A` | `Fable 3/engine/XLip.cpp:420` |

| `LipPathRemoveChar` | `sub_17C47E0` | `0x17C47E0 – 0x17C4842` | `Fable 3/engine/XLip.cpp:1426` |

| `XLipComponentCtor` | `sub_17C65E0` | `0x17C65E0 – 0x17C6654` | `Fable 3/engine/XLip.cpp:1754` |

| `XLipClearTaskVector` | `sub_17C6B20` | `0x17C6B20 – 0x17C6DB0` | `Fable 3/engine/XLip.cpp:2687` |

| `InitLipRuntime` | `sub_17CA130` | `0x17CA130 – 0x17CA256` | `Fable 3/engine/XLip.cpp:498` |

| `ReleaseLipRuntime` | `sub_17CA260` | `0x17CA260 – 0x17CA3FB` | `Fable 3/engine/XLip.cpp:4039` |

| `XLipIsFSRoot` | `sub_17D1800` | `0x17D1800 – 0x17D1832` | `Fable 3/engine/XLip.cpp:3857` |

| `XLipCultureParamsDtor` | `sub_17CA610` | `0x17CA610 – 0x17CA63C` | `Fable 3/engine/XLip.cpp:1289` |

| `LipDwordVecResize` | `sub_17CA660` | `0x17CA660 – 0x17CA71D` | `Fable 3/engine/XLip.cpp:425` |

| `LipCultureParamsCtor` | `sub_17CB6F0` | `0x17CB6F0 – 0x17CB717` | `Fable 3/engine/XLip.cpp:475` |

| `XLipClearCultureList` | `sub_17CB740` | `0x17CB740 – 0x17CB7FC` | `Fable 3/engine/XLip.cpp:820` |

| `XLipCultureInfoDtorFree` | `sub_17CB870` | `0x17CB870 – 0x17CB89C` | `Fable 3/engine/XLip.cpp:757` |

| `XLipGetCultureInfoPtr` | `sub_17CC320` | `0x17CC320 – 0x17CC4E2` | `Fable 3/engine/XLip.cpp:3287` |

| `XLipGetCultureInfo` | `sub_17CC4F0` | `0x17CC4F0 – 0x17CD06D` | `Fable 3/engine/XLip.cpp:2372` |

| `XLipLoadCultures` | `sub_17CC7C0` | `0x17CC7C0 – 0x17CC931` | `Fable 3/engine/XLip.cpp:1299` |

| `XLipParseVersionLine` | `sub_17CC940` | `0x17CC940 – 0x17CCAAF` | `Fable 3/engine/XLip.cpp:1042` |

| `XLipParseCultureDefLine` | `sub_17CCAB0` | `0x17CCAB0 – 0x17CD061` | `Fable 3/engine/XLip.cpp:1104` |

| `XLipFindCultureDef` | `sub_17CD070` | `0x17CD070 – 0x17CD149` | `Fable 3/engine/XLip.cpp:2330` |

| `XLipCultureParamsInstall` | `sub_17CD150` | `0x17CD150 – 0x17CD169` | `Fable 3/engine/XLip.cpp:1250` |

| `LipCultureListReserve` | `sub_17CD1B0` | `0x17CD1B0 – 0x17CD319` | `Fable 3/engine/XLip.cpp:782` |

| `LipCultureListCap` | `sub_17CD320` | `0x17CD320 – 0x17CD354` | `Fable 3/engine/XLip.cpp:768` |

| `LipCultureListPush` | `sub_17CD360` | `0x17CD360 – 0x17CD3D3` | `Fable 3/engine/XLip.cpp:801` |

| `LipCultureListSize` | `sub_17CD570` | `0x17CD570 – 0x17CD58A` | `Fable 3/engine/XLip.cpp:776` |

| `XLipReadCultureFile` | `sub_17CEC00` | `0x17CEC00 – 0x17CF274` | `Fable 3/engine/XLip.cpp:865` |

| `XLipTrimWide` | `sub_17CF280` | `0x17CF280 – 0x17CF36D` | `Fable 3/engine/XLip.cpp:605` |

| `XLipCultureInfoCtor` | `sub_17CF840` | `0x17CF840 – 0x17CF967` | `Fable 3/engine/XLip.cpp:730` |

| `SetLipMemAllocators` | not stated — likely `sub_17D0330` | `0x17D0330 – 0x17D0346` | `Fable 3/engine/XLip.cpp:334` |

| `LipMemAlloc` | `sub_17D0350` | `0x17D0350 – 0x17D043D` | `Fable 3/engine/XLip.cpp:364` |

| `LipMemFree` | `sub_17D0440` | `0x17D0440 – 0x17D049A` | `Fable 3/engine/XLip.cpp:388` |

| `XLipAssert` | `sub_17D04A0` | `0x17D04A0 – 0x17D056F` | `Fable 3/engine/XLip.cpp:1368` |

| `XLipDebugMessage` | not stated — likely `sub_17D0570` | `0x17D0570 – 0x17D0602` | `Fable 3/engine/XLip.cpp:1810` |

| `XLipDebugMessageSink` | `sub_17D0610` | `0x17D0610 – 0x17D0615` | `Fable 3/engine/XLip.cpp:1804` |

| `XLipFSRootCtor` | `sub_17D08C0` | `0x17D08C0 – 0x17D090C` | `Fable 3/engine/XLip.cpp:1557` |

| `XLipFSRootDtor` | `sub_17D1A10` | `0x17D1A10 – 0x17D1A3C` | `Fable 3/engine/XLip.cpp:1518` |

| `NvApiTeardownUnload` | not stated — likely `sub_17D1E60` | `0x17D1E60 – 0x17D1F31` | `Fable 3/engine/worker.cpp:4597` |

| `NvApiTeardownFlush` | not stated — likely `sub_17D6510` | `0x17D6510 – 0x17D65BF` | `Fable 3/engine/worker.cpp:4557` |

| `NvApiDestroyObject` | not stated — likely `sub_17D6740` | `0x17D6740 – 0x17D67F5` | `Fable 3/engine/worker.cpp:4642` |

| `SteamAPI_Init` | not stated — likely `sub_17DA5EA` | `0x17DA5EA – 0x17DA5F0` | `Fable 3/engine/gamemain.cpp:118` |

| `WriteStreamEnterElement` | not stated — likely `sub_17DAC00` | `0x17DAC00 – 0x17DAC73` | `Fable 3/engine/gamemain.cpp:1392` |

| `WriteXmlStreamAdvance` | `sub_17DAC80` | `0x17DAC80 – 0x17DAC89` | `Fable 3/engine/gamemain.h:286` |

| `WriteXmlStreamToFile` | not stated — likely `sub_17DB2C0` | `0x17DB2C0` (start only) | `Fable 3/engine/gamemain.h:293` |

| `CXMLWriteStreamCtor` | not stated — likely `sub_17DB800` | `0x17DB800` (start only) | `Fable 3/engine/gamemain.h:264` |

| `CXMLWriteStreamDtor` | not stated — likely `sub_17DB830` | `0x17DB830` (start only) | `Fable 3/engine/gamemain.h:267` |

| `ReopenXmlFileBlock` | `sub_17DBD50` | `0x17DBD50 – 0x17DBD9C` | `Fable 3/engine/gamemain_filesys.cpp:12234` |

| `XmlParseEntryBlock` | `sub_17E69D0` | `0x17E69D0 – 0x17E6A42` | `Fable 3/engine/gamemain_xml.cpp:358` |

| `CLegacyMemoryFileSlot8Stub` | not stated — likely `sub_17FD6F0` | `0x17FD6F0 – 0x17FD6F3` | `Fable 3/engine/gamemain.cpp:6683` |

| `WidePathToAnsiSlot` | not stated — likely `sub_17FD700` | `0x17FD700 – 0x17FD712` | `Fable 3/engine/gamemain.cpp:6801` |

| `LegacyFileDtor` | not stated — likely `sub_17FD970` | `0x17FD970 – 0x17FD9A7` | `Fable 3/engine/gamemain.h:172` |

| `LegacyFileHasData` | `sub_17FDC30` | `0x17FDC30 – 0x17FDC39` | `Fable 3/engine/gamemain.h:127` |

| `CLegacyMemoryFileCtorInit` | `sub_17FDC40` | `0x17FDC40 – 0x17FDC5C` | `Fable 3/engine/gamemain.cpp:6992`<br>`Fable 3/engine/gamemain.h:131` |

| `CLegacyMemoryFileReleaseFileHandle` | not stated — likely `sub_17FDC60` | `0x17FDC60 – 0x17FDC7B` | `Fable 3/engine/gamemain.cpp:6462` |

| `CLegacyMemoryFileReadChunk` | not stated — likely `sub_17FDC80` | `0x17FDC80 – 0x17FDCC8` | `Fable 3/engine/gamemain.cpp:6493` |

| `CLegacyMemoryFileWrite` | not stated — likely `sub_17FDCD0` | `0x17FDCD0 – 0x17FDD12` | `Fable 3/engine/gamemain.cpp:6552` |

| `CLegacyMemoryFileSetCounter` | not stated — likely `sub_17FDD20` | `0x17FDD20 – 0x17FDD30` | `Fable 3/engine/gamemain.cpp:6608` |

| `CLegacyMemoryFileAddCounter` | not stated — likely `sub_17FDD30` | `0x17FDD30 – 0x17FDD40` | `Fable 3/engine/gamemain.cpp:6635` |

| `CLegacyMemoryFileGetCounter` | not stated — likely `sub_17FDD40` | `0x17FDD40 – 0x17FDD4D` | `Fable 3/engine/gamemain.cpp:6660` |

| `CLegacyMemoryFileGetLength` | not stated — likely `sub_17FDD50` | `0x17FDD50 – 0x17FDD5A` | `Fable 3/engine/gamemain.cpp:6699` |

| `CLegacyMemoryFileReleaseInnerStream` | not stated — likely `sub_17FDD60` | `0x17FDD60 – 0x17FDD83` | `Fable 3/engine/gamemain.cpp:6767` |

| `LegacyMemoryFileGetDataWord` | `sub_17FDD90` | `0x17FDD90 – 0x17FDDAF` | `Fable 3/engine/luavm.cpp:9690` |

| `GetGlobalFileSystemSlot` | `sub_17FDDF0` | `0x17FDDF0 – 0x17FDE20` | `Fable 3/engine/gamemain.cpp:6414` |

| `ReleaseLegacyMemoryFile` | `sub_17FDE20` | `0x17FDE20 – 0x17FDE5D` | `Fable 3/engine/gamemain.cpp:9139`<br>`Fable 3/engine/gamemain.h:164` |

| `CLegacyFileOpen` | not stated — likely `sub_17FE0A0` | `0x17FE0A0 – 0x17FE271` | `Fable 3/engine/gamemain.cpp:7030` |

| `CLegacyMemoryFileOpen` | `sub_17FE290` | `0x17FE290 – 0x17FE46B` | `Fable 3/engine/gamemain.cpp:6865` |

| `LegacyFileCtor` | not stated — likely `sub_17FE870` | `0x17FE870 – 0x17FE8A5` | `Fable 3/engine/gamemain.h:117` |

| `CLegacyMemoryFileCtor` | `sub_17FE8B0` | `0x17FE8B0 – 0x17FE8E4` | `Fable 3/engine/gamemain.cpp:7010` |

| `Dtor` | `sub_18004B0` | `0x18004B0 – 0x1800502` | `Fable 3/engine/gamemain.cpp:6845` |

| `FinalizeModelHeaders` | not stated — likely `sub_18013B0` | `0x18013B0 – 0x18013C6` | `Fable 3/engine/gamemain.cpp:19441` |

| `FileSubsysBuildDirNode` | `sub_18013D0` | `0x18013D0 – 0x18014EA` | `Fable 3/engine/gamemain.cpp:22199` |

| `FileSubsysEntrySearch` | `sub_18014F0` | `0x18014F0 – 0x180156F` | `Fable 3/engine/gamemain.cpp:21824` |

| `FileSubsysLoadVfsConfig` | `sub_1801580` | `0x1801580 – 0x180161F` | `Fable 3/engine/gamemain.cpp:22136` |

| `FileSubsysMountCollection` | not stated — likely `sub_1801620` | `0x1801620 – 0x18016F3` | `Fable 3/engine/gamemain.cpp:8372` |

| `FileSubsysErase` | `sub_1801700` | `0x1801700 – 0x18017B0` | `Fable 3/engine/XLip.cpp:275` |

| `FileSubsysRegisterDir` | `sub_1801890` | `0x1801890 – 0x1801990` | `Fable 3/engine/gamemain.cpp:22281` |

| `FileSubsysRegisterArchive` | `sub_1801990` | `0x1801990 – 0x1801A25` | `Fable 3/engine/gamemain_filesys.cpp:15547` |

| `FileSubsysCtor` | `sub_1801A30` | `0x1801A30 – 0x1801A95` | `Fable 3/engine/gamemain.cpp:21147` |

| `GetFileSubsystem` | not stated — likely `sub_1801C20` | `0x1801C20 – 0x1801C70` | `Fable 3/engine/gamemain.cpp:21282` |

| `FileSubsysEntryAdvance` | `sub_1801EE0` | `0x1801EE0 – 0x1801F43` | `Fable 3/engine/gamemain.cpp:21760` |

| `FileSubsysReleaseRange` | `sub_18030E0` | `0x18030E0 – 0x18030F1` | `Fable 3/engine/gamemain.cpp:21173` |

| `FileSubsysVecGrow` | `sub_1803F80` | `0x1803F80 – 0x180402F` | `Fable 3/engine/gamemain_filesys.cpp:5761` |

| `FileSubsysVecAlloc` | `sub_18020E0` | `0x18020E0 – 0x180214E` | `Fable 3/engine/gamemain_filesys.cpp:5540` |

| `FileSubsysVecCopyRange` | `sub_1802C20` | `0x1802C20 – 0x1802C5E` | `Fable 3/engine/gamemain_filesys.cpp:5550` |

| `FileSubsysVecAssignRange` | `sub_1802860` | `0x1802860 – 0x180289E` | `Fable 3/engine/gamemain_filesys.cpp:5571` |

| `FileSubsysVecFill` | `sub_1803150` | `0x1803150 – 0x1803186` | `Fable 3/engine/gamemain_filesys.cpp:5591` |

| `FileSubsysVecMoveRangeBack` | `sub_1802D80` | `0x1802D80 – 0x1802DCA` | `Fable 3/engine/gamemain_filesys.cpp:5614` |

| `FileSubsysVecTooLong` | `sub_1803250` | `0x1803250 – 0x18032D9` | `Fable 3/engine/gamemain_filesys.cpp:5640` |

| `FileSubsysVecCopyRangeRet` | `sub_1803940` | `0x1803940 – 0x180396C` | modelled inline inside `FileSubsysVecInsert` |

| `FileSubsysVecInsert` | `sub_18039B0` | `0x18039B0 – 0x1803BD9` | `Fable 3/engine/gamemain_filesys.cpp:5669` |

| `FileSubsysAppendDirNode` | `sub_18041D0` | `0x18041D0 – 0x1804244` | `Fable 3/engine/gamemain.cpp:22252` |

| `FileSubsysDtor` | `sub_1804620` | `0x1804620 – 0x18046C5` | `Fable 3/engine/gamemain.cpp:21238` |

| `LookupBnk` | `LookupBnk` | `0x1806060 – 0x1806067` | `Fable 3/engine/gamemain_gui.cpp:979` |

| `ScriptHashHasError` | `sub_180AF10` | `0x180AF10 – 0x180AF64` | `Fable 3/engine/luavm.cpp:9682` |

| `VfsReloadFileEntry` | `sub_180D220` | `0x180D220 – 0x180D3E1` | `Fable 3/engine/gamemain.cpp:21862` |

| `VfsEntryLoad` | `sub_180D3F0` | `0x180D3F0 – 0x180D571` | `Fable 3/engine/gamemain.cpp:9966` |

| `GetVfsArchiveCollection` | `sub_180D9B0` | `0x180D9B0 – 0x180DA37` | `Fable 3/engine/gamemain.cpp:21681` |

| `VfsTreeRightmost` | `sub_180DD60` | `0x180DD60 – 0x180DD7C` | `Fable 3/engine/gamemain_filesys.cpp:14343` |

| `VfsTreeLeftmost` | `sub_180DD80` | `0x180DD80 – 0x180DD9B` | `Fable 3/engine/gamemain_filesys.cpp:14361` |

| `VfsTreeRotateRight` | `sub_180DDB0` | `0x180DDB0 – 0x180DE00` | `Fable 3/engine/gamemain_filesys.cpp:14416` |

| `VfsCollectionVecIterAdvance` | `sub_180DF70` | `0x180DF70 – 0x180DFD3` | `Fable 3/engine/gamemain.cpp:21432` |

| `VfsCollectionTreeIterAdvance` | `sub_180E070` | `0x180E070 – 0x180E0D3` | `Fable 3/engine/gamemain.cpp:21474` |

| `VfsTreeRotateLeft` | `sub_180E5A0` | `0x180E5A0 – 0x180E5EB` | `Fable 3/engine/gamemain_filesys.cpp:14382` |

| `VfsCollectionVecNodeDtor` | `sub_180F060` | `0x180F060 – 0x180F0A4` | `Fable 3/engine/gamemain.cpp:21383` |

| `VfsCollectionTreeSearch` | `sub_180F0E0` | `0x180F0E0 – 0x180F167` | `Fable 3/engine/gamemain.cpp:21712` |

| `VfsCollectionTreeInit` | `sub_180F350` | `0x180F350 – 0x180F3C4` | `Fable 3/engine/gamemain.cpp:21310` |

| `VfsCollectionVecInit` | `sub_180F3D0` | `0x180F3D0 – 0x180F444` | `Fable 3/engine/gamemain.cpp:21337` |

| `VfsCollectionVecEraseElement` | `sub_180F450` | `0x180F450 – 0x180F77F` | `Fable 3/engine/gamemain.cpp:21511` |

| `VfsCollectionVecEraseRange` | `sub_180FA60` | `0x180FA60 – 0x180FB3E` | `Fable 3/engine/gamemain.cpp:21537` |

| `VfsCollectionTreeEraseElement` | `sub_1810650` | `0x1810650 – 0x18109AA` | `Fable 3/engine/gamemain.cpp:21524` |

| `VfsCollectionTreeNodeDtor` | `sub_18109B0` | `0x18109B0 – 0x1810A1C` | `Fable 3/engine/gamemain.cpp:21403` |

| `VfsCollectionTreeEraseRange` | `sub_1810D20` | `0x1810D20 – 0x1810DFB` | `Fable 3/engine/gamemain.cpp:21594` |

| `VfsArchiveCollectionDtor` | `sub_1810F50` | `0x1810F50 – 0x1810FD6` | `Fable 3/engine/gamemain.cpp:21641` |

| `BuildVfsConfigGroup` | `sub_1812980` | `0x1812980 – 0x1812C0A` | `Fable 3/engine/gamemain.cpp:22040` |

| `FileSubsysCtorBody` | `sub_18134F0` | `0x18134F0 – 0x1813754` | `Fable 3/engine/gamemain.cpp:21094` |

| `VfsLoadConfigRoot` | `sub_1813760` | `0x1813760 – 0x1813850` | `Fable 3/engine/gamemain.cpp:22059` |

| `FileSubsysLoadVfsConfigFile` | `sub_1813850` | `0x1813850 – 0x18138FA` | `Fable 3/engine/gamemain.cpp:22098` |

| `FileSubsysDtorBody` | `sub_1813900` | `0x1813900 – 0x18139AC` | `Fable 3/engine/gamemain.cpp:21199` |

| `FileSubsysSubObjReset72` | `sub_1816500` | `0x1816500` (start only) | `Fable 3/engine/gamemain.cpp:21190` |

| `FileSubsysSubObjReset48` | `sub_18171D0` | `0x18171D0` (start only) | `Fable 3/engine/gamemain.cpp:21194` |

| `FileProviderCtorSlot` | `sub_1817B50` | `0x1817B50 – 0x1817D14` | `Fable 3/engine/gamemain.cpp:21001` |

| `VfsCfgNodeDtor` | `sub_1817FE0` | `0x1817FE0` (start only) | `Fable 3/engine/gamemain.cpp:21182` |

| `RegisterVfsConfig` | `sub_18192A0` | `0x18192A0 – 0x181931B` | `Fable 3/engine/gamemain.cpp:22051` |

| `VfsCfgNodeResCtor` | `sub_18194C0` | `0x18194C0 – 0x18194EC` | `Fable 3/engine/gamemain.cpp:21022` |

| `VfsCfgGroupNodeInit` | `sub_1819600` | `0x1819600 – 0x18196A2` | `Fable 3/engine/gamemain.cpp:21031` |

| `VfsCfgNodeNameSlot` | `sub_181D270` | `0x181D270` (start only) | `Fable 3/engine/gamemain.cpp:21013` |

| `F3QueryAdapterState` | not stated — likely `sub_1887790` | `0x1887790 – 0x1887814` | `Fable 3/engine/worker.cpp:3397` |

| `F3IsOsMajorVersionAtLeast6` | not stated — likely `sub_1887820` | `0x1887820 – 0x188787F` | `Fable 3/engine/worker.cpp:3168` |

| `F3QueryAdapterViaExtEscape` | not stated — likely `sub_1887880` | `0x1887880 – 0x188793A` | `Fable 3/engine/worker.cpp:3187` |

| `F3QueryAdapterViaD3DKMT` | not stated — likely `sub_1887940` | `0x1887940 – 0x1887BB6` | `Fable 3/engine/worker.cpp:3283` |

| `F3GetPrimaryAdapterHandle` | not stated — likely `sub_1887BC0` | `0x1887BC0 – 0x1887CC6` | `Fable 3/engine/worker.cpp:3220` |

| `HandleRawInput` | not stated — likely `sub_188D710` | `0x188D710 – 0x188D8DF` | `Fable 3/engine/worker.cpp:2101` |

| `CInputManagerDxCtor` | not stated — likely `sub_188DE60` | `0x188DE60 – 0x188DF82` | `Fable 3/engine/manager.cpp:213` |

| `StreamWindowAdvance` | not stated — likely `sub_1891170` | `0x1891170 – 0x18911BF` | `Fable 3/engine/gamemain.cpp:9412` |

| `FileDataInputStreamDtor` | not stated — likely `sub_18917A0` | `0x18917A0 – 0x1891801` | `Fable 3/engine/gamemain.cpp:9303` |

| `FileDataInputStreamCtor` | not stated — likely `sub_1892420` | `0x1892420 – 0x1892496` | `Fable 3/engine/gamemain.cpp:9446` |

| `KorePushString` | `sub_18982A0` | `0x18982A0` (start only) | `Fable 3/engine/luavm.cpp:12004` |

| `PauseDebugDNameNodeCtor` | not stated — likely `sub_1898300` | `0x1898300 – 0x189830F` | `Fable 3/engine/gamemain.cpp:17794` |

| `PauseDebugSharedNodeRelease` | not stated — likely `sub_1898310` | `0x1898310 – 0x1898348` | `Fable 3/engine/gamemain.cpp:17824` |

| `PauseDebugSharedNodeFinalize` | not stated — likely `sub_1898350` | `0x1898350 – 0x1898395` | `Fable 3/engine/gamemain.cpp:17804` |

| `PauseDebugSharedNodeRef` | not stated — likely `sub_18983A0` | `0x18983A0 – 0x1898427` | `Fable 3/engine/gamemain.cpp:17841` |

| `CBaseClassDtor` | not stated — likely `sub_18984C0` | `0x18984C0 – 0x18984C6` | `Fable 3/engine/gamethread.cpp:166` |

| `CBaseClassNonCopyableCtor` | not stated — likely `sub_18984D0` | `0x18984D0 – 0x18984D8` | `Fable 3/engine/gamethread.cpp:153` |

| `CNetPacketCallbackDtor` | not stated — likely `sub_1898510` | `0x1898510 – 0x1898553` | `Fable 3/engine/netinit.cpp:551`<br>`Fable 3/engine/netinit.h:95` |

| `HeapStressTest` | not stated — likely `sub_18986E0` | `0x18986E0 – 0x189888C` | `Fable 3/engine/gamethread.cpp:1842` |
| `CompositeRequestGetByteTotal` | `sub_18A1F10` | `0x18A1F10 – 0x18A1F14` | `Fable 3/engine/gamemain_filesys.cpp:370` |


| `CompositeRequestCtor` | `sub_18A2610` | `0x18A2610 – 0x18A2679` | `Fable 3/engine/gamemain_filesys.cpp:493` |

| `CompositeRequestAppendRequest` | `sub_18A26C0` | `0x18A26C0 – 0x18A2788` | `Fable 3/engine/gamemain_filesys.cpp:529` |


| `Win32FileGetWidePathPointer` | `Win32FileGetWidePathPointer` (renamed from `sub_18A36B0`) | `0x18A36B0 – 0x18A36B4` | `Fable 3/engine/gamemain.cpp:6579` |

| `Win32FileSeekAndTruncate` | `Win32FileSeekAndTruncate` (renamed from `sub_18A36C0`) | `0x18A36C0 – 0x18A3727` | `Fable 3/engine/gamemain.cpp:6531` |

| `Win32FileGetFileSize` | `Win32FileGetFileSize` (renamed from `sub_18A3730`) | `0x18A3730 – 0x18A376D` | `Fable 3/engine/gamemain.cpp:6510` |

| `Win32FileGetSubobject` | `Win32FileGetSubobject` (renamed from `sub_18A37A0`) | `0x18A37A0 – 0x18A37BC` | `Fable 3/engine/gamemain.cpp:6554` |

| `Win32FileRead` | `Win32FileRead` (renamed from `sub_18A37C0`) | `0x18A37C0 – 0x18A386E` | `Fable 3/engine/gamemain.cpp:6604` |

| `Win32FileDtor` | `Win32FileDtor` (renamed from `sub_18A38F0`) | `0x18A38F0` (start only) | `Fable 3/engine/gamemain.cpp:6001` |

| `Win32FileInit` | `Win32FileInit` (renamed from `sub_18A3960`) | `0x18A3960 – 0x18A39CE` | `Fable 3/engine/gamemain.cpp:5980` |
| `Win32FileReadRequest` | `Win32FileReadRequest` (renamed from `sub_18A39D0`) | `0x18A39D0 – 0x18A3B9F` | `Fable 3/engine/gamemain_filesys.cpp:1297` |

| `Win32FileCreateScatterRequest` | `Win32FileCreateScatterRequest` (renamed from `sub_18A3BA0`) | `0x18A3BA0 – 0x18A3D22` | `Fable 3/engine/gamemain_filesys.cpp:1416` |

| `Win32ScatterRequestCtor` | `Win32ScatterRequestCtor` (renamed from `sub_189C2F0`; implemented) | `0x189C2F0 – 0x189C638` | `Fable 3/engine/gamemain_filesys.cpp:2095` |

| `ScatterPageListReserve` | `ScatterPageListReserve` (renamed from `sub_1_5C4E80`; modelled inline, not a 1:1 transcription) | `0x5C4E90 – 0x5C4F3B` | `Fable 3/engine/gamemain_filesys.cpp:1992` |

| `ScatterPageListPushBack` | `ScatterPageListPushBack` (renamed from `sub_1_5C4F60`; modelled inline, not a 1:1 transcription) | `0x5C4F70 – 0x5C4FD8` | `Fable 3/engine/gamemain_filesys.cpp:2023` |

| `BasicScatterRequestCtor` | `BasicScatterRequestCtor` (renamed from `sub_18A18F0`; implemented) | `0x18A18F0 – 0x18A1A6D` | `Fable 3/engine/gamemain_filesys.cpp:2441` |

| `BasicScatterRequestDeletingDtor` | `BasicScatterRequestDeletingDtor` (renamed from `sub_1_5C2CF0`; implemented, inlines the sub_18A18A0 teardown) | `0x5C2D00 – 0x5C2D23` | `Fable 3/engine/gamemain_filesys.cpp:2508` |

| `SubRequestListReserve` | `SubRequestListReserve` (renamed from `sub_1_5C2DC0`; modelled inline, not a 1:1 transcription) | `0x5C2DD0 – 0x5C2E87` | `Fable 3/engine/gamemain_filesys.cpp:2258` |

| `SubRequestListPushBack` | `SubRequestListPushBack` (renamed from `sub_1_5C2EC0`; modelled inline, not a 1:1 transcription) | `0x5C2ED0 – 0x5C2F3E` | `Fable 3/engine/gamemain_filesys.cpp:2314` |

| `SubRequestListClear` | `SubRequestListClear` (renamed from `sub_1_5C31F0`; modelled inline, not a 1:1 transcription) | `0x5C3200 – 0x5C3257` | `Fable 3/engine/gamemain_filesys.cpp:2389` |

| `Win32AsyncReadRequestCtor` | `Win32AsyncReadRequestCtor` (renamed from `sub_189C0B0`) | `0x189C0B0 – 0x189C2E2` | `Fable 3/engine/gamemain_filesys.cpp:1782` |

| `Win32RequestSetRange` | `Win32RequestSetRange` (renamed from `sub_189BD00`) | `0x189BD00 – 0x189C046` | `Fable 3/engine/gamemain_filesys.cpp:1595` |

| `Win32RequestDeletingDtor` | `Win32RequestDeletingDtor` (renamed from `sub_5C4CB0`; [BYTE-IDENTICAL] 3-byte naked asm) | `0x5C4CB0 – 0x5C4CB3` | `Fable 3/engine/gamemain_filesys.cpp:479` |


| `Win32FileWrite` | `Win32FileWrite` (renamed from `sub_18A3D30`) | `0x18A3D30 – 0x18A3FA2` | `Fable 3/engine/gamemain.cpp:6648` |

| `RecordCollectionOp` | `RecordCollectionOp` (renamed from `sub_18A5410`) | `0x18A5410 – 0x18A5484` | `Fable 3/engine/gamemain_banks.cpp:2263` |

| `RecordAllocBlock` | `RecordAllocBlock` (renamed from `sub_18A5490`) | `0x18A5490 – 0x18A54C5` | `Fable 3/engine/gamemain_banks.cpp:1846` |

| `Zero3Words` | `unknown_libname_2582` | `0x18A5F10` (start only) | `Fable 3/engine/gamemain.cpp:20143` |

| `BuildReloadedObject` | `sub_18A65B0` | `0x18A65B0 – 0x18A66AE` | `Fable 3/engine/gamemain.cpp:8478` |

| `GetEngineTime` | not stated — likely `sub_18A88E0` | `0x18A88E0` (start only) | `Fable 3/engine/worker.cpp:101` |

| `InitEngineTime` | not stated — likely `sub_18A89A0` | `0x18A89A0 – 0x18A8A2F` | `Fable 3/engine/worker.cpp:125` |

| `MemoryFileReleaseStreamMember` | not stated — likely `sub_18A8C30` | `0x18A8C30 – 0x18A8C91` | `Fable 3/engine/gamemain.cpp:6727` |

| `MemoryFileDtor` | `sub_18A8D60` | `0x18A8D70 – 0x18A8E08` | `Fable 3/engine/gamemain_filesys.cpp:697` |

| `RequestUnsupported` (the twin body) | `sub_18A1F10` | `0x18A1F20 – 0x18A1F26` | `Fable 3/engine/gamemain_filesys.cpp:367` (the same `RequestUnsupported` function, wired into `g_CompositeRequestVtable[8]` too) |

| `MemoryFileCtor` | `sub_18A92A0` | `0x18A92A0 – 0x18A932A` | `Fable 3/engine/gamemain.cpp:5787` |

| `CreateEmptyMemoryFile` | `sub_18A9330` | `0x18A9330 – 0x18A9366` | `Fable 3/engine/gamemain.cpp:5813` |

| `MemoryFileReadFromSource` | `sub_18A9440` | `0x18A9440 – 0x18A96E7` | `Fable 3/engine/gamemain_filesys.cpp:742` |

| `OpenMemoryFile` | `sub_18A9770` | `0x18A9770 – 0x18A97BB` | `Fable 3/engine/gamemain_filesys.cpp:870` |

| `VirtualFileSystemCtor` | not stated — likely `sub_18A98F0` | `0x18A98F0 – 0x18A9961` | `Fable 3/engine/gamemain_vfs.cpp:819` |

| `CreateStreamingManager84` | `sub_18A9970` | `0x18A9970 – 0x18A99A0` | `Fable 3/engine/gamemain_filesys.cpp:14715` |
| `VirtualFileSystemAddArchive` | `sub_18AA190` | `0x18AA190 – 0x18AA2CB` | `Fable 3/engine/gamemain_vfs.cpp:1338` |
| `VirtualFileSystemReindexArchives` | `sub_18A9C60` | `0x18A9C60 – 0x18AA180` | `Fable 3/engine/gamemain_vfs.cpp:1251` |
| `VfsArchiveEntryInit` | `sub_18A9B10` | `0x18A9B10 – 0x18A9B4E` | `Fable 3/engine/gamemain_vfs.cpp:872` |
| `VfsArchiveEntryReset` | `sub_5B2360` | `0x5B2360 – 0x5B239F` | `Fable 3/engine/gamemain_vfs.cpp:851` |
| `VfsArchiveEntryFind` | `sub_5B3DE0` | `0x5B3DE0 – 0x5B3E0B` | `Fable 3/engine/gamemain_vfs.cpp:1228` |
| `VfsArchiveEntryAppend` | `sub_5B25F0` | `0x5B25F0 – 0x5B2680` | `Fable 3/engine/gamemain_vfs.cpp:1196` |
| `VfsArchiveEntryCopy` | `sub_5B3C20` | `0x5B3C20 – 0x5B3C5C` | `Fable 3/engine/gamemain_vfs.cpp:891` |
| `VfsArchiveEntryCopyRange` | `sub_5B4680` | `0x5B4680 – 0x5B46DD` | `Fable 3/engine/gamemain_vfs.cpp:911` |
| `VfsArchiveVectorFillN` | `sub_5B2D20` | `0x5B2D20 – 0x5B2D48` | `Fable 3/engine/gamemain_vfs.cpp:939` |
| `VfsArchiveVectorCopyRange` | `sub_5B5510` | `0x5B5510 – 0x5B5575` | `Fable 3/engine/gamemain_vfs.cpp:951` |
| `VfsArchiveVectorDestroyRange` | `sub_5B4620` | `0x5B4620 – 0x5B4676` | `Fable 3/engine/gamemain_vfs.cpp:970` |
| `VfsArchiveVectorMoveFill` | `sub_5B4810` | `0x5B4810 – 0x5B485E` | `Fable 3/engine/gamemain_vfs.cpp:994` |
| `VfsArchiveVectorShiftUp` | `sub_5B5310` | `0x5B5310 – 0x5B5367` | `Fable 3/engine/gamemain_vfs.cpp:1026` |
| `VfsArchiveVectorIteratorAt` | `sub_5B3B40` | `0x5B3B40 – 0x5B3B8E` | `Fable 3/engine/gamemain_vfs.cpp:1054` |
| `VfsArchiveVectorInsertAt` | `sub_5B2BF0` | `0x5B2BF0 – 0x5B2C90` | `Fable 3/engine/gamemain_vfs.cpp:1168` |
| `VfsArchiveVectorInsert` | `sub_5B3480` | `0x5B3480 – 0x5B36FD` | `Fable 3/engine/gamemain_vfs.cpp:1078` |
| `VfsArchiveVectorAlloc` | `sub_5B4180` | `0x5B4180 – 0x5B41EC` | `Fable 3/engine/gamemain_vfs.cpp:838` |
| `VfsThrowVectorTooLong` | `sub_5B3700` | `0x5B3700 – 0x5B3789` | `Fable 3/engine/gamemain_vfs.cpp:827` |

| `Win32FileSystemGetVolumeInfo` | not stated — likely `sub_18AAB60` | `0x18AAB60 – 0x18AAC2E` | `Fable 3/engine/gamemain.cpp:5944` |

| `Win32FileSystemDtor` | not stated — likely `sub_18AAC30` | `0x18AAC30 – 0x18AAC9A` | `Fable 3/engine/gamemain.cpp:5859` |

| `Win32FileSystemHashResolve` | not stated — likely `sub_18AACA0` | `0x18AACA0 – 0x18AAC30` | `Fable 3/engine/gamemain.cpp:6287` |

| `Win32FileSystemReportOpenFailure` | not stated — likely `sub_18AB350` | `0x18AB350 – 0x18AB3BB` | `Fable 3/engine/gamemain.cpp:6129` |

| `Win32FileSystemOpen` | not stated — likely `sub_18AB470` | `0x18AB470 – 0x18AB768` | `Fable 3/engine/gamemain.cpp:6162` |

| `CreateFileSystemWrapper` | `sub_18ABA60` | `0x18ABA60 – 0x18ABB45` | `Fable 3/engine/gamemain_filesys.cpp:1920` |

| `Win32FileSystemClearOutSlot` | `Win32FileSystemClearOutSlot` (renamed from `sub_18AAB50`) | `0x18AAB50 – 0x18AAB5D` | `Fable 3/engine/gamemain.cpp:7013` |

| `ExtractPathComponent` | not stated — likely `sub_18ABC00` | `0x18ABC00 – 0x18ABC63` | `Fable 3/engine/gamemain.cpp:2969` |

| `NextPathComponent` | not stated — likely `sub_18ABE80` | `0x18ABE80 – 0x18ABEF3` | `Fable 3/engine/gamemain.cpp:3025` |

| `MakePathSlot` | not stated — likely `sub_18ABF00` | `0x18ABF00 – 0x18AC000` | `Fable 3/engine/gamemain.cpp:3200` |

| `SplitPathIntoSlots` | not stated — likely `sub_18ABFA0` | `0x18ABFA0 – 0x18AC060` | `Fable 3/engine/gamemain.cpp:3165` |

| `CwdIntoSlot` | `sub_18AEC00` | `0x18AEC00 – 0x18AEC49` | `Fable 3/engine/gamemain.cpp:2557` |

| `NormalizedCopySlot` | `sub_18AED30` | `0x18AED30 – 0x18AEE0B` | `Fable 3/engine/gamemain.cpp:2620` |

| `RefCwdSlot` | not stated — likely `sub_18AEE10` | `0x18AEE10 – 0x18AEEE3` | `Fable 3/engine/gamemain.cpp:3048` |

| `ChdirSlot` | not stated — likely `sub_18AFA80` | `0x18AFA80 – 0x18AFAFD` | `Fable 3/engine/gamemain.cpp:3119` |


| `ResolvePathCore` | `sub_18AE050` (renamed) | `0x18AE050 – 0x18AE17D` | `Fable 3/engine/gamemain_path.cpp` |

| `ResolvePathSlot` | `sub_18AFB90` | `0x18AFB90 – 0x18AFBF1` | `Fable 3/engine/gamemain.cpp:2656` |

| `DeleteSharedFile` | not stated — likely `sub_18B0420` | `0x18B0420 – 0x18B0494` | `Fable 3/engine/gamemain.cpp:2757`<br>`Fable 3/engine/gamemain.h:213` |

| `CreatePathTree` | not stated — likely `sub_18B0730` | `0x18B0730 – 0x18B0969` | `Fable 3/engine/gamemain.cpp:3229` |

| `SharedFileExists` | not stated — likely `sub_18B0F30` | `0x18B0F30 – 0x18B0F98` | `Fable 3/engine/gamemain.cpp:2711`<br>`Fable 3/engine/gamemain.h:208` |

| `SharedPathExists` | not stated — likely `sub_18B1000` | `0x18B1000 – 0x18B104F` | `Fable 3/engine/gamemain.cpp:3338` |

| `EnsureParentDirectory` | not stated — likely `sub_18B1360` | `0x18B1360 – 0x18B14F5` | `Fable 3/engine/gamemain.cpp:3373`<br>`Fable 3/engine/gamemain.h:298` |

| `SetFrontendEvent` | not stated — likely `sub_18C4540` | `0x18C4540 – 0x18C454E` | `Fable 3/engine/gamemain.cpp:17611` |

| `ResetEventObj` | not stated — likely `sub_18C4550` | `0x18C4550` (start only) | `Fable 3/engine/gamemain.cpp:12668` |

| `WaitForEvent` | not stated — likely `sub_18C4560` | `0x18C4560 – 0x18C45B3` | `Fable 3/engine/gamemain.cpp:17586` |

| `EventObjCtor` | not stated — likely `sub_18C46E0` | `0x18C46E0` (start only) | `Fable 3/engine/gamemain.cpp:12655` |

| `CDiskFileWin32Close` | not stated — likely `sub_18C4840` | `0x18C4840 – 0x18C4873` | `Fable 3/engine/gamemain.cpp:400` |

| `NormalizeSpeechPath` | `sub_18C4AE0` | `0x18C4AE0 – 0x18C4F1E` | `Fable 3/engine/gamemain.cpp:10346` |

| `CDiskFileWin32Open` | not stated — likely `sub_18C5150` | `0x18C5150 – 0x18C53FA` | `Fable 3/engine/gamemain.cpp:279` |

| `SetThreadName` | not stated — likely `sub_18C5840` | `0x18C5840 – 0x18C58C3` | `Fable 3/engine/thread.cpp:7` |

| `VfsWorkerSetAffinity` | not stated — likely `sub_18C5970` | `0x18C5970 – 0x18C597D` | `Fable 3/engine/gamemain.cpp:12070` |

| `VfsWorkerStartThread` | `VfsWorkerStartThread` (renamed from `sub_18C58F0`) | `0x18C58F0 – 0x18C5929` | `Fable 3/engine/gamemain.cpp:14161` |

| `VfsWorkerSpawnThread` | `VfsWorkerSpawnThread` (renamed from `sub_18C59D0`) | `0x18C59D0 – 0x18C5A0E` | `Fable 3/engine/gamemain.cpp:14184` |

| `VfsWorkerCtor` | `VfsWorkerCtor` (renamed from `sub_18C5A60`) | `0x18C5A60 – 0x18C5A89` | `Fable 3/engine/gamemain.cpp:14204` |

| `FillFpsRecordStackStruct` | not stated — likely `sub_18CB350` | `0x18CB350 – 0x18CB3C6` | `Fable 3/engine/worker.cpp:5427` |

| `FreeObjectListContainer` | not stated — likely `sub_18CB3D0` | `0x18CB3D0 – 0x18CB50C` | `Fable 3/engine/worker.cpp:4951` |

| `EnsureObjectListInit` | not stated — likely `sub_18CB5A0` | `0x18CB5A0` (start only) | `Fable 3/engine/worker.cpp:5068` |

| `FlushDeviceOperationLists` | not stated — likely `sub_18CB6A0` | `0x18CB6A0 – 0x18CB96F` | `Fable 3/engine/worker.cpp:5100` |

| `AddStateRegistration` | not stated — likely `sub_18CDB70` | `0x18CDB70 – 0x18CDC3C` | `Fable 3/engine/gamemain.cpp:3668` |

| `SubmitStateRegistration` | not stated — likely `sub_18CDE00` | `0x18CDE00 – 0x18CDE63` | `Fable 3/engine/gamemain.cpp:3726` |

| `ReRegisterGraphicsState` | not stated — likely `sub_18CF6E0` | `0x18CF6E0 – 0x18CF957` | `Fable 3/engine/gamemain.cpp:3789` |

| `BuildGraphicsEntityPool` | not stated — likely `sub_18CFA70` | `0x18CFA70 – 0x18D02D5` | `Fable 3/engine/gamemain.cpp:4490` |

| `SyncGraphicsEntities` | `sub_18D02E0` | `0x18D02E0 – 0x18D0357` | `Fable 3/engine/gamemain.cpp:4901` |

| `RegisterGraphicsEntities` | not stated — likely `sub_18D04D0` | `0x18D04D0 – 0x18D195E` | `Fable 3/engine/gamemain.cpp:4731` |

| `ResetGraphicsEntities` | not stated — likely `sub_18D1960` | `0x18D1960 – 0x18D19AE` | `Fable 3/engine/gamemain.cpp:4964` |

| `CsurfaceGetReadData` | not stated — likely `sub_18D1FA0` | `0x18D1FA0 – 0x18D202E` | `Fable 3/engine/gamemain.cpp:4196` |

| `ClearCsurfacePacked` | not stated — likely `sub_18D2180` | `0x18D2180 – 0x18D22E6` | `Fable 3/engine/gamemain.cpp:4248` |

| `ClearCsurface` | not stated — likely `sub_18D2940` | `0x18D2940 – 0x18D2BF1` | `Fable 3/engine/gamemain.cpp:4350` |

| `CSurfaceGetType` | `CSurfaceGetType` (renamed from `sub_18D33A0`) | `0x18D33A0 – 0x18D33A4` | `Fable 3/engine/gamemain.cpp:4550` |

| `CreateTexture` | not stated — likely `sub_18D33B0` | `0x18D33B0 – 0x18D346A` | `Fable 3/engine/gamemain.cpp:3870` |

| `CSurfaceRowDims` | `CSurfaceRowDims` (renamed from `sub_18D3480`) | `0x18D3480 – 0x18D36FC` | `Fable 3/engine/gamemain.cpp:4439` |

| `CSurfaceAreaForRow` | `CSurfaceAreaForRow` (renamed from `sub_18D3520`) | `0x18D3520 – 0x18D356E` | `Fable 3/engine/gamemain.cpp:4453` |

| `CSurfaceTotalArea` | `CSurfaceTotalArea` (renamed from `sub_18D3680`) | `0x18D3680 – 0x18D36BC` | `Fable 3/engine/gamemain.cpp:4524` |

| `RefreshCsurfaceSlot` | not stated — likely `sub_18D36C0` | `0x18D36C0 – 0x18D374C` | `Fable 3/engine/gamemain.cpp:4083` |

| `FlushFrameStateBuffers` | not stated — likely `sub_18DDDB0` | `0x18DDDB0 – 0x18DDDF2` | `Fable 3/engine/gamemain.cpp:5147` |

| `GlobalZeroInit` | not stated — likely `sub_18E3860` | `0x18E3860 – 0x18E3BF5` | `Fable 3/engine/gamemain.cpp:8888` |

| `ResetGraphicsSurfaces` | not stated — likely `sub_18E6D40` | `0x18E6D40 – 0x18E700C` | `Fable 3/engine/gamemain.cpp:3499` |

| `SetEngineStartedFlag` | not stated — likely `sub_18E7180` | `0x18E7180 – 0x18E7188` | `Fable 3/engine/gamemain.cpp:19666` |

| `TextureStreamerWork` | not stated — likely `sub_18E7FC0` | `0x18E7FC0 – 0x18E8460` | `Fable 3/engine/gamemain.cpp:19680` |

| `TextureStreamerThread` | not stated — likely `sub_18E8460` | `0x18E8460 – 0x18E84BF` | `Fable 3/engine/gamemain.cpp:19684` |

| `StartTextureStreamer` | not stated — likely `sub_18E84C0` | `0x18E84C0 – 0x18E84F4` | `Fable 3/engine/gamemain.cpp:19705` |

| `GetEngineService` | not stated — likely `sub_18E8960` | `0x18E8960 – 0x18E8966` | `Fable 3/engine/gamemain.cpp:19634` |

| `ForwardEngineServiceImpl` | not stated — likely `sub_18E8D50` | `0x18E8D50 – 0x18E8D58` | `Fable 3/engine/gamemain.cpp:19654` |

| `CSortedMapDtor` | not stated — likely `sub_18EB1A0` | `0x18EB1A0 – 0x18EB1C5` | `Fable 3/engine/gamemain.cpp:15030` |

| `InitGlobalsOnce` | not stated — likely `sub_18EBEB0` | `0x18EBEB0 – 0x18EBEC6` | `Fable 3/engine/gamemain.cpp:8898` |

| `GlobalVfsRegistration` | not stated — likely `sub_18ED640` | `0x18ED640 – 0x18EDA79` | `Fable 3/engine/gamemain.cpp:8913` |

| `GetDisplayModeClass` | `sub_18EFF00` | `0x18EFF00 – 0x18EFF49` | `Fable 3/engine/worker.cpp:2848` |

| `IsDeviceLost` | not stated — likely `sub_18EFFA0` | `0x18EFFA0 – 0x18EFFC1` | `Fable 3/engine/gamemain.cpp:5236` |

| `EndFrame` | not stated — likely `sub_18F0100` | `0x18F0100 – 0x18F011A` | `Fable 3/engine/gamemain.cpp:5249` |

| `ClearCurrentThreadId` | not stated — likely `sub_18F0180` | `0x18F0180 – 0x18F018B` | `Fable 3/engine/worker.cpp:292` |

| `IsFullScreen` | not stated — likely `sub_18F02B0` | `0x18F02B0 – 0x18F02BC` | `Fable 3/engine/gamemain.cpp:3451` |

| `GetInterpolatedFrameTime` | not stated — likely `sub_18F0460` | `0x18F0460 – 0x18F04B0` | `Fable 3/engine/worker.cpp:5470` |

| `GetSlotClientRect` | not stated — likely `sub_18F0710` | `0x18F0710 – 0x18F0785` | `Fable 3/engine/worker.cpp:4802` |

| `ApplySlotViewport` | `sub_18F0850` | `0x18F0850 – 0x18F08C7` | `Fable 3/engine/worker.cpp:4709` |

| `BeginFrame` | not stated — likely `sub_18F0B60` | `0x18F0B60 – 0x18F0BBE` | `Fable 3/engine/gamemain.cpp:5216` |

| `TeardownDeviceBase` | not stated — likely `sub_18F0C10` | `0x18F0C10 – 0x18F0C6C` | `Fable 3/engine/worker.cpp:4837` |

| `TeardownDeviceSlot` | not stated — likely `sub_18F0E00` | `0x18F0E00 – 0x18F0E9B` | `Fable 3/engine/worker.cpp:4749` |

| `PresentFrame` | not stated — likely `sub_18F1060` | `0x18F1060 – 0x18F10A7` | `Fable 3/engine/gamemain.cpp:5197` |

| `GetCurrentResolution` | not stated — likely `sub_18F1100` | `0x18F1100 – 0x18F1115` | `Fable 3/engine/gamemain.cpp:3480` |

| `F3InitAdapterState` | not stated — likely `sub_18F1150` | `0x18F1150 – 0x18F11B3` | `Fable 3/engine/worker.cpp:3440` |

| `ReleaseDeviceObjects` | not stated — likely `sub_18F1220` | `0x18F1220 – 0x18F1306` | `Fable 3/engine/worker.cpp:5285` |

| `F3PickBestModeDescriptor` | `sub_18F1510` | `0x18F1510 – 0x18F175B` | `Fable 3/engine/worker.cpp:3718` |

| `DestroyDevice` | not stated — likely `sub_18F1760` | `0x18F1760 – 0x18F17A1` | `Fable 3/engine/worker.cpp:5373` |

| `ShutdownDevice` | not stated — likely `sub_18F17B0` | `0x18F17B0 – 0x18F1804` | `Fable 3/engine/worker.cpp:6100` |

| `SetHWndParent` | not stated — likely `sub_18F1AE0` | `0x18F1AE0 – 0x18F1B21` | `Fable 3/engine/worker.cpp:2802` |

| `FlushRenderFrame` | not stated — likely `sub_18F1F60` | `0x18F1F60 – 0x18F1FB4` | `Fable 3/engine/gamemain.cpp:5260` |

| `CreateD3D9DisplayObject` | not stated — likely `sub_18F21A0` | `0x18F21A0 – 0x18F230F` | `Fable 3/engine/worker.cpp:3472` |

| `ResetXloDevice` | not stated — likely `sub_18F2310` | `0x18F2310 – 0x18F2850` | `Fable 3/engine/worker.cpp:1410` |

| `IsDisplayReady` | not stated — likely `sub_18F2850` | `0x18F2850 – 0x18F28B5` | `Fable 3/engine/worker.cpp:1702` |

| `TrySetDisplayMode` | not stated — likely `sub_18F28C0` | `0x18F28C0 – 0x18F2B22` | `Fable 3/engine/worker.cpp:3833` |

| `SetDisplayMode` | not stated — likely `sub_18F2B30` | `0x18F2B30 – 0x18F2D66` | `Fable 3/engine/worker.cpp:3962` |

| `ScriptHandleTableSlotWriter` | `sub_18F3B20` | `0x18F3B20` (start only) | `Fable 3/engine/luavm.cpp:9208` |

| `ScriptHandleTableCtor` | `sub_18F5E10` | `0x18F5E10` (start only) | `Fable 3/engine/luavm.cpp:9225` |

| `ReadXmlNamedValue` | not stated — likely `sub_18F6600` | `0x18F6600 – 0x18F6641` | `Fable 3/engine/gamemain.cpp:2840`<br>`Fable 3/engine/gamemain.h:302` |

| `GetWorker` | not stated — likely `sub_18F6A40` | `0x18F6A40 – 0x18F6A46` | `Fable 3/engine/worker.cpp:250` |

| `ResizeWorkerWindow` | not stated — likely `sub_18F6A70` | `0x18F6A70 – 0x18F6B77` | `Fable 3/engine/worker.cpp:4067` |

| `WaitForWorkerClose` | not stated — likely `sub_18F6C10` | `0x18F6C10 – 0x18F6C3C` | `Fable 3/engine/gamemain.cpp:5292` |

| `SetOnResetDevice` | not stated — likely `sub_18F6C50` | `0x18F6C50 – 0x18F6C5D` | `Fable 3/engine/worker.cpp:6199` |

| `SetNetHeldCoopFailed` | not stated — likely `sub_18F6C60` | `0x18F6C60 – 0x18F6C6D` | `Fable 3/engine/worker.cpp:6287` |

| `SetArmedPauseOnVMState` | not stated — likely `sub_18F6C70` | `0x18F6C70 – 0x18F6C7D` | `Fable 3/engine/worker.cpp:6264` |

| `SetMultiplayerPauseOnVMState` | not stated — likely `sub_18F6C80` | `0x18F6C80 – 0x18F6C8D` | `Fable 3/engine/worker.cpp:6242` |

| `SetPauseGameOnVMState` | not stated — likely `sub_18F6C90` | `0x18F6C90 – 0x18F6C99` | `Fable 3/engine/worker.cpp:6220` |

| `SetOnCreateDevice` | not stated — likely `sub_18F6CA0` | `0x18F6CA0 – 0x18F6CAD` | `Fable 3/engine/worker.cpp:263` |

| `CManagerWin32_SetFlag` | not stated — likely `sub_18F6CB0` | `0x18F6CB0 – 0x18F6CBA` | `Fable 3/engine/manager.cpp:494` |

| `CManagerWin32_PostFlagMsg` | not stated — likely `sub_18F6CC0` | `0x18F6CC0 – 0x18F6CD6` | `Fable 3/engine/manager.cpp:522` |

| `CManagerWin32_PostMessage` | not stated — likely `sub_18F6CE0` | `0x18F6CE0 – 0x18F6CFE` | `Fable 3/engine/manager.cpp:125` |

| `CManagerWin32_GetFlag` | not stated — likely `sub_18F6DB0` | `0x18F6DB0 – 0x18F6DB4` | `Fable 3/engine/manager.cpp:481` |

| `CManagerWin32_GetWindow` | not stated — likely `sub_18F6DC0` | `0x18F6DC0 – 0x18F6DCC` | `Fable 3/engine/manager.cpp:84` |

| `CManagerBase_MarkExited` | not stated — likely `sub_18F6E20` | `0x18F6E20 – 0x18F6E2D` | `Fable 3/engine/manager.cpp:364` |

| `SetPreTranslate` | not stated — likely `sub_18F6F20` | `0x18F6F20 – 0x18F6F44` | `Fable 3/engine/worker.cpp:6310` |

| `CManagerWin32_StopWorker` | not stated — likely `sub_18F6F80` | `0x18F6F80 – 0x18F6FB8` | `Fable 3/engine/manager.cpp:102` |

| `SetWorker` | not stated — likely `sub_18F6FC0` | `0x18F6FC0` (start only) | `Fable 3/engine/worker.cpp:226` |

| `CWorkerWin32Ctor` | not stated — likely `sub_18F7040` | `0x18F7040 – 0x18F7152` | `Fable 3/engine/worker.cpp:151`<br>`Fable 3/engine/worker.h:89` |

| `CManagerWin32Ctor` | not stated — likely `sub_18F7160` | `0x18F7160 – 0x18F718E` | `Fable 3/engine/manager.cpp:559`<br>`Fable 3/engine/manager.h:23` |

| `SaveSettingsBeforeExit` | not stated — likely `sub_18F71E0` | `0x18F71E0 – 0x18F72AC` | `Fable 3/engine/gamemain.h:228` |

| `InitAccessibilitySettings` | not stated — likely `sub_18F72B0` | `0x18F72B0 – 0x18F7455` | `Fable 3/engine/gamemain.cpp:2871`<br>`Fable 3/engine/gamemain.h:220` |

| `WorkerWndProc` | not stated — likely `sub_18F7A70` | `0x18F7A70 – 0x18F7AD4` | `Fable 3/engine/worker.cpp:2701` |

| `CreateWorkerWindow` | not stated — likely `sub_18F7AE0` | `0x18F7AE0 – 0x18F7C48` | `Fable 3/engine/worker.cpp:2737` |

| `CWorkerWin32_RunGame` | not stated — likely `sub_18F7C50` | `0x18F7C50 – 0x18F7D21` | `Fable 3/engine/worker.cpp:1800` |

| `CManagerWin32_RunGame` | not stated — likely `sub_18F7D30` | `0x18F7D30 – 0x18F7E58` | `Fable 3/engine/manager.cpp:262` |

| `ApplyDisplaySettings` | not stated — likely `sub_18F7E60` | `0x18F7E60 – 0x18F805C` | `Fable 3/engine/worker.cpp:4105` |

| `HandleDisplayModeChange` | not stated — likely `sub_18F8060` | `0x18F8060 – 0x18F82D6` | `Fable 3/engine/worker.cpp:4330` |

| `EnsureWorkerWindow` | not stated — likely `sub_18F82E0` | `0x18F82E0 – 0x18F852D` | `Fable 3/engine/worker.cpp:4218` |

| `PumpWorkerMessages` | not stated — likely `sub_18F8530` | `0x18F8530 – 0x18F85FB` | `Fable 3/engine/worker.cpp:4482` |

| `PumpWorker` | not stated — likely `sub_18F8600` | `0x18F8600 – 0x18F86A9` | `Fable 3/engine/worker.cpp:6147` |

| `CManagerBase_InputQuery3` | not stated — likely `sub_18F86E0` | `0x18F86E0 – 0x18F86EF` | `Fable 3/engine/manager.cpp:406` |

| `CManagerBase_InputQuery2` | not stated — likely `sub_18F86F0` | `0x18F86F0 – 0x18F86FF` | `Fable 3/engine/manager.cpp:383` |

| `CManagerBase_WaitForExit` | not stated — likely `sub_18F8700` | `0x18F8700 – 0x18F8723` | `Fable 3/engine/manager.cpp:344` |

| `GetManager` | not stated — likely `sub_18F8750` | `0x18F8750 – 0x18F8756` | `Fable 3/engine/manager.cpp:669` |

| `CManagerBase_InputAdvance38` | not stated — likely `sub_18F8760` | `0x18F8760 – 0x18F879E` | `Fable 3/engine/manager.cpp:459` |

| `SetManager` | not stated — likely `sub_18F87E0` | `0x18F87E0 – 0x18F8817` | `Fable 3/engine/manager.cpp:642` |

| `CreateMusicManager` | not stated — likely `sub_18F93E0` | `0x18F93E0 – 0x18F94F7` | `Fable 3/engine/gamemain.cpp:14380` |

| `CSoundPlayerCtor` | not stated — likely `sub_18FA020` | `0x18FA020 – 0x18FA0EE` | `Fable 3/engine/gamemain.cpp:14416` |

| `LoadAudioMasteringProfiles` | not stated — likely `sub_18FA3F0` | `0x18FA3F0 – 0x18FA42D` | `Fable 3/engine/gamemain.cpp:17420` |

| `ApplyManagerFadeRates` | not stated — likely `sub_18FA8C0` | `0x18FA8C0 – 0x18FA996` | `Fable 3/engine/gamemain.cpp:14577` |

| `SetManagerLevel` | not stated — likely `sub_18FAA00` | `0x18FAA00 – 0x18FAA59` | `Fable 3/engine/gamemain.cpp:14601` |

| `HeapManagerSetArmed` | `sub_18FAC40` | `0x18FAC40 – 0x18FACB9` | `Fable 3/engine/gamemain.cpp:19261` |

| `SpeechBankRecordReloadAudioBank` | `sub_18FADD0` | `0x18FADD0 – 0x18FAE16` | `Fable 3/engine/gamemain.cpp:10964` |

| `SpeechBankRecordMountReload` | `sub_18FAED0` (renamed) | `0x18FAED0 – 0x18FAF7E` | `Fable 3/engine/gamemain_banks.cpp` |

| `LoadApplyMasteringProfile` | not stated — likely `sub_18FB930` | `0x18FB930 – 0x18FB9AC` | `Fable 3/engine/gamemain.cpp:17547` |

| `RegisterManagerPlayer` | not stated — likely `sub_18FB9B0` | `0x18FB9B0 – 0x18FBA1F` | `Fable 3/engine/gamemain.cpp:14469` |

| `InitManagerFields` | not stated — likely `sub_18FBBA0` | `0x18FBBA0 – 0x18FBCF5` | `Fable 3/engine/gamemain.cpp:14513` |

| `CreateHeapManager` | not stated — likely `sub_18FBD00` | `0x18FBD00 – 0x18FBE09` | `Fable 3/engine/gamemain.cpp:14625` |

| `WideLoadStream` | not stated — likely `sub_1922280` | `0x1922280 – 0x19223F2` | `Fable 3/engine/gamemain.cpp:9259` |

| `OpenDataStreamFile` | not stated — likely `sub_1926050` | `0x1926050 – 0x1926119` | `Fable 3/engine/gamemain.cpp:9489` |

| `GdbLookupBlockInit` | not stated — likely `sub_1926A10` | `0x1926A10 – 0x1926A69` | `Fable 3/engine/gamemain.cpp:7684` |

| `KoreBeginMistInstance` | `sub_19DD510` | `0x19DD510 – 0x19DD539` | `Fable 3/engine/luavm.cpp:12517`<br>`KoreCopyDirectionVector` (`sub_4172B0`, 0x4172B0 - 0x417345) -> `Fable 3/engine/luavm.cpp:12468` |

| `KoreStoreSelectedPrimitive` | `sub_19DE1B0` | `0x19DE1B0` (start only) | `Fable 3/engine/luavm.cpp:12374`<br>`KoreStoreSelectedPrimitiveImpl` (`sub_19DD760`, 0x19DD760 - 0x19DD7CB) -> `Fable 3/engine/luavm.cpp:12333` |

| `KoreReadSelectedPrimitiveEntry` | `sub_19DD840` | `0x19DD840 – 0x19DD8BA` | `Fable 3/engine/luavm.cpp:12287` |

| `KoreReadSelectedPrimitiveID` | `sub_19DE1E0` | `0x19DE1E0 – 0x19DE1EE` | `Fable 3/engine/luavm.cpp:12324` |

| `InitVideoOptionsDefaults` | not stated — likely `sub_19E1380` | `0x19E1380 – 0x19E13BF` | `Fable 3/engine/gamemain.cpp:2244` |

| `KoreCommitRecordBuffer` | `sub_19E19B0` | `0x19E19B0` - `0x19E19B7` | `Fable 3/engine/luavm.cpp:12609` |

| `KoreMaterialUpdateVec4` | `sub_19E2370` | `0x19E2370` (start only) | `Fable 3/engine/luavm.cpp:12268` |

| `KoreMaterialUpdateFloat` | `sub_19E23D0` | `0x19E23D0` (start only) | `Fable 3/engine/luavm.cpp:12009` |

| `KoreFinishMistInstance` | `sub_19E2610` | `0x19E2610 - 0x19E2672` | `Fable 3/engine/luavm.cpp:12594`<br>`WorkerChannelPostPooledSlot` (sub_19D19C0, 0x19D19C0 - 0x19D1AB8) and `PrimitiveInstanceRegister` (sub_19D1AC0, 0x19D1AC0 - 0x19D1BAD) -> `Fable 3/engine/luavm.cpp:18214` / `Fable 3/engine/luavm.cpp:18496` (the pool refill `KoreHandlePoolRefill`, sub_1A38600, stays a [remaining stub]) |

| `PrimitiveInstanceRegister` | `sub_19D1AC0` | `0x19D1AC0 - 0x19D1BAD` | `Fable 3/engine/luavm.cpp:18496` |

| `GuiMistSpriteRefresh` | `sub_19E25B0` | `0x19E25C0 - 0x19E260D` | `Fable 3/engine/luavm.cpp:19593`<br>`WorkerStepRetime` (sub_19D5CF0, 0x19D5D00 - 0x19D5D82) -> `Fable 3/engine/luavm.cpp:19541` (module-static; its other caller is the channel executor's opcode-5 case at 0x19D6A43) |

| `WorkerStepRetime` | `sub_19D5CF0` | `0x19D5D00 - 0x19D5D82` | `Fable 3/engine/luavm.cpp:19541` |

| `PrimitiveTableResize` | `sub_1_42D590` | `0x42D5A0 - 0x42D611` | `Fable 3/engine/luavm.cpp:18354` |

| `DwordListPushBack` | `sub_1_42D1B0` | `0x42D1C0 - 0x42D23B` | `Fable 3/engine/luavm.cpp:18412` |

| `KoreKeyRecord` | `sub_19FAF90` | `0x19FAF90` - `0x19FAF94` | `Fable 3/engine/luavm.cpp:10133` |

| `GetSharedSlotWide` | not stated — likely `sub_19FF560` | `0x19FF560 – 0x19FF56F` | `Fable 3/common/common.cpp:692`<br>`Fable 3/common/common.h:225` |

| `GetLocalizedString` | not stated — likely `sub_19FF570` | `0x19FF570 – 0x19FF57F` | `Fable 3/common/common.cpp:659`<br>`Fable 3/common/common.h:183` |

| `InitSharedSlotWide` | not stated — likely `sub_19FF580` | `0x19FF580 – 0x19FF598` | `Fable 3/common/common.cpp:423`<br>`Fable 3/common/common.h:132` |

| `AssignSharedSlotWide` | `sub_19FF9E0` | `0x19FF9E0 – 0x19FFA14` | `Fable 3/engine/gamemain.cpp:5692` |

| `CopySharedSlotWide` | not stated — likely `sub_19FFA20` | `0x19FFA20 – 0x19FFA65` | `Fable 3/common/common.cpp:561`<br>`Fable 3/common/common.h:172` |

| `ReleaseSharedSlotWide` | not stated — likely `sub_19FFA70` | `0x19FFA70 – 0x19FFAAD` | `Fable 3/common/common.cpp:512`<br>`Fable 3/common/common.h:145` |

| `AnsiFromWideSlot` | not stated — likely `sub_19FFAB0` | `0x19FFAB0 – 0x19FFB51` | `Fable 3/engine/gamemain.cpp:3082` |

| `SharedBlockFromWide` | `sub_19FFB60` | `0x19FFB60 – 0x19FFBD4` | `Fable 3/engine/gamemain.cpp:2519` |

| `SharedSlotCloneWide` | not stated — likely `sub_1A00580` | `0x1A00580 – 0x1A00615` | `Fable 3/engine/gamemain.cpp:2447` |

| `InitSharedSlot` | not stated — likely `sub_1A00C30` | `0x1A00C30 – 0x1A00C48` | `Fable 3/common/common.cpp:396`<br>`Fable 3/common/common.h:124` |

| `SharedSlotDiffers` | `sub_1A00E80` | `0x1A00E80 – 0x1A00EC2` | `Fable 3/engine/XLip.cpp:3673` |

| `RefSharedSlot` | not stated — likely `sub_1A012C0` | `0x1A012C0 – 0x1A012F5` | `Fable 3/common/common.cpp:446`<br>`Fable 3/common/common.h:155` |

| `ReleaseSharedSlot` | not stated — likely `sub_1A01320` | `0x1A01320 – 0x1A0135D` | `Fable 3/common/common.cpp:484`<br>`Fable 3/common/common.h:139` |

| `SharedBufferCreate` | not stated — likely `sub_1A01360` | `0x1A01360 – 0x1A013D3` | `Fable 3/common/common.cpp:356`<br>`Fable 3/common/common.h:80` |

| `DetachSharedSlot` | `sub_1A01500` | `0x1A01500 – 0x1A015BE` | `Fable 3/engine/gamemain.cpp:1749` |

| `SharedSlotFormat` | not stated — likely `sub_1A01670` | `0x1A01670` (start only) | `Fable 3/engine/luavm.cpp:12059` |

| `AppendSharedSlot` | `sub_1A01880` | `0x1A01880 – 0x1A01934` | `Fable 3/engine/gamemain.cpp:1796`<br>`Fable 3/engine/gamemain.h:203` |

| `SetSaveGamePath` | not stated — likely `sub_1A019B0` | `0x1A019B0 – 0x1A01A32` | `Fable 3/save/save.cpp:26` |

| `DetachToUpperSharedSlot` | `sub_1A01B80` | `0x1A01B80 – 0x1A01BD7` | `Fable 3/engine/gamemain.cpp:10326` |

| `DetachToLowerSharedSlot` | `sub_1A01BE0` | `0x1A01BE0 – 0x1A01C38` | `Fable 3/engine/gamemain.cpp:5643` |

| `SubstringSharedSlot` | `sub_1A01C40` | `0x1A01C40 – 0x1A01CBE` | `Fable 3/engine/gamemain.cpp:5664` |

| `SetSharedSlot` | not stated — likely `sub_1A01CC0` | `0x1A01CC0 – 0x1A01D26` | `Fable 3/common/common.cpp:610`<br>`Fable 3/common/common.h:164` |

| `SharedSlotConcatLiteral` | `sub_1A02200` | `0x1A02200 – 0x1A02228` | `Fable 3/engine/gamemain.h:109` |

| `MakeSettingsFilePath` | `sub_1A02230` | `0x1A02230 – 0x1A02251` | `Fable 3/engine/gamemain.cpp:1832` |

| `SharedSlotToWide` | not stated — likely `sub_1A02560` | `0x1A02560 – 0x1A02572` | `Fable 3/engine/gamemain.cpp:2496` |

| `ComputeExeDirectory` | not stated — likely `sub_1A02870` | `0x1A02870 – 0x1A02937` | `Fable 3/framework/framework.cpp:36` |

| `FrameworkInit` | not stated — likely `sub_1A02B50` | `0x1A02B50 – 0x1A02B76` | `Fable 3/framework/framework.cpp:125` |

| `SetDebugHandler` | not stated — likely `sub_1A02DD0` | `0x1A02DD0 – 0x1A02E1C` | `Fable 3/engine/object_registry.cpp:88`<br>`Fable 3/engine/object_registry.h:59` |

| `SetDebugTrace` | not stated — likely `sub_1A02E20` | `0x1A02E20 – 0x1A02E6C` | `Fable 3/engine/object_registry.cpp:54`<br>`Fable 3/engine/object_registry.h:46` |

| `FrameworkShutdown` | not stated — likely `sub_1A02E70` | `0x1A02E70 – 0x1A02EA3` | `Fable 3/framework/framework.cpp:149` |

| `LHFree` | not stated — likely `sub_1A032C0` | `0x1A032C0 – 0x1A032CB` | `Fable 3/common/common.cpp:247`<br>`Fable 3/common/common.h:32` |

| `LHFreeAligned` | not stated — likely `sub_1A034D0` | `0x1A034D0 – 0x1A034ED` | `Fable 3/common/common.cpp:189`<br>`Fable 3/common/common.h:38` |

| `OutOfMemory` | not stated — likely `sub_1A034F0` | `0x1A034F0 – 0x1A0356C` | `Fable 3/common/common.cpp:72` |

| `LHAlloc` | not stated — likely `sub_1A035C0` | `0x1A035C0 – 0x1A03627` | `Fable 3/common/common.cpp:111`<br>`Fable 3/common/common.h:27` |

| `LHAllocAligned` | not stated — likely `sub_1A03630` | `0x1A03630 – 0x1A0365E` | `Fable 3/common/common.cpp:131`<br>`Fable 3/common/common.h:44` |

| `CreateCsurface` | not stated — likely `sub_1A042B0` | `0x1A042B0 – 0x1A0430A` | `Fable 3/engine/gamemain.cpp:4448` |

| `CreateGdbLoader` | not stated — likely `sub_1A19D20` | `0x1A19D20 – 0x1A19D69` | `Fable 3/engine/gamemain.cpp:7658` |

| `GdbReaderLookup` | not stated — likely `sub_1A19D70` | `0x1A19D70 – 0x1A19E04` | `Fable 3/engine/gamemain.cpp:7721` |

| `LoadOneGdbFile` | not stated — likely `sub_1A19E10` | `0x1A19E10 – 0x1A19F76` | `Fable 3/engine/gamemain.cpp:7820` |

| `CsGuardRelease` | not stated — likely `sub_1A22460` | `0x1A22460 – 0x1A22478` | `Fable 3/engine/gamemain.cpp:5389` |

| `CNetLiveSystemAtExit` | not stated — likely `sub_1AC2490` | `0x1AC2490 – 0x1AC249A` | `Fable 3/engine/netinit.cpp:139` |

| `PauseDebugInstanceAtExit` | `sub_1AC26C0` | `0x1AC26C0 – 0x1AC26DA` | `Fable 3/engine/gamemain.cpp:18586` |

| `ReleaseLegacyFileSystem` | not stated — likely `sub_1AD38E0` | `0x1AD38E0 – 0x1AD38F2` | `Fable 3/engine/gamemain.cpp:6404` |

| `ReleaseGlobalFileSystem` | `sub_1AD3900` | `0x1AD3900 – 0x1AD3912` | `Fable 3/engine/gamemain.cpp:6395` |

| `FileSubsysAtExit` | `sub_1AD3940` | `0x1AD3940 – 0x1AD394A` | `Fable 3/engine/gamemain.cpp:21275` |

| `VfsArchiveCollectionAtExit` | `sub_1AD39E0` | `0x1AD39E0 – 0x1AD39EA` | `Fable 3/engine/gamemain.cpp:21669` |



---



## Fable3.exe — Section B: Functions with no project name



Stubs still implemented as raw `sub_*`/`nullsub_*`/`unknown_libname_*` names. Sorted by expected address.



| Project name | IDA name | Expected address | Source |

| --- | --- | --- | --- |

| `RecordArrayInsertAbsent` | `sub_57B160` | `0x57B160 – 0x57B255` | `Fable 3/engine/gamemain_gui.cpp` |

| `—` | `sub_5BC1C0` | `0x5BC1C0 – 0x5BC1D4` | `Fable 3/engine/gamemain.cpp:12989` |

| `—` | `nullsub_27` | `0x6EFF60 – 0x6EFF61` | `Fable 3/engine/luavm.cpp:11607` |


| `—` | `sub_72B7B0` | `0x72B7B0 – 0x72B814` | `Fable 3/engine/gamemain.cpp:7929` |

| `—` | `sub_7306A0` | `0x7306A0 – 0x730706` | `Fable 3/engine/gamemain.cpp:19929` |

| `—` | `sub_731490` | `0x731490 – 0x731634` | `Fable 3/engine/gamemain.cpp:19902` |

| `—` | `sub_1926AA0` | `0x1926AA0 – 0x1926C7D` | `Fable 3/engine/gamemain.cpp:7790` |

| `—` | `sub_1A198D0` | `0x1A198D0 – 0x1A1991F` | `Fable 3/engine/gamemain.cpp:7802` |

| `—` | `aLowMemoryWarni` | `0x1AE1454` (start only) | `Fable 3/engine/luavm.cpp:5342` |



---



## FableLauncher.exe — Section A: Functions with a project name



Launcher functions with a project name (e.g. `WinMain`). Sorted by expected address.



| Project name | IDA name | Expected address | Source |

| --- | --- | --- | --- |

| `WinMain` | `_WinMain@16` | `0x401BB0 – 0x401D71` | `Fable 3 Launcher/main.cpp:660` |



---



## FableLauncher.exe — Section B: Functions with no project name



Launcher stubs (`sub_*`/`unknown_libname_*`) that are not named in the code. Sorted by expected address.



| Project name | IDA name | Expected address | Source |

| --- | --- | --- | --- |

| `—` | `sub_401000` | `0x401000 – 0x40100B` | `Fable 3 Launcher/main.cpp:1884` |

| `—` | `sub_401010` | `0x401010 – 0x401034` | `Fable 3 Launcher/main.cpp:172` |

| `—` | `sub_401040` | `0x401040 – 0x4010AA` | `Fable 3 Launcher/main.cpp:186` |

| `—` | `unknown_libname_1` | `0x4010B0 – 0x4010BE` | `Fable 3 Launcher/main.cpp:201` |

| `—` | `sub_4010C0` | `0x4010C0 – 0x401146` | `Fable 3 Launcher/main.cpp:215` |

| `—` | `sub_401150` | `0x401150 – 0x401222` | `Fable 3 Launcher/main.cpp:233` |

| `—` | `sub_401230` | `0x401230 – 0x4012A1` | `Fable 3 Launcher/main.cpp:255` |

| `—` | `sub_4012B0` | `0x4012B0 – 0x4012D7` | `Fable 3 Launcher/main.cpp:270` |

| `—` | `sub_4012E0` | `0x4012E0 – 0x40131A` | `Fable 3 Launcher/main.cpp:284` |

| `—` | `sub_401320` | `0x401320 – 0x401327` | `Fable 3 Launcher/main.cpp:301` |

| `—` | `sub_401380` | `0x401380 – 0x4013A8` | `Fable 3 Launcher/main.cpp:317` |

| `—` | `sub_4013B0` | `0x4013B0 – 0x4013CF` | `Fable 3 Launcher/main.cpp:331` |

| `—` | `sub_4013D0` | `0x4013D0 – 0x401415` | `Fable 3 Launcher/main.cpp:343` |

| `—` | `sub_401420` | `0x401420 – 0x40151D` | `Fable 3 Launcher/main.cpp:355` |

| `—` | `sub_401520` | `0x401520 – 0x401541` | `Fable 3 Launcher/main.cpp:368` |

| `—` | `sub_401550` | `0x401550 – 0x40156E` | `Fable 3 Launcher/main.cpp:376` |

| `—` | `sub_401570` | `0x401570 – 0x4015A8` | `Fable 3 Launcher/main.cpp:384` |

| `—` | `sub_4015B0` | `0x4015B0 – 0x4015E8` | `Fable 3 Launcher/main.cpp:397` |

| `—` | `sub_4015F0` | `0x4015F0 – 0x401604` | `Fable 3 Launcher/main.cpp:410` |

| `—` | `sub_401610` | `0x401610 – 0x401641` | `Fable 3 Launcher/main.cpp:418` |

| `—` | `sub_401650` | `0x401650 – 0x401664` | `Fable 3 Launcher/main.cpp:430` |

| `—` | `sub_401670` | `0x401670 – 0x4016A1` | `Fable 3 Launcher/main.cpp:438` |

| `—` | `sub_4016B0` | `0x4016B0 – 0x4016F3` | `Fable 3 Launcher/main.cpp:450` |

| `—` | `sub_401700` | `0x401700 – 0x401722` | `Fable 3 Launcher/main.cpp:462` |

| `—` | `sub_401730` | `0x401730 – 0x4017A2` | `Fable 3 Launcher/main.cpp:473` |

| `—` | `sub_4017B0` | `0x4017B0 – 0x4017FF` | `Fable 3 Launcher/main.cpp:492` |

| `—` | `sub_401800` | `0x401800 – 0x401829` | `Fable 3 Launcher/main.cpp:504` |

| `—` | `sub_401830` | `0x401830 – 0x4018B5` | `Fable 3 Launcher/main.cpp:515` |

| `—` | `sub_4018C0` | `0x4018C0 – 0x4018F7` | `Fable 3 Launcher/main.cpp:534` |

| `—` | `sub_401900` | `0x401900 – 0x401932` | `Fable 3 Launcher/main.cpp:547` |

| `—` | `sub_401940` | `0x401940 – 0x401A5E` | `Fable 3 Launcher/main.cpp:560` |

| `—` | `sub_401A60` | `0x401A60 – 0x401A8E` | `Fable 3 Launcher/main.cpp:587` |

| `—` | `sub_401A90` | `0x401A90 – 0x401B0C` | `Fable 3 Launcher/main.cpp:602` |

| `—` | `sub_401B10` | `0x401B10 – 0x401B57` | `Fable 3 Launcher/main.cpp:624` |

| `—` | `sub_401B60` | `0x401B60 – 0x401B79` | `Fable 3 Launcher/main.cpp:639` |

| `—` | `sub_401B80` | `0x401B80 – 0x401BA8` | `Fable 3 Launcher/main.cpp:649` |

| `—` | `sub_401D80` | `0x401D80 – 0x401DB9` | `Fable 3 Launcher/main.cpp:711` |

| `—` | `sub_401DC0` | `0x401DC0 – 0x401DE5` | `Fable 3 Launcher/main.cpp:724` |

| `—` | `sub_401E20` | `0x401E20 – 0x401E76` | `Fable 3 Launcher/main.cpp:737` |

| `—` | `sub_401E90` | `0x401E90 – 0x401E9F` | `Fable 3 Launcher/main.cpp:761` |

| `—` | `sub_401EA0` | `0x401EA0 – 0x401F10` | `Fable 3 Launcher/main.cpp:771` |

| `—` | `sub_401F10` | `0x401F10 – 0x401F18` | `Fable 3 Launcher/main.cpp:795` |

| `—` | `sub_401F20` | `0x401F20 – 0x401F26` | `Fable 3 Launcher/main.cpp:805` |

| `—` | `sub_401F30` | `0x401F30 – 0x401F5C` | `Fable 3 Launcher/main.cpp:814` |

| `—` | `sub_401F60` | `0x401F60 – 0x401F76` | `Fable 3 Launcher/main.cpp:830` |

| `—` | `sub_401F80` | `0x401F80 – 0x40202A` | `Fable 3 Launcher/main.cpp:841` |

| `—` | `sub_402030` | `0x402030 – 0x4020D3` | `Fable 3 Launcher/main.cpp:869` |

| `—` | `unknown_libname_2` | `0x4020E0 – 0x4020FA` | `Fable 3 Launcher/main.cpp:897` |

| `—` | `unknown_libname_3` | `0x402100 – 0x40211A` | `Fable 3 Launcher/main.cpp:907` |

| `—` | `sub_402120` | `0x402120 – 0x402125` | `Fable 3 Launcher/main.cpp:917` |

| `—` | `sub_402130` | `0x402130 – 0x402133` | `Fable 3 Launcher/main.cpp:927` |

| `—` | `nullsub_2` | `0x402140 – 0x402143` | `Fable 3 Launcher/main.cpp:936` |

| `—` | `sub_402150` | `0x402150 – 0x4021E7` | `Fable 3 Launcher/main.cpp:945` |

| `—` | `sub_4021F0` | `0x4021F0 – 0x402271` | `Fable 3 Launcher/main.cpp:962` |

| `—` | `sub_402280` | `0x402280 – 0x40229A` | `Fable 3 Launcher/main.cpp:977` |

| `—` | `sub_4022D0` | `0x4022D0 – 0x402336` | `Fable 3 Launcher/main.cpp:987` |

| `—` | `sub_402340` | `0x402340 – 0x402543` | `Fable 3 Launcher/main.cpp:1006` |

| `—` | `sub_402550` | `0x402550 – 0x4025AD` | `Fable 3 Launcher/main.cpp:1062` |

| `—` | `sub_4025B0` | `0x4025B0 – 0x402618` | `Fable 3 Launcher/main.cpp:1080` |

| `—` | `sub_402620` | `0x402620 – 0x40278B` | `Fable 3 Launcher/main.cpp:1099` |

| `—` | `sub_402790` | `0x402790 – 0x40286A` | `Fable 3 Launcher/main.cpp:1147` |

| `—` | `sub_4028A0` | `0x4028A0 – 0x4028D9` | `Fable 3 Launcher/main.cpp:1195` |

| `—` | `sub_4028E0` | `0x4028E0 – 0x402942` | `Fable 3 Launcher/main.cpp:1208` |

| `—` | `sub_402950` | `0x402950 – 0x402989` | `Fable 3 Launcher/main.cpp:1227` |

| `—` | `sub_402990` | `0x402990 – 0x4029AE` | `Fable 3 Launcher/main.cpp:1240` |

| `—` | `sub_4029B0` | `0x4029B0 – 0x4029E5` | `Fable 3 Launcher/main.cpp:1250` |

| `—` | `sub_4029F0` | `0x4029F0 – 0x402A45` | `Fable 3 Launcher/main.cpp:1263` |

| `—` | `sub_402A50` | `0x402A50 – 0x402A6E` | `Fable 3 Launcher/main.cpp:1278` |

| `—` | `sub_402A70` | `0x402A70 – 0x402B4A` | `Fable 3 Launcher/main.cpp:1288` |

| `—` | `sub_402B50` | `0x402B50 – 0x402B75` | `Fable 3 Launcher/main.cpp:1327` |

| `—` | `sub_402B80` | `0x402B80 – 0x402BCA` | `Fable 3 Launcher/main.cpp:1336` |

| `—` | `sub_402BD0` | `0x402BD0 – 0x402BE1` | `Fable 3 Launcher/main.cpp:1351` |

| `—` | `sub_402BF0` | `0x402BF0 – 0x402C01` | `Fable 3 Launcher/main.cpp:1360` |

| `—` | `sub_402C10` | `0x402C10 – 0x402C7A` | `Fable 3 Launcher/main.cpp:1369` |

| `—` | `sub_402C80` | `0x402C80 – 0x402E02` | `Fable 3 Launcher/main.cpp:1380` |

| `—` | `sub_402E10` | `0x402E10 – 0x402E61` | `Fable 3 Launcher/main.cpp:1406` |

| `—` | `sub_402E70` | `0x402E70 – 0x402EF6` | `Fable 3 Launcher/main.cpp:1421` |

| `—` | `sub_402F00` | `0x402F00 – 0x402F70` | `Fable 3 Launcher/main.cpp:1435` |

| `—` | `sub_402F70` | `0x402F70 – 0x403046` | `Fable 3 Launcher/main.cpp:1446` |

| `—` | `sub_403050` | `0x403050 – 0x4030D3` | `Fable 3 Launcher/main.cpp:1489` |

| `—` | `sub_4030E0` | `0x4030E0 – 0x40313B` | `Fable 3 Launcher/main.cpp:1511` |

| `—` | `sub_403140` | `0x403140 – 0x4031D7` | `Fable 3 Launcher/main.cpp:1521` |

| `—` | `sub_4031E0` | `0x4031E0 – 0x4032D1` | `Fable 3 Launcher/main.cpp:1543` |

| `—` | `sub_403300` | `0x403300 – 0x40346E` | `Fable 3 Launcher/main.cpp:1577` |

| `—` | `sub_403470` | `0x403470 – 0x403516` | `Fable 3 Launcher/main.cpp:1612` |

| `—` | `sub_403520` | `0x403520 – 0x4035C1` | `Fable 3 Launcher/main.cpp:1637` |

| `—` | `sub_4035D0` | `0x4035D0 – 0x403625` | `Fable 3 Launcher/main.cpp:1661` |

| `—` | `sub_403630` | `0x403630 – 0x4036DF` | `Fable 3 Launcher/main.cpp:1679` |

| `—` | `sub_4036E0` | `0x4036E0 – 0x40376F` | `Fable 3 Launcher/main.cpp:1701` |

| `—` | `sub_403770` | `0x403770 – 0x4037CC` | `Fable 3 Launcher/main.cpp:1722` |

| `—` | `sub_4037D0` | `0x4037D0 – 0x403946` | `Fable 3 Launcher/main.cpp:1741` |

| `—` | `sub_403950` | `0x403950 – 0x403A91` | `Fable 3 Launcher/main.cpp:1777` |

| `—` | `sub_403AA0` | `0x403AA0 – 0x403DAC` | `Fable 3 Launcher/main.cpp:1826` |

| `—` | `sub_403DB0` | `0x403DB0 – 0x404010` | `Fable 3 Launcher/main.cpp:1837` |

| `—` | `sub_404010` | `0x404010 – 0x404029` | `Fable 3 Launcher/main.cpp:1849` |

| `—` | `sub_404030` | `0x404030 – 0x404099` | `Fable 3 Launcher/main.cpp:1859` |



---



## Caveats



- Names and addresses come from the source comments (the project documents every

  decompiled function with its original IDA address range). They describe the

  *supposed* location; they are **not** a verified IDA map. That is the point of the IDA pass.

- Data globals (`g_*`, `dword_*`, `byte_*`, `stru_*`, `unk_*`, …) and prose mentions were

  deliberately excluded — they are data, not functions.

- “Likely `sub_<addr>`” labels are an inference, not a verified IDA name.

- The Launcher is a separate binary (FableLauncher.exe, .text 0x00401000–0x00404099); the

  engine is Fable3.exe (.text 0x00401000–0x01AD4000). The two share an image base but are

  distinct; address ranges overlap in range but not in meaning.

- Project names recovered from source comments / code positions are inferred and

  should be sanity-checked when working through IDA; the IDA name column carries

  source-stated originals, and `—` means the code does not name the function.



## Regenerating this document



```

python .tmp_work/inventory3.py    # re-extract addresses from the source comments

python .tmp_work/gen_doc3.py      # rebuild this file

```



Both scripts ignore the `Debug`/`Release` build outputs and read only the

source (`./Fable 3`, `./Fable 3 Launcher`).



