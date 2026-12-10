// Share route coordinates and the optional coarse snapshot with the reflected reader.
#pragma once

#include <cstddef>
#include <cstdint>

namespace route
{
// UE4.27 FVector and heap-backed TArray storage on Windows x64.
struct Vector { float x, y, z; };
template<typename T> struct Array { T* data; int count, capacity; };

// Use the game's allocator for arrays owned by the Blueprint actor.
using Reallocate = void* (*)(void*, std::size_t, std::uint32_t);

// Enable the build-matched native observers once the loader is ready.
void InstallCoarseHooks();
// Stop observing before the loader removes the reflected reader.
void StopCoarseHooks();
// Report whether the coarse route observers are available on this build.
int CoarseStatus();
// Watch exactly the movement component used by the current preview actor.
void WatchMovement(void* bridge, void* movement);
// Retire the matching watch when its preview actor ends play.
void ForgetBridge(void* bridge);
// Copy a changed coarse route into the actor's reflected output fields.
void WriteCoarse(void* bridge, Array<Vector>& points, std::uint32_t& revision, int& joinIndex, Reallocate reallocate);
}
