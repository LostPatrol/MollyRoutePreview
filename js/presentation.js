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

/** Resolve assets for the current preview. Live actors and components own their
 * classes and meshes. A JS wrapper can survive travel after its UObject is gone. */
function asset(shortName, type) {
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
  return loaded;
}

/** A dispatch serviced by a worker returns no object. Resubmit the whole
 * operation, so the test and allocation always run in the same invocation. */
function create(owner, method, ...args) {
  for (let attempt = 0; attempt < 4; attempt++) {
    const item = call(owner, method, false, ...args);
    if (name(item)) return item;
  }
  throw new Error("Could not create a route object on the game thread: " + method);
}

/** Use the preview's class default object as a stateless factory. */
export function spawnRouteActor(player, blueprint) {
  const cls = asset(blueprint, "BlueprintGeneratedClass");
  const factory = StaticFindObject("/Game/MollyRoutePreview/BP_RoutePreview.Default__BP_RoutePreview_C");
  if (!name(factory)) throw new Error("Route preview factory unavailable");
  return create(factory, "TrySpawnRouteActor", player, cls);
}

/** Construct a local mesh component and configure it before registration. */
function component(owner, cls, mesh) {
  const item = create(owner, "TryAddRouteStrip", cls);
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
