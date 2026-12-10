// Place local, collision-free route visuals in the engine's two views.

// The strip and arrow are authored to face +X in local coordinates.
const identity = {
  Rotation: { X: 0, Y: 0, Z: 0, W: 1 },
  Translation: { X: 0, Y: 0, Z: 0 },
  Scale3D: { X: 1, Y: 1, Z: 1 },
};
// The arrow mesh is 96 cm long at unit scale.
const symbolScale = { X: 0.54, Y: 0.66, Z: 0.72 };
// Avoid unbounded marker creation in unusually long caves.
const maxArrows = 96;
// Prepare the stock-size window of three pieces per route segment before landing.
const warmStripCount = 45;
const warmArrowCount = 4;
// The strip is authored as a 100 cm mesh starting at its local origin.
const stripLength = 100;
// Lift the map line above the cave surface captured by the scanner.
const stripLift = 32;
// A light vertical separation keeps ground-following arrows above the route.
const arrowLift = 27;

/** Identify the live object without keeping raw object addresses. */
export function name(object) {
  try {
    return object?.IsValid?.() ? object.GetFullName() : "";
  } catch {
    // Unreal can retire a world after the loader's shallow validity check.
    return "";
  }
}

/** Make a synchronous engine call on the game thread. */
export function call(object, method, ...args) {
  return __umgDispatchSync(object, method, ...args);
}

/** Load an owned asset from its explicit object path, even without a registry entry. */
function asset(shortName, type) {
  const pkg = "/Game/MollyRoutePreview/" + shortName;
  const objectName = type === "BlueprintGeneratedClass" ? shortName + "_C" : shortName;
  const path = pkg + "." + objectName;
  const existing = StaticFindObject(path);
  if (name(existing)) {
    existing.AddToRoot();
    return existing;
  }
  const registry = StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers");
  const loaded = call(registry, "GetAsset", {
    ObjectPath: path, PackageName: pkg, AssetName: objectName,
    PackagePath: "/Game/MollyRoutePreview", AssetClass: type,
  });
  if (!name(loaded)) throw new Error("Could not load " + path);
  // Keep the owned cooked assets across maps while preview actors remain world-scoped.
  loaded.AddToRoot();
  return loaded;
}

/** Spawn one local Blueprint actor to own the graphics and path snapshot. */
export function spawnPreview(player) {
  const statics = StaticFindObject("/Script/Engine.Default__GameplayStatics");
  const cls = asset("BP_RoutePreview", "BlueprintGeneratedClass");
  const pending = call(statics, "BeginDeferredActorSpawnFromClass", player, cls, identity, 1, player);
  if (!name(pending)) throw new Error("Could not spawn the route actor");
  return call(statics, "FinishSpawningActor", pending, identity);
}

/** Construct a local mesh component and configure it before registration. */
function component(owner, cls, mesh, scannerOnly) {
  const item = call(owner, "AddComponentByClass", cls, true, identity, true);
  if (!name(item)) throw new Error("Unable to create a route mesh component");
  __umgDispatchAsync(item, "SetStaticMesh", mesh);
  __umgDispatchAsync(item, "SetCollisionEnabled", 0);
  __umgDispatchAsync(item, "SetCastShadow", false);
  if (scannerOnly) __umgDispatchAsync(item, "SetVisibleInSceneCaptureOnly", true);
  else __umgDispatchAsync(item, "SetVisibility", false, false);
  __umgDispatchAsync(owner, "FinishAddComponent", item, true, identity);
  if (scannerOnly) __umgDispatchAsync(item, "SetVisibleOnScanner", false);
  return { item, key: "", visible: false };
}

/** Apply changed geometry and hide components that have fallen behind Molly. */
export function makePresentation(owner) {
  const scannerMesh = asset("SM_RouteStrip", "StaticMesh");
  const arrowMesh = asset("SM_RouteArrow", "StaticMesh");
  // The scanner rebuilds its capture list from registered native scanner components.
  const scannerClass = StaticFindObject("/Script/FSD.TerrainScannerStaticMesh");
  const meshClass = StaticFindObject("/Script/Engine.StaticMeshComponent");
  const math = StaticFindObject("/Script/Engine.Default__KismetMathLibrary");
  const strips = [];
  const dashes = [];
  const arrows = [];
  if (!name(scannerClass)) print("[MollyRoutePreview] Terrain Scanner mesh class unavailable");

  /** Toggle only entries that actually change visibility. */
  function show(entry, visible, map) {
    if (entry.visible === visible) return;
    if (map) __umgDispatchAsync(entry.item, "SetVisibleOnScanner", visible);
    else __umgDispatchAsync(entry.item, "SetVisibility", visible, false);
    entry.visible = visible;
  }

  /** Move or reuse the meshes needed by one render view. */
  function update(pool, shapes, map) {
    for (let index = 0; index < shapes.length; index++) {
      const entry = pool[index] ?? (pool[index] = component(owner, map ? scannerClass : meshClass, map ? scannerMesh : arrowMesh, map));
      const shape = shapes[index];
      const key = JSON.stringify(shape);
      if (entry.key !== key) {
        if (map) {
          const scale = { X: shape.length / stripLength, Y: shape.width ?? 1, Z: 1 };
          const location = { ...shape.location, Z: shape.location.Z + stripLift };
          const transform = CallFunction(math, "MakeTransform", location, shape.rotation, scale);
          __umgDispatchAsync(entry.item, "K2_SetWorldTransform", transform, false, {}, true);
        } else {
          const location = { ...shape.location, Z: shape.location.Z + arrowLift };
          const transform = CallFunction(math, "MakeTransform", location, shape.rotation, symbolScale);
          __umgDispatchAsync(entry.item, "K2_SetWorldTransform", transform, false, {}, true);
        }
        entry.key = key;
      }
      show(entry, true, map);
    }
    for (let index = shapes.length; index < pool.length; index++) show(pool[index], false, map);
  }

  return {
    /** Amortize registration before the first movement snapshot is available. */
    prepare() {
      for (let count = 0; name(scannerClass) && count < 2 && strips.length < warmStripCount; count++) {
        strips.push(component(owner, scannerClass, scannerMesh, true));
      }
      if (arrows.length < warmArrowCount) arrows.push(component(owner, meshClass, arrowMesh, false));
    },
    /** Unregister the route strips before their preview actor is destroyed. */
    detach() {
      for (const entry of strips) show(entry, false, true);
      for (const entry of dashes) show(entry, false, true);
    },
    /** Advance both views from one route sample. */
    render(route) {
      update(arrows, route.arrows.slice(0, maxArrows), false);
      if (name(scannerClass)) {
        update(strips, route.strips, true);
        update(dashes, route.dashes, true);
      }
    },
  };
}
