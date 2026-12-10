// Show the untraversed stock Molly route during drop-pod extraction.
import { add, geometry, isVector, remaining } from "./geometry.js";
import { call, makePresentation, name, spawnPreview } from "./presentation.js";

// Discovery can run slower than the visible leading edge.
const idleInterval = 750;
const activeInterval = 175;
// Leave startup clear before falling back on live controller discovery.
const startupDelay = 12000;
// UE4.27 movement state for an accepted path being traversed.
const moving = 2;
// Match the stock full-size Mule and the stock extraction transport.
const mollyClass = "BP_Donkey_C";
const extractionClass = /^BP_DropPod_Escape(?:_[A-Za-z0-9]+)*_C\s/;
// Wait for a playable map before discovery starts. Later seamless travel may bypass this hook.
const playableMap = /(?:^|[/\\.])(LVL_SpaceRig|LVL_Procedural)(?:\.\1)?(?:[?#]|$)/i;

let active = null;
let lastError = "";
let nextUpdate = 0;
let monitoring = false;

/** Find a local player in the active mission and the replicated escape transport. */
function mission() {
  const player = (FindAllOf("PlayerController") ?? []).find(item =>
    name(item).includes("LVL_Procedural:PersistentLevel.") && CallFunction(item, "IsLocalController"));
  if (!player) return null;
  const statics = StaticFindObject("/Script/Engine.Default__GameplayStatics");
  const state = call(statics, "GetGameState", player);
  const pod = name(state) ? GetProperty(state, "EscapePod") : null;
  if (!extractionClass.test(name(pod))) return null;
  return { player, pod };
}

/** Decode the live route and trim the part already consumed by Molly. */
function readRoute(bridge, molly) {
  call(bridge, "ReadMollyRoute");
  const count = GetProperty(bridge, "RouteCount");
  const state = GetProperty(bridge, "RouteState");
  if (state < 0) throw new Error("Could not read the reflected Molly path");
  if (state !== moving || count < 1 || count > 16) return [];
  const base = GetProperty(bridge, "RouteBase");
  if (!isVector(base)) return [];
  const points = [];
  for (let index = 0; index < count; index++) {
    const offset = GetProperty(bridge, "RouteOffset" + index);
    if (!isVector(offset)) return [];
    points.push(add(base, offset));
  }
  const index = GetProperty(bridge, "RouteIndex");
  return remaining(points, CallFunction(molly, "K2_GetActorLocation"), index);
}

/** Retire the local preview while its world is still active. */
function clear() {
  if (name(active?.bridge)) {
    active.presentation.detach();
    call(active.bridge, "K2_DestroyActor");
  }
  active = null;
}

/** Poll the local game state and publish one complete geometry snapshot. */
function update() {
  const peer = mission();
  if (!peer) {
    if (active) clear();
    return;
  }
  if (active && (name(active.pod) !== name(peer.pod) || !name(active.molly) || !name(active.bridge))) clear();
  if (!active) {
    const molly = (FindAllOf(mollyClass) ?? []).find(item => name(item).includes("LVL_Procedural:PersistentLevel."));
    if (!molly) return;
    const bridge = spawnPreview(peer.player);
    try {
      SetProperty(bridge, "SourceMolly", molly);
      SetProperty(bridge, "RouteState", -3);
      active = { bridge, molly, pod: peer.pod, presentation: makePresentation(bridge, peer.player), sawRoute: false };
      print("[MollyRoutePreview] Extraction preview initialized");
    } catch (error) {
      if (name(bridge)) call(bridge, "K2_DestroyActor");
      throw error;
    }
  }
  const attached = CallFunction(active.molly, "GetAttachParentActor");
  const route = name(attached) === name(peer.pod) ? [] : readRoute(active.bridge, active.molly);
  if (route.length >= 2 && !active.sawRoute) {
    active.sawRoute = true;
    print("[MollyRoutePreview] Received a moving route");
  }
  if (route.length < 2 && !name(attached).startsWith("BP_DropPod_Escape")) active.presentation.prepare();
  active.presentation.render(geometry(route));
}

/** Keep errors local to the preview and retry safely when the required objects return. */
function tick() {
  if (Date.now() < nextUpdate) return;
  try {
    update();
    lastError = "";
  } catch (error) {
    const message = String(error);
    if (message !== lastError) print("[MollyRoutePreview] " + message);
    lastError = message;
    try { active?.presentation.render({ strips: [], arrows: [] }); } catch {}
  }
  nextUpdate = Date.now() + (active && !lastError ? 0 : idleInterval);
}

/** Start one discovery timer, even if map notifications are unavailable or missed. */
function startMonitoring() {
  if (monitoring) return;
  setInterval(() => {
    if (typeof __withExecBudget === "function") __withExecBudget(1500, tick);
    else tick();
  }, activeInterval);
  monitoring = true;
  print("[MollyRoutePreview] Monitoring for extraction");
}

/** Start discovery as soon as a playable map is reported. */
function mapLoaded(event) {
  if (!event.error && playableMap.test(event.map)) startMonitoring();
}

setTimeout(startMonitoring, startupDelay);
if (typeof RegisterLoadMapPostHook === "function") {
  try { RegisterLoadMapPostHook(mapLoaded); } catch (error) {
    print("[MollyRoutePreview] LoadMap hook unavailable: " + String(error));
  }
}
