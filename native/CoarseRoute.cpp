// Observe Molly's native navigation request without changing its inputs or result.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <iterator>
#include <mutex>
#include <vector>
#include "CoarseRoute.h"

namespace route
{
namespace
{
// The four observed functions are ordered Submit, Execute, Refine and Receive.
constexpr std::array<std::size_t, 4> EntrySizes{125, 107, 5390, 90};
struct Profile
{
    const char* build;
    std::array<std::uintptr_t, EntrySizes.size()> entries;
    std::array<std::uint64_t, EntrySizes.size()> bodyHashes;
    std::uintptr_t cellSize;
};
// Exact FNV-1a hashes cover the x64 unwind spans from each reviewed Steam image.
constexpr Profile Profiles[]{
    {"27475788", {0x019acb20, 0x019a5730, 0x03efc2c0, 0x019a2bb0},
        {0x46a0e857c3b8c6c2ull, 0x14d8ad669c66041eull, 0xb8866641bb68fb08ull, 0x9740d7cb733c4189ull}, 0x06192ac0},
    {"27284476", {0x019acaf0, 0x019a5700, 0x03efc290, 0x019a2b80},
        {0x2407e0656ea4946bull, 0x14d8ad669c66041eull, 0xcdba451505bc413eull, 0x9740d7cb733c4189ull}, 0x06192ac0},
    {"27111607", {0x019ab340, 0x019a3f40, 0x03ef7f10, 0x019a13c0},
        {0x3313186a93680114ull, 0x6eefb5a342bf6b94ull, 0xdd7ee5ab65b9187aull, 0x9740d7cb733c4189ull}, 0x0618d840},
};
// FNV-1a 64-bit constants used by the offline span inspector.
constexpr std::uint64_t HashBasis = 14695981039346656037ull;
constexpr std::uint64_t HashPrime = 1099511628211ull;
// Stock world units per coarse cell and secondary movement listener base.
constexpr float ExpectedCellSize = 200.f;
constexpr std::uintptr_t Listener = 0x138;
// The baked walk request has kind 0 and uses the stock Molly's large navigation grid.
constexpr int WalkRequest = 0;
constexpr unsigned char WalkGrid = 0;
constexpr unsigned char LargeGrid = 3;
// Offsets within the observed walk-request object.
constexpr int RequestKind = 0x08, RequestStatus = 0x10, RequestGrid = 0x12, RequestSize = 0x13;
constexpr int RequestGoal = 0x24;
// The fine solver's context owns the graph pointer and the current coarse node indices.
constexpr int CoarseIndices = 0x90;
constexpr int NodeStride = 32;
constexpr int CellsPerRegion = 4;
constexpr int VoxelsPerCell = 8;
// Permit a coarse node to sit away from the finer destination snapped by the game.
constexpr float GoalTolerance = 600.f;
// Bound reads of the native scratch array above any generated cave's route size.
constexpr int MaxCoarseNodes = 32768;

// Only the coordinate fields at the start of a graph node are needed for drawing.
struct PackedNode { std::int16_t region[3], cell[3]; std::int8_t voxel[3]; };
static_assert(offsetof(PackedNode, voxel) == 12);

using SubmitFn = void (*)(void*, void*, void*);
using ExecuteFn = void (*)(void*, void*);
using RefineFn = unsigned char (*)(void*, unsigned char, const void*, const void*, void*);
using ReceiveFn = void (*)(void*, void*);
SubmitFn submitOriginal;
ExecuteFn executeOriginal;
RefineFn refineOriginal;
ReceiveFn receiveOriginal;

// Guard the association between game-thread submission, worker and completion.
struct Plan { std::vector<Vector> points; int joinIndex = 0; };
std::mutex routeMutex;
std::atomic<void*> watchedMovement{nullptr};
void* watchedBridge = nullptr;
void* pendingRequest = nullptr;
std::uint64_t ticket = 0;
std::uint32_t activeRevision = 0;
Plan computed, active;

// Collect the graph selected inside the synchronous fine search on this worker.
struct Search { void* context = nullptr; const void* target = nullptr; };
thread_local Search* currentSearch = nullptr;

// Keep the originals alive for calls already in flight at loader shutdown.
std::array<void*, EntrySizes.size()> hookTargets{};
std::atomic<int> hookStatus{-1};
// The matching profile supplies the stock cell scale before the hooks are enabled.
float coarseVoxelSize = 0.f;

// Replace the association and invalidate in-flight results under routeMutex.
void ResetWatch(void* bridge, void* movement)
{
    watchedBridge = bridge;
    pendingRequest = nullptr;
    computed = {};
    active = {};
    ++ticket;
    ++activeRevision;
    watchedMovement.store(movement, std::memory_order_release);
}

// Read the known layout without imposing alignment on packed graph fields.
template<typename T> T Read(const void* address, std::size_t offset)
{
    T value{};
    std::memcpy(&value, static_cast<const unsigned char*>(address) + offset, sizeof(T));
    return value;
}

// Decode the packed cell center using the same region and voxel scales as the solver.
Vector NodePosition(const PackedNode& node, float voxelSize)
{
    float world[3]{};
    for (int axis = 0; axis < 3; ++axis)
    {
        const int cell = node.region[axis] * CellsPerRegion + node.cell[axis];
        world[axis] = (float(cell * VoxelsPerCell + node.voxel[axis]) + 0.5f) * voxelSize;
    }
    return {world[0], world[1], world[2]};
}

// Copy the selected coarse chain while it still belongs to this worker's request.
Plan CopyPlan(const Search& search, const void* request)
{
    Plan plan;
    if (!search.context || Read<unsigned char>(request, RequestStatus) != 0) return plan;
    const auto indices = Read<Array<int>>(search.context, CoarseIndices);
    if (!indices.data || indices.count < 2 || indices.count > indices.capacity || indices.count > MaxCoarseNodes) return plan;
    const void* graph = Read<const void*>(search.context, 0);
    const auto* nodes = graph ? Read<const unsigned char*>(graph, 0) : nullptr;
    if (!nodes) return plan;
    const Vector goal = Read<Vector>(request, RequestGoal);
    if (!std::isfinite(goal.x) || !std::isfinite(goal.y) || !std::isfinite(goal.z)) return plan;

    plan.points.reserve(indices.count + 1);
    plan.joinIndex = indices.count - 1;
    for (int i = 0; i < indices.count; ++i)
    {
        const int id = indices.data[i];
        if (id < 0) return {};
        const auto* node = nodes + std::size_t(id) * NodeStride;
        if (node == search.target) plan.joinIndex = i;
        plan.points.push_back(NodePosition(Read<PackedNode>(node, 0), coarseVoxelSize));
    }
    const Vector end = plan.points.back();
    const float x = end.x - goal.x, y = end.y - goal.y, z = end.z - goal.z;
    if (x * x + y * y + z * z > GoalTolerance * GoalTolerance) return {};
    plan.points.push_back(goal);
    return plan;
}

// Associate only the currently watched Molly with a newly queued request.
void OnSubmit(void* manager, void* movement, void* request)
{
    if (movement && movement == watchedMovement.load(std::memory_order_acquire))
    {
        std::lock_guard lock(routeMutex);
        if (movement == watchedMovement.load(std::memory_order_relaxed))
        {
            pendingRequest = request;
            ++ticket;
            computed = {};
        }
    }
    submitOriginal(manager, movement, request);
}

// Remember the fine target that bounds the splice to the coarse continuation.
unsigned char OnRefine(void* nav, unsigned char preference, const void* start, const void* target, void* output)
{
    if (currentSearch) *currentSearch = {nav, target};
    return refineOriginal(nav, preference, start, target, output);
}

// Let stock solve normally, then copy the exact graph for the matched request.
void OnExecute(void* request, void* solver)
{
    std::uint64_t workerTicket = 0;
    if (watchedMovement.load(std::memory_order_acquire))
    {
        std::lock_guard lock(routeMutex);
        if (request && request == pendingRequest && Read<int>(request, RequestKind) == WalkRequest &&
            Read<unsigned char>(request, RequestGrid) == WalkGrid && Read<unsigned char>(request, RequestSize) == LargeGrid)
            workerTicket = ticket;
    }
    if (!workerTicket)
    {
        executeOriginal(request, solver);
        return;
    }

    Search search;
    auto* previousSearch = currentSearch;
    currentSearch = &search;
    executeOriginal(request, solver);
    currentSearch = previousSearch;
    try
    {
        auto plan = CopyPlan(search, request);
        std::lock_guard lock(routeMutex);
        if (request == pendingRequest && workerTicket == ticket) computed = std::move(plan);
    }
    catch (...) {} // A failed optional capture leaves the stock path untouched.
}

// Publish a worker result only when stock hands that same request to Molly.
void OnReceive(void* listener, void* request)
{
    const void* movement = watchedMovement.load(std::memory_order_acquire);
    const bool watched = movement && static_cast<const unsigned char*>(movement) + Listener == listener;
    receiveOriginal(listener, request);
    if (!watched) return;
    std::lock_guard lock(routeMutex);
    if (request && request == pendingRequest && movement == watchedMovement.load(std::memory_order_relaxed))
    {
        active = std::move(computed);
        pendingRequest = nullptr;
        ++activeRevision;
    }
}

// Check a complete reviewed function body, including its call operands.
bool MatchesBody(const unsigned char* image, std::size_t size, std::uintptr_t entry, std::size_t length, std::uint64_t expected)
{
    if (entry >= size || length > size - entry) return false;
    std::uint64_t hash = HashBasis;
    for (std::size_t index = 0; index < length; ++index) hash = (hash ^ image[entry + index]) * HashPrime;
    return hash == expected;
}

// Select a complete native profile only when every audited body and the stock scale match.
const Profile* FindProfile(const unsigned char* image, std::size_t size)
{
    for (const auto& profile : Profiles)
    {
        // The cell-size constant follows the four entry points in each reviewed image.
        if (size < profile.cellSize + sizeof(float) || Read<float>(image, profile.cellSize) != ExpectedCellSize) continue;
        std::size_t index = 0;
        for (; index < profile.entries.size(); ++index)
        {
            if (!MatchesBody(image, size, profile.entries[index], EntrySizes[index], profile.bodyHashes[index])) break;
        }
        if (index == profile.entries.size()) return &profile;
    }
    return nullptr;
}

// Verify the loaded game image and prepare only the selected profile's entry points.
bool MatchImage()
{
    const HMODULE game = GetModuleHandleW(nullptr);
    if (!game) return false;
    auto* gameBase = reinterpret_cast<unsigned char*>(game);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(gameBase);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(gameBase + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const auto* profile = FindProfile(gameBase, nt->OptionalHeader.SizeOfImage);
    if (!profile) return false;
    for (std::size_t index = 0; index < profile->entries.size(); ++index)
        hookTargets[index] = gameBase + profile->entries[index];
    coarseVoxelSize = Read<float>(gameBase, profile->cellSize) / VoxelsPerCell;
    return true;
}

// Bind an exact native function while preserving its calling convention.
template<typename T> bool Create(void* address, T replacement, T& original)
{
    void* trampoline = nullptr;
    if (MH_CreateHook(address, reinterpret_cast<void*>(replacement), &trampoline) != MH_OK) return false;
    original = reinterpret_cast<T>(trampoline);
    return true;
}
}

// Install the optional observers as a group, keeping the module safe during loader teardown.
void InstallCoarseHooks()
{
    if (!MatchImage() || MH_Initialize() != MH_OK) return;
    if (!Create(hookTargets[0], OnSubmit, submitOriginal) || !Create(hookTargets[1], OnExecute, executeOriginal) ||
        !Create(hookTargets[2], OnRefine, refineOriginal) || !Create(hookTargets[3], OnReceive, receiveOriginal))
    {
        MH_Uninitialize();
        return;
    }
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
        reinterpret_cast<LPCWSTR>(&hookStatus), &pinned))
    {
        MH_Uninitialize();
        return;
    }
    if (MH_EnableHook(MH_ALL_HOOKS) == MH_OK) hookStatus.store(1, std::memory_order_release);
    else MH_DisableHook(MH_ALL_HOOKS);
}

// Disable only this module's hooks and leave any executing trampolines allocated.
void StopCoarseHooks()
{
    if (hookStatus.exchange(-1, std::memory_order_acq_rel) == 1) MH_DisableHook(MH_ALL_HOOKS);
    WatchMovement(nullptr, nullptr);
}

// Let the script fall back to the ordinary precise preview on other builds.
int CoarseStatus()
{
    return hookStatus.load(std::memory_order_acquire);
}

// Clear association and geometry together whenever the preview changes world or source.
void WatchMovement(void* bridge, void* movement)
{
    std::lock_guard lock(routeMutex);
    if (bridge == watchedBridge && movement == watchedMovement.load(std::memory_order_relaxed)) return;
    ResetWatch(bridge, movement);
}

// Ignore EndPlay from any actor other than the currently watched bridge.
void ForgetBridge(void* bridge)
{
    if (!watchedMovement.load(std::memory_order_acquire)) return;
    std::lock_guard lock(routeMutex);
    if (bridge == watchedBridge) ResetWatch(nullptr, nullptr);
}

// Publish only changed data, allocating the owned TArray with Unreal's allocator.
void WriteCoarse(void* bridge, Array<Vector>& points, std::uint32_t& revision, int& joinIndex, Reallocate reallocate)
{
    std::lock_guard lock(routeMutex);
    if (bridge != watchedBridge || revision == activeRevision) return;
    const int count = static_cast<int>(active.points.size());
    if (points.capacity < count)
    {
        auto* storage = static_cast<Vector*>(reallocate(points.data, active.points.size() * sizeof(Vector), alignof(Vector)));
        if (!storage) return;
        points.data = storage;
        points.capacity = count;
    }
    if (count) std::memcpy(points.data, active.points.data(), active.points.size() * sizeof(Vector));
    points.count = count;
    joinIndex = active.joinIndex;
    revision = activeRevision;
}
}
