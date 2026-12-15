// Read Molly's reflected path on the game thread for the owned Blueprint actor.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include "CoarseRoute.h"

namespace
{
// Mirror the public UE4SS Lite callback options for the supported SDK.
struct CallbackOptions
{
    bool once = false;
    bool readOnly = false;
    std::wstring owner = L"MollyRoutePreview";
    std::wstring hook = L"ReadMollyRoute";
};

using route::Vector;
// Match the reflected DeepRepPath array.
constexpr int PointCapacity = 16;
// Public EFindName value that interns a name before its Blueprint is loaded.
constexpr int AddName = 1;

using Find = void* (*)(void*, void*, const wchar_t*, bool);
using Property = void* (*)(void*, const wchar_t*);
using MemberPointer = void** (*)(void*);
using MemberInteger = const int* (*)(const void*);
using Callback = std::function<void(void*, void*, void*, void*)>;
using Register = uint64_t (*)(Callback, CallbackOptions);
using Unregister = bool (*)(uint64_t);
using ConstructName = void (*)(void*, const wchar_t*, int, void*);
using ObjectName = const void* (*)(const void*);
using ObjectOuter = const void* const* (*)(const void*);
using NameToken = uint64_t (*)(const void*);

struct NamedField
{
    // Use the MSVC member return convention for the reflected field name.
    std::wstring name();
};
using FieldName = decltype(&NamedField::name);

struct Reflection
{
    Find find = nullptr;
    Property property = nullptr;
    MemberPointer scriptStruct = nullptr;
    MemberPointer children = nullptr;
    MemberPointer next = nullptr;
    MemberInteger offset = nullptr;
    MemberInteger width = nullptr;
    MemberInteger dimension = nullptr;
    FieldName fieldName = nullptr;
    ConstructName constructName = nullptr;
    ObjectName objectName = nullptr;
    ObjectOuter objectOuter = nullptr;
    NameToken nameToken = nullptr;
    Register registerPre = nullptr;
    Unregister unregister = nullptr;
    route::Reallocate reallocate = nullptr;
};

Reflection api;
// The loader owns the callback until the mod is uninstalled.
uint64_t callbackId = 0;
// Process-local tokens for the owned Blueprint and the actor lifecycle event.
uint64_t readFunctionName = 0;
uint64_t bridgeClassName = 0;
uint64_t bridgePackageName = 0;
uint64_t endPlayName = 0;
uint64_t tickName = 0;
uint64_t spawnName = 0;
uint64_t stripName = 0;
std::atomic<DWORD> gameThread{0};
// Delay optional game bindings until a host actually needs a coarse route.
std::once_flag coarseStart;

// Find a named loader export. Game addresses and field offsets come from reflection.
template<typename T>
bool Resolve(T& Out, HMODULE Module, const char* Symbol)
{
    const FARPROC Address = GetProcAddress(Module, Symbol);
    static_assert(sizeof(T) == sizeof(Address));
    std::memcpy(&Out, &Address, sizeof(Out));
    return Out != nullptr;
}

// Bind only the published UE4SS Lite reflection and callback interfaces.
bool ResolveReflection()
{
    const HMODULE Loader = GetModuleHandleW(L"UE4SSL.dll");
    return Loader &&
        Resolve(api.find, Loader, "?StaticFindObject_InternalSlow@UObjectGlobals@Unreal@RC@@YAPEAVUObject@23@PEAVUClass@23@PEAV423@PEB_W_N@Z") &&
        Resolve(api.property, Loader, "?GetPropertyByNameInChain@UObject@Unreal@RC@@QEAAPEAVFProperty@23@PEB_W@Z") &&
        Resolve(api.scriptStruct, Loader, "?GetStruct@FStructProperty@Unreal@RC@@QEAAAEAV?$TObjectPtr@VUScriptStruct@Unreal@RC@@@23@XZ") &&
        Resolve(api.children, Loader, "?GetChildProperties@UStruct@Unreal@RC@@QEAAAEAPEAVFField@23@XZ") &&
        Resolve(api.next, Loader, "?GetNext@FField@Unreal@RC@@AEAAAEAPEAV123@XZ") &&
        Resolve(api.fieldName, Loader, "?GetName@FField@Unreal@RC@@QEAA?AV?$basic_string@_WU?$char_traits@_W@std@@V?$allocator@_W@2@@std@@XZ") &&
        Resolve(api.constructName, Loader, "??0FName@Unreal@RC@@QEAA@PEB_WW4EFindName@12@PEAX@Z") &&
        Resolve(api.objectName, Loader, "?GetNamePrivate@UObjectBase@Unreal@RC@@QEBAAEBVFName@23@XZ") &&
        Resolve(api.objectOuter, Loader, "?GetOuterPrivate@UObjectBase@Unreal@RC@@QEBAAEAPEBVUObject@23@XZ") &&
        Resolve(api.nameToken, Loader, "?ToUnstableInt@FName@Unreal@RC@@QEBA_KXZ") &&
        Resolve(api.offset, Loader, "?GetOffset_Internal@FProperty@Unreal@RC@@QEBAAEBHXZ") &&
        Resolve(api.width, Loader, "?GetElementSize@FProperty@Unreal@RC@@QEBAAEBHXZ") &&
        Resolve(api.dimension, Loader, "?GetArrayDim@FProperty@Unreal@RC@@QEBAAEBHXZ") &&
        Resolve(api.registerPre, Loader, "?RegisterProcessEventPreCallback@Hook@Unreal@RC@@YA_KV?$function@$$A6AXAEAV?$TCallbackIterationData@X@Hook@Unreal@RC@@PEAVUObject@34@PEAVUFunction@34@PEAX@Z@std@@UFCallbackOptions@123@@Z") &&
        Resolve(api.unregister, Loader, "?UnregisterCallback@Hook@Unreal@RC@@YA_N_K@Z");
}

// Intern a name without searching the object array or loading a package.
uint64_t InternName(const wchar_t* Name)
{
    // Allow storage for both the ordinary and case-preserving UE4 FName layout.
    uint64_t Storage[2]{};
    api.constructName(Storage, Name, AddName, nullptr);
    return api.nameToken(Storage);
}

// Read one scalar property only when its reflected storage matches the requested type.
template<typename T>
T* Value(void* Object, const wchar_t* Name)
{
    const void* Field = Object ? api.property(Object, Name) : nullptr;
    if (!Field || *api.width(Field) != sizeof(T) || *api.dimension(Field) != 1) return nullptr;
    return reinterpret_cast<T*>(static_cast<unsigned char*>(Object) + *api.offset(Field));
}

// Resolve a struct member using the runtime field list.
void* StructField(void* ScriptStruct, const wchar_t* Wanted)
{
    for (void* Field = *api.children(ScriptStruct); Field; Field = *api.next(Field))
    {
        auto* Named = static_cast<NamedField*>(Field);
        if ((Named->*api.fieldName)() == Wanted) return Field;
    }
    return nullptr;
}

// Check a field against the enclosing structure before using its offset.
bool Fits(const void* Field, int Width, int Count, int StructWidth)
{
    return Field && *api.width(Field) == Width && *api.dimension(Field) == Count &&
        *api.offset(Field) >= 0 && *api.offset(Field) <= StructWidth - Width * Count;
}

// Update the optional coarse path on the same local Blueprint that holds the precise window.
void PublishCoarse(void* Bridge, void* Movement)
{
    int* Status = Value<int>(Bridge, L"CoarseStatus");
    if (!Status) return;
    const int* Capture = Value<int>(Bridge, L"CaptureCoarse");
    if (!Capture || !*Capture || !api.reallocate)
    {
        *Status = -1;
        return;
    }
    if (Movement) std::call_once(coarseStart, route::InstallCoarseHooks);
    *Status = route::CoarseStatus();
    if (*Status != 1) return;
    route::WatchMovement(Bridge, Movement);
    auto* Points = Value<route::Array<Vector>>(Bridge, L"CoarsePoints");
    auto* Revision = Value<std::uint32_t>(Bridge, L"CoarseRevision");
    int* JoinIndex = Value<int>(Bridge, L"CoarseJoinIndex");
    if (Points && Revision && JoinIndex) route::WriteCoarse(Bridge, *Points, *Revision, *JoinIndex, api.reallocate);
}

// Write an isolated snapshot to the preview Blueprint and leave stock movement untouched.
void Sample(void* Bridge)
{
    int* Count = Value<int>(Bridge, L"RouteCount");
    int* State = Value<int>(Bridge, L"RouteState");
    int* Index = Value<int>(Bridge, L"RouteIndex");
    Vector* Base = Value<Vector>(Bridge, L"RouteBase");
    if (!Count || !State || !Index || !Base) return;
    *Count = 0;
    *State = -1;
    auto** Source = Value<void*>(Bridge, L"SourceMolly");
    auto** Movement = Source ? Value<void*>(*Source, L"PathfinderMovement") : nullptr;
    PublishCoarse(Bridge, Movement ? *Movement : nullptr);
    if (!Movement || !*Movement) return;
    void* Path = api.property(*Movement, L"Path");
    const int* Progress = Value<int>(*Movement, L"CurrentPathIndex");
    if (!Path || !Progress) return;
    // The runtime field must resolve to the original UE4 script struct.
    void* Expected = api.find(nullptr, nullptr, L"/Script/FSD.DeepRepPath", false);
    if (!Expected || *api.scriptStruct(Path) != Expected) return;
    void* PathLength = StructField(Expected, L"PathLength");
    void* PathBase = StructField(Expected, L"PathBase");
    void* PathState = StructField(Expected, L"State");
    void* Offsets = StructField(Expected, L"PathOffsets");
    const int Width = *api.width(Path);
    if (!Fits(PathLength, 1, 1, Width) || !Fits(PathBase, sizeof(Vector), 1, Width) ||
        !Fits(PathState, 1, 1, Width) || !Fits(Offsets, sizeof(Vector), PointCapacity, Width)) return;
    const auto* Data = static_cast<unsigned char*>(*Movement) + *api.offset(Path);
    const int Length = Data[*api.offset(PathLength)];
    if (Length > PointCapacity) return;
    *State = Data[*api.offset(PathState)];
    *Index = *Progress;
    std::memcpy(Base, Data + *api.offset(PathBase), sizeof(Vector));
    for (int I = 0; I < Length; ++I)
    {
        wchar_t Name[32]{};
        swprintf_s(Name, L"RouteOffset%d", I);
        auto* Output = Value<Vector>(Bridge, Name);
        if (!Output) return;
        std::memcpy(Output, Data + *api.offset(Offsets) + I * sizeof(Vector), sizeof(Vector));
    }
    *Count = Length;
}

// Filter by the function and its owner without looking up any unloaded assets.
void OnEvent(void*, void* Object, void* Function, void* Params)
{
    if (!Object || !Function) return;
    const auto Name = api.nameToken(api.objectName(Function));
    // Blueprint actor ticks run on the game thread. The dispatcher's generic
    // ProcessEvent callback can also run on a worker, including during travel.
    if (Name == tickName && !gameThread.load(std::memory_order_relaxed))
    {
        DWORD Unset = 0;
        gameThread.compare_exchange_strong(Unset, GetCurrentThreadId());
        return;
    }
    if (Name == endPlayName)
    {
        route::ForgetBridge(Object);
        return;
    }
    if (Name != readFunctionName && Name != spawnName && Name != stripName) return;
    const void* Class = *api.objectOuter(Function);
    if (!Class || api.nameToken(api.objectName(Class)) != bridgeClassName) return;
    const void* Package = *api.objectOuter(Class);
    if (!Package || api.nameToken(api.objectName(Package)) != bridgePackageName) return;
    if (Name == readFunctionName) Sample(Object);
    else if (Params)
    {
        // Both owned factory graphs start with an input bool, false by default.
        // Never create an Async UObject on a worker or alter a stock function.
        const auto* Flag = StructField(Function, L"OnGameThread");
        if (Fits(Flag, sizeof(bool), 1, sizeof(bool)))
            *static_cast<bool*>(Params) = GetCurrentThreadId() == gameThread.load();
    }
}
}

// Use the versioned opaque context contract supported by the installed loader.
extern "C" __declspec(dllexport) void* ue4ssl_mod_start_v1(const void*) noexcept
{
    return &api;
}

// Register after the loader has initialized Unreal reflection.
extern "C" __declspec(dllexport) void ue4ssl_mod_on_unreal_init_v1(void*) noexcept
{
    try
    {
        if (ResolveReflection())
        {
            readFunctionName = InternName(L"ReadMollyRoute");
            bridgeClassName = InternName(L"BP_RoutePreview_C");
            bridgePackageName = InternName(L"/Game/MollyRoutePreview/BP_RoutePreview");
            endPlayName = InternName(L"ReceiveEndPlay");
            tickName = InternName(L"ReceiveTick");
            spawnName = InternName(L"TrySpawnRouteActor");
            stripName = InternName(L"TryAddRouteStrip");
            if (readFunctionName && bridgeClassName && bridgePackageName && tickName && spawnName && stripName)
                callbackId = api.registerPre(OnEvent, {});
            if (callbackId) Resolve(api.reallocate, GetModuleHandleW(L"UE4SSL.dll"),
                "?Realloc@FMemory@Unreal@RC@@SAPEAXPEAX_KI@Z");
        }
        if (!callbackId) OutputDebugStringW(L"Molly Route Preview: UE4SS Lite callback unavailable.\n");
    }
    catch (...) { OutputDebugStringW(L"Molly Route Preview: native initialization failed.\n"); }
}

// Remove the callback before the loader releases this module.
extern "C" __declspec(dllexport) void ue4ssl_mod_uninstall_v1(void*) noexcept
{
    if (callbackId) api.unregister(callbackId);
    callbackId = 0;
    route::StopCoarseHooks();
}
