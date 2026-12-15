// Run with Node 24. Simulate a guest going cave -> rig -> cave without a
// second LoadMap callback. Old wrappers still pass the loader's shallow check.
import assert from "node:assert/strict";
import test from "node:test";

test("guest resolves fresh route assets after returning to the rig", async () => {
  let round = 0;
  let timer;
  let player;
  let state;
  let molly;
  let relay;
  const assets = [];
  const previews = [];
  const errors = [];
  let spawnCalls = 0;
  let stripCalls = 0;
  const game = { IsValid: () => true, GetFullName: () => "GameEngine" };
  const object = (path, generation = round) => ({
    IsValid: () => true,
    GetFullName: () => path,
    GetAddress: () => generation,
    generation,
  });
  const engine = object("Engine", 0);
  const queue = () => { const next = timer; timer = null; next(); };
  globalThis.setTimeout = fn => { timer = fn; };
  globalThis.print = message => {
    if (!/Preview initialized|Using the host|Received a moving/.test(message)) errors.push(message);
  };
  globalThis.FindAllOf = () => [game];
  globalThis.StaticFindObject = path => path.includes("BP_RouteSync") ? relay?.cls :
    path.endsWith(".Default__BP_RoutePreview_C") ? object("Factory") :
    path.startsWith("/Game/MollyRoutePreview/") ? null : engine;
  globalThis.GetProperty = (obj, key) => {
    if (key === "LocalPlayers") return [engine];
    if (key === "PlayerController") return player;
    return obj[key];
  };
  globalThis.SetProperty = (obj, key, value) => { obj[key] = value; };
  globalThis.CallFunction = () => "";
  globalThis.__umgDispatchAsync = (obj, method, arg) => {
    if (method === "SetStaticMesh") assert.equal(arg.generation, round);
  };
  globalThis.__umgDispatchSync = (obj, method, ...args) => {
    switch (method) {
      case "GetGameState": return state;
      case "IsServer": return false;
      case "GetActorOfClass": return args[1] === engine ? molly : relay;
      case "GetAsset": {
        const path = args[0].ObjectPath;
        assert.ok(!path.includes("BP_RouteSync"));
        assets.push([round, path.split(".").at(-1)]);
        return object(path);
      }
      case "TrySpawnRouteActor":
        assert.equal(args[0], false);
        assert.equal(args[1], player);
        assert.equal(args[2].generation, round);
        if (++spawnCalls % 2) return null;
        previews.push(object("Preview" + round));
        return previews.at(-1);
      case "ReadMollyRoute": obj.RouteState = 0; break;
      case "TryAddRouteStrip":
        assert.equal(args[0], false);
        assert.equal(obj, previews.at(-1));
        return ++stripCalls % 2 ? null : object("Strip");
      case "GetRouteSnapshot": relay.read = true; return "[[],[]]";
    }
  };
  await import("../js/main.js");
  for (round = 1; round <= 2; ++round) {
    player = object("BP_PlayerController_SpaceRig_C LVL_Procedural:PersistentLevel.Old");
    queue();
    player = object("LVL_Procedural:PersistentLevel.Player");
    queue();
    player.Pawn = object("LVL_Procedural:PersistentLevel.Character");
    state = object("LVL_Procedural:PersistentLevel.State");
    molly = object("Molly");
    queue();
    queue();
    if (round === 2) {
      relay = { ...object("Relay"), cls: object("BP_RouteSync_C") };
      queue();
      assert.ok(relay.read);
    }
    player.Pawn = null;
    state = null;
    queue();
    player = object("LVL_SpaceRig:PersistentLevel.Player");
    queue();
  }
  assert.deepEqual(errors, []);
  assert.equal(spawnCalls, 4);
  assert.ok(stripCalls > 0 && stripCalls % 2 === 0);
  assert.deepEqual(previews.map(p => p.SourceMolly.generation), [1, 2]);
  assert.deepEqual(assets, [1, 2].flatMap(n => [[n, "BP_RoutePreview_C"], [n, "SM_RouteStrip"]]));
});
