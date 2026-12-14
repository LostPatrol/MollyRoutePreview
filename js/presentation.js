// Place local, capture-only route visuals on the Terrain Scanner.

// The strip is authored to face +X in local coordinates.
const identity = {
  Rotation: { X: 0, Y: 0, Z: 0, W: 1 },
  Translation: { X: 0, Y: 0, Z: 0 },
  Scale3D: { X: 1, Y: 1, Z: 1 },
};
// Prepare the stock-size window of three pieces per route segment before landing.
const warmStripCount = 45;
// The strip is authored as a 100 cm mesh starting at its local origin.
const stripLength = 100;
// Lift the map line above the cave surface captured by the scanner.
const stripLift = 32;
// Retain one rooted wrapper per owned asset for the lifetime of the script.
const ownedAssets = new Map();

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
export function asset(shortName, type) {
  if (ownedAssets.has(shortName)) return ownedAssets.get(shortName);
  const pkg = "/Game/MollyRoutePreview/" + shortName;
  const objectName = type === "BlueprintGeneratedClass" ? shortName + "_C" : shortName;
  const path = pkg + "." + objectName;
  let loaded = StaticFindObject(path);
  if (!name(loaded)) {
    const registry = StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers");
    loaded = call(registry, "GetAsset", {
      ObjectPath: path, PackageName: pkg, AssetName: objectName,
      PackagePath: "/Game/MollyRoutePreview", AssetClass: type,
    });
  }
  if (!name(loaded)) throw new Error("Could not load " + path);
  // Keep the owned cooked assets across maps while preview actors remain world-scoped.
  loaded.AddToRoot();
  ownedAssets.set(shortName, loaded);
  return loaded;
}

/** Spawn one local Blueprint actor to own the graphics and path snapshot. */
export function spawnRouteActor(player, blueprint) {
  const statics = StaticFindObject("/Script/Engine.Default__GameplayStatics");
  const cls = asset(blueprint, "BlueprintGeneratedClass");
  const pending = call(statics, "BeginDeferredActorSpawnFromClass", player, cls, identity, 1, null);
  if (!name(pending)) throw new Error("Could not spawn the route actor");
  return call(statics, "FinishSpawningActor", pending, identity);
}

/** Construct a local mesh component and configure it before registration. */
function component(owner, cls, mesh) {
  const item = call(owner, "AddComponentByClass", cls, true, identity, true);
  if (!name(item)) throw new Error("Unable to create a route mesh component");
  // Registration may run after the hide request. Start hidden even in that order.
  SetProperty(item, "bVisibleAtBeginPlay", false);
  __umgDispatchAsync(item, "SetStaticMesh", mesh);
  __umgDispatchAsync(item, "SetCollisionEnabled", 0);
  __umgDispatchAsync(item, "SetCastShadow", false);
  __umgDispatchAsync(item, "SetVisibleInSceneCaptureOnly", true);
  __umgDispatchAsync(owner, "FinishAddComponent", item, true, identity);
  __umgDispatchAsync(item, "SetVisibleOnScanner", false);
  return { item, key: "", visible: false };
}

/** Apply changed geometry and hide components that have fallen behind Molly. */
export function makePresentation(owner) {
  const scannerMesh = asset("SM_RouteStrip", "StaticMesh");
  // The scanner rebuilds its capture list from registered native scanner components.
  const scannerClass = StaticFindObject("/Script/FSD.TerrainScannerStaticMesh");
  const math = StaticFindObject("/Script/Engine.Default__KismetMathLibrary");
  const strips = [];
  const dashes = [];
  let checkAfterStop = false;
  if (!name(scannerClass)) print("[MollyRoutePreview] Terrain Scanner mesh class unavailable");

  /** Toggle only entries that actually change visibility. */
  function show(entry, visible) {
    if (entry.visible === visible) return;
    __umgDispatchAsync(entry.item, "SetVisibleOnScanner", visible);
    entry.visible = visible;
  }

  /** Move or reuse the meshes needed by one render view. */
  function update(pool, shapes) {
    for (let index = 0; index < shapes.length; index++) {
      const entry = pool[index] ?? (pool[index] = component(owner, scannerClass, scannerMesh));
      const shape = shapes[index];
      const key = JSON.stringify(shape);
      if (entry.key !== key) {
        const scale = { X: shape.length / stripLength, Y: shape.width ?? 1, Z: 1 };
        const location = { ...shape.location, Z: shape.location.Z + stripLift };
        const transform = CallFunction(math, "MakeTransform", location, shape.rotation, scale);
        __umgDispatchAsync(entry.item, "K2_SetWorldTransform", transform, false, {}, true);
        entry.key = key;
      }
      show(entry, true);
    }
    for (let index = shapes.length; index < pool.length; index++) show(pool[index], false);
  }

  return {
    /** Amortize registration before the first movement snapshot is available. */
    prepare() {
      // Reconcile queued visibility changes once after a walk, never on every idle poll.
      if (checkAfterStop) {
        checkAfterStop = false;
        for (const entry of [...strips, ...dashes]) {
          if (!entry.visible && GetProperty(entry.item, "bVisibleOnScanner")) {
            __umgDispatchAsync(entry.item, "SetVisibleOnScanner", false);
          }
        }
      }
      for (let count = 0; strips.length < warmStripCount && count < 2 && name(scannerClass); count++) {
        strips.push(component(owner, scannerClass, scannerMesh));
      }
    },
    /** Unregister the route strips before their preview actor is destroyed. */
    detach() {
      for (const entry of strips) show(entry, false);
      for (const entry of dashes) show(entry, false);
    },
    /** Advance both scanner layers from one route sample. */
    render(route) {
      if (name(scannerClass)) {
        update(strips, route.strips);
        update(dashes, route.dashes);
        checkAfterStop = !route.strips.length && !route.dashes.length;
      }
    },
  };
}
