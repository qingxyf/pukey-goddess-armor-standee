// Offline only. No game process, engine code or plugin entry point is run.
#include "../src/standee_main.cpp"
#include <fstream>
#include <iterator>
#include <array>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); std::exit(1); } } while (0)
template<class T> static void put(void* p, size_t offset, T value) {
    std::memcpy(static_cast<uint8_t*>(p) + offset, &value, sizeof(value));
}

static std::vector<uint8_t> readFile(const wchar_t* path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    CHECK(f && f.tellg() > 0);
    std::vector<uint8_t> data(static_cast<size_t>(f.tellg()));
    CHECK(f.seekg(0).read(reinterpret_cast<char*>(data.data()), data.size()));
    return data;
}

static void checkGame(const wchar_t* path) {
    auto bytes = readFile(path);
    CHECK(bytes.size() > sizeof(IMAGE_DOS_HEADER));
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(bytes.data());
    CHECK(dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0);
    CHECK(size_t(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) < bytes.size());
    auto pe = reinterpret_cast<IMAGE_NT_HEADERS64*>(bytes.data()+dos->e_lfanew);
    CHECK(pe->Signature == IMAGE_NT_SIGNATURE && pe->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64);
    auto& header = pe->OptionalHeader;
    CHECK(header.SizeOfImage < 512u*1024u*1024u);
    std::vector<uint8_t> image(header.SizeOfImage);
    auto base = reinterpret_cast<uintptr_t>(image.data());
    CHECK(header.SizeOfHeaders <= bytes.size() && header.SizeOfHeaders <= image.size());
    std::memcpy(image.data(), bytes.data(), header.SizeOfHeaders);
    auto sections = IMAGE_FIRST_SECTION(pe);
    CHECK(reinterpret_cast<uint8_t*>(sections + pe->FileHeader.NumberOfSections) <= bytes.data()+header.SizeOfHeaders);
    for (int i = 0; i < pe->FileHeader.NumberOfSections; ++i) {
        auto& s = sections[i];
        if (std::memcmp(s.Name, ".text", 5) && std::memcmp(s.Name, ".rdata", 6)) continue;
        CHECK(size_t(s.PointerToRawData) + s.SizeOfRawData <= bytes.size());
        CHECK(size_t(s.VirtualAddress) + std::max(s.SizeOfRawData,s.Misc.VirtualSize) <= image.size());
        auto dest = image.data()+s.VirtualAddress;
        std::memcpy(dest, bytes.data()+s.PointerToRawData, s.SizeOfRawData);
        if (!std::memcmp(s.Name, ".rdata", 6)) {
            for (size_t j=0; j+8<=s.SizeOfRawData; j+=8) {
                uint64_t va;
                std::memcpy(&va, dest+j, 8);
                if (va >= header.ImageBase && va-header.ImageBase < image.size())
                    put(dest, j, base+(va-header.ImageBase));
            }
        }
    }
    ResolvedAddrs out{};
    CHECK(ResolveAllGameAddrs(base, out));
    CHECK(out.GUObjectArray_NumElements == out.GUObjectArray_Objects + 8);
    // Support both 2026-12-11 and 2026-12-17 game builds dynamically, and verify subsystem classes!
    CHECK(out.FinishAddComponent == base + 0x2437490 || out.FinishAddComponent == base + 0x2437550);
    CHECK(out.CreateMeshSection_LC == base + 0x60cb5a0 || out.CreateMeshSection_LC == base + 0x60cb670);
    CHECK(out.StaticMeshComp_StaticClass == base + 0x27285e0 || out.StaticMeshComp_StaticClass == base + 0x27286a0);
    CHECK(out.ProceduralMeshComp_StaticClass == base + 0x60c68c0 || out.ProceduralMeshComp_StaticClass == base + 0x60c6990);
    CHECK(out.SearchModeSub_StaticClass != 0 && out.MainGameSub_StaticClass != 0);

    PeSectionSpan rdata{};
    CHECK(GetPeSectionSpan(base,".rdata",rdata));
    auto hasField=[&](const char* key, uint8_t type, uintptr_t offset) {
        const auto* start=rdata.ptr;
        auto end=start+rdata.size;
        const size_t len=std::strlen(key)+1;
        for (auto q=start; q+0x38<=end; q+=8) {
            if (q[0x18]!=type || q[0x30]!=1) continue;
            uint16_t off; std::memcpy(&off,q+0x32,2);
            if (off!=offset) continue;
            uintptr_t label; std::memcpy(&label,q,8);
            if (label>=uintptr_t(start) && label<=uintptr_t(end)-len &&
                !std::memcmp(reinterpret_cast<const void*>(label),key,len)) return true;
        }
        return false;
    };
    CHECK(hasField("OverlayMaterial",0x52,UeOffsets::MeshComp_OverlayMaterial));
    CHECK(hasField("MaterialSlotsOverlayMaterial",0x16,UeOffsets::MeshComp_OverlaySlots));
    CHECK(hasField("Parent",0x52,UeOffsets::MaterialInstance_Parent));
    CHECK(hasField("TextureParameterValues",0x16,UeOffsets::MID_TextureParameters));
    CHECK(hasField("CurrentCanSearchCount",0x03,UeOffsets::SearchSub_CanSearchCount));
    std::puts("PASS offline resolver, deferred finish, SearchMode/MainGame subsystems, overlay & MID fields");
}

static void checkResources() {
    g_SelfModule = LoadLibraryExW(L"release\\standee.asi", nullptr, LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE);
    CHECK(g_SelfModule && LoadEmbeddedAssets());
    struct ResCheck { int id; const wchar_t* path; };
    const ResCheck items[] = {
        { IDR_STANDEE_TEX,    L"assets\\standee_print.png"   },
        { IDR_FLAT_NORMAL,    L"assets\\flat_normal.png"     },
        { IDR_STANDEE_MESH,   L"assets\\standee_mesh.bin"    },
        { IDR_STANDEE_TEX_1,  L"assets\\standee_print_1.png" },
        { IDR_STANDEE_MESH_1, L"assets\\standee_mesh_1.bin"  },
        { IDR_STANDEE_TEX_2,  L"assets\\standee_print_2.png" },
        { IDR_STANDEE_MESH_2, L"assets\\standee_mesh_2.bin"  },
    };
    for (const auto& item : items) {
        auto src = readFile(item.path);
        EmbeddedBlob blob{};
        CHECK(LoadEmbeddedResource(item.id, blob) && blob.size == src.size());
        CHECK(!std::memcmp(src.data(), blob.data, blob.size));
    }
    std::printf("PASS embedded RCDATA x7: v0=%zu/%zu, v1=%zu/%zu, v2=%zu/%zu\n",
                g_Variants[0].mesh.verts.size(), g_Variants[0].mesh.indices.size(),
                g_Variants[1].mesh.verts.size(), g_Variants[1].mesh.indices.size(),
                g_Variants[2].mesh.verts.size(), g_Variants[2].mesh.indices.size());
}

static void checkLighting() {
    StandeeConfig cfg{};
    PrepareLighting(cfg);
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    {
        using namespace PrintLighting;
        ComPtr<IWICImagingFactory> factory;
        CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))));
        for (int v = 0; v < kVariantCount; ++v) {
            CHECK(!g_Variants[v].lighting.ambient.empty() && !g_Variants[v].lighting.hint.empty());
            Print p{};
            Pixels original, dim, hint;
            CHECK(Decode(factory.Get(), PrintFor(p, v, Cue::Focus), original));
            CHECK(Decode(factory.Get(), PrintFor(p, v, Cue::Idle), dim));
            CHECK(Decode(factory.Get(), PrintFor(p, v, Cue::Hint), hint));
            CHECK(original.width >= 1024 && original.height >= 1280 &&
                  original.bgr.size() == dim.bgr.size() && original.bgr.size() == hint.bgr.size());
            size_t rim = 0, ink = 0;
            for (size_t i = 0; i < original.bgr.size(); i += 3) {
                const auto* pixel = original.bgr.data() + i;
                for (int j = 0; j < 3; ++j) CHECK(dim.bgr[i + j] == uint8_t(pixel[j] * .62f + .5f));
                if (std::min({pixel[0], pixel[1], pixel[2]}) >= 235) {
                    ++rim;
                    CHECK(hint.bgr[i] == 255 && hint.bgr[i + 1] == 219 && hint.bgr[i + 2] == 114);
                } else if (pixel[0] < 180 && pixel[2] > 220) {
                    ++ink;
                    CHECK(dim.bgr[i + 2] < hint.bgr[i + 2] && hint.bgr[i + 2] < pixel[2]);
                }
            }
            CHECK(ink > 100000 && rim > 1000);
            p.unlit = false;
            CHECK(PrintFor(p, v, Cue::Idle).data == g_Variants[v].texPng.data);
            std::printf("PASS print lighting [%d %s]: %zu ink and %zu paper pixels, 62%% ambient, blue hint, original focus\n",
                        v + 1, g_Variants[v].label, ink, rim);
        }
    }
    CoUninitialize();
}

namespace mock {
using namespace UeOffsets;
struct alignas(16) Object { uint8_t bytes[0x700]{}; };
static Object world,level,owner,swordOwner,knight,sword,proc,armor,accessory,mid,smClass,procClass,mat,matCls,unlit;
static Object propLevel, hint, focus, dynamicFocus, unrelated, otherWorld;
static Object dynamicClass, mirror, gray;
static Object searchSub, mainGameSub, searchSubClass, mainGameSubClass;
static Object texStore[kVariantCount][3];
static Object flatNormTex;
static uint8_t section[0x60], overrides[0x28 * 24];
static int imports = 0, textureChanges = 0, meshUploads = 0;
static bool failImport = false;
static bool mockInSearchPhase = true;
static int mockNextVariant = 0;
static uintptr_t materialVtbl[64], primVtbl[256], searchVtbl[128];
static uintptr_t items[3 * 96], *chunk = items, **chunks = &chunk;
static int32_t total = 0;
static bool canCreate = false, built = false, finished = false, bothSides = true;
static int attempts = 0;
static int expectedVariant = 0;

static uint64_t* name(uint64_t* out, const wchar_t* text) {
    *out = 1;
    while (*text) *out = *out * 131 + *text++;
    return out;
}
static void setupObject(Object* p, const wchar_t* text) {
    put(p, UObject_InternalIndex, total);
    put(p, UObject_NamePrivate, MakeFNameSafe(text));
    items[3 * total++ + 1] = reinterpret_cast<uintptr_t>(p);
}
static void setupPrim(Object* p, Object* actor) {
    put(p, ActorComp_OwnerPrivate, actor); put(p, ActorComp_World, &world);
    put(p, PrimComp_ComponentId, ReadU32Safe(p, UObject_InternalIndex) + 100u);
    put(p, SceneComp_VisFlagsByteA8, uint8_t(0x21));
    put(p, ActorComp_Status, uint8_t(3)); put(p, PrimComp_SceneProxy, p);
    put(p, PrimComp_LastRenderOnScreen, -1000.f);
    put(p, PrimComp_MaterialInterface, &materialVtbl[0]); put(p, 0, &primVtbl[0]);
    UeFTransform3d tf{};
    tf.RotW = std::cos(-12.5 * kPi / 180.);
    tf.RotZ = std::sin(-12.5 * kPi / 180.);
    tf.ScaleX = tf.ScaleY = tf.ScaleZ = 1.2;
    tf.TransX = 251; tf.TransY = -415.8;
    if (p == &sword) { tf.TransX = 229.13; tf.TransY = -374.28; tf.TransZ = 138.82; }
    put(p, SceneComp_ComponentToWorld, tf);
}
static bool isSearchPhase(void* sub) {
    CHECK(sub == &searchSub);
    return mockInSearchPhase;
}
static int pickTestVariant(int) {
    return mockNextVariant;
}
static void setHidden(void* p, bool hidden, uint8_t propagate) {
    CHECK(!propagate);
    put(p, SceneComp_HiddenFlagsByteA9, uint8_t(hidden ? 8 : 0));
}
static void setVisible(void* p, bool visible, uint8_t propagate) {
    CHECK(!propagate);
    put(p, SceneComp_VisFlagsByteA8, uint8_t(visible ? 32 : 0));
}
static void* add(void* actor, void* const* cls, bool manual, const UeFTransform3d* tf, bool deferred) {
    CHECK(deferred && !manual && *cls == &procClass && actor == &owner && tf->RotW == 1);
    ++attempts;
    return canCreate ? &proc : nullptr;
}
static void finish(void* actor, void* p, bool manual, const UeFTransform3d* tf) {
    CHECK(actor == &owner && p == &proc && !manual && tf->ScaleZ == 1 && built);
    CHECK(HasTextureOverride(p == &proc ? &mid : nullptr, MakeFNameSafe(L"Texture"), &texStore[expectedVariant][0]));
    CHECK(!IsHidden(&knight) && !IsHidden(&sword));
    put(p, ActorComp_Status, uint8_t(3));
    finished = true;
}
static void mesh(void* p, int32_t slot, const UeTArray<UeFVector3d>* v, const UeTArray<int32_t>* tr,
                 const UeTArray<UeFVector3d>* n, const UeTArray<UeFVector2d>* uv, const UeTArray<UeFVector2d>*,
                 const UeTArray<UeFVector2d>*, const UeTArray<UeFVector2d>*, const UeTArray<UeFLinearColor>*,
                 const UeTArray<UeFProcMeshTangent>* tangent, bool collision, bool) {
    CHECK(!slot && p == &proc && !collision);
    CHECK(v->Num == n->Num && n->Num == uv->Num && uv->Num == tangent->Num);
    ++meshUploads;
    int back = v->Num / 6;
    const auto& a = v->Data[0]; const auto& b = v->Data[back];
    CHECK(std::abs(std::hypot(a.X - b.X, a.Y - b.Y) * 1.2 - 2.) < 1.e-6);
    const double normal = std::atan2(a.Y - b.Y, a.X - b.X) * 180. / kPi;
    CHECK(std::abs(normal - (bothSides ? 85. : 122.)) < 1.e-5);
    const auto& asset = g_Variants[expectedVariant];
    CHECK(v->Num == static_cast<int32_t>(asset.mesh.verts.size()));
    CHECK(tr->Num == static_cast<int32_t>(asset.mesh.indices.size()));
    if (bothSides && expectedVariant == 0 && !finished) {
        const double ang = -25. * kPi / 180.;
        const auto& orig = asset.mesh.verts.front();
        const double y = orig.y * 186. * asset.heightFactor / asset.mesh.rawHeightCm;
        const double x0 = (a.X + b.X) * .5 + y * std::sin(normal * kPi / 180.);
        const double y0 = (a.Y + b.Y) * .5 - y * std::cos(normal * kPi / 180.);
        const double wx = 251.04 + 1.2 * (x0 * std::cos(ang) - y0 * std::sin(ang));
        const double wy = -415.85 + 1.2 * (x0 * std::sin(ang) + y0 * std::cos(ang));
        CHECK(std::hypot(wx - 274.25, wy + 398.64) < 20.);
        CHECK(std::abs(normal - 25. - 60.) < 1.e-5);
        std::printf("PASS fixed lobby world normal %.1f deg, center %.1f %.1f within native reward footprint\n", normal - 25., wx, wy);
    }
    CHECK((uv->Data[0].X == uv->Data[back].X) == bothSides);
    double minZ = 1e6, maxZ = -1e6;
    for (int j = 0; j < v->Num; ++j) {
        auto& nm = n->Data[j]; auto& t = tangent->Data[j];
        CHECK(std::abs(nm.X * t.X + nm.Y * t.Y + nm.Z * t.Z) < 1.e-5);
        minZ = std::min(minZ, v->Data[j].Z); maxZ = std::max(maxZ, v->Data[j].Z);
    }
    CHECK(std::abs(minZ) < 1.e-6 && std::abs(maxZ - 186. * asset.heightFactor) < 1.e-5);
    put(section, 0, &proc); put(section, 8, v->Num); put(section, 0x10, &proc); put(section, 0x18, tr->Num);
    section[0x50] = section[0x59] = 1;
    put(p, ProcMeshComp_SectionsData, section); put(p, ProcMeshComp_SectionsNum, 1);
    built = true;
}
static void* getMaterial(void* iface, int32_t) {
    return static_cast<uint8_t*>(iface) - PrimComp_MaterialInterface == proc.bytes ? &mid : &mat;
}
static void* createMID(void*, int32_t, void* source, uint64_t) {
    CHECK(source == &unlit || source == &mat);
    return &mid;
}
static void setMaterial(void*, int32_t, void* m) { CHECK(m == &mid); }
static void setTex(void* m, const UeFMaterialParameterInfo* info, void* texture) {
    CHECK(m == &mid && texture != nullptr);
    int count = ReadI32Safe(m, MID_TextureParameters + 8);
    int index = 0;
    for (; index < count; ++index) {
        uint64_t key;
        std::memcpy(&key, overrides + 0x28 * index, 8);
        if (key == info->Name) break;
    }
    CHECK(index < 24);
    if (info->Name == MakeFNameSafe(L"Texture")) ++textureChanges;
    put(overrides, 0x28 * index, *info); put(overrides, 0x28 * index + 16, texture);
    put(m, MID_TextureParameters, overrides); put(m, MID_TextureParameters + 8, std::max(count, index + 1));
}
static void setVec(void*, const UeFMaterialParameterInfo*, const UeFLinearColor* c) { CHECK(c->R >= 1.f); }
static void* importTex(const UeTArray<uint8_t>* blob) {
    CHECK(blob->Num > 16);
    ++imports;
    if (failImport) return nullptr;
    if (blob->Data == g_FlatNormalPng.data) return &flatNormTex;
    for (int v = 0; v < kVariantCount; ++v) {
        if (blob->Data == g_Variants[v].lighting.ambient.data()) return &texStore[v][0];
        if (blob->Data == g_Variants[v].lighting.hint.data())    return &texStore[v][1];
        if (blob->Data == g_Variants[v].texPng.data)             return &texStore[v][2];
    }
    CHECK(false);
    return nullptr;
}
static void* getProcClass(bool) { return &procClass; }
static void* getSMClass(bool)   { return &smClass; }
static void* getSearchSubClass(bool)   { return &searchSubClass; }
static void* getMainGameSubClass(bool) { return &mainGameSubClass; }
static UeFBoxSphereBounds3d* box(void*, UeFBoxSphereBounds3d* out) {
    *out = {{-2.7, 4.8, 91.1}, {35.9, 26.6, 93.0}, 110}; return out;
}

static void tests() {
    g_TestVariantPicker = pickTestVariant;
    g_Addr.GUObjectArray_Objects = reinterpret_cast<uintptr_t>(&chunks);
    g_Addr.GUObjectArray_NumElements = reinterpret_cast<uintptr_t>(&total);
    g_Addr.FName_CtorW = reinterpret_cast<uintptr_t>(name);
    g_Addr.StaticMeshComp_StaticClass = reinterpret_cast<uintptr_t>(getSMClass);
    g_Addr.ProceduralMeshComp_StaticClass = reinterpret_cast<uintptr_t>(getProcClass);
    g_Addr.SearchModeSub_StaticClass = reinterpret_cast<uintptr_t>(getSearchSubClass);
    g_Addr.MainGameSub_StaticClass = reinterpret_cast<uintptr_t>(getMainGameSubClass);
    g_Addr.StaticMesh_GetBounds = reinterpret_cast<uintptr_t>(box);
    g_Addr.AddComponentByClass = reinterpret_cast<uintptr_t>(add);
    g_Addr.FinishAddComponent = reinterpret_cast<uintptr_t>(finish);
    g_Addr.ImportBufferAsTex2D = reinterpret_cast<uintptr_t>(importTex);
    g_Addr.CreateMeshSection_LC = reinterpret_cast<uintptr_t>(mesh);
    g_Addr.MID_SetTextureParamByInfo = reinterpret_cast<uintptr_t>(setTex);
    g_Addr.MID_SetVectorParamByInfo = reinterpret_cast<uintptr_t>(setVec);
    g_Addr.SceneComp_SetVisibility = reinterpret_cast<uintptr_t>(setVisible);
    g_Addr.SceneComp_SetHiddenInGame = reinterpret_cast<uintptr_t>(setHidden);
    materialVtbl[PrimComp_GetMaterialIfaceVtbl / 8] = reinterpret_cast<uintptr_t>(getMaterial);
    primVtbl[PrimComp_SetMaterialVtbl / 8] = reinterpret_cast<uintptr_t>(setMaterial);
    primVtbl[PrimComp_CreateMIDVtbl / 8] = reinterpret_cast<uintptr_t>(createMID);
    searchVtbl[SearchSub_IsInPhaseVtbl / 8] = reinterpret_cast<uintptr_t>(isSearchPhase);

    for (auto p : {&world,&level,&owner,&swordOwner,&knight,&sword,&proc,&mid,&smClass,&procClass,&mat,&flatNormTex})
        setupObject(p, L"Mock");
    for (auto p : {&propLevel,&otherWorld,&searchSubClass,&mainGameSubClass,&searchSub,&mainGameSub})
        setupObject(p, L"Sub");
    for (int v = 0; v < kVariantCount; ++v)
        for (int c = 0; c < 3; ++c)
            setupObject(&texStore[v][c], L"PrintTex");

    put(&searchSub, 0, &searchVtbl[0]);
    put(&searchSub, UObject_ClassPrivate, &searchSubClass);
    put(&searchSub, UObject_OuterPrivate, &world);
    put(&searchSub, SearchSub_CanSearchCount, int32_t(2));
    put(&mainGameSub, UObject_ClassPrivate, &mainGameSubClass);
    put(&mainGameSub, UObject_OuterPrivate, &world);
    put(&mainGameSub, MainGameSub_RoundIndex, int32_t(0));

    setupObject(&hint, L"MI_OverlayOutline_Hint_SoulGlow_M2");
    setupObject(&focus, L"MI_OverlayOutline_Focus_Glow_Gray");
    setupObject(&dynamicFocus, L"MaterialInstanceDynamic_18");
    setupObject(&unrelated, L"M_OtherFocusHint");
    setupObject(&dynamicClass, L"MaterialInstanceDynamic");
    setupObject(&gray, L"MI_OverlayOutline_Hint_SoulGlow_M2_Gray");
    setupObject(&mirror, L"MI_OverlayOutline_Hint_SoulGlow_M2_Mirror");
    put(&dynamicFocus, UObject_ClassPrivate, &dynamicClass);
    put(&dynamicFocus, MaterialInstance_Parent, &unrelated);
    CHECK(MaterialCue(&dynamicFocus) == Cue::Idle);
    put(&dynamicFocus, MaterialInstance_Parent, &dynamicFocus);
    CHECK(MaterialCue(&dynamicFocus) == Cue::Idle);
    put(&dynamicFocus, MaterialInstance_Parent, &mirror);
    CHECK(MaterialCue(&dynamicFocus) == Cue::Hint && MaterialCue(&gray) == Cue::Hint);
    put(&dynamicFocus, MaterialInstance_Parent, &focus);
    CHECK(MaterialCue(&dynamicFocus) == Cue::Focus);
    setupObject(&armor, L"SM_GothicKnight01");
    setupObject(&accessory, L"SM_GothicKnight_Sword01");
    setupObject(&matCls, L"MaterialInstanceConstant");
    setupObject(&unlit, L"MI_KEY_I_00_SilverKey");
    put(&unlit, UObject_ClassPrivate, &matCls);
    put(&owner, UObject_OuterPrivate, &level); put(&swordOwner, UObject_OuterPrivate, &propLevel);
    put(&owner, Actor_RootComponent, &knight);
    setupPrim(&knight, &owner); setupPrim(&sword, &swordOwner); setupPrim(&proc, &owner);
    put(&knight, StaticMeshComp_StaticMesh, &armor); put(&sword, StaticMeshComp_StaticMesh, &accessory);
    put(&knight, UObject_ClassPrivate, &smClass); put(&sword, UObject_ClassPrivate, &smClass);
    put(&proc, UObject_ClassPrivate, &procClass);
    put(&proc, ActorComp_Status, uint8_t(0)); put(&proc, PrimComp_SceneProxy, uintptr_t(0));

    g_IniPath = g_ModDir + L"\\mock.ini";
    expectedVariant = mockNextVariant = 0;
    DiscoverTargets(1);
    CHECK(g_Knights.size() == 1 && g_Swords.size() == 1);
    auto& s = g_Knights.at(&knight);
    CHECK(s.config.preferUnlit && s.config.syncInteractGlow && s.config.unlitBrightness == .62f && s.config.fixedVariant == 0);
    CheckBoard(s, 200); SyncSwords();
    CHECK(!attempts && !IsHidden(&knight) && !IsHidden(&sword));
    CheckBoard(s, 1100); SyncSwords();
    CHECK(attempts == 1 && !s.board.ptr && !IsHidden(&knight) && !IsHidden(&sword));
    canCreate = true;
    CheckBoard(s, 4000); SyncSwords();
    CHECK(finished && attempts == 2 && !IsHidden(&knight) && !IsHidden(&sword));
    put(&proc, PrimComp_LastRenderTime, 1.f);
    CheckBoard(s, 6800); SyncSwords();
    CHECK(!IsHidden(&knight) && !IsHidden(&sword));
    put(&proc, PrimComp_SceneProxy, &proc);
    CheckBoard(s, 7000); SyncSwords();
    CHECK(!IsHidden(&knight) && !IsHidden(&sword));
    put(&proc, PrimComp_LastRenderOnScreen, 3.f);
    section[0x59] = 0;
    CheckBoard(s, 7500); SyncSwords();
    CHECK(!IsHidden(&knight) && !IsHidden(&sword));
    section[0x59] = 1;
    put(overrides, 16, uintptr_t(0));
    CheckBoard(s, 7700); SyncSwords();
    CHECK(!IsHidden(&knight) && !IsHidden(&sword));
    put(overrides, 16, &texStore[0][0]);
    CheckBoard(s, 8000); SyncSwords();
    CHECK(s.committed && IsHidden(&knight) && IsHidden(&sword));
    CHECK(s.variant == 0 && s.print.texture == &texStore[0][0] && s.print.cue == Cue::Idle);

    // Verify overlay hint/focus/clear on Variant 0
    const int before = imports;
    put(&knight, MeshComp_OverlayMaterial, &unrelated);
    CheckBoard(s, 8050);
    CHECK(s.print.cue == Cue::Idle && imports == before);
    put(&knight, MeshComp_OverlayMaterial, &hint);
    CheckBoard(s, 8100);
    CHECK(s.print.cue == Cue::Hint && s.print.texture == &texStore[0][1] && imports == before + 1);
    CHECK(HasTextureOverride(&mid, MakeFNameSafe(L"Texture"), &texStore[0][1]));
    int changes = textureChanges;
    CheckBoard(s, 8200);
    CHECK(textureChanges == changes && imports == before + 1);
    void* slots[] = {nullptr, &focus};
    put(&knight, MeshComp_OverlaySlots, &slots[0]); put(&knight, MeshComp_OverlaySlots + 8, 2);
    CheckBoard(s, 8250);
    CHECK(s.print.cue == Cue::Focus && s.print.texture == &texStore[0][2] && imports == before + 2);
    put(&knight, MeshComp_OverlaySlots + 8, 0);
    CheckBoard(s, 8300);
    CHECK(s.print.cue == Cue::Hint && s.print.texture == &texStore[0][1]);
    put(&knight, MeshComp_OverlayMaterial, uintptr_t(0));
    put(&proc, MeshComp_OverlayMaterial, &dynamicFocus);
    CheckBoard(s, 8400);
    CHECK(s.print.cue == Cue::Focus && s.print.texture == &texStore[0][2]);
    put(&proc, MeshComp_OverlayMaterial, uintptr_t(0));
    CheckBoard(s, 8450);
    CHECK(s.print.cue == Cue::Idle && s.print.texture == &texStore[0][0] && imports == before + 2);
    std::puts("PASS overlay hint, focus, dynamic focus, clear, unrelated, cache");

    // === NEW: 3-Variant Round-End SearchMode Re-Roll State Machine Tests ===
    const int uploadsBeforeBattle = meshUploads;
    // 1. Enter battle (inSearchPhase true -> false, count 2 -> 0): must NOT re-roll!
    mockInSearchPhase = false;
    put(&searchSub, SearchSub_CanSearchCount, int32_t(0));
    CheckBoard(s, 8600);
    CHECK(s.variant == 0 && meshUploads == uploadsBeforeBattle);

    // 2. Mini-round ends -> SearchMode starts (inSearchPhase false -> true, count 0 -> 2): MUST re-roll to Variant 1!
    expectedVariant = mockNextVariant = 1;
    mockInSearchPhase = true;
    put(&searchSub, SearchSub_CanSearchCount, int32_t(2));
    put(&mainGameSub, MainGameSub_RoundIndex, int32_t(1));
    CheckBoard(s, 8700);
    CHECK(s.variant == 1 && s.print.variant == 1 && s.print.texture == &texStore[1][0] && s.print.cue == Cue::Idle);
    CHECK(meshUploads == uploadsBeforeBattle + 1 && SectionValid(&proc, 1));
    CHECK(IsHidden(&knight) && IsHidden(&sword));

    // 3. Player inspects props during SearchMode (count 2 -> 1 -> 0): must NOT re-roll!
    expectedVariant = mockNextVariant = 2;
    put(&searchSub, SearchSub_CanSearchCount, int32_t(1));
    CheckBoard(s, 8800);
    put(&searchSub, SearchSub_CanSearchCount, int32_t(0));
    CheckBoard(s, 8900);
    CHECK(s.variant == 1 && meshUploads == uploadsBeforeBattle + 1);

    // 4. Consecutive SearchMode refill (inSearchPhase stays true, count 0 -> 2) WHILE Hint glow is active:
    //    MUST re-roll to Variant 2 AND immediately show Variant 2's ice-blue Hint texture!
    put(&knight, MeshComp_OverlayMaterial, &hint);
    put(&searchSub, SearchSub_CanSearchCount, int32_t(2));
    CheckBoard(s, 9000);
    CHECK(s.variant == 2 && s.print.variant == 2 && s.print.cue == Cue::Hint && s.print.texture == &texStore[2][1]);
    CHECK(HasTextureOverride(&mid, MakeFNameSafe(L"Texture"), &texStore[2][1]));
    CHECK(meshUploads == uploadsBeforeBattle + 2 && SectionValid(&proc, 2));

    // 5. Transient import failure during round-end re-roll must keep Variant 2 intact!
    put(&knight, MeshComp_OverlayMaterial, uintptr_t(0));
    CheckBoard(s, 9050);
    CHECK(s.print.cue == Cue::Idle && s.print.texture == &texStore[2][0]);
    mockInSearchPhase = false;
    put(&searchSub, SearchSub_CanSearchCount, int32_t(0));
    CheckBoard(s, 9100);
    // Invalidate Variant 1 Focus/Idle cache so import must run, then fail import
    SetMidTextureParamSafe(&mid, CacheKey(1, Cue::Idle), &texStore[2][0]);
    failImport = true;
    expectedVariant = mockNextVariant = 1;
    mockInSearchPhase = true;
    put(&searchSub, SearchSub_CanSearchCount, int32_t(2));
    CheckBoard(s, 9200);
    CHECK(s.variant == 2 && s.print.texture == &texStore[2][0] && s.committed && IsHidden(&knight));
    failImport = false;

    // 6. Re-roll back to Variant 0 (already cached in MID -> zero new imports!)
    const int impBeforeCacheHit = imports;
    mockInSearchPhase = false;
    CheckBoard(s, 9250);
    expectedVariant = mockNextVariant = 0;
    mockInSearchPhase = true;
    CheckBoard(s, 9300);
    CHECK(s.variant == 0 && s.print.texture == &texStore[0][0] && imports == impBeforeCacheHit);

    // 7. Pinned Variant=2 in config suppresses random re-roll
    s.config.fixedVariant = 1;
    mockInSearchPhase = false;
    CheckBoard(s, 9350);
    mockNextVariant = 2;
    mockInSearchPhase = true;
    CheckBoard(s, 9400);
    CHECK(s.variant == 0);
    s.config.fixedVariant = 0;
    std::puts("PASS 3-variant round-end SearchMode re-roll, refill, hint-preserving hot-swap, cache hit, fallback");

    // Verify paired sword & rollback invariants
    UeFTransform3d placed{};
    CHECK(ReadTransformSafe(&sword, &placed));
    auto distant = placed;
    distant.TransX += 480.;
    put(&sword, SceneComp_ComponentToWorld, distant);
    SyncSwords();
    CHECK(!IsHidden(&sword) && IsHidden(&knight));
    put(&sword, SceneComp_ComponentToWorld, placed);
    put(&sword, ActorComp_World, &otherWorld);
    g_Swords.at(&sword).ref = PrimitiveRef(&sword);
    SyncSwords();
    CHECK(!IsHidden(&sword));
    put(&sword, ActorComp_World, &world);
    g_Swords.at(&sword).ref = PrimitiveRef(&sword);
    SyncSwords();
    CHECK(IsHidden(&sword));
    put(&proc, PrimComp_SceneProxy, uintptr_t(0));
    CheckBoard(s, 12000); SyncSwords();
    CHECK(!s.committed && !IsHidden(&knight) && !IsHidden(&sword));
    put(&proc, PrimComp_ComponentId, 999u);
    CheckBoard(s, 14000); SyncSwords();
    CHECK(!IsHidden(&knight) && !s.board.ptr);
    std::puts("PASS paired prop, rollback, recycled IDs");

    // Verify single-sided & lit fallback across all 3 variants
    UeFTransform3d tf{};
    tf.RotW = 1; tf.ScaleX = tf.ScaleY = tf.ScaleZ = 1.2;
    UeFBoxSphereBounds3d bounds{};
    box(nullptr, &bounds);
    s.config.yawOffsetDeg = 37.f;
    s.config.doubleSidedPrint = bothSides = finished = false;
    for (int v = 0; v < kVariantCount; ++v) {
        expectedVariant = v;
        CHECK(UploadBoard(&proc, v, s.config, bounds, tf));
        Print alt{}; alt.texture = &texStore[v][0];
        CHECK(BindPrint(&proc, &mat, false, v, s.config, alt));
    }
    std::puts("PASS all 3 variants orientation, floor, 2cm thickness, UV, tangents, single/double print, lit fallback");
    g_TestVariantPicker = nullptr;
}
}

int wmain(int argc, wchar_t** argv) {
    g_ModDir = GetModuleDirectory(nullptr);
    checkResources();
    checkLighting();
    if (argc > 1) checkGame(argv[1]);
    mock::tests();
    FreeLibrary(g_SelfModule);
    return 0;
}
