#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <share.h>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "resource.h"

static HMODULE g_SelfModule = nullptr;
static constexpr UINT WM_STANDEE_SYNC = WM_APP + 0x57;
static constexpr double kPi = 3.14159265358979323846;

// ============================================================================
// 1. Settings (standee.ini) & Logging (standee.log)
// ============================================================================
struct StandeeConfig {
    float yawOffsetDeg     = 0.0f;
    float heightScale      = 1.0f;
    float thicknessCm      = 2.0f;
    float offsetX          = 0.0f;
    float offsetY          = 0.0f;
    float offsetZ          = 0.0f;
    float brightness       = 1.0f;
    float unlitBrightness  = .62f;
    bool  syncInteractGlow = true;
    bool  preferUnlit      = true;
    bool  doubleSidedPrint = true;
    bool  hideSword        = true;
    bool  enableLog        = true;
    int   fixedVariant     = 0; // 0 = random 1-of-3 on entry & each round-end search; 1..3 = pin variant
};

static std::mutex    g_CfgMutex;
static StandeeConfig g_Cfg{};
static std::wstring  g_ModDir;
static std::wstring  g_IniPath;

static std::mutex g_LogMutex;
static FILE*      g_LogFile = nullptr;

static void LogMsg(const char* fmt, ...) {
    bool enabled = false;
    {
        std::lock_guard<std::mutex> lk(g_CfgMutex);
        enabled = g_Cfg.enableLog;
    }
    if (!enabled) return;

    std::lock_guard<std::mutex> lk(g_LogMutex);
    if (!g_LogFile) {
        std::wstring path = g_ModDir + L"\\standee.log";
        g_LogFile = _wfsopen(path.c_str(), L"w", _SH_DENYNO);
        if (!g_LogFile) return;
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(g_LogFile, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(g_LogFile, fmt, ap);
    va_end(ap);
    std::fprintf(g_LogFile, "\n");
    std::fflush(g_LogFile);
}

static std::wstring GetModuleDirectory(HMODULE mod) {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(mod, buf, MAX_PATH);
    std::wstring s(buf);
    size_t pos = s.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : s.substr(0, pos);
}

static void EnsureDefaultIniExists(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    FILE* f = nullptr;
    _wfopen_s(&f, path.c_str(), L"wb");
    if (!f) return;
    static const char kDefaultIni[] =
        "; PUKEY GODDESS SHOT TRICK - 3D Armor Standee Mod (standee.asi)\r\n"
        "; 修改后重启游戏生效。\r\n"
        "[Standee]\r\n"
        "; 固定朝向的水平微调（度），0 与大厅后墙平行\r\n"
        "YawOffset=0.0\r\n"
        "; 高度倍率（1.0 = 与原盔甲架等高）\r\n"
        "HeightScale=1.0\r\n"
        "; 立牌厚度（单位：厘米，默认 2.0）\r\n"
        "ThicknessCm=2.0\r\n"
        "; 位置微调（单位：厘米，盔甲架本地坐标）\r\n"
        "OffsetX=0.0\r\n"
        "OffsetY=0.0\r\n"
        "OffsetZ=0.0\r\n"
        "; 优先使用大厅自带的不受光材质，避免暗处看不清印刷图。\r\n"
        "PreferUnlit=1\r\n"
        "; 普通状态印刷和白边亮度（0.1 到 1.0），1.0 为原图。\r\n"
        "UnlitBrightness=0.62\r\n"
        "; 跟随原版可互动和聚焦提示。不会改变掉落、按键或交互范围。\r\n"
        "SyncInteractGlow=1\r\n"
        "; 受光材质亮度倍率，PreferUnlit=0 或回退时生效。\r\n"
        "Brightness=1.0\r\n"
        "; 1=正反双面印刷（侧面 2cm 保持白边）；0=仅正面印刷、背面纯白 KT 板\r\n"
        "DoubleSidedPrint=1\r\n"
        "; 1=同时隐藏盔甲架手持的长剑\r\n"
        "HideSword=1\r\n"
        "; 立牌款式选择：0=每次进场与每小局结束后随机三选一；1=摸肚子；2=马步招手；3=握拳全身\r\n"
        "Variant=0\r\n"
        "; 1=输出调试日志到 standee.log\r\n"
        "EnableLog=1\r\n";
    std::fwrite(kDefaultIni, 1, sizeof(kDefaultIni) - 1, f);
    std::fclose(f);
}

static float ReadIniFloat(const wchar_t* key, float defVal, const std::wstring& path) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(L"Standee", key, L"", buf, 64, path.c_str());
    if (!buf[0]) return defVal;
    wchar_t* endPtr = nullptr;
    double v = std::wcstod(buf, &endPtr);
    if (endPtr == buf || !std::isfinite(v)) return defVal;
    return static_cast<float>(v);
}

static bool ReadIniBool(const wchar_t* key, bool defVal, const std::wstring& path) {
    int v = GetPrivateProfileIntW(L"Standee", key, defVal ? 1 : 0, path.c_str());
    return v != 0;
}

static void LoadConfigFromIni(StandeeConfig& cfg, const std::wstring& path) {
    EnsureDefaultIniExists(path);
    cfg.yawOffsetDeg     = ReadIniFloat(L"YawOffset", 0.0f, path);
    cfg.heightScale      = std::clamp(ReadIniFloat(L"HeightScale", 1.0f, path), 0.1f, 5.0f);
    cfg.thicknessCm      = std::clamp(ReadIniFloat(L"ThicknessCm", 2.0f, path), 0.2f, 20.0f);
    cfg.offsetX          = ReadIniFloat(L"OffsetX", 0.0f, path);
    cfg.offsetY          = ReadIniFloat(L"OffsetY", 0.0f, path);
    cfg.offsetZ          = ReadIniFloat(L"OffsetZ", 0.0f, path);
    cfg.brightness       = std::clamp(ReadIniFloat(L"Brightness", 1.0f, path), 0.1f, 5.0f);
    cfg.unlitBrightness  = std::clamp(ReadIniFloat(L"UnlitBrightness", .62f, path), .1f, 1.f);
    cfg.syncInteractGlow = ReadIniBool(L"SyncInteractGlow", true, path);
    cfg.preferUnlit      = ReadIniBool(L"PreferUnlit", true, path);
    cfg.doubleSidedPrint = ReadIniBool(L"DoubleSidedPrint", true, path);
    cfg.hideSword        = ReadIniBool(L"HideSword", true, path);
    cfg.enableLog        = ReadIniBool(L"EnableLog", true, path);
    cfg.fixedVariant     = std::clamp(
        static_cast<int>(GetPrivateProfileIntW(L"Standee", L"Variant", 0, path.c_str())), 0, 3);
}

// ============================================================================
// 2. Embedded Resource Loader (PNG Texture + Flat Normal + 3D Mesh)
// ============================================================================
struct EmbeddedBlob {
    const uint8_t* data = nullptr;
    size_t         size = 0;
};

static bool LoadEmbeddedResource(int resId, EmbeddedBlob& out) {
    out = {};
    HRSRC hRes = FindResourceW(g_SelfModule, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hRes) return false;
    DWORD sz = SizeofResource(g_SelfModule, hRes);
    HGLOBAL hMem = LoadResource(g_SelfModule, hRes);
    if (!hMem || sz == 0) return false;
    const void* ptr = LockResource(hMem);
    if (!ptr) return false;
    out.data = reinterpret_cast<const uint8_t*>(ptr);
    out.size = static_cast<size_t>(sz);
    return true;
}

struct RawStandeeVertex {
    float x, y, z;
    float nx, ny, nz;
    float u, v;
};

struct StandeeMeshData {
    std::vector<RawStandeeVertex> verts;
    std::vector<int32_t>          indices;
    uint32_t                      contourN = 0;
    float                         rawHeightCm = 175.0f;
    float                         rawHalfThickCm = 1.0f;
};

static constexpr int kVariantCount = 3;

#include "print_lighting.h"

struct StandeeVariantAsset {
    StandeeMeshData         mesh;
    EmbeddedBlob            texPng{};
    PrintLighting::Variants lighting;
    double                  heightFactor = 1.0;
    const char*             label = "";
};

static StandeeVariantAsset g_Variants[kVariantCount];
static EmbeddedBlob        g_FlatNormalPng{};

static int (*g_TestVariantPicker)(int current) = nullptr;

static int PickVariant(int fixedVariant, int current) {
    if (fixedVariant >= 1 && fixedVariant <= kVariantCount) {
        return fixedVariant - 1;
    }
    if (g_TestVariantPicker) {
        return std::clamp(g_TestVariantPicker(current), 0, kVariantCount - 1);
    }
    static std::mt19937_64 rng = [] {
        std::random_device rd;
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        uint64_t seed = (uint64_t(rd()) << 32) ^ uint64_t(rd()) ^
                        uint64_t(GetTickCount64()) ^ uint64_t(qpc.QuadPart) ^
                        (uint64_t(GetCurrentProcessId()) << 17);
        return std::mt19937_64(seed);
    }();
    std::uniform_int_distribution<int> dist(0, kVariantCount - 1);
    return dist(rng);
}

static void PrepareLighting(const StandeeConfig& cfg) {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool allOk = true;
    if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
        for (int i = 0; i < kVariantCount; ++i) {
            bool ok = false;
            try {
                ok = g_Variants[i].lighting.build(g_Variants[i].texPng, cfg.unlitBrightness, cfg.syncInteractGlow);
            } catch (const std::bad_alloc&) {
                ok = false;
            }
            allOk &= ok;
            LogMsg("Print lighting [%d %s]: ambient=%.2f hint=%zu B sync=%d%s",
                   i + 1, g_Variants[i].label, g_Variants[i].lighting.brightness,
                   g_Variants[i].lighting.hint.size(), int(cfg.syncInteractGlow),
                   ok ? "" : " (fallback to original print)");
        }
        if (SUCCEEDED(hr)) CoUninitialize();
    }
    if (!allOk) {
        LogMsg("WARN: One or more lighting variants fell back to original print.");
    }
}

static bool ParseMeshBlob(const EmbeddedBlob& meshBlob, StandeeMeshData& out) {
    out = {};
    if (!meshBlob.data || meshBlob.size < 8) return false;

    uint32_t numVerts = 0, numIndices = 0;
    std::memcpy(&numVerts, meshBlob.data, 4);
    std::memcpy(&numIndices, meshBlob.data + 4, 4);
    const size_t expectedSize = 8 + static_cast<size_t>(numVerts) * sizeof(RawStandeeVertex)
                                  + static_cast<size_t>(numIndices) * sizeof(int32_t);
    if (numVerts < 18 || numVerts > 60000 || numVerts % 6 ||
        numIndices != (4 * (numVerts / 6) - 4) * 3 || meshBlob.size != expectedSize) {
        return false;
    }

    out.verts.resize(numVerts);
    out.indices.resize(numIndices);
    std::memcpy(out.verts.data(), meshBlob.data + 8, numVerts * sizeof(RawStandeeVertex));
    std::memcpy(out.indices.data(), meshBlob.data + 8 + numVerts * sizeof(RawStandeeVertex),
                numIndices * sizeof(int32_t));
    out.contourN = numVerts / 6;
    for (auto index : out.indices) {
        if (index < 0 || static_cast<uint32_t>(index) >= numVerts) return false;
    }

    float minZ = 1e9f, maxZ = -1e9f, maxAbsX = 0.0f;
    for (const auto& v : out.verts) {
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) ||
            !std::isfinite(v.nx) || !std::isfinite(v.ny) || !std::isfinite(v.nz) ||
            !(v.u >= 0 && v.u <= 1 && v.v >= 0 && v.v <= 1)) return false;
        if (v.z < minZ) minZ = v.z;
        if (v.z > maxZ) maxZ = v.z;
        if (std::fabs(v.x) > maxAbsX) maxAbsX = std::fabs(v.x);
    }
    if (std::abs(minZ) > 0.001f || maxZ <= minZ || maxAbsX < 0.001f) return false;
    out.rawHeightCm = maxZ - minZ;
    out.rawHalfThickCm = maxAbsX;
    return true;
}

static bool LoadEmbeddedAssets() {
    if (!LoadEmbeddedResource(IDR_FLAT_NORMAL, g_FlatNormalPng)) return false;

    struct VariantSpec { int texId; int meshId; double heightFactor; const char* label; };
    static constexpr VariantSpec kSpecs[kVariantCount] = {
        { IDR_STANDEE_TEX,   IDR_STANDEE_MESH,   1.00, "belly"   },
        { IDR_STANDEE_TEX_1, IDR_STANDEE_MESH_1, 0.88, "martial" },
        { IDR_STANDEE_TEX_2, IDR_STANDEE_MESH_2, 1.00, "fist"    },
    };
    for (int i = 0; i < kVariantCount; ++i) {
        EmbeddedBlob meshBlob{};
        g_Variants[i].heightFactor = kSpecs[i].heightFactor;
        g_Variants[i].label        = kSpecs[i].label;
        if (!LoadEmbeddedResource(kSpecs[i].texId, g_Variants[i].texPng) ||
            !LoadEmbeddedResource(kSpecs[i].meshId, meshBlob) ||
            !ParseMeshBlob(meshBlob, g_Variants[i].mesh)) {
            return false;
        }
    }
    return true;
}

// ============================================================================
// 3. UE 5.8 ABI Types, Offsets, and Dynamic Runtime Resolver
// ============================================================================
template <typename T>
struct UeTArray {
    T*      Data = nullptr;
    int32_t Num  = 0;
    int32_t Max  = 0;
};

struct UeFString {
    wchar_t* Data = nullptr;
    int32_t  Num  = 0;
    int32_t  Max  = 0;
};

struct UeFVector3d {
    double X, Y, Z;
};

struct UeFVector2d {
    double X, Y;
};

struct UeFLinearColor {
    float R, G, B, A;
};

struct UeFProcMeshTangent {
    double  X, Y, Z;
    uint8_t bFlipTangentY;
    uint8_t Pad[7];
};

struct UeFBoxSphereBounds3d {
    UeFVector3d Origin;
    UeFVector3d BoxExtent;
    double      SphereRadius;
};

struct alignas(16) UeFTransform3d {
    double RotX, RotY, RotZ, RotW;
    double TransX, TransY, TransZ, Pad1;
    double ScaleX, ScaleY, ScaleZ, Pad2;
};

struct UeFAttachmentTransformRules {
    uint8_t LocationRule;
    uint8_t RotationRule;
    uint8_t ScaleRule;
    uint8_t bWeldSimulatedBodies;
};

struct UeFMaterialParameterInfo {
    uint64_t Name;
    uint8_t  Association;
    uint8_t  Pad[3];
    int32_t  Index;
};

static_assert(sizeof(UeFVector3d) == 24, "FVector3d must be 24 bytes");
static_assert(sizeof(UeFVector2d) == 16, "FVector2d must be 16 bytes");
static_assert(sizeof(UeFLinearColor) == 16, "FLinearColor must be 16 bytes");
static_assert(sizeof(UeFProcMeshTangent) == 32, "FProcMeshTangent must be 32 bytes");
static_assert(sizeof(UeFBoxSphereBounds3d) == 56, "FBoxSphereBounds3d must be 56 bytes");
static_assert(sizeof(UeFTransform3d) == 96, "FTransform3d must be 96 bytes");
static_assert(sizeof(UeFMaterialParameterInfo) == 16, "FMaterialParameterInfo must be 16 bytes");

namespace UeOffsets {
    constexpr uintptr_t UObject_Flags                = 0x08;
    constexpr uintptr_t UObject_InternalIndex        = 0x0C;
    constexpr uintptr_t UObject_ClassPrivate         = 0x10;
    constexpr uintptr_t UObject_NamePrivate          = 0x18;
    constexpr uintptr_t UObject_OuterPrivate         = 0x20;
    constexpr uintptr_t UStruct_SuperStructArray     = 0x30;
    constexpr uintptr_t UStruct_SuperStructDepth     = 0x38;

    constexpr uintptr_t ActorComp_Status             = 0x98; // registered / render state created
    constexpr uintptr_t ActorComp_OwnerPrivate       = 0xA8;
    constexpr uintptr_t ActorComp_World              = 0xB0;
    constexpr uintptr_t Actor_RootComponent          = 0x1B8;
    constexpr uintptr_t SceneComp_VisFlagsByteA8     = 0x1A8; // bit 5 (0x20) = bVisible
    constexpr uintptr_t SceneComp_HiddenFlagsByteA9  = 0x1A9; // bit 3 (0x08) = bHiddenInGame
    constexpr uintptr_t SceneComp_ComponentToWorld   = 0x1F0; // FTransform3d (96 bytes)
    constexpr uintptr_t StaticMeshComp_StaticMesh    = 0x5E8;
    constexpr uintptr_t ProcMeshComp_SectionsData    = 0x5E8; // TArray<FProcMeshSection>
    constexpr uintptr_t ProcMeshComp_SectionsNum     = 0x5F0;
    constexpr uintptr_t PrimComp_LastRenderTime      = 0x340;
    constexpr uintptr_t PrimComp_LastRenderOnScreen  = 0x344;
    constexpr uintptr_t PrimComp_ComponentId         = 0x34C;
    constexpr uintptr_t PrimComp_SceneProxy          = 0x558;
    constexpr uintptr_t MaterialInstance_Parent      = 0x170;
    constexpr uintptr_t MID_TextureParameters        = 0x220;
    constexpr uintptr_t MeshComp_OverlayMaterial     = 0x588;
    constexpr uintptr_t MeshComp_OverlaySlots        = 0x598; // TArray<UMaterialInterface*>
    constexpr uintptr_t PrimComp_MaterialInterface   = 0x268; // IBlendableInterface / IMaterialInterface offset

    // UBCS_SearchModeSubsystem & UBCS_MainGameSubsystem (verified on 2026-12-17 Shipping build)
    constexpr uintptr_t SearchSub_CanSearchCount     = 0x78;  // int32 CurrentCanSearchCount
    constexpr uintptr_t SearchSub_IsInPhaseVtbl      = 0x2E8; // bool IsInGamePhase()
    constexpr uintptr_t MainGameSub_RoundIndex       = 0x26C; // int32 CurrentRoundIndex

    // Virtual table offsets (verified on UE 5.8 Win64 Shipping)
    constexpr uintptr_t SceneComp_AttachToCompVtbl   = 0x4F0;
    constexpr uintptr_t PrimComp_GetMaterialIfaceVtbl= 0xC0;
    constexpr uintptr_t PrimComp_SetMaterialVtbl     = 0x698;
    constexpr uintptr_t PrimComp_CreateMIDVtbl       = 0x6B8;

    // EObjectFlags masks
    constexpr uint32_t  RF_CDO_Or_Archetype          = 0x30;
}

using FnVoidSelf               = void  (__fastcall*)(void* self);
using FnSetBGM                 = void  (__fastcall*)(void* self, uint8_t layer, void* sound, const void* params, void* requester);
using FnStaticClass            = void* (__fastcall*)(bool bCanCreateCDO);
using FnFMemoryFree            = void  (__fastcall*)(void* ptr);
using FnFNameCtorW             = uint64_t* (__fastcall*)(uint64_t* outName, const wchar_t* str);
using FnFNameToString          = void  (__fastcall*)(const uint64_t* selfName, UeFString* outStr);
using FnImportBufferAsTex2D    = void* (__fastcall*)(const UeTArray<uint8_t>* buf);
using FnAddComponentByClass    = void* (__fastcall*)(void* actor, void* const* classPtr, bool bManualAttachment, const UeFTransform3d* relTf, bool bDeferredFinish);
using FnFinishAddComponent     = void  (__fastcall*)(void*, void*, bool, const UeFTransform3d*);
using FnCreateMeshSectionLC    = void  (__fastcall*)(
    void* procComp,
    int32_t sectionIndex,
    const UeTArray<UeFVector3d>* verts,
    const UeTArray<int32_t>* tris,
    const UeTArray<UeFVector3d>* normals,
    const UeTArray<UeFVector2d>* uv0,
    const UeTArray<UeFVector2d>* uv1,
    const UeTArray<UeFVector2d>* uv2,
    const UeTArray<UeFVector2d>* uv3,
    const UeTArray<UeFLinearColor>* colors,
    const UeTArray<UeFProcMeshTangent>* tangents,
    bool bCreateCollision,
    bool bSRGBConversion);
using FnStaticMeshGetBounds    = UeFBoxSphereBounds3d* (__fastcall*)(void* staticMesh, UeFBoxSphereBounds3d* outBounds);
using FnSetVisibility          = void  (__fastcall*)(void* sceneComp, bool bNewVis, uint8_t propagateMode);
using FnSetHiddenInGame        = void  (__fastcall*)(void* sceneComp, bool bNewHidden, uint8_t propagateMode);
using FnSetTexParamByInfo      = void  (__fastcall*)(void* mid, const UeFMaterialParameterInfo* info, void* tex);
using FnSetVecParamByInfo      = void  (__fastcall*)(void* mid, const UeFMaterialParameterInfo* info, const UeFLinearColor* col);

using FnAttachToComponent      = bool  (__fastcall*)(void* self, void* parent, const UeFAttachmentTransformRules* rules, uint64_t socketName);
using FnGetMaterialIface       = void* (__fastcall*)(void* iface, int32_t elementIdx);
using FnSetMaterial            = void  (__fastcall*)(void* primComp, int32_t elementIdx, void* mat);
using FnCreateMID              = void* (__fastcall*)(void* primComp, int32_t elementIdx, void* srcMat, uint64_t optionalName);
using FnIsInGamePhase          = bool  (__fastcall*)(void* subsystem);

struct ResolvedAddrs {
    uintptr_t GUObjectArray_Objects           = 0;
    uintptr_t GUObjectArray_NumElements       = 0;
    uintptr_t AudioSubsystem_SetBGM           = 0;

    uintptr_t StaticMeshComp_StaticClass      = 0;
    uintptr_t ProceduralMeshComp_StaticClass  = 0;
    uintptr_t SearchModeSub_StaticClass       = 0;
    uintptr_t MainGameSub_StaticClass         = 0;

    uintptr_t FMemory_Free                    = 0;
    uintptr_t FName_CtorW                     = 0;
    uintptr_t FName_ToString                  = 0;
    uintptr_t ImportBufferAsTex2D             = 0;
    uintptr_t AddComponentByClass             = 0;
    uintptr_t FinishAddComponent              = 0;
    uintptr_t CreateMeshSection_LC            = 0;
    uintptr_t StaticMesh_GetBounds            = 0;
    uintptr_t SceneComp_SetVisibility         = 0;
    uintptr_t SceneComp_SetHiddenInGame       = 0;
    uintptr_t MID_SetTextureParamByInfo       = 0;
    uintptr_t MID_SetVectorParamByInfo        = 0;
};

static ResolvedAddrs g_Addr{};

// ============================================================================
// 4. PE Section & Dynamic Signature Scanner (POD-only SEH helpers)
// ============================================================================
struct PeSectionSpan {
    const uint8_t* ptr  = nullptr;
    size_t         size = 0;
};

static bool GetPeSectionSpan(uintptr_t moduleBase, const char* secName, PeSectionSpan& out) {
    out = {};
    if (!moduleBase) return false;
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(moduleBase);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(moduleBase + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
        const auto* sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            if (std::strncmp(reinterpret_cast<const char*>(sec[i].Name), secName, 8) == 0) {
                const size_t sz = (sec[i].Misc.VirtualSize > 0) ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
                out.ptr  = reinterpret_cast<const uint8_t*>(moduleBase + sec[i].VirtualAddress);
                out.size = sz;
                return (out.ptr != nullptr && out.size > 0);
            }
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static size_t ScanAobSpanSeh(const uint8_t* data, size_t size,
                             const uint8_t* bytes, const uint8_t* mask, size_t patLen,
                             size_t bestStart, size_t bestLen, uintptr_t* outFound) {
    *outFound = 0;
    const uint8_t* anchor = bytes + bestStart;
    const uint8_t firstByte = anchor[0];
    const size_t endLimit = size - patLen;
    size_t matchCount = 0;

    __try {
        size_t pos = bestStart;
        const size_t maxAnchorPos = endLimit + bestStart;
        while (pos <= maxAnchorPos) {
            const void* hit = std::memchr(data + pos, firstByte, maxAnchorPos - pos + 1);
            if (!hit) break;
            const size_t hitOff = static_cast<const uint8_t*>(hit) - data;
            const size_t st = hitOff - bestStart;
            if (std::memcmp(data + hitOff, anchor, bestLen) == 0) {
                bool ok = true;
                for (size_t i = 0; i < patLen; ++i) {
                    if (mask[i] && data[st + i] != bytes[i]) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    *outFound = reinterpret_cast<uintptr_t>(data + st);
                    ++matchCount;
                    if (matchCount > 1) break;
                }
            }
            pos = hitOff + 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outFound = 0;
        return 0;
    }
    return matchCount;
}

static uintptr_t FindUniqueAob(const PeSectionSpan& span, const char* pattern, const char* label) {
    if (!span.ptr || span.size == 0 || !pattern) return 0;

    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;
    bytes.reserve(64);
    mask.reserve(64);

    const char* p = pattern;
    while (*p) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        if (*p == '?') {
            bytes.push_back(0);
            mask.push_back(0);
            while (*p == '?') ++p;
        } else {
            auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return -1;
            };
            int hi = hexVal(p[0]);
            int lo = p[1] ? hexVal(p[1]) : -1;
            if (hi < 0 || lo < 0) return 0;
            bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
            mask.push_back(1);
            p += 2;
        }
    }

    const size_t patLen = bytes.size();
    if (patLen == 0 || patLen > span.size) return 0;

    size_t bestStart = 0, bestLen = 0, curStart = 0, curLen = 0;
    for (size_t i = 0; i < patLen; ++i) {
        if (mask[i]) {
            if (curLen == 0) curStart = i;
            ++curLen;
            if (curLen > bestLen) {
                bestStart = curStart;
                bestLen = curLen;
            }
        } else {
            curLen = 0;
        }
    }
    if (bestLen == 0) return 0;

    uintptr_t found = 0;
    const size_t matchCount = ScanAobSpanSeh(span.ptr, span.size, bytes.data(), mask.data(), patLen, bestStart, bestLen, &found);
    if (matchCount != 1) {
        LogMsg("ERROR: AOB '%s' matched %zu times (expected 1)", label, matchCount);
        return 0;
    }
    return found;
}

static uintptr_t ResolveRel32Safe(uintptr_t instrAddr, size_t dispOffset, size_t instrLen) {
    if (!instrAddr) return 0;
    __try {
        int32_t disp = *reinterpret_cast<const int32_t*>(instrAddr + dispOffset);
        return static_cast<uintptr_t>(static_cast<intptr_t>(instrAddr + instrLen) + static_cast<intptr_t>(disp));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static uintptr_t FindStaticClassFromRdataSeh(const PeSectionSpan& textSpan, const PeSectionSpan& rdataSpan,
                                             const wchar_t* className, size_t needleBytes) {
    if (!textSpan.ptr || !rdataSpan.ptr || needleBytes < 4) return 0;
    const uintptr_t textLo = reinterpret_cast<uintptr_t>(textSpan.ptr);
    const uintptr_t textHi = textLo + textSpan.size;

    __try {
        const uint8_t* p = rdataSpan.ptr;
        const size_t limit = (rdataSpan.size >= needleBytes) ? (rdataSpan.size - needleBytes) : 0;
        const uint8_t firstLo = static_cast<uint8_t>(className[0] & 0xFF);
        const uint8_t firstHi = static_cast<uint8_t>((className[0] >> 8) & 0xFF);

        for (size_t off = 0; off <= limit; off += 2) {
            if (p[off] == firstLo && p[off + 1] == firstHi && std::memcmp(p + off, className, needleBytes) == 0) {
                if (off < 2 || (p[off - 2] == 0 && p[off - 1] == 0)) {
                    const uintptr_t strVa = reinterpret_cast<uintptr_t>(p + off);
                    for (size_t q = 8; q + 8 <= rdataSpan.size; q += 8) {
                        if (*reinterpret_cast<const uintptr_t*>(p + q) == strVa) {
                            uintptr_t fnPtr = *reinterpret_cast<const uintptr_t*>(p + q - 8);
                            if (fnPtr >= textLo && fnPtr < textHi) {
                                return fnPtr;
                            }
                        }
                    }
                }
            }
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Find all FNativeFunctionRegistrar { const char* NameUTF8; FNativeFuncPtr Exec; } entries in .rdata
static size_t FindNativeRegistrarTargetsSeh(const PeSectionSpan& textSpan, const PeSectionSpan& rdataSpan,
                                            const char* funcName, size_t nameLenWithNull,
                                            uintptr_t* outTargets, size_t maxTargets) {
    if (!textSpan.ptr || !rdataSpan.ptr || !funcName || nameLenWithNull < 2 || !outTargets || maxTargets == 0) return 0;
    const uintptr_t textLo = reinterpret_cast<uintptr_t>(textSpan.ptr);
    const uintptr_t textHi = textLo + textSpan.size;
    size_t count = 0;

    __try {
        const uint8_t* p = rdataSpan.ptr;
        const size_t limit = (rdataSpan.size >= nameLenWithNull) ? (rdataSpan.size - nameLenWithNull) : 0;
        const uint8_t firstCh = static_cast<uint8_t>(funcName[0]);

        for (size_t off = 0; off <= limit; ++off) {
            if (p[off] == firstCh && (off == 0 || p[off - 1] == 0) &&
                std::memcmp(p + off, funcName, nameLenWithNull) == 0) {
                const uintptr_t strVa = reinterpret_cast<uintptr_t>(p + off);
                for (size_t q = 0; q + 16 <= rdataSpan.size; q += 8) {
                    if (*reinterpret_cast<const uintptr_t*>(p + q) == strVa) {
                        const uintptr_t fnPtr = *reinterpret_cast<const uintptr_t*>(p + q + 8);
                        if (fnPtr >= textLo && fnPtr < textHi) {
                            bool dup = false;
                            for (size_t k = 0; k < count; ++k) {
                                if (outTargets[k] == fnPtr) { dup = true; break; }
                            }
                            if (!dup && count < maxTargets) {
                                outTargets[count++] = fnPtr;
                            }
                        }
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return count;
}

static size_t MeasureFunctionLenSeh(uintptr_t fnAddr, size_t maxBytes) {
    if (!fnAddr) return 0;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(fnAddr);
        for (size_t i = 16; i + 3 < maxBytes; ++i) {
            if (p[i] == 0xCC && p[i + 1] == 0xCC && p[i + 2] == 0xCC) {
                return i;
            }
        }
        return maxBytes;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Search an exec* thunk for a unique pattern and extract its E8 call target at callOffset
static uintptr_t ExtractCallFromNamedExec(const PeSectionSpan& textSpan, const PeSectionSpan& rdataSpan,
                                          const char* funcName, const char* callsitePattern,
                                          size_t callOffsetInPattern, const char* label) {
    uintptr_t candidates[16]{};
    const size_t n = FindNativeRegistrarTargetsSeh(textSpan, rdataSpan, funcName, std::strlen(funcName) + 1, candidates, 16);
    for (size_t i = 0; i < n; ++i) {
        const size_t fnLen = MeasureFunctionLenSeh(candidates[i], 0x600);
        if (fnLen < 32) continue;
        PeSectionSpan fnSpan{ reinterpret_cast<const uint8_t*>(candidates[i]), fnLen };
        // Silent scan inside candidate
        std::vector<uint8_t> bytes, mask;
        const char* p = callsitePattern;
        while (*p) {
            while (*p == ' ' || *p == '\t') ++p;
            if (!*p) break;
            if (*p == '?') { bytes.push_back(0); mask.push_back(0); while (*p == '?') ++p; }
            else {
                auto hv = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    return -1;
                };
                bytes.push_back(static_cast<uint8_t>((hv(p[0]) << 4) | hv(p[1])));
                mask.push_back(1);
                p += 2;
            }
        }
        if (bytes.empty() || bytes.size() > fnSpan.size) continue;
        size_t bestStart = 0, bestLen = 0, curStart = 0, curLen = 0;
        for (size_t k = 0; k < bytes.size(); ++k) {
            if (mask[k]) {
                if (curLen == 0) curStart = k;
                if (++curLen > bestLen) { bestStart = curStart; bestLen = curLen; }
            } else curLen = 0;
        }
        uintptr_t site = 0;
        if (bestLen > 0 && ScanAobSpanSeh(fnSpan.ptr, fnSpan.size, bytes.data(), mask.data(), bytes.size(), bestStart, bestLen, &site) == 1) {
            uintptr_t target = ResolveRel32Safe(site + callOffsetInPattern, 1, 5);
            const uintptr_t textLo = reinterpret_cast<uintptr_t>(textSpan.ptr);
            const uintptr_t textHi = textLo + textSpan.size;
            if (target >= textLo && target < textHi) {
                return target;
            }
        }
    }
    LogMsg("ERROR: Failed to extract '%s' from exec '%s' (candidates=%zu)", label, funcName, n);
    return 0;
}

static bool ResolveAllGameAddrs(uintptr_t base, ResolvedAddrs& out) {
    out = {};
    PeSectionSpan textSpan{}, rdataSpan{};
    if (!GetPeSectionSpan(base, ".text", textSpan) || !GetPeSectionSpan(base, ".rdata", rdataSpan)) {
        LogMsg("ERROR: Failed to locate .text/.rdata sections.");
        return false;
    }

    // 1. Extract GUObjectArray directly from SetBGM (read-only, zero code patching!)
    out.AudioSubsystem_SetBGM = FindUniqueAob(
        textSpan,
        "48 89 5C 24 20 57 48 83 EC 60 49 8B F8 48 8B D9 44 0F B6 C2 48 85 FF 0F 85 ?? ?? 00 00 0F 29 74 24 50 F3 41 0F 10 71 04",
        "SetBGM");

    if (out.AudioSubsystem_SetBGM) {
        PeSectionSpan setSpan{ reinterpret_cast<const uint8_t*>(out.AudioSubsystem_SetBGM), 0x200 };
        uintptr_t site = FindUniqueAob(
            setSpan,
            "8B 47 0C 3B 05 ?? ?? ?? ?? 7D ?? 8B C8 0F B7 C0 48 C1 E9 10 48 8D 14 40 48 8B 05",
            "GUObjectArray_Ref");
        if (site) {
            out.GUObjectArray_NumElements = ResolveRel32Safe(site + 3, 2, 6);
            out.GUObjectArray_Objects     = ResolveRel32Safe(site + 24, 3, 7);
        }
    }

    // 2. UClass StaticClass functions from UE5 .rdata reflection table
    static const wchar_t kStaticMeshComp[] = L"UStaticMeshComponent";
    static const wchar_t kProcMeshComp[]   = L"UProceduralMeshComponent";
    static const wchar_t kSearchModeSub[]  = L"UBCS_SearchModeSubsystem";
    static const wchar_t kMainGameSub[]    = L"UBCS_MainGameSubsystem";
    out.StaticMeshComp_StaticClass     = FindStaticClassFromRdataSeh(textSpan, rdataSpan, kStaticMeshComp, sizeof(kStaticMeshComp));
    out.ProceduralMeshComp_StaticClass = FindStaticClassFromRdataSeh(textSpan, rdataSpan, kProcMeshComp, sizeof(kProcMeshComp));
    out.SearchModeSub_StaticClass      = FindStaticClassFromRdataSeh(textSpan, rdataSpan, kSearchModeSub, sizeof(kSearchModeSub));
    out.MainGameSub_StaticClass        = FindStaticClassFromRdataSeh(textSpan, rdataSpan, kMainGameSub, sizeof(kMainGameSub));

    // 3. Unique RIP-masked AOBs for UE5 core engine functions
    out.FMemory_Free = FindUniqueAob(
        textSpan,
        "48 85 C9 74 2E 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 0C E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8B 01",
        "FMemory_Free");
    out.FName_ToString = FindUniqueAob(
        textSpan,
        "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 30 83 79 04 00 48 8B FA 8B 19 48 8B F1 75 66 80 3D ?? ?? ?? ?? 00 74 09 4C 8D",
        "FName_ToString");
    out.ImportBufferAsTex2D = FindUniqueAob(
        textSpan,
        "48 83 EC 38 48 8B 01 48 89 44 24 20 48 63 41 08 48 8D 4C 24 20 48 89 44 24 28 E8 ?? ?? ?? ?? 48 83 C4 38 C3",
        "ImportBufferAsTexture2D");
    out.CreateMeshSection_LC = FindUniqueAob(
        textSpan,
        "4C 8B DC 49 89 4B 08 48 81 EC D8 00 00 00 49 89 5B 10 33 DB 4D 89 63 F0 4D 8B E0 4D 89 6B E8 44 8B EA 4D 89 73 E0",
        "CreateMeshSection_LinearColor");
    out.StaticMesh_GetBounds = FindUniqueAob(
        textSpan,
        "0F 10 81 48 02 00 00 48 8B C2 0F 10 89 58 02 00 00 0F 11 02 0F 10 81 68 02 00 00 0F 11 4A 10 F2 0F 10 89 78 02 00 00",
        "UStaticMesh_GetBounds");
    out.SceneComp_SetVisibility = FindUniqueAob(
        textSpan,
        "48 89 5C 24 18 55 56 57 48 81 EC 10 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 00 01 00 00 44 0F B6 89 A8 01 00",
        "SetVisibility");
    out.SceneComp_SetHiddenInGame = FindUniqueAob(
        textSpan,
        "48 89 5C 24 18 55 56 57 48 81 EC 10 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 00 01 00 00 44 0F B6 89 A9 01 00",
        "SetHiddenInGame");

    // 4. Blueprint FNativeFunctionRegistrar exec* callsite extraction (patch-proof!)
    out.FName_CtorW = ExtractCallFromNamedExec(
        textSpan, rdataSpan, "Conv_StringToName",
        "48 89 7B 20 48 0F 45 54 24 20 E8 ?? ?? ?? ?? 48 8B 4C 24 20", 10, "FName_CtorW");
    out.AddComponentByClass = ExtractCallFromNamedExec(
        textSpan, rdataSpan, "AddComponentByClass",
        "40 88 6C 24 20 45 0F B6 C4 48 8D 54 24 40 49 8B CE E8 ?? ?? ?? ?? 49 89 07", 17, "AddComponentByClass");
    out.MID_SetTextureParamByInfo = ExtractCallFromNamedExec(
        textSpan, rdataSpan, "SetTextureParameterValue",
        "4C 8B C6 48 8D 55 ?? 49 8B CE E8 ?? ?? ?? ??", 10, "SetTextureParameterValueByInfo");
    out.MID_SetVectorParamByInfo = ExtractCallFromNamedExec(
        textSpan, rdataSpan, "SetVectorParameterValue",
        "48 89 44 24 20 48 89 7B 20 E8 ?? ?? ?? ??", 9, "SetVectorParameterValueByInfo");
    out.FinishAddComponent = ExtractCallFromNamedExec(
        textSpan, rdataSpan, "FinishAddComponent",
        "40 0F 95 C7 48 03 F8 48 89 7B 20 E8 ?? ?? ?? ?? 48 8B 8C 24 90 00 00 00", 11, "FinishAddComponent");
    LogMsg("Deferred finish=0x%llX",
        static_cast<unsigned long long>(out.FinishAddComponent ? out.FinishAddComponent - base : 0));

    LogMsg("Resolved RVAs: GUObj=0x%llX/+8 SetBGM=0x%llX SMCls=0x%llX PMCls=0x%llX SearchSub=0x%llX MainSub=0x%llX",
        static_cast<unsigned long long>(out.GUObjectArray_Objects ? out.GUObjectArray_Objects - base : 0),
        static_cast<unsigned long long>(out.AudioSubsystem_SetBGM ? out.AudioSubsystem_SetBGM - base : 0),
        static_cast<unsigned long long>(out.StaticMeshComp_StaticClass ? out.StaticMeshComp_StaticClass - base : 0),
        static_cast<unsigned long long>(out.ProceduralMeshComp_StaticClass ? out.ProceduralMeshComp_StaticClass - base : 0),
        static_cast<unsigned long long>(out.SearchModeSub_StaticClass ? out.SearchModeSub_StaticClass - base : 0),
        static_cast<unsigned long long>(out.MainGameSub_StaticClass ? out.MainGameSub_StaticClass - base : 0));
    LogMsg("Resolved Engine: Free=0x%llX FNameCtor=0x%llX FNameStr=0x%llX ImpTex=0x%llX AddComp=0x%llX CreateMesh=0x%llX",
        static_cast<unsigned long long>(out.FMemory_Free ? out.FMemory_Free - base : 0),
        static_cast<unsigned long long>(out.FName_CtorW ? out.FName_CtorW - base : 0),
        static_cast<unsigned long long>(out.FName_ToString ? out.FName_ToString - base : 0),
        static_cast<unsigned long long>(out.ImportBufferAsTex2D ? out.ImportBufferAsTex2D - base : 0),
        static_cast<unsigned long long>(out.AddComponentByClass ? out.AddComponentByClass - base : 0),
        static_cast<unsigned long long>(out.CreateMeshSection_LC ? out.CreateMeshSection_LC - base : 0));
    LogMsg("Resolved Mat/Vis: Bounds=0x%llX Vis=0x%llX Hidden=0x%llX SetTex=0x%llX SetVec=0x%llX",
        static_cast<unsigned long long>(out.StaticMesh_GetBounds ? out.StaticMesh_GetBounds - base : 0),
        static_cast<unsigned long long>(out.SceneComp_SetVisibility ? out.SceneComp_SetVisibility - base : 0),
        static_cast<unsigned long long>(out.SceneComp_SetHiddenInGame ? out.SceneComp_SetHiddenInGame - base : 0),
        static_cast<unsigned long long>(out.MID_SetTextureParamByInfo ? out.MID_SetTextureParamByInfo - base : 0),
        static_cast<unsigned long long>(out.MID_SetVectorParamByInfo ? out.MID_SetVectorParamByInfo - base : 0));

    return out.GUObjectArray_Objects &&
           out.GUObjectArray_NumElements &&
           out.StaticMeshComp_StaticClass &&
           out.ProceduralMeshComp_StaticClass &&
           out.FMemory_Free &&
           out.FName_CtorW &&
           out.FName_ToString &&
           out.ImportBufferAsTex2D &&
           out.AddComponentByClass &&
           out.FinishAddComponent &&
           out.CreateMeshSection_LC &&
           out.StaticMesh_GetBounds &&
           out.SceneComp_SetVisibility &&
           out.SceneComp_SetHiddenInGame &&
           out.MID_SetTextureParamByInfo &&
           out.MID_SetVectorParamByInfo;
}

// ============================================================================
// 5. UE 5.8 Safe Reflection & Object Helpers (POD-only SEH!)
// ============================================================================
static bool IsUObjectAlive(void* obj) {
    if (!obj || !g_Addr.GUObjectArray_Objects || !g_Addr.GUObjectArray_NumElements) return false;
    __try {
        int32_t idx = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(obj) + UeOffsets::UObject_InternalIndex);
        int32_t maxElems = *reinterpret_cast<const int32_t*>(g_Addr.GUObjectArray_NumElements);
        if (idx < 0 || idx >= maxElems) return false;

        uintptr_t** chunks = *reinterpret_cast<uintptr_t***>(g_Addr.GUObjectArray_Objects);
        if (!chunks) return false;
        uintptr_t* chunk = chunks[static_cast<uint32_t>(idx) >> 16];
        if (!chunk) return false;

        const uint32_t lowIdx = static_cast<uint32_t>(idx) & 0xFFFF;
        const uintptr_t itemAddr = reinterpret_cast<uintptr_t>(chunk) + static_cast<size_t>(lowIdx) * 24;
        void* itemObj = *reinterpret_cast<void* const*>(itemAddr + 8);
        if (itemObj != obj) return false;

        const int64_t header = *reinterpret_cast<const int64_t*>(itemAddr);
        const int32_t flags = static_cast<int32_t>(header >> 32);
        return (flags & 0x10200000) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool IsObjectOfClassSeh(void* obj, void* targetClass) {
    if (!obj || !targetClass) return false;
    __try {
        void* objCls = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(obj) + UeOffsets::UObject_ClassPrivate);
        if (!objCls) return false;
        if (objCls == targetClass) return true;

        int32_t targetDepth = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(targetClass) + UeOffsets::UStruct_SuperStructDepth);
        int32_t objDepth    = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(objCls) + UeOffsets::UStruct_SuperStructDepth);
        if (targetDepth < 0 || objDepth < targetDepth) return false;

        void** superArr = *reinterpret_cast<void***>(reinterpret_cast<uintptr_t>(objCls) + UeOffsets::UStruct_SuperStructArray);
        if (!superArr) return false;
        return superArr[targetDepth] == static_cast<uint8_t*>(targetClass) + UeOffsets::UStruct_SuperStructArray;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool ReadUObjectNameWide(void* obj, wchar_t* outBuf, size_t outCap) {
    if (!obj || !outBuf || outCap == 0) return false;
    outBuf[0] = L'\0';
    auto fnToStr = reinterpret_cast<FnFNameToString>(g_Addr.FName_ToString);
    auto fnFree  = reinterpret_cast<FnFMemoryFree>(g_Addr.FMemory_Free);
    if (!fnToStr || !fnFree) return false;

    __try {
        const auto* fnamePtr = reinterpret_cast<const uint64_t*>(reinterpret_cast<uintptr_t>(obj) + UeOffsets::UObject_NamePrivate);
        UeFString fs{};
        fnToStr(fnamePtr, &fs);
        bool ok = false;
        if (fs.Data && fs.Num > 0) {
            size_t copyLen = static_cast<size_t>(fs.Num - 1);
            if (copyLen >= outCap) copyLen = outCap - 1;
            std::wmemcpy(outBuf, fs.Data, copyLen);
            outBuf[copyLen] = L'\0';
            ok = true;
        }
        if (fs.Data) {
            fnFree(fs.Data);
        }
        return ok;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBuf[0] = L'\0';
        return false;
    }
}

static uint64_t MakeFNameSafe(const wchar_t* str) {
    auto fnCtor = reinterpret_cast<FnFNameCtorW>(g_Addr.FName_CtorW);
    if (!fnCtor || !str) return 0;
    __try {
        uint64_t n = 0;
        fnCtor(&n, str);
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void* ReadPtrSafe(void* base, uintptr_t offset) {
    if (!base) return nullptr;
    __try {
        return *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(base) + offset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static uint32_t ReadU32Safe(void* base, uintptr_t offset) {
    if (!base) return 0;
    __try {
        return *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(base) + offset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void* GetPrimCompMaterialSafe(void* primComp, int32_t idx) {
    if (!primComp) return nullptr;
    __try {
        void* iface = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(primComp) + UeOffsets::PrimComp_MaterialInterface);
        uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(iface);
        if (!vtbl) return nullptr;
        auto fn = *reinterpret_cast<FnGetMaterialIface const*>(vtbl + UeOffsets::PrimComp_GetMaterialIfaceVtbl);
        if (!fn) return nullptr;
        return fn(iface, idx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void* CreateMidSafe(void* primComp, int32_t idx, void* srcMat) {
    if (!primComp || !srcMat) return nullptr;
    __try {
        uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(primComp);
        if (!vtbl) return nullptr;
        auto fn = *reinterpret_cast<FnCreateMID const*>(vtbl + UeOffsets::PrimComp_CreateMIDVtbl);
        if (!fn) return nullptr;
        return fn(primComp, idx, srcMat, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static bool SetPrimCompMaterialSafe(void* primComp, int32_t idx, void* mat) {
    if (!primComp || !mat) return false;
    __try {
        uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(primComp);
        if (!vtbl) return false;
        auto fn = *reinterpret_cast<FnSetMaterial const*>(vtbl + UeOffsets::PrimComp_SetMaterialVtbl);
        if (!fn) return false;
        fn(primComp, idx, mat);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool AttachToCompSafe(void* childComp, void* parentComp) {
    if (!childComp || !parentComp) return false;
    __try {
        uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(childComp);
        if (!vtbl) return false;
        auto fn = *reinterpret_cast<FnAttachToComponent const*>(vtbl + UeOffsets::SceneComp_AttachToCompVtbl);
        if (!fn) return false;
        UeFAttachmentTransformRules rules{ 0, 0, 0, 0 }; // KeepRelativeTransform
        return fn(childComp, parentComp, &rules, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SetHiddenNoPropagateSafe(void* sceneComp, bool bHidden) {
    if (!sceneComp || !g_Addr.SceneComp_SetHiddenInGame) return false;
    __try {
        auto fn = reinterpret_cast<FnSetHiddenInGame>(g_Addr.SceneComp_SetHiddenInGame);
        fn(sceneComp, bHidden, 0); // 0 = EVisibilityPropagation::NoPropagation (verified at 0x2708B17!)
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SetVisibilityNoPropagateSafe(void* sceneComp, bool bVis) {
    if (!sceneComp || !g_Addr.SceneComp_SetVisibility) return false;
    __try {
        auto fn = reinterpret_cast<FnSetVisibility>(g_Addr.SceneComp_SetVisibility);
        fn(sceneComp, bVis, 0); // 0 = EVisibilityPropagation::NoPropagation!
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool ReadTransformSafe(void* sceneComp, UeFTransform3d* outTf) {
    if (!sceneComp || !outTf) return false;
    __try {
        std::memcpy(outTf, reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(sceneComp) + UeOffsets::SceneComp_ComponentToWorld), sizeof(UeFTransform3d));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uint8_t ReadByteSafe(void* base, uintptr_t offset) {
    if (!base) return 0;
    __try {
        return *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(base) + offset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static int32_t ReadI32Safe(void* base, uintptr_t offset) {
    if (!base) return 0;
    __try {
        return *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(base) + offset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static bool GetStaticMeshBoundsSafe(void* staticMesh, UeFBoxSphereBounds3d* outBounds) {
    if (!staticMesh || !outBounds || !g_Addr.StaticMesh_GetBounds) return false;
    __try {
        auto fn = reinterpret_cast<FnStaticMeshGetBounds>(g_Addr.StaticMesh_GetBounds);
        fn(staticMesh, outBounds);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void* ImportPngTextureSafe(const EmbeddedBlob& blob) {
    if (!blob.data || blob.size == 0 || !g_Addr.ImportBufferAsTex2D) return nullptr;
    __try {
        auto fn = reinterpret_cast<FnImportBufferAsTex2D>(g_Addr.ImportBufferAsTex2D);
        UeTArray<uint8_t> arr{};
        arr.Data = const_cast<uint8_t*>(blob.data);
        arr.Num  = static_cast<int32_t>(blob.size);
        arr.Max  = static_cast<int32_t>(blob.size);
        return fn(&arr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void* AddProcMeshComponentSafe(void* actor, void* procMeshClass, bool bManualAttachment) {
    if (!actor || !procMeshClass || !g_Addr.AddComponentByClass) return nullptr;
    __try {
        auto fn = reinterpret_cast<FnAddComponentByClass>(g_Addr.AddComponentByClass);
        UeFTransform3d ident{};
        ident.RotW = 1.0;
        ident.ScaleX = 1.0;
        ident.ScaleY = 1.0;
        ident.ScaleZ = 1.0;
        void* clsPtr = procMeshClass;
        return fn(actor, &clsPtr, bManualAttachment, &ident, true /*bDeferredFinish*/);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static bool CreateMeshSectionSafe(
    void* procComp,
    const UeTArray<UeFVector3d>* verts,
    const UeTArray<int32_t>* tris,
    const UeTArray<UeFVector3d>* normals,
    const UeTArray<UeFVector2d>* uv0,
    const UeTArray<UeFLinearColor>* colors,
    const UeTArray<UeFProcMeshTangent>* tangents) {
    if (!procComp || !verts || !tris || !normals || !uv0 || !colors || !tangents || !g_Addr.CreateMeshSection_LC) return false;
    __try {
        auto fn = reinterpret_cast<FnCreateMeshSectionLC>(g_Addr.CreateMeshSection_LC);
        UeTArray<UeFVector2d> emptyUv{};
        fn(procComp, 0, verts, tris, normals, uv0, &emptyUv, &emptyUv, &emptyUv, colors, tangents, false, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SetMidTextureParamSafe(void* mid, uint64_t paramName, void* tex) {
    if (!mid || !paramName || !tex || !g_Addr.MID_SetTextureParamByInfo) return false;
    __try {
        auto fn = reinterpret_cast<FnSetTexParamByInfo>(g_Addr.MID_SetTextureParamByInfo);
        UeFMaterialParameterInfo info{};
        info.Name        = paramName;
        info.Association = 2; // GlobalParameter
        info.Index       = -1;
        fn(mid, &info, tex);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SetMidVectorParamSafe(void* mid, uint64_t paramName, float r, float g, float b, float a) {
    if (!mid || !paramName || !g_Addr.MID_SetVectorParamByInfo) return false;
    __try {
        auto fn = reinterpret_cast<FnSetVecParamByInfo>(g_Addr.MID_SetVectorParamByInfo);
        UeFMaterialParameterInfo info{};
        info.Name        = paramName;
        info.Association = 2; // GlobalParameter
        info.Index       = -1;
        UeFLinearColor col{ r, g, b, a };
        fn(mid, &info, &col);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ============================================================================
// 6. Core Standee Replacement Logic (Strictly GameThread Only!)
// ============================================================================
// The window thread owns all UObject references. The watchdog posts work only.
static std::atomic<unsigned> g_PollMs{350};
static std::atomic<bool> g_MessagePending{false};
static thread_local bool t_InStandeeSync = false;

static void* GetGUObjectAtSeh(int32_t idx) {
    __try {
        uintptr_t** chunks = *reinterpret_cast<uintptr_t***>(g_Addr.GUObjectArray_Objects);
        if (!chunks) return nullptr;
        uintptr_t* chunk = chunks[static_cast<uint32_t>(idx) >> 16];
        if (!chunk) return nullptr;
        const uint32_t lowIdx = static_cast<uint32_t>(idx) & 0xFFFF;
        const uintptr_t itemAddr = reinterpret_cast<uintptr_t>(chunk) + static_cast<size_t>(lowIdx) * 24;
        const int64_t header = *reinterpret_cast<const int64_t*>(itemAddr);
        const int32_t flags = static_cast<int32_t>(header >> 32);
        if ((flags & 0x10200000) != 0) return nullptr;
        return *reinterpret_cast<void* const*>(itemAddr + 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static int32_t GetGUObjectCountSeh() {
    __try {
        return *reinterpret_cast<const int32_t*>(g_Addr.GUObjectArray_NumElements);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static bool IsLiveInstance(void* obj) {
    // Ignore templates, objects still loading, and objects being torn down.
    constexpr uint32_t unavailable = UeOffsets::RF_CDO_Or_Archetype | 0x3600 | 0x18000;
    return IsUObjectAlive(obj) && !(ReadU32Safe(obj, UeOffsets::UObject_Flags) & unavailable);
}

static bool IsVisibleFlagSet(void* obj) {
    return (ReadByteSafe(obj, UeOffsets::SceneComp_VisFlagsByteA8) & 0x20) != 0;
}

static bool IsHidden(void* obj) {
    return (ReadByteSafe(obj, UeOffsets::SceneComp_HiddenFlagsByteA9) & 0x08) != 0;
}

static bool IsRegisteredForRendering(void* comp) {
    return (ReadByteSafe(comp, UeOffsets::ActorComp_Status) & 3) == 3 &&
           ReadPtrSafe(comp, UeOffsets::PrimComp_SceneProxy) != nullptr;
}

static float RenderTime(void* comp, uintptr_t offset) {
    __try {
        return *reinterpret_cast<const volatile float*>(static_cast<uint8_t*>(comp) + offset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1000.f;
    }
}

static bool FinishComponentSafe(void* actor, void* component, bool manual) {
    __try {
        UeFTransform3d id{};
        id.RotW = id.ScaleX = id.ScaleY = id.ScaleZ = 1;
        auto finish = reinterpret_cast<FnFinishAddComponent>(g_Addr.FinishAddComponent);
        finish(actor, component, manual, &id);
        return (ReadByteSafe(component, UeOffsets::ActorComp_Status) & 1) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}


static bool ValidTransform(const UeFTransform3d& t) {
    double q = t.RotX*t.RotX + t.RotY*t.RotY + t.RotZ*t.RotZ + t.RotW*t.RotW;
    return std::abs(q - 1.) < .01 && std::isfinite(t.TransX) && std::isfinite(t.TransY) &&
           std::isfinite(t.TransZ) && std::abs(t.ScaleX) > .001 && std::abs(t.ScaleX) < 100 &&
           std::abs(t.ScaleY) > .001 && std::abs(t.ScaleY) < 100 &&
           std::abs(t.ScaleZ) > .001 && std::abs(t.ScaleZ) < 100;
}

// Lobby knight yaw -25 deg. The rear wall runs at -30 deg, so the front
// normal is +60 deg in the level. Bake that pose in the knight's local frame.
// The small horizontal correction clears the corner while staying in the
// original reward box. No dependence on the menu, spawn or player camera.
static constexpr double kBoardYaw = 85.;
static constexpr double kBoardRight = 18.;
static constexpr double kBoardForward = 5.;

static bool NameEquals(void* object, uint64_t name) {
    return name && ReadU32Safe(object, UeOffsets::UObject_NamePrivate) == static_cast<uint32_t>(name) &&
           ReadU32Safe(object, UeOffsets::UObject_NamePrivate + 4) == static_cast<uint32_t>(name >> 32);
}

// These lobby material instances use BaseM_UnLitMasked_RemovePostProcess.
// Only create a new MID. Never change the material on the key actors.
static void* FindPrintMaterial(int32_t total) {
    const uint64_t silver = MakeFNameSafe(L"MI_KEY_I_00_SilverKey");
    const uint64_t gold = MakeFNameSafe(L"MI_KEY_I_01_GoldKey");
    const uint64_t materialClass = MakeFNameSafe(L"MaterialInstanceConstant");
    for (int32_t i = 0; i < total; ++i) {
        void* obj = GetGUObjectAtSeh(i);
        if (!obj || (!NameEquals(obj, silver) && !NameEquals(obj, gold))) continue;
        if (IsLiveInstance(obj) && NameEquals(ReadPtrSafe(obj, UeOffsets::UObject_ClassPrivate), materialClass))
            return obj;
    }
    return nullptr;
}

static bool HasTextureOverride(void* mid, uint64_t parameter, void* texture) {
    // Same TArray<FTextureParameterValue> and element stride used by the setter.
    const int32_t count = ReadI32Safe(mid, UeOffsets::MID_TextureParameters + 8);
    auto* data = static_cast<uint8_t*>(ReadPtrSafe(mid, UeOffsets::MID_TextureParameters));
    if (!data || count < 1 || count > 256 || !texture || !parameter) return false;
    for (int32_t i = 0; i < count; ++i) {
        auto* item = data + i * 0x28;
        if (ReadU32Safe(item, 0) == static_cast<uint32_t>(parameter) &&
            ReadU32Safe(item, 4) == static_cast<uint32_t>(parameter >> 32) &&
            ReadByteSafe(item, 8) == 2 && ReadI32Safe(item, 12) == -1 &&
            ReadPtrSafe(item, 0x10) == texture) return true;
    }
    return false;
}

enum class Cue : unsigned { Idle, Hint, Focus };

struct Print {
    void* mid = nullptr;
    void* texture = nullptr;
    uint64_t parameter = 0;
    bool unlit = true;
    int variant = 0;
    Cue cue = Cue::Idle;
    void* cached[kVariantCount][3]{};
    ULONGLONG retryCue = 0;
};

static EmbeddedBlob PrintFor(const Print& print, int variant, Cue cue) {
    const auto& v = g_Variants[std::clamp(variant, 0, kVariantCount - 1)];
    if (cue == Cue::Idle && print.unlit && !v.lighting.ambient.empty())
        return {v.lighting.ambient.data(), v.lighting.ambient.size()};
    if (cue == Cue::Hint && !v.lighting.hint.empty())
        return {v.lighting.hint.data(), v.lighting.hint.size()};
    return v.texPng;
}

// UE owns texture references in the MID. Never reuse a native pointer after
// its corresponding override disappears, even if another object is at that
// address. The extra parameter names are private to the standee's own MID.
static uint64_t CacheKey(int variant, Cue cue) {
    static const uint64_t keys[kVariantCount][3] = {
        { MakeFNameSafe(L"Standee_V0_Ambient"), MakeFNameSafe(L"Standee_V0_Hint"), MakeFNameSafe(L"Standee_V0_Focus") },
        { MakeFNameSafe(L"Standee_V1_Ambient"), MakeFNameSafe(L"Standee_V1_Hint"), MakeFNameSafe(L"Standee_V1_Focus") },
        { MakeFNameSafe(L"Standee_V2_Ambient"), MakeFNameSafe(L"Standee_V2_Hint"), MakeFNameSafe(L"Standee_V2_Focus") },
    };
    return keys[std::clamp(variant, 0, kVariantCount - 1)][unsigned(cue)];
}

static void CachePrint(Print& print, int variant, Cue cue, void* texture) {
    const int idx = std::clamp(variant, 0, kVariantCount - 1);
    const auto key = CacheKey(idx, cue);
    if (SetMidTextureParamSafe(print.mid, key, texture) && HasTextureOverride(print.mid, key, texture))
        print.cached[idx][unsigned(cue)] = texture;
}

static void* ResolvePrintTexture(Print& print, int variant, Cue cue) {
    const int idx = std::clamp(variant, 0, kVariantCount - 1);
    void* texture = print.cached[idx][unsigned(cue)];
    if (texture && HasTextureOverride(print.mid, CacheKey(idx, cue), texture) && IsLiveInstance(texture)) {
        return texture;
    }
    // Lazy import once per (variant, cue), never per tick or on each hover.
    texture = ImportPngTextureSafe(PrintFor(print, idx, cue));
    if (IsLiveInstance(texture)) {
        CachePrint(print, idx, cue, texture);
        return texture;
    }
    return nullptr;
}

static bool BindPrint(void* proc, void* parent, bool unlit, int variant, const StandeeConfig& cfg, Print& print) {
    print.unlit = unlit;
    print.variant = std::clamp(variant, 0, kVariantCount - 1);
    print.cue = Cue::Idle;
    print.parameter = MakeFNameSafe(unlit ? L"Texture" : L"Base Texture");
    print.mid = CreateMidSafe(proc, 0, parent);
    if (!IsLiveInstance(print.mid) || !SetMidTextureParamSafe(print.mid, print.parameter, print.texture) ||
        !HasTextureOverride(print.mid, print.parameter, print.texture)) return false;
    if (!unlit) {
        void* normal = ImportPngTextureSafe(g_FlatNormalPng);
        if (!normal || !SetMidTextureParamSafe(print.mid, MakeFNameSafe(L"Normal Texture"), normal) ||
            !SetMidVectorParamSafe(print.mid, MakeFNameSafe(L"Base Color Tint"),
                                   cfg.brightness, cfg.brightness, cfg.brightness, 1.f)) return false;
    }
    CachePrint(print, print.variant, Cue::Idle, print.texture);
    return SetPrimCompMaterialSafe(proc, 0, print.mid) && GetPrimCompMaterialSafe(proc, 0) == print.mid;
}

static bool SectionValid(void* proc, int variant) {
    const auto& meshData = g_Variants[std::clamp(variant, 0, kVariantCount - 1)].mesh;
    void* section = ReadPtrSafe(proc, UeOffsets::ProcMeshComp_SectionsData);
    return section && ReadI32Safe(proc, UeOffsets::ProcMeshComp_SectionsNum) == 1 &&
           ReadPtrSafe(section, 0) && ReadPtrSafe(section, 0x10) &&
           ReadI32Safe(section, 8) == static_cast<int32_t>(meshData.verts.size()) &&
           ReadI32Safe(section, 0x18) == static_cast<int32_t>(meshData.indices.size()) &&
           ReadByteSafe(section, 0x50) != 0 && ReadByteSafe(section, 0x59) != 0;
}

static bool UploadBoard(void* procComp, int variant, const StandeeConfig& cfg, const UeFBoxSphereBounds3d& bounds,
                        const UeFTransform3d& tf) {
    const int idx = std::clamp(variant, 0, kVariantCount - 1);
    const auto& asset = g_Variants[idx];
    const auto& meshData = asset.mesh;
    const double yawRad = (kBoardYaw + cfg.yawOffsetDeg) * kPi / 180.;
    const double cosY = std::cos(yawRad), sinY = std::sin(yawRad);
    const double targetHeight = bounds.BoxExtent.Z * 2. * cfg.heightScale * asset.heightFactor;
    const double heightRatio = targetHeight / meshData.rawHeightCm;
    // For a plane normal n, the distance after scaling is divided by |S^-T n|.
    const double thickRatio = 0.5 * cfg.thicknessCm * std::hypot(cosY/tf.ScaleX, sinY/tf.ScaleY)
                             / meshData.rawHalfThickCm;
    const double baseX = bounds.Origin.X + kBoardRight + cfg.offsetX;
    const double baseY = bounds.Origin.Y + kBoardForward + cfg.offsetY;
    const double low = bounds.Origin.Z - bounds.BoxExtent.Z;
    // The knight pivot is on the floor but its padded local bounds extend below it.
    const double baseZ = (std::abs(low) < 3. ? 0. : low) + cfg.offsetZ;
    LogMsg("Board [%d %s] local base=[%.1f,%.1f,%.1f] yaw=%.1f+%.1f world height=%.1fcm thickness=%.1fcm",
           idx + 1, asset.label, baseX, baseY, baseZ, kBoardYaw, cfg.yawOffsetDeg,
           targetHeight*std::abs(tf.ScaleZ), cfg.thicknessCm);
    const size_t nv = meshData.verts.size();
    const uint32_t contourN = meshData.contourN;
    std::vector<UeFVector3d>        verts(nv);
    std::vector<UeFVector3d>        norms(nv);
    std::vector<UeFVector2d>        uv0(nv);
    std::vector<UeFLinearColor>     colors(nv, UeFLinearColor{ 1.0f, 1.0f, 1.0f, 1.0f });
    std::vector<UeFProcMeshTangent> tangents(nv);

    for (size_t i = 0; i < nv; ++i) {
        const auto& sv = meshData.verts[i];
        const double lx = static_cast<double>(sv.x) * thickRatio;
        const double ly = static_cast<double>(sv.y) * heightRatio;
        const double lz = static_cast<double>(sv.z) * heightRatio;

        verts[i].X = baseX + (lx * cosY - ly * sinY);
        verts[i].Y = baseY + (lx * sinY + ly * cosY);
        verts[i].Z = baseZ + lz;

        const double nx = static_cast<double>(sv.nx);
        const double ny = static_cast<double>(sv.ny);
        const double nz = static_cast<double>(sv.nz);
        norms[i].X = nx * cosY - ny * sinY;
        norms[i].Y = nx * sinY + ny * cosY;
        norms[i].Z = nz;

        // Strictly perpendicular tangent basis (avoids degenerate cross(N,T)=0 when empty!)
        double tx = 1.0, ty = 0.0, tz = 0.0;
        if (i < contourN) {
            tx = 0.0; ty = -1.0; tz = 0.0; // front (+X): tangent along +U (-Y)
        } else if (i < static_cast<size_t>(contourN) * 2) {
            tx = 0.0; ty = -1.0; tz = 0.0; // same UV direction as front
        } else {
            tx = 1.0; ty = 0.0; tz = 0.0;  // 2cm side rim (0, ny, nz): tangent along +X
        }
        tangents[i].X = tx * cosY - ty * sinY;
        tangents[i].Y = tx * sinY + ty * cosY;
        tangents[i].Z = tz;
        tangents[i].bFlipTangentY = i >= contourN && i < size_t(contourN)*2;
        std::memset(tangents[i].Pad, 0, sizeof(tangents[i].Pad));

        // If DoubleSidedPrint is enabled, mirror printed front UVs onto the back face (indices contourN .. 2*contourN-1)
        // while keeping the 2.0 cm side rim (2*contourN .. 6*contourN-1) pure KT-board white!
        if (cfg.doubleSidedPrint && i >= contourN && i < static_cast<size_t>(contourN) * 2) {
            const auto& fv = meshData.verts[i - contourN];
            uv0[i].X = static_cast<double>(fv.u);
            uv0[i].Y = static_cast<double>(fv.v);
        } else {
            uv0[i].X = static_cast<double>(sv.u);
            uv0[i].Y = static_cast<double>(sv.v);
        }
    }

    UeTArray<UeFVector3d>        arrVerts{ verts.data(),    static_cast<int32_t>(verts.size()),    static_cast<int32_t>(verts.size()) };
    UeTArray<int32_t>            arrTris { const_cast<int32_t*>(meshData.indices.data()), static_cast<int32_t>(meshData.indices.size()), static_cast<int32_t>(meshData.indices.size()) };
    UeTArray<UeFVector3d>        arrNorms{ norms.data(),    static_cast<int32_t>(norms.size()),    static_cast<int32_t>(norms.size()) };
    UeTArray<UeFVector2d>        arrUv0  { uv0.data(),      static_cast<int32_t>(uv0.size()),      static_cast<int32_t>(uv0.size()) };
    UeTArray<UeFLinearColor>     arrCols { colors.data(),   static_cast<int32_t>(colors.size()),   static_cast<int32_t>(colors.size()) };
    UeTArray<UeFProcMeshTangent> arrTans { tangents.data(), static_cast<int32_t>(tangents.size()), static_cast<int32_t>(tangents.size()) };

    if (!CreateMeshSectionSafe(procComp, &arrVerts, &arrTris, &arrNorms, &arrUv0, &arrCols, &arrTans)) {
        LogMsg("ERROR: CreateMeshSection_LinearColor failed.");
        return false;
    }

    return SectionValid(procComp, idx);
}

// Component IDs change when UE recycles an address during a map transition.
struct PrimitiveRef {
    void* ptr = nullptr;
    void* owner = nullptr;
    void* world = nullptr;
    uint32_t id = 0;

    PrimitiveRef() = default;
    explicit PrimitiveRef(void* c) : ptr(c),
        owner(ReadPtrSafe(c, UeOffsets::ActorComp_OwnerPrivate)),
        world(ReadPtrSafe(c, UeOffsets::ActorComp_World)),
        id(ReadU32Safe(c, UeOffsets::PrimComp_ComponentId)) {}

    bool alive() const {
        return ptr && IsLiveInstance(ptr) && id == ReadU32Safe(ptr, UeOffsets::PrimComp_ComponentId) &&
               owner && owner == ReadPtrSafe(ptr, UeOffsets::ActorComp_OwnerPrivate) && IsLiveInstance(owner) &&
               world && world == ReadPtrSafe(ptr, UeOffsets::ActorComp_World) && IsLiveInstance(world);
    }
};

struct SearchEpoch {
    void*     searchSub = nullptr;
    void*     mainGameSub = nullptr;
    ULONGLONG nextLookup = 0;
    bool      initialized = false;
    bool      inSearchPhase = false;
    int32_t   searchCount = 0;
    int32_t   roundIndex = -1;
};

struct Replacement {
    PrimitiveRef knight, board;
    void* mesh = nullptr;
    UeFBoxSphereBounds3d bounds{};
    Print print;
    StandeeConfig config;
    SearchEpoch epoch;
    ULONGLONG nextTry = 0;
    ULONGLONG nextReport = 0;
    float initialTime = -1000.f;
    int variant = 0;
    bool committed = false;
    bool failed = false;
};

struct Sword {
    PrimitiveRef ref;
    void* mesh = nullptr;
    bool changed = false;
};

static std::unordered_map<void*, Replacement> g_Knights;
static std::unordered_map<void*, Sword> g_Swords;

static bool ToggleHidden(const PrimitiveRef& ref, bool hide) {
    if (!ref.alive()) return false;
    if (IsHidden(ref.ptr) == hide) return true;
    return SetHiddenNoPropagateSafe(ref.ptr, hide) && IsHidden(ref.ptr) == hide;
}

static void RestoreKnight(Replacement& state) {
    if (state.committed) {
        if (state.knight.alive() && !ToggleHidden(state.knight, false)) {
            LogMsg("WARN: Unable to restore original component.");
            return;
        }
        state.committed = false;
        LogMsg("RESTORED: Original mesh visibility.");
    }
}

static void RejectBoard(Replacement& state, const char* stage) {
    RestoreKnight(state);
    if (state.board.alive()) SetVisibilityNoPropagateSafe(state.board.ptr, false);
    state.failed = true;
    LogMsg("REJECTED: %s. Leaving original visible, no duplicate components.", stage);
}

static void PrepareBoard(Replacement& state, ULONGLONG now) {
    auto& k = state.knight;
    state.nextTry = now + 2000;
    if (!IsRegisteredForRendering(k.ptr) || !IsVisibleFlagSet(k.ptr) || IsHidden(k.ptr)) return;
    UeFTransform3d tf{};
    UeFBoxSphereBounds3d box{};
    if (!ReadTransformSafe(k.ptr, &tf) || !ValidTransform(tf) ||
        !GetStaticMeshBoundsSafe(state.mesh, &box) || !(box.BoxExtent.Z > 10 && box.BoxExtent.Z < 500) ||
        !std::isfinite(box.Origin.X) || !std::isfinite(box.Origin.Y) || !std::isfinite(box.Origin.Z)) return;

    void* procClass = reinterpret_cast<FnStaticClass>(g_Addr.ProceduralMeshComp_StaticClass)(false);
    if (!procClass) return;
    void* unlit = state.config.preferUnlit ? FindPrintMaterial(GetGUObjectCountSeh()) : nullptr;
    void* parent = unlit ? unlit : GetPrimCompMaterialSafe(k.ptr, 0);
    if (!IsLiveInstance(parent)) return;
    state.bounds = box;
    state.variant = PickVariant(state.config.fixedVariant, -1);
    LogMsg("Preparing id=%u world pos=[%.1f,%.1f,%.1f] variant=%d (%s) fixed yaw material=%s",
           k.id, tf.TransX, tf.TransY, tf.TransZ, state.variant + 1, g_Variants[state.variant].label,
           unlit ? "unlit Texture" : "lit Base Texture");
    state.print = {};
    state.print.unlit = unlit != nullptr;
    state.print.variant = state.variant;
    state.print.texture = ImportPngTextureSafe(PrintFor(state.print, state.variant, Cue::Idle));
    if (!IsLiveInstance(state.print.texture)) {
        LogMsg("WARN: Print import not ready, preserving original.");
        return;
    }

    const bool manual = ReadPtrSafe(k.owner, UeOffsets::Actor_RootComponent) != k.ptr;
    void* proc = AddProcMeshComponentSafe(k.owner, procClass, manual);
    if (!proc) {
        LogMsg("WARN: Component creation deferred, preserving original.");
        return;
    }
    // FinishAddComponent registers a fully populated section instead of an empty proxy.
    // Never change any original visibility during creation or in the same pump tick.
    if (!IsLiveInstance(proc) || !IsObjectOfClassSeh(proc, procClass) ||
        ReadPtrSafe(proc, UeOffsets::ActorComp_OwnerPrivate) != k.owner ||
        !UploadBoard(proc, state.variant, state.config, box, tf) ||
        !BindPrint(proc, parent, unlit != nullptr, state.variant, state.config, state.print)) {
        if (IsLiveInstance(proc)) SetVisibilityNoPropagateSafe(proc, false);
        RejectBoard(state, "preparing geometry or print");
        return;
    }
    state.initialTime = RenderTime(proc, UeOffsets::PrimComp_LastRenderOnScreen);
    bool registered = FinishComponentSafe(k.owner, proc, manual);
    state.board = PrimitiveRef(proc);
    if (!registered || !state.board.alive() || state.board.world != k.world ||
        (manual && !AttachToCompSafe(proc, k.ptr)) ||
        !SetHiddenNoPropagateSafe(proc, false) || !SetVisibilityNoPropagateSafe(proc, true)) {
        RejectBoard(state, "registering or attaching component");
        return;
    }
    state.nextReport = now + 2500;
    const auto& meshData = g_Variants[state.variant].mesh;
    LogMsg("PENDING: id=%u variant=%d (%s) section=%zu/%zu initialScreen=%.3f. Waiting for on-screen rendering.",
           state.board.id, state.variant + 1, g_Variants[state.variant].label,
           meshData.verts.size(), meshData.indices.size(), state.initialTime);
}

static bool AlignedToKnight(void* knight, void* board) {
    UeFTransform3d a{}, b{};
    if (!ReadTransformSafe(knight, &a) || !ReadTransformSafe(board, &b) ||
        !ValidTransform(a) || !ValidTransform(b)) return false;
    double rot = a.RotX*b.RotX + a.RotY*b.RotY + a.RotZ*b.RotZ + a.RotW*b.RotW;
    return std::abs(a.TransX-b.TransX) < .5 && std::abs(a.TransY-b.TransY) < .5 &&
           std::abs(a.TransZ-b.TransZ) < .5 && std::abs(rot) > .999 &&
           std::abs(a.ScaleX-b.ScaleX) < .001 && std::abs(a.ScaleY-b.ScaleY) < .001 &&
           std::abs(a.ScaleZ-b.ScaleZ) < .001;
}

static bool HasRendered(float atCreation, float current) {
    return std::isfinite(current) && current >= 0 && current > atCreation;
}

// BP_InteractObjectReward_C_9 references the placed knight as OutlineActor.
// Only observe the existing overlay. The game's Box, soul assignment, input,
// and the original collision remain untouched, including when our mesh is up.
static Cue MaterialCue(void* overlay) {
    if (!overlay) return Cue::Idle;
    // FocusMID can have an anonymous name. Resolve only the original game's
    // overlay families, following the parent of a real dynamic instance.
    // Cache FNames, not UObjects, so unloading the lobby cannot stale them.
    static const uint64_t dynamicClass = MakeFNameSafe(L"MaterialInstanceDynamic");
    static const uint64_t hints[] = {
        MakeFNameSafe(L"MI_OverlayOutline_Hint_SoulGlow_M2"),
        MakeFNameSafe(L"MI_OverlayOutline_Hint_SoulGlow_M2_Gray"),
        MakeFNameSafe(L"MI_OverlayOutline_Hint_SoulGlow_M2_Mirror"),
        MakeFNameSafe(L"BaseM_OverlayOutline_SoulGlow")
    };
    static const uint64_t focus[] = {
        MakeFNameSafe(L"MI_OverlayOutline_Focus_Glow"),
        MakeFNameSafe(L"MI_OverlayOutline_Focus_Glow_Gray"),
        MakeFNameSafe(L"MI_OverlayOutline_Focus_Glow_Mirror"),
        MakeFNameSafe(L"BaseM_OverlayOutline_FocusGlow")
    };
    for (int depth = 0; depth < 3 && IsLiveInstance(overlay); ++depth) {
        for (auto name : hints) if (NameEquals(overlay, name)) return Cue::Hint;
        for (auto name : focus) if (NameEquals(overlay, name)) return Cue::Focus;
        if (!NameEquals(ReadPtrSafe(overlay, UeOffsets::UObject_ClassPrivate), dynamicClass)) break;
        overlay = ReadPtrSafe(overlay, UeOffsets::MaterialInstance_Parent);
    }
    return Cue::Idle;
}

static Cue ComponentCue(void* mesh) {
    using namespace UeOffsets;
    Cue result = MaterialCue(ReadPtrSafe(mesh, MeshComp_OverlayMaterial));
    const int32_t count = ReadI32Safe(mesh, MeshComp_OverlaySlots + 8);
    if (count <= 0 || count > 64 || result == Cue::Focus) return result;
    void* data = ReadPtrSafe(mesh, MeshComp_OverlaySlots);
    if (data) {
        for (int i = 0; i < count && result != Cue::Focus; ++i)
            result = std::max(result, MaterialCue(ReadPtrSafe(data, i * sizeof(void*))));
    }
    return result;
}

static bool ReadSearchInPhaseSafe(void* searchSub) {
    if (!searchSub) return false;
    __try {
        uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(searchSub);
        if (!vtbl) return false;
        auto fn = *reinterpret_cast<FnIsInGamePhase const*>(vtbl + UeOffsets::SearchSub_IsInPhaseVtbl);
        if (!fn) return false;
        return fn(searchSub);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void* FindLiveSubsystemByClass(uintptr_t staticClassFnAddr, void* preferredOuter) {
    if (!staticClassFnAddr) return nullptr;
    auto fnCls = reinterpret_cast<FnStaticClass>(staticClassFnAddr);
    void* cls = fnCls(false);
    if (!cls) return nullptr;
    const int32_t count = GetGUObjectCountSeh();
    void* fallback = nullptr;
    for (int32_t i = 0; i < count; ++i) {
        void* obj = GetGUObjectAtSeh(i);
        if (!obj || !IsLiveInstance(obj) || !IsObjectOfClassSeh(obj, cls)) continue;
        if (preferredOuter && ReadPtrSafe(obj, UeOffsets::UObject_OuterPrivate) == preferredOuter) {
            return obj;
        }
        if (!fallback) fallback = obj;
    }
    return fallback;
}

static void ApplyLitCueTint(const Replacement& state, Cue cue) {
    if (state.print.unlit) return;
    const float gain = state.config.brightness *
        (cue == Cue::Focus ? 2.8f : cue == Cue::Hint ? 1.85f : 1.f);
    SetMidVectorParamSafe(state.print.mid, MakeFNameSafe(L"Base Color Tint"), gain, gain, gain, 1.f);
}

static void SyncInteractionCue(Replacement& state, ULONGLONG now) {
    auto& p = state.print;
    if (!state.config.syncInteractGlow || now < p.retryCue) return;
    // Some blueprint paths apply an overlay to every mesh on OutlineActor.
    const Cue wanted = std::max(ComponentCue(state.knight.ptr), ComponentCue(state.board.ptr));
    if (wanted == p.cue && p.variant == state.variant) return;

    void* texture = ResolvePrintTexture(p, state.variant, wanted);
    if (!IsLiveInstance(texture) || !SetMidTextureParamSafe(p.mid, p.parameter, texture) ||
        !HasTextureOverride(p.mid, p.parameter, texture)) {
        p.retryCue = now + 2000;
        LogMsg("WARN: Could not change interaction print for id=%u.", state.board.id);
        return;
    }
    ApplyLitCueTint(state, wanted);
    p.texture = texture;
    p.variant = state.variant;
    p.cue = wanted;
    LogMsg("INTERACT: id=%u variant=%d (%s) print=%s", state.board.id,
           state.variant + 1, g_Variants[state.variant].label,
           wanted == Cue::Focus ? "focus" : wanted == Cue::Hint ? "hint" : "ambient");
}

static bool SwitchBoardVariant(Replacement& state, int newVariant, const char* trigger) {
    newVariant = std::clamp(newVariant, 0, kVariantCount - 1);
    if (newVariant == state.variant) {
        LogMsg("REROLL: id=%u trigger=%s kept variant=%d (%s)",
               state.board.id, trigger, newVariant + 1, g_Variants[newVariant].label);
        return true;
    }

    UeFTransform3d tf{};
    if (!ReadTransformSafe(state.knight.ptr, &tf) || !ValidTransform(tf)) return false;

    const Cue cue = state.config.syncInteractGlow
        ? std::max(ComponentCue(state.knight.ptr), ComponentCue(state.board.ptr))
        : Cue::Idle;

    // Import & cache the new variant texture BEFORE touching geometry so a transient
    // import failure leaves the current visible standee 100% untouched.
    void* newTex = ResolvePrintTexture(state.print, newVariant, cue);
    if (!IsLiveInstance(newTex)) {
        LogMsg("WARN: Variant %d (%s) texture import failed on %s; keeping variant=%d.",
               newVariant + 1, g_Variants[newVariant].label, trigger, state.variant + 1);
        return false;
    }

    const int oldVariant = state.variant;
    if (!UploadBoard(state.board.ptr, newVariant, state.config, state.bounds, tf)) {
        LogMsg("WARN: Variant %d mesh upload failed on %s; restoring variant=%d.",
               newVariant + 1, trigger, oldVariant + 1);
        UploadBoard(state.board.ptr, oldVariant, state.config, state.bounds, tf);
        return false;
    }

    if (!SetMidTextureParamSafe(state.print.mid, state.print.parameter, newTex) ||
        !HasTextureOverride(state.print.mid, state.print.parameter, newTex)) {
        LogMsg("WARN: Variant %d texture bind failed on %s; restoring variant=%d.",
               newVariant + 1, trigger, oldVariant + 1);
        UploadBoard(state.board.ptr, oldVariant, state.config, state.bounds, tf);
        return false;
    }

    ApplyLitCueTint(state, cue);
    state.variant = newVariant;
    state.print.variant = newVariant;
    state.print.texture = newTex;
    state.print.cue = cue;
    LogMsg("SWITCH: id=%u trigger=%s variant %d (%s) -> %d (%s) cue=%s",
           state.board.id, trigger,
           oldVariant + 1, g_Variants[oldVariant].label,
           newVariant + 1, g_Variants[newVariant].label,
           cue == Cue::Focus ? "focus" : cue == Cue::Hint ? "hint" : "ambient");
    return true;
}

static void CheckRoundEndReroll(Replacement& state, ULONGLONG now) {
    if (state.config.fixedVariant >= 1 && state.config.fixedVariant <= kVariantCount) return;
    if (!g_Addr.SearchModeSub_StaticClass) return;

    auto& ep = state.epoch;
    auto fnSearchCls = reinterpret_cast<FnStaticClass>(g_Addr.SearchModeSub_StaticClass);
    void* searchCls = fnSearchCls(false);
    if (ep.searchSub && (!IsLiveInstance(ep.searchSub) || !IsObjectOfClassSeh(ep.searchSub, searchCls))) {
        ep.searchSub = nullptr;
        ep.initialized = false;
    }
    if (ep.mainGameSub && g_Addr.MainGameSub_StaticClass) {
        auto fnMainCls = reinterpret_cast<FnStaticClass>(g_Addr.MainGameSub_StaticClass);
        void* mainCls = fnMainCls(false);
        if (!IsLiveInstance(ep.mainGameSub) || !IsObjectOfClassSeh(ep.mainGameSub, mainCls)) {
            ep.mainGameSub = nullptr;
        }
    }
    if (!ep.searchSub && now >= ep.nextLookup) {
        ep.searchSub = FindLiveSubsystemByClass(g_Addr.SearchModeSub_StaticClass, state.knight.world);
        if (!ep.mainGameSub && g_Addr.MainGameSub_StaticClass) {
            ep.mainGameSub = FindLiveSubsystemByClass(g_Addr.MainGameSub_StaticClass, state.knight.world);
        }
        ep.nextLookup = now + (ep.searchSub ? 5000 : 1500);
    }
    if (!ep.searchSub) return;

    const bool nowInSearch = ReadSearchInPhaseSafe(ep.searchSub);
    const int32_t nowCount = ReadI32Safe(ep.searchSub, UeOffsets::SearchSub_CanSearchCount);
    const int32_t nowRound = ep.mainGameSub ? ReadI32Safe(ep.mainGameSub, UeOffsets::MainGameSub_RoundIndex) : -1;

    if (!ep.initialized) {
        ep.initialized = true;
        ep.inSearchPhase = nowInSearch;
        ep.searchCount = nowCount;
        ep.roundIndex = nowRound;
        return;
    }

    const char* trigger = nullptr;
    if (!ep.inSearchPhase && nowInSearch) {
        trigger = "SearchModeEnter";
    } else if (nowInSearch && nowCount > ep.searchCount && nowCount > 0) {
        trigger = "SearchCountRefill";
    } else if (nowInSearch && nowRound >= 0 && ep.roundIndex >= 0 && nowRound != ep.roundIndex) {
        trigger = "RoundIndexChanged";
    }

    ep.inSearchPhase = nowInSearch;
    ep.searchCount = nowCount;
    ep.roundIndex = nowRound;

    if (trigger) {
        const int picked = PickVariant(state.config.fixedVariant, state.variant);
        SwitchBoardVariant(state, picked, trigger);
    }
}

static void CheckBoard(Replacement& state, ULONGLONG now) {
    if (state.failed) {
        RestoreKnight(state);
        return;
    }
    if (!state.board.ptr) {
        if (now >= state.nextTry) PrepareBoard(state, now);
        return;
    }
    if (!state.board.alive()) {
        RestoreKnight(state);
        state.board = {};
        state.print = {};
        state.epoch = {};
        state.nextTry = now + 1000;
        LogMsg("Board left the world, will retry if the original survives.");
        return;
    }

    void* proc = state.board.ptr;
    const bool proxy = IsRegisteredForRendering(proc);
    const bool visible = IsVisibleFlagSet(proc) && !IsHidden(proc);
    const bool mesh = SectionValid(proc, state.variant);
    const bool material = IsLiveInstance(state.print.mid) && IsLiveInstance(state.print.texture) &&
                          GetPrimCompMaterialSafe(proc, 0) == state.print.mid &&
                          HasTextureOverride(state.print.mid, state.print.parameter, state.print.texture);
    const bool aligned = AlignedToKnight(state.knight.ptr, proc);
    const float screen = RenderTime(proc, UeOffsets::PrimComp_LastRenderOnScreen);
    const bool healthy = visible && proxy && mesh && material && aligned;
    if (!healthy && state.committed) {
        RestoreKnight(state);
        state.initialTime = screen;
        state.nextReport = now;
    }
    // Looking away after a successful draw must not bring the armor back.
    if (state.committed) {
        ToggleHidden(state.knight, true);
        CheckRoundEndReroll(state, now);
        SyncInteractionCue(state, now);
        return;
    }
    if (healthy && HasRendered(state.initialTime, screen) && !IsHidden(state.knight.ptr) &&
        ToggleHidden(state.knight, true)) {
        state.committed = true;
        CheckRoundEndReroll(state, now); // capture baseline SearchMode epoch without double-rolling
        SyncInteractionCue(state, now);
        LogMsg("ACTIVE: id=%u variant=%d (%s) screen=%.3f proxy=1 aligned=1 mesh=1 print=1, original hidden.",
               state.board.id, state.variant + 1, g_Variants[state.variant].label, screen);
    } else if (now >= state.nextReport) {
        LogMsg("WAIT: reg=0x%02X proxy=%d visible=%d aligned=%d mesh=%d print=%d last=%.3f screen=%.3f knightScreen=%.3f",
               ReadByteSafe(proc, UeOffsets::ActorComp_Status), int(proxy), int(visible), int(aligned),
               int(mesh), int(material), RenderTime(proc, UeOffsets::PrimComp_LastRenderTime), screen,
               RenderTime(state.knight.ptr, UeOffsets::PrimComp_LastRenderOnScreen));
        state.nextReport = now + 15000;
    }
}

static bool LiveTarget(const PrimitiveRef& c, void* mesh) {
    return c.alive() && mesh && ReadPtrSafe(c.ptr, UeOffsets::StaticMeshComp_StaticMesh) == mesh &&
           IsLiveInstance(mesh);
}

// The paired prop and knight are in different streamed sublevels. Match
// their world transforms (47 cm apart horizontally in the lobby), never a
// different stand's prop or another world's copy of the same mesh.
static bool NearbyAccessory(void* knight, void* accessory) {
    UeFTransform3d a{}, b{};
    return ReadTransformSafe(knight, &a) && ReadTransformSafe(accessory, &b) &&
           ValidTransform(a) && ValidTransform(b) &&
           std::hypot(a.TransX - b.TransX, a.TransY - b.TransY) <= 110. &&
           std::abs(a.TransZ - b.TransZ) <= 250.;
}

static void SyncSwords() {
    for (auto it = g_Swords.begin(); it != g_Swords.end();) {
        auto& s = it->second;
        if (!LiveTarget(s.ref, s.mesh)) {
            if (s.changed && s.ref.alive()) ToggleHidden(s.ref, false);
            it = g_Swords.erase(it);
            continue;
        }
        bool hide = false;
        for (const auto& item : g_Knights) {
            const auto& k = item.second;
            if (k.committed && k.config.hideSword && k.knight.world == s.ref.world &&
                NearbyAccessory(k.knight.ptr, s.ref.ptr)) {
                hide = true;
                break;
            }
        }
        // Only restore a flag that we actually changed.
        if (hide && !IsHidden(s.ref.ptr) && ToggleHidden(s.ref, true)) {
            if (!s.changed) LogMsg("Hid matching accessory id=%u after activation.", s.ref.id);
            s.changed = true;
        } else if (!hide && s.changed && ToggleHidden(s.ref, false)) {
            s.changed = false;
        }
        ++it;
    }
}

static void DiscoverTargets(ULONGLONG now) {
    void* smClass = reinterpret_cast<FnStaticClass>(g_Addr.StaticMeshComp_StaticClass)(false);
    const int32_t count = GetGUObjectCountSeh();
    if (!smClass || count <= 0) return;
    const uint64_t knightName = MakeFNameSafe(L"SM_GothicKnight01");
    const uint64_t swordName = MakeFNameSafe(L"SM_GothicKnight_Sword01");
    for (int32_t i = 0; i < count; ++i) {
        void* obj = GetGUObjectAtSeh(i);
        if (!obj || !IsObjectOfClassSeh(obj, smClass) ||
            !(ReadByteSafe(obj, UeOffsets::ActorComp_Status) & 1)) continue;
        void* mesh = ReadPtrSafe(obj, UeOffsets::StaticMeshComp_StaticMesh);
        bool isKnight = mesh && NameEquals(mesh, knightName);
        if (!mesh || (!isKnight && !NameEquals(mesh, swordName))) continue;
        PrimitiveRef ref(obj);
        if (!LiveTarget(ref, mesh)) continue;
        if (!isKnight) {
            g_Swords.try_emplace(obj, Sword{ref, mesh});
        } else if (g_Knights.find(obj) == g_Knights.end()) {
            Replacement entry{};
            entry.knight = ref;
            entry.mesh = mesh;
            entry.nextTry = now + 1000;
            {
                std::lock_guard<std::mutex> lock(g_CfgMutex);
                LoadConfigFromIni(g_Cfg, g_IniPath);
                entry.config = g_Cfg;
            }
            g_Knights.emplace(obj, entry);
            LogMsg("FOUND: Knight id=%u, waiting for level registration.", ref.id);
        }
    }
}

static void SyncArmorStandOnGameThread() {
    if (t_InStandeeSync) return;
    struct Scope {
        Scope() { t_InStandeeSync = true; }
        ~Scope() { t_InStandeeSync = false; }
    } guard;
    const auto now = GetTickCount64();
    static ULONGLONG nextScan = 0;
    bool pending = false, watchLive = false;
    for (auto it = g_Knights.begin(); it != g_Knights.end();) {
        auto& state = it->second;
        if (!LiveTarget(state.knight, state.mesh)) {
            RestoreKnight(state);
            if (state.board.alive()) SetVisibilityNoPropagateSafe(state.board.ptr, false);
            it = g_Knights.erase(it);
            nextScan = 0;
            continue;
        }
        CheckBoard(state, now);
        pending |= !state.committed && !state.failed;
        watchLive |= state.committed && (state.config.syncInteractGlow || state.config.fixedVariant == 0);
        ++it;
    }
    if (now >= nextScan) {
        DiscoverTargets(now);
        nextScan = now + (g_Knights.empty() ? 700 : g_Swords.empty() ? 3000 : 15000);
    }
    SyncSwords();
    g_PollMs.store(g_Knights.empty() ? 350 : watchLive ? 100 : pending ? 160 : 1000);
}

// ============================================================================
// 7. Lightweight GameThread Window Message Pump Watchdog (Zero Code Patching!)
// ============================================================================
static std::atomic<HWND> g_GameHwnd{nullptr};
static std::atomic<WNDPROC> g_OrigWndProc{nullptr};
static std::atomic<bool> g_WatchdogRun{ false };
static std::thread       g_WatchdogThread;

static LRESULT CALLBACK Hook_WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_STANDEE_SYNC) {
        if (g_WatchdogRun.load() && hwnd == g_GameHwnd.load()) {
            try {
                SyncArmorStandOnGameThread();
            } catch (...) {
                LogMsg("ERROR: Standee synchronization failed.");
            }
        }
        g_MessagePending.store(false);
        return 0;
    }
    if (auto previous = g_OrigWndProc.load()) {
        return CallWindowProcW(previous, hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

struct EnumWndCtx {
    DWORD pid = 0;
    HWND  found = nullptr;
};

static BOOL CALLBACK EnumGameWindowProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumWndCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, 64);
    if (std::wcsstr(cls, L"UnrealWindow") != nullptr) {
        ctx->found = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND FindGameMainWindow() {
    EnumWndCtx ctx{ GetCurrentProcessId(), nullptr };
    EnumWindows(EnumGameWindowProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

static void WatchdogThreadProc() {
    while (g_WatchdogRun.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(g_PollMs.load()));
        if (!g_WatchdogRun.load()) break;
        HWND hw = g_GameHwnd.load();
        if (!hw || !IsWindow(hw)) {
            hw = FindGameMainWindow();
            if (!hw) continue;
            auto previous = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hw, GWLP_WNDPROC));
            if (!previous || previous == Hook_WndProc) continue;
            g_OrigWndProc.store(previous);
            auto saved = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrW(hw, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Hook_WndProc)));
            if (!saved) continue;
            g_OrigWndProc.store(saved);
            g_GameHwnd.store(hw);
            g_MessagePending.store(false);
            LogMsg("Attached to UnrealWindow for game-thread sync.");
        }
        if (!g_MessagePending.exchange(true) && !PostMessageW(hw, WM_STANDEE_SYNC, 0, 0)) {
            g_MessagePending.store(false);
        }
    }
}

// ============================================================================
// 8. Initialization & DLL Entry Point
// ============================================================================
static bool IsTargetGameProcess() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring name(exePath);
    size_t pos = name.find_last_of(L"\\/");
    if (pos != std::wstring::npos) name = name.substr(pos + 1);
    return _wcsicmp(name.c_str(), L"PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe") == 0;
}

static DWORD WINAPI InitThreadProc(LPVOID) {
    if (!IsTargetGameProcess()) return 0;

    g_ModDir  = GetModuleDirectory(g_SelfModule);
    g_IniPath = g_ModDir + L"\\standee.ini";
    {
        std::lock_guard<std::mutex> lk(g_CfgMutex);
        LoadConfigFromIni(g_Cfg, g_IniPath);
    }

    LogMsg("=== standee.asi v1.3.0 Starting (3-Variant Random Standee) ===");

    if (!LoadEmbeddedAssets()) {
        LogMsg("ERROR: Failed to load embedded standee texture/mesh resources!");
        return 0;
    }
    PrepareLighting(g_Cfg);
    for (int i = 0; i < kVariantCount; ++i) {
        LogMsg("Loaded embedded 3D standee [%d %s]: %zu verts, %zu tris, tex=%zu B, scale=%.2f",
               i + 1, g_Variants[i].label,
               g_Variants[i].mesh.verts.size(), g_Variants[i].mesh.indices.size() / 3,
               g_Variants[i].texPng.size, g_Variants[i].heightFactor);
    }

    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!ResolveAllGameAddrs(base, g_Addr)) {
        LogMsg("ERROR: Symbol resolution incomplete; aborting cleanly to keep game safe.");
        return 0;
    }

    g_WatchdogRun.store(true);
    g_WatchdogThread = std::thread(WatchdogThreadProc);

    LogMsg("=== standee.asi v1.3.0 Ready (Variant=%d) ===", g_Cfg.fixedVariant);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_SelfModule = hModule;
        DisableThreadLibraryCalls(hModule);
        HANDLE hThread = CreateThread(nullptr, 0, InitThreadProc, nullptr, 0, nullptr);
        if (hThread) CloseHandle(hThread);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_WatchdogRun.store(false);
        HWND hw = g_GameHwnd.load();
        auto previous = g_OrigWndProc.load();
        if (hw && previous && IsWindow(hw) &&
            GetWindowLongPtrW(hw, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(Hook_WndProc)) {
            SetWindowLongPtrW(hw, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(previous));
        }
        if (g_WatchdogThread.joinable()) {
            g_WatchdogThread.detach();
        }
        if (g_LogFile) {
            std::fclose(g_LogFile);
            g_LogFile = nullptr;
        }
    }
    return TRUE;
}
