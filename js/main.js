// Show the untraversed stock Molly route during drop-pod extraction.
import { add, continuation, geometry, isVector, remaining } from "./geometry.js";
import { call, makePresentation, name, spawnPreview } from "./presentation.js";

// Discovery can run slower than the visible leading edge.
const idleInterval = 750;
const activeInterval = 175;
// Leave startup clear before falling back on live controller discovery.
const startupDelay = 12000;
// UE4.27 movement state for an accepted path being traversed.
const moving = 2;
// Resolve the stock full-size Mule class in the local player's world.
const mollyClass = "/Game/GameElements/Donkey/BP_Donkey.BP_Donkey_C";
// Match the stock escape transport during extraction.
const extractionClass = /^BP_DropPod_Escape(?:_[A-Za-z0-9]+)*_C\s/;
// Match controllers and game states that belong to a generated mission.
const missionLevel = "LVL_Procedural:PersistentLevel.";
// Wait for a playable map before discovery starts. Later seamless travel may bypass this hook.
const playableMap = /(?:^|[/\\.])(LVL_SpaceRig|LVL_Procedural)(?:\.\1)?(?:[?#]|$)/i;

let active = null;
let lastError = "";
let nextUpdate = 0;
let monitoring = false;
let coarseUnavailableLogged = false;

/** Identify the live mission and, during extraction, its escape transport. */
function mission() {
  // The local player tracks the current controller through seamless travel.
  const game = (FindAllOf("FSDGameInstance") ?? []).find(item => name(item).includes("GameEngine"));
  const localPlayer = game && GetProperty(game, "LocalPlayers")?.[0];
  const player = name(localPlayer) ? GetProperty(localPlayer, "PlayerController") : null;
  const playerName = name(player);
  if (!playerName) return null;
  if (!playerName.includes(missionLevel)) return { stateName: "" };
  const statics = StaticFindObject("/Script/Engine.Default__GameplayStatics");
  const state = call(statics, "GetGameState", player);
  const stateName = name(state);
  if (!stateName.includes(missionLevel)) return null;
  const podName = name(GetProperty(state, "EscapePod"));
  return { player, statics, stateName, stateAddress: state.GetAddress(), podName: extractionClass.test(podName) ? podName : "" };
}

/** Read a changed coarse route once and splice it after the current precise window. */
function readContinuation(preview, points) {
  const { bridge } = preview;
  const revision = GetProperty(bridge, "CoarseRevision");
  if (revision !== preview.coarseRevision) {
    const coarse = GetProperty(bridge, "CoarsePoints");
    preview.coarsePoints = Array.isArray(coarse) && coarse.every(isVector) ? coarse : [];
    preview.coarseJoin = GetProperty(bridge, "CoarseJoinIndex") ?? 0;
    preview.coarseRevision = revision;
  }
  return continuation(points, preview.coarsePoints, preview.coarseJoin);
}

/** Decode the live route and trim the precise portion already consumed by Molly. */
function readRoute(preview) {
  const { bridge, molly } = preview;
  call(bridge, "ReadMollyRoute");
  if (!coarseUnavailableLogged && GetProperty(bridge, "CoarseStatus") === -1) {
    coarseUnavailableLogged = true;
    print("[MollyRoutePreview] Coarse path unavailable on this build. Current path preview is still active.");
  }
  const empty = { near: [], far: [] };
  const count = GetProperty(bridge, "RouteCount");
  const state = GetProperty(bridge, "RouteState");
  if (state < 0) throw new Error("Could not read the reflected Molly path");
  if (state !== moving || count < 1 || count > 16) return empty;
  const base = GetProperty(bridge, "RouteBase");
  if (!isVector(base)) return empty;
  const points = [];
  for (let index = 0; index < count; index++) {
    const offset = GetProperty(bridge, "RouteOffset" + index);
    if (!isVector(offset)) return empty;
    points.push(add(base, offset));
  }
  const index = GetProperty(bridge, "RouteIndex");
  return { near: remaining(points, CallFunction(molly, "K2_GetActorLocation"), index), far: readContinuation(preview, points) };
}

/** Retire the local preview while its world is still active. */
function clear() {
  const previous = active;
  active = null;
  if (!previous?.bridge || name(previous.bridge) !== previous.bridgeName) return;
  try {
    previous.presentation.detach();
  } finally {
    call(previous.bridge, "K2_DestroyActor");
  }
}

/** Poll the local game state and publish one complete geometry snapshot. */
function update() {
  const peer = mission();
  if (!peer) return;
  // World teardown retires the actor and components in the outgoing world.
  if (!peer.stateName) {
    active = null;
    return;
  }
  if (active && (active.stateAddress !== peer.stateAddress || active.stateName !== peer.stateName)) active = null;
  if (active && (active.podName !== peer.podName || (!active.finished &&
    (name(active.molly) !== active.mollyName || name(active.bridge) !== active.bridgeName)))) clear();
  if (!peer.podName || active?.finished) return;

  let molly = active?.molly;
  if (!molly) {
    const cls = StaticFindObject(mollyClass);
    if (!name(cls)) return;
    molly = call(peer.statics, "GetActorOfClass", peer.player, cls);
  }
  const mollyName = name(molly);
  if (!mollyName) return;
  if (name(call(molly, "GetAttachParentActor")) === peer.podName) {
    try {
      clear();
    } finally {
      // Keep only the completed extraction's identity until the next pod or world.
      active = { stateAddress: peer.stateAddress, stateName: peer.stateName, podName: peer.podName, finished: true };
    }
    return;
  }
  if (!active) {
    const bridge = spawnPreview(peer.player);
    try {
      SetProperty(bridge, "SourceMolly", molly);
      SetProperty(bridge, "RouteState", -3);
      active = { bridge, bridgeName: name(bridge), molly, mollyName, podName: peer.podName,
        stateName: peer.stateName, stateAddress: peer.stateAddress, presentation: makePresentation(bridge),
        coarseRevision: -1, coarsePoints: [], coarseJoin: 0, sawRoute: false };
      print("[MollyRoutePreview] Extraction preview initialized");
    } catch (error) {
      if (name(bridge)) call(bridge, "K2_DestroyActor");
      throw error;
    }
  }
  const route = readRoute(active);
  if (route.near.length >= 2 && !active.sawRoute) {
    active.sawRoute = true;
    print("[MollyRoutePreview] Received a moving route");
  }
  if (route.near.length < 2) active.presentation.prepare();
  active.presentation.render(geometry(route.near, route.far));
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
  }
  nextUpdate = Date.now() + (active?.bridge && !lastError ? 0 : idleInterval);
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
