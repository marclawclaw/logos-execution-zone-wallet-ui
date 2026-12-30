// The backend runs as the core module phi_lez_wallet_ui_backend ("backend": "module"):
// it is loaded and restricted to this app, and the view is connected to it
// (no wallet is configured, so nothing reaches lez_core here). Run with `nix run .#ui-tests`.
import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

const APP = "phi_lez_wallet_ui";
const BACKEND = `${APP}_backend`;

function sessionLog() {
  const logs = join(process.env.BASECAMP_TEST_USER_DIR, "logs");
  const file = readdirSync(logs).filter((f) => /^basecamp_.*\.log$/.test(f)).sort().pop();
  if (!file) throw new Error(`no session log in ${logs}`);
  return readFileSync(join(logs, file), "utf8");
}

// Evaluated in the context of the object, so the view's ids resolve. The view's
// root is found by its own property: it sets no objectName.
async function evalOn(app, property, expression) {
  const match = ((await app.findByProperty(property)).matches ?? [])[0];
  if (!match) throw new Error(`no object with ${property}`);
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(res.error);
  return res.result;
}

test("backend module: the view is connected to it", async (app) => {
  let v;
  await app.waitFor(async () => {
    v = await evalOn(app, "publicAccountModel", "root.backend.isStartupResolved");
    if (!(v === true)) throw new Error(`root.backend.isStartupResolved: ${v}`);
  }, { timeout: 60000, interval: 500, description: "the view to reach the backend" });
});

// metadata.json's lez_networks, read at start from the backend's own copy (the builder ships it),
// at the path its log line names: ui-tests copy each test file into the store on its own.
test("backend module: the network presets come from the backend's metadata.json", async (app) => {
  const lines = sessionLog().split("\n");
  const read = lines.map((l) => l.match(/lez_networks read from (\S+\/metadata\.json) /)).find(Boolean);
  if (!read) throw new Error("no line saying the presets were read");
  const networks = JSON.parse(readFileSync(read[1], "utf8")).lez_networks;
  const urls = JSON.parse(await evalOn(app, "publicAccountModel",
    "JSON.stringify({ testnet: root.backend.testnetUrl, devnet: root.backend.devnetUrl })"));
  if (urls.testnet !== networks.testnet.sequencer) throw new Error(`testnetUrl: ${urls.testnet}`);
  if (urls.devnet !== networks.devnet.sequencer) throw new Error(`devnetUrl: ${urls.devnet}`);
  if (!lines.some((l) => l.includes("lez_networks read from") && l.includes(networks.testnet.channel_id)))
    throw new Error("no line saying the presets were read, with testnet's channel");
  const hit = lines.find((l) => l.includes("lez_networks.") || l.includes("no network presets"));
  if (hit) throw new Error(`warned: ${hit}`);
});

test("backend module: loaded as a core module, restricted to the app", async () => {
  const log = sessionLog();
  const restricted = log.indexOf(`Restricted ${BACKEND} to ${APP}`);
  const loaded = log.indexOf(`Module loaded: ${BACKEND}`);
  if (restricted < 0) throw new Error("no restriction line in the session log");
  if (loaded < 0) throw new Error("no load line for the backend in the session log");
  if (restricted > loaded) throw new Error("the backend was loaded before its restriction");
});

test("backend module: no ui-host deprecation for the app", async () => {
  const hit = sessionLog().split("\n").find((l) => l.includes("DEPRECATED") && l.includes(APP));
  if (hit) throw new Error(`deprecation logged: ${hit}`);
});

test("backend module: no stopped panel", async (app) => {
  const res = await app.findByProperty("objectName", "appStopped.root");
  const shown = (res.matches ?? []).filter((m) => m.visible !== false);
  if (shown.length) throw new Error("the app's stopped panel is shown");
});

// Two clients for one dependency each mint a token, and the dependency keeps one per caller:
// the other's calls are refused, all along. A call made as the backend loads can be refused
// once too, before lez_core has learnt its token (Basecamp's startup race, #627); the SDK takes
// a new token and sends it again, so each of those must have its retry, and nothing after.
test("backend module: no call refused for a stale token", async (app) => {
  const refused = (l) => /auth token not recognized|rejecting unauthorized call/.test(l);
  const atLoad = sessionLog().split("\n");
  const refusals = atLoad.filter(refused);
  const retries = atLoad.filter((l) => l.includes(`[${BACKEND}]`) && l.includes("re-exchanging and retrying once"));
  if (refusals.length > retries.length)
    throw new Error(`refused without a retry: ${refusals.join(" | ")}`);
  // A call to lez_core after load: a stale token is refused here again.
  await evalOn(app, "publicAccountModel", `(root.backend.getBalance("${"00".repeat(32)}", true), true)`);
  await new Promise((r) => setTimeout(r, 3000));
  const hit = sessionLog().split("\n").slice(atLoad.length).find(refused);
  if (hit) throw new Error(`refused after load: ${hit}`);
});

run();
