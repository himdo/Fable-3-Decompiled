// Fable 3 — xlive.dll (XLiveAPI) import declarations.
//
// In the original Fable3.exe each of these is a link-time import from
// xlive.dll (import-directory name "xlive.dll"), resolved BY ORDINAL. The
// build reproduces the same import table: the build scripts generate an
// import library from engine/xlive.def (`lib /def` -> xlive.lib) and link it,
// so every call site binds to an xlive.dll IAT slot imported by ordinal,
// exactly as the original does.
//
// Calling conventions were taken from the bundled xlive.dll epilogues
// (verified in IDA): 13 of the 14 are stdcall (WINAPI) and XOnlineStartup is
// the odd one — a bare `retn` with zero arguments (the original calls
// `call XOnlineStartup` with no push / no caller cleanup at 0x181F50b).
// The stdcall @N on each declaration matches the retn N in xlive.dll, so the
// caller does not clean the stack and the callee (the real xlive.dll) does.
#ifndef F3_XLIVE_H
#define F3_XLIVE_H

#include <windows.h>

// The 56-byte XLO device-caps block (defined in engine/xlo_device.cpp).
struct F3XloDeviceCaps;

#ifdef __cplusplus
extern "C" {
#endif

// ---- xlive.dll imports driven by RunFrontEnd (0x61CB70) ----
// XNotifyCreateListener  ordinal 5270  stdcall @8
int   __stdcall XNotifyCreateListener(int dwFilter, int bAsync);
// XHVCreateEngine        ordinal 5008  stdcall @12
// Create a Havoc (XHV) voice engine. pConfig = the 28-byte XHV_CONFIG (the
// CNetVoiceManagerInit stack struct); ppEngine = out pointer (0 = none);
// pEngine = the XHV_ENGINE record to initialize (CNetVoiceManager +0x08).
// Returns 0 (XHV_SUCCESS) or a negative XHV_ERROR code.
int   __stdcall XHVCreateEngine(void *pConfig, int *ppEngine, void *pEngine);
// XNotifyGetNext         ordinal 651   stdcall @16
int   __stdcall XNotifyGetNext(int hListener, int dwFlags,
                     void *pExtendedData, void *pNotificationData);
// XUserGetSigninState    ordinal 5262  stdcall @4
int   __stdcall XUserGetSigninState(int dwUser);
// XUserGetSigninInfo     ordinal 5267  stdcall @12
// The sign-in buffer out-parameter is at least 16 bytes: { XUID hi, XUID lo,
// flags, state } (see F3NetUserSignin / CNetUserManagerRefreshSignin).
int   __stdcall XUserGetSigninInfo(int dwUser, int whichSignin, void *pSigninInfo);
// XShowSigninUI          ordinal 5260  stdcall @8
int   __stdcall XShowSigninUI(int dwUser, int dwMessage);
// XShowGamerCardUI       ordinal 5252  stdcall @12
// The gamer-card UI over the XBL user slot dwUser (0..3) for the 64-bit XUID
// split into two 32-bit args (low first, then high -- the xlive 64-bit
// convention).  Every original call site pairs it with a FieldObjOwnerIndex /
// sub_912C10 owner index and the +0x10 id pair of a CHeroUniqueID record or a
// field object (see ShowGamerCardUIForOwner, 0x7714F0, which is the guarded
// wrapper all five call sites go through).
int   __stdcall XShowGamerCardUI(int dwUser, int xuidLow, int xuidHigh);
// XShowGuideUI           ordinal 5215  stdcall @4
int   __stdcall XShowGuideUI(int dwMessage);
// XShowMessageBoxUI      ordinal 5266  stdcall @36
int   __stdcall XShowMessageBoxUI(int dwUser, int pszTitle, int pszText,
                        int dwTextLines, void *rgwchButtons,
                        int dwDefaultButton, int dwButtonCount,
                        void *pdwButtonResult, void *pOverlapped);
// XCancelOverlapped      ordinal 5254  stdcall @4
int   __stdcall XCancelOverlapped(void *pOverlapped);

// XLiveRender            ordinal 5002  stdcall @0, bare `retn` (zero args).
// The XNA live-render pump; RunGameLoop (0x619D70) calls it once per frame
// while the device is not in a lost state.
int   __stdcall XLiveRender(void);

// ---- xlive.dll imports driven by XContentEnumeratePackageCollections
//      (sub_762EB0) et al. ----
// XContentCreateEnumerator ordinal 5360 stdcall @16
DWORD __stdcall XContentCreateEnumerator(DWORD dwFlags, const void *pCreateEnumerator,
                                         DWORD *pdwBufferSize, HANDLE *phContent);
// XEnumerate ordinal 5256 stdcall @20
DWORD __stdcall XEnumerate(HANDLE hContent, void *pBuffer, DWORD dwBufferSize,
                           DWORD *pdwNumEntries, DWORD dwFlags);
// XMarketplaceCreateOfferEnumerator ordinal 5372 stdcall @24
// Build the marketplace offer enumerator for the user settings handle:
// *pdwCount receives the offer count and *phEnumerator the enumerator
// handle (CPackageDataOfferRefresh stores it at +0x7C and later feeds it
// to XEnumerate). Returns 0 / a negative error code.
DWORD __stdcall XMarketplaceCreateOfferEnumerator(int dwSettings, int a2,
                                                  int a3, int dwFlags,
                                                  DWORD *pdwCount,
                                                  int *phEnumerator);

// ---- xlive.dll content imports driven by CPackageDataBuildCollectionEntry's
//      collection-entry builder (sub_1_EED660, 0xEED670) ----
// XLiveContentGetPath ordinal 5355 stdcall @16
// Resolve the content package's path for (hContent, titleId) into the caller's
// wide path buffer (pBuffer, with its capacity in/out at *pdwSize). Returns a
// non-negative index on success, a negative XCONTENTERROR on failure.
int   __stdcall XLiveContentGetPath(int hContent, int dwTitleId,
                                    wchar_t *pBuffer, int *pdwSize);
// XLivePBufferAllocate ordinal 5016 stdcall @8
// Allocate a pBuffer descriptor of dwSize bytes; *pdwHandle receives the
// handle. Returns 0 / a negative XCONTENTERROR.
int   __stdcall XLivePBufferAllocate(int dwSize, int *pdwHandle);
// XLiveContentCreateAccessHandle ordinal 5350 stdcall @28
int   __stdcall XLiveContentCreateAccessHandle(int hContent, int dwTitleId,
                                    int dwUsage, int pBuffer, int dwOffset,
                                    int *pdwBytes, int dwFlags);
// XLivePBufferGetByteArray ordinal 5294 stdcall @16
int   __stdcall XLivePBufferGetByteArray(int hPBuffer, int dwIndex,
                                         int *pByteArray, int dwSize);
// XLivePBufferFree ordinal 5017 stdcall @4
int   __stdcall XLivePBufferFree(int hPBuffer);

// ---- xlive.dll imports driven by GamerpicCacheUpdate (sub_D7A690) ----
// XUserReadProfileSettings      ordinal 5331  stdcall @28
// The original call shapes (0xD7A7E1 / 0xD7A868): the first read passes
// (hUser = 0, dwUserIndex, cFields = 1, pFields = the 12-byte settings
// descriptor at 0x1B2A200, pReader, pRequest = 0, pContext = 0); the
// pending re-issue passes the live request/context pair instead of the two
// zeros.  Returns 0x7A (122) while the read is pending.
int   __stdcall XUserReadProfileSettings(int hUser, int dwUserIndex, int cFields,
                                 void *pFields, void *pReader,
                                 void *pRequest, void *pContext);
// XUserReadProfileSettingsByXuid ordinal 5339  stdcall @36
// The original call shape (0xD7A7FA / 0xD7A85E): (hUser = 0, dwUserIndex,
// cFields = 1, pXuid = &the 8-byte xuid, dwFlags = 1, pFields, pReader,
// pRequest, pContext).
int   __stdcall XUserReadProfileSettingsByXuid(int hUser, int dwUserIndex,
                                       int cFields, void *pXuid, int dwFlags,
                                       void *pFields, void *pReader,
                                       void *pRequest, void *pContext);
// XUserReadGamerpictureByKey    ordinal 5273  stdcall @24
// The original call site (0xD7A90F) pushes three arguments (the +0x18 of the
// request's +4 sub-object, 0 and the settings record) and lets the callee's
// `retn 24` consume the three leftover stack words the sub_19DB010 /
// sub_19DB030 calls left behind -- the 6-arg prototype is xlive.dll's (the
// ordinal-5273 epilogue is `retn 24`; IDA's inferred 6-arg pseudocode is
// consistent with it).  Returns 0x3E5 (997) while the read is pending.
int   __stdcall XUserReadGamerpictureByKey(int a1, int a2, int a3,
                                   int a4, int a5, int a6);

// ---- xlive.dll imports driven by InitNetworking (0x6A7210) et al. ----
// XLiveInitializeEx      ordinal 5297  stdcall @8
DWORD __stdcall XLiveInitializeEx(const void *pConfiguration, DWORD dwVersion);
// XNetStartup            ordinal 51    stdcall @4
DWORD __stdcall XNetStartup(const void *pConfig);
// XSessionDelete         ordinal 5330  stdcall @8
// Delete the XNet session (CNetLiveSystemDtor's session-delete tail, 0xC2A36D).
int   __stdcall XSessionDelete(int hSession, int dwFlags);
// XNetQosListen          ordinal 69    stdcall @20
// (Re)start the QoS listener over the session block (the CNetLiveSystemDtor
// tail at 0xC2A34A passes {&session[0x0C], 0, 0, 0, 0x10}).
int   __stdcall XNetQosListen(void *pSession, int dwFlags, int cAddresses,
                              int pAddresses, int dwListenType);
// XOnlineStartup         ordinal 5310  bare `retn`, ZERO args (cdecl)
DWORD XOnlineStartup(void);
// XOnlineGetNatType       ordinal 5324  bare `retn`, ZERO args (cdecl)
// The Xbox Live NAT type (1 = open, 2 = moderate, 3 = strict).  Read by
// OnlineNatTypeMapped (0xC1A150, gamemain_net.cpp) for the coop-failed /
// coop-kicked screen-key selection.
int XOnlineGetNatType(void);
// XPresenceInitialize    ordinal 5313  stdcall @4
DWORD __stdcall XPresenceInitialize(int dwTimeoutMs);
// XLivePreTranslateMessage ordinal 5030 stdcall @4
// Installed as the worker's stdcall F3PreTranslateFn pre-translate hook slot
// (PumpWorkerMessages, 0x18F8530); returning FALSE means "not handled".
BOOL  __stdcall XLivePreTranslateMessage(LPMSG pMsg);

// ---- XLO device callbacks (engine/xlo_device.cpp) ----
// XLiveOnCreateDevice    ordinal 5005  stdcall @8
DWORD __stdcall XLiveOnCreateDevice(DWORD dwDevice, struct F3XloDeviceCaps *pCaps);
// XLiveOnResetDevice     ordinal 5007  stdcall @4
DWORD __stdcall XLiveOnResetDevice(struct F3XloDeviceCaps *pCaps);

#ifdef __cplusplus
}
#endif

#endif  // F3_XLIVE_H
