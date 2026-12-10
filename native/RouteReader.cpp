// Read Molly's reflected path on the game thread for the owned Blueprint actor.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>

namespace
{
// Mirror the public UE4SS Lite callback options for the supported SDK.
struct CallbackOptions
{
    bool once = false;
    bool readOnly = true;
    std::wstring owner = L"MollyRoutePreview";
    std::wstring hook = L"ReadMollyRoute";
};

// FVector uses three floats in the supported UE 4.27 game.
struct Vector { float x, y, z; };
constexpr int PointCapacity = 16;
constexpr DWORD RetryMs = 1000;

using Find = void* (*)(void*, void*, const wchar_t*, bool);
using Property = void* (*)(void*, const wchar_t*);
using MemberPointer = void** (*)(void*);
using MemberInteger = const int* (*)(const void*);
using Callback = std::function<void(void*, void*, void*, void*)>;
using Register = uint64_t (*)(Callback, CallbackOptions);
using Unregister = bool (*)(uint64_t);
using ObjectName = const void* (*)(const void*);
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
    ObjectName objectName = nullptr;
    NameToken nameToken = nullptr;
    Register registerPost = nullptr;
    Unregister unregister = nullptr;
};

Reflection api;
uint64_t callbackId = 0;
uint64_t readFunctionName = 0;
DWORD lastLookup = 0;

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
        Resolve(api.objectName, Loader, "?GetNamePrivate@UObjectBase@Unreal@RC@@QEBAAEBVFName@23@XZ") &&
        Resolve(api.nameToken, Loader, "?ToUnstableInt@FName@Unreal@RC@@QEBA_KXZ") &&
        Resolve(api.offset, Loader, "?GetOffset_Internal@FProperty@Unreal@RC@@QEBAAEBHXZ") &&
        Resolve(api.width, Loader, "?GetElementSize@FProperty@Unreal@RC@@QEBAAEBHXZ") &&
        Resolve(api.dimension, Loader, "?GetArrayDim@FProperty@Unreal@RC@@QEBAAEBHXZ") &&
        Resolve(api.registerPost, Loader, "?RegisterProcessEventPostCallback@Hook@Unreal@RC@@YA_KV?$function@$$A6AXAEAV?$TCallbackIterationData@X@Hook@Unreal@RC@@PEAVUObject@34@PEAVUFunction@34@PEAX@Z@std@@UFCallbackOptions@123@@Z") &&
        Resolve(api.unregister, Loader, "?UnregisterCallback@Hook@Unreal@RC@@YA_N_K@Z");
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

// Compare the process-local name token so the Blueprint may reload across map travel.
void OnEvent(void*, void* Object, void* Function, void*)
{
    if (!readFunctionName)
    {
        const DWORD Now = GetTickCount();
        if (Now - lastLookup < RetryMs) return;
        lastLookup = Now;
        const void* FunctionAsset = api.find(nullptr, nullptr,
            L"/Game/MollyRoutePreview/BP_RoutePreview.BP_RoutePreview_C:ReadMollyRoute", false);
        if (FunctionAsset) readFunctionName = api.nameToken(api.objectName(FunctionAsset));
    }
    if (readFunctionName && Function && api.nameToken(api.objectName(Function)) == readFunctionName) Sample(Object);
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
        if (ResolveReflection()) callbackId = api.registerPost(OnEvent, {});
        if (!callbackId) OutputDebugStringW(L"Molly Route Preview: UE4SS Lite callback unavailable.\n");
    }
    catch (...) { OutputDebugStringW(L"Molly Route Preview: native initialization failed.\n"); }
}

// Remove the callback before the loader releases this module.
extern "C" __declspec(dllexport) void ue4ssl_mod_uninstall_v1(void*) noexcept
{
    if (callbackId) api.unregister(callbackId);
    callbackId = 0;
    readFunctionName = 0;
}
