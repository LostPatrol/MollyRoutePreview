// Show the remaining path of the original full-size Molly on the Terrain Scanner.
import { add, continuation, geometry, isVector, remaining } from "./geometry.js";
import { call, makePresentation, name, spawnRouteActor } from "./presentation.js";

// Keep the native listener attached between walks, but sample less often at rest.
const outsideMissionInterval = 2000;
const idleInterval = 1000;
const restingInterval = 650;
const activeInterval = 250;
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
// Keep one replicated property comfortably within UE4's partial bunch limit.
const maxNetworkPoints = 800;
// The host-only actor forwards an entire route at once through UE property replication.
const relayClass = "BP_RouteSync";
const relayPath = "/Game/MollyRoutePreview/" + relayClass + "." + relayClass + "_C";
// Reuse the empty result to skip unnecessary scanner redraws.
const emptyRoute = { near: [], far: [] };
const emptyPayload = "[[],[]]";

let active = null;
let game = null;
let statics = null;
let lastError = "";
let timer;
let coarseUnavailableLogged = false;
let extractionOnly;

/** Identify the live mission and, during extraction, its escape transport. */
function mission() {
  // The local player tracks the current controller through seamless travel.
  if (!name(game).includes("GameEngine")) {
    game = (FindAllOf("FSDGameInstance") ?? []).find(item => name(item).includes("GameEngine"));
  }
  const localPlayer = game && GetProperty(game, "LocalPlayers")?.[0];
  const player = name(localPlayer) ? GetProperty(localPlayer, "PlayerController") : null;
  const playerName = name(player);
  if (!playerName) return null;
  if (!playerName.includes(missionLevel)) return { stateName: "" };
  // Seamless travel can move the rig controller into the cave before handing
  // over control. Results also remove the pawn before retiring the old world.
  if (playerName.startsWith("BP_PlayerController_SpaceRig_C ")) return null;
  if (!name(GetProperty(player, "Pawn")).includes(missionLevel)) return null;
  statics ??= StaticFindObject("/Script/Engine.Default__GameplayStatics");
  const state = call(statics, "GetGameState", player);
  const stateName = name(state);
  if (!stateName.includes(missionLevel)) return null;
  const podName = name(GetProperty(state, "EscapePod"));
  return { player, stateName, stateAddress: state.GetAddress(), podName: extractionClass.test(podName) ? podName : "" };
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
  if (preview.authority && !coarseUnavailableLogged && GetProperty(bridge, "CoarseStatus") === -1) {
    coarseUnavailableLogged = true;
    print("[MollyRoutePreview] Coarse path unavailable on this build. Current path preview is still active.");
  }
  const count = GetProperty(bridge, "RouteCount");
  const state = GetProperty(bridge, "RouteState");
  if (state < 0) throw new Error("Could not read the reflected Molly path");
  if (state !== moving || count < 2 || count > 16) return emptyRoute;
  const base = GetProperty(bridge, "RouteBase");
  if (!isVector(base)) return emptyRoute;
  const points = [];
  for (let index = 0; index < count; index++) {
    const offset = GetProperty(bridge, "RouteOffset" + index);
    if (!isVector(offset)) return emptyRoute;
    points.push(add(base, offset));
  }
  const index = GetProperty(bridge, "RouteIndex");
  return { near: remaining(points, CallFunction(molly, "K2_GetActorLocation"), index), far: readContinuation(preview, points) };
}

/** Pack both layers together in centimeters, preserving the destination on exceptionally long paths. */
function encodeRoute({near, far}) {
  const pack = points => points.map(({X, Y, Z}) => [Math.round(X), Math.round(Y), Math.round(Z)]);
  const reduced = far.length <= maxNetworkPoints ? far : Array.from({length: maxNetworkPoints},
    (_, index) => far[Math.round(index * (far.length - 1) / (maxNetworkPoints - 1))]);
  return JSON.stringify([pack(near), pack(reduced)]);
}

/** Decode a host snapshot that has already arrived as one replicated string. */
function decodeRoute(payload) {
  if (payload === emptyPayload) return emptyRoute;
  const [near, far] = JSON.parse(payload);
  if (!Array.isArray(near) || !Array.isArray(far) || near.length > 16 || far.length > maxNetworkPoints) return null;
  const unpack = points => points.map(([X, Y, Z]) => ({X, Y, Z}));
  const route = {near: unpack(near), far: unpack(far)};
  return route.near.every(isVector) && route.far.every(isVector) ? route : null;
}

/** Use the host's matched near/far snapshot, with local precise preview when no relay is present. */
function currentRoute(preview, player) {
  if (!preview.authority) {
    if (!name(preview.relay)) {
      // Replication loads the relay class when the host supplies it. A guest
      // with a stock host has no relay and needs only the local fine path.
      const cls = StaticFindObject(relayPath);
      if (name(cls)) preview.relay = call(statics, "GetActorOfClass", player, cls);
      preview.networkPayload = "";
    }
    if (name(preview.relay)) {
      const payload = call(preview.relay, "GetRouteSnapshot");
      if (typeof payload === "string" && payload) {
        if (payload !== preview.networkPayload) {
          try { preview.networkRoute = decodeRoute(payload); }
          catch { preview.networkRoute = null; }
          preview.networkPayload = payload;
          if (preview.networkRoute && !preview.received) {
            preview.received = true;
            print("[MollyRoutePreview] Using the host's scanner route");
          }
        }
        if (preview.networkRoute) return preview.networkRoute;
      }
    }
  }
  const route = readRoute(preview);
  if (preview.authority && name(preview.relay)) {
    const payload = route === emptyRoute ? emptyPayload : encodeRoute(route);
    if (payload !== preview.networkPayload) {
      call(preview.relay, "SetRouteSnapshot", payload);
      preview.networkPayload = payload;
    }
  }
  return route;
}

/** Retire the local preview while its world is still active. */
function clear() {
  const previous = active;
  active = null;
  if (previous?.authority && name(previous.relay)) {
    try { call(previous.relay, "K2_DestroyActor"); }
    catch (error) { print("[MollyRoutePreview] Could not retire the network preview: " + String(error)); }
  }
  if (!previous?.bridge || name(previous.bridge) !== previous.bridgeName) return;
  try {
    previous.presentation?.detach();
  } finally {
    call(previous.bridge, "K2_DestroyActor");
  }
}

/** Poll the local game state and publish one complete geometry snapshot. */
function update() {
  const peer = mission();
  if (!peer) return outsideMissionInterval;
  // World teardown retires the actor and components in the outgoing world.
  if (!peer.stateName) {
    active = null;
    return outsideMissionInterval;
  }
  if (active && (active.stateAddress !== peer.stateAddress || active.stateName !== peer.stateName)) active = null;
  if (active?.finished) {
    if (active.podName === peer.podName) return idleInterval;
    active = null;
  }
  // Keep the same watcher when the escape pod arrives. The first return request
  // may already have been submitted by the time this timer sees the pod.
  if (active && (name(active.molly) !== active.mollyName || name(active.bridge) !== active.bridgeName)) clear();

  let molly = active?.molly;
  if (!molly) {
    const cls = StaticFindObject(mollyClass);
    if (!name(cls)) return idleInterval;
    molly = call(statics, "GetActorOfClass", peer.player, cls);
  }
  const mollyName = name(molly);
  if (!mollyName) return idleInterval;
  if (peer.podName && name(call(molly, "GetAttachParentActor")) === peer.podName) {
    try {
      clear();
    } finally {
      // Keep only the completed extraction's identity until the next pod or world.
      active = { stateAddress: peer.stateAddress, stateName: peer.stateName, podName: peer.podName, finished: true };
    }
    return idleInterval;
  }
  if (!active) {
    const system = StaticFindObject("/Script/Engine.Default__KismetSystemLibrary");
    extractionOnly ??= /(?:^|\s)-MollyExtractionOnly(?:\s|$)/i.test(CallFunction(system, "GetCommandLine"));
    const authority = call(system, "IsServer", peer.player);
    const bridge = spawnRouteActor(peer.player, "BP_RoutePreview");
    try {
      SetProperty(bridge, "SourceMolly", molly);
      SetProperty(bridge, "RouteState", -3);
      SetProperty(bridge, "CaptureCoarse", authority ? 1 : 0);
      active = { bridge, bridgeName: name(bridge), authority, molly, mollyName,
        stateName: peer.stateName, stateAddress: peer.stateAddress,
        coarseRevision: -1, coarsePoints: [], coarseJoin: 0, sawRoute: false };
      print("[MollyRoutePreview] Preview initialized for " + (extractionOnly ? "extraction" : "all movement"));
    } catch (error) {
      if (name(bridge)) call(bridge, "K2_DestroyActor");
      throw error;
    }
    if (authority && !call(system, "IsStandalone", peer.player)) {
      try { active.relay = spawnRouteActor(peer.player, relayClass); }
      catch (error) { print("[MollyRoutePreview] Could not start the network preview: " + String(error)); }
    }
  }
  // The launch option is local. A listen host still supplies both layers to guests.
  const visible = !extractionOnly || !!peer.podName;
  const route = visible || active.authority ? currentRoute(active, peer.player) : emptyRoute;
  const walking = route.near.length >= 2;
  const interval = walking || peer.podName ? activeInterval : restingInterval;
  if (!visible) {
    if (active.renderedRoute) active.presentation.detach();
    active.renderedRoute = null;
    return interval;
  }
  active.presentation ??= makePresentation(active.bridge);
  if (walking && !active.sawRoute) {
    active.sawRoute = true;
    print("[MollyRoutePreview] Received a moving route");
  }
  if (!walking) active.presentation.prepare();
  if (route !== active.renderedRoute) {
    active.presentation.render(geometry(route.near, route.far));
    active.renderedRoute = route;
  }
  return interval;
}

/** Keep errors local to the preview and retry safely when the required objects return. */
function tick() {
  let delay = idleInterval;
  try {
    delay = update();
    lastError = "";
  } catch (error) {
    const message = String(error);
    if (message !== lastError) print("[MollyRoutePreview] " + message);
    lastError = message;
  }
  timer = setTimeout(runTick, delay);
}

/** Run one discovery pass and let it schedule the next world-specific interval. */
function runTick() {
  try {
    if (typeof __withExecBudget === "function") __withExecBudget(1500, tick);
    else tick();
  } catch (error) {
    print("[MollyRoutePreview] Preview timer: " + String(error));
    timer = setTimeout(runTick, idleInterval);
  }
}

/** Start discovery as soon as a playable map is reported. */
function mapLoaded(event) {
  if (event.error || !playableMap.test(event.map)) return;
  clearTimeout(timer);
  timer = setTimeout(runTick, 0);
}

timer = setTimeout(runTick, startupDelay);
if (typeof RegisterLoadMapPostHook === "function") {
  try { RegisterLoadMapPostHook(mapLoaded); } catch (error) {
    print("[MollyRoutePreview] LoadMap hook unavailable: " + String(error));
  }
}
