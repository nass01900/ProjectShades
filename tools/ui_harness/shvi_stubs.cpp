// Off-game UI harness: stand-ins for every ScriptHookVI export (compiled with /DSHVI_BUILD_DLL so the declarations match).
// Natives return zeros, the world is empty, there is no host bridge. Only the UI is real.

#include "scripthook_vi.h"
#include "nod_renderer.h"

#include <cstdio>
#include <cstring>

extern "C" {

static uint64_t g_nativeRet[64];

void      scriptRegister(shvi_module_t, ShviScriptMainFn) {}
void      scriptRegisterAdditionalThread(shvi_module_t, ShviScriptMainFn) {}
void      scriptUnregister(shvi_module_t) {}
void      scriptWait(shvi_dword_t) {}
void      nativeInit(uint64_t) { std::memset(g_nativeRet, 0, sizeof(g_nativeRet)); }
void      nativePush64(uint64_t) {}
uint64_t* nativeCall(void) { return g_nativeRet; }
void      keyboardHandlerRegister(ShviKeyboardHandler) {}
void      keyboardHandlerUnregister(ShviKeyboardHandler) {}
void      presentCallbackRegister(ShviPresentCallback) {}
void      presentCallbackUnregister(ShviPresentCallback) {}
const struct NodHostBridge* shviGetHostBridge(void) { return nullptr; }
int32_t     worldGetAllVehicles(ShviGuid*, int32_t) { return 0; }
int32_t     worldGetAllPeds(ShviGuid*, int32_t) { return 0; }
int32_t     worldGetAllObjects(ShviGuid*, int32_t) { return 0; }
int32_t     shviGetPoolLiveCount(uint32_t) { return 0; }
shvi_bool_t shviIsWorldPoolReady(void) { return 0; }
uint32_t    shviGetApiVersion(void) { return SHVI_API_VERSION; }
uint32_t    shviGetNativeCount(void) { return 0; }
shvi_bool_t shviIsNativeAvailable(uint64_t) { return 0; }
uint64_t    shviGetTickCount(void) { return 0; }
uint32_t    shviGetFrameTag(void) { return 0; }
shvi_bool_t shviIsReady(void) { return 1; }
shvi_bool_t shviIsShuttingDown(void) { return 0; }
void        shviReloadPlugins(void) {}
void        shviRequestUnload(void) {}
void        shviDisableAllControls(uint32_t) {}
void        shviClearAllControlLocks(void) {}
int g_harnessFakeVP = 0;   // harness: 1 = a fixed top-down camera over the demo sequence (world 6,30 at screen centre)
shvi_bool_t shviGetRenderViewProj(float out[16]) {
    std::memset(out, 0, sizeof(float) * 16);
    if (!g_harnessFakeVP) return 0;
    out[0] = 2.0f;  out[12] = -12.0f;   // clip x = 2 (x - 6)
    out[5] = 2.0f;  out[13] = -72.0f;   // clip y = 2 (y - 36)
    out[11] = -1.0f; out[15] = 80.0f;   // w = 80 - z
    return 1;
}
shvi_bool_t shviGetRenderCamFrame(float out[16], float* fov) { std::memset(out, 0, sizeof(float) * 16); if (fov) *fov = 50.0f; return 0; }
shvi_bool_t shviSetEntityMaskLayerColor(int32_t, float, float, float, float, float, float) { return 0; }
void        shviLog(const char* text) {
    static FILE* f = nullptr;
    if (!f) f = std::fopen("harness_shvi.log", "w");
    if (f && text) { std::fputs(text, f); std::fputc('\n', f); std::fflush(f); }
}
shvi_bool_t shviEmbedInit(const ShviEmbedConfig*) { return 0; }
void        shviEmbedTick(void) {}
void        shviEmbedPresent(void*) {}
void        shviEmbedShutdown(void) {}

} // extern "C"
