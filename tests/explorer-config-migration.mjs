// The Explorer's sequencer config, saved while the backend ran in ui-host (that process's
// AppLocalDataLocation, Logos/ui-host), is copied once into the backend module's data folder and
// loaded from there. Run with `nix run .#ui-tests`.
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

// Set before the app starts: the app inherits this environment.
const MARKER = "http://localhost:18999";
const dataHome = mkdtempSync(join(tmpdir(), "lez-explorer-legacy-"));
process.env.XDG_DATA_HOME = dataHome;
const legacy = join(dataHome, "Logos", "ui-host");
mkdirSync(legacy, { recursive: true });
writeFileSync(join(legacy, "sequencer_config.json"), JSON.stringify({
  max_num_tx_in_block: 100, mempool_max_size: 100, block_create_timeout: "1h",
  retry_pending_blocks_timeout: "7s", metrics_listen_address: null,
  bedrock_config: { node_url: MARKER, channel_id: "04".repeat(32) },
  gossip: { listen_addr: "/ip4/127.0.0.1/udp/0/quic-v1", bootstrap_peers: [] },
}));

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

// The view's root, found by its own property: it sets no objectName.
async function onView(app, expression) {
  const match = ((await app.findByProperty("publicAccountModel")).matches ?? [])[0];
  if (!match) throw new Error("no view");
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(res.error);
  return res.result;
}

function filesUnder(dir) {
  const out = [];
  for (const e of readdirSync(dir)) {
    const p = join(dir, e);
    if (statSync(p).isDirectory()) out.push(...filesUnder(p));
    else out.push(p);
  }
  return out;
}

test("explorer config: the one the ui-host backend saved is loaded", async (app) => {
  let v;
  await app.waitFor(async () => {
    v = await onView(app, "root.backend ? root.backend.explorerConfigText : ''");
    if (!v) throw new Error("no config yet");
  }, { timeout: 60000, interval: 500, description: "the Explorer's config" });
  if (!v.includes(MARKER)) throw new Error(`the saved config wasn't loaded: ${v}`);
});

test("explorer config: copied into the backend's data folder, the old one left in place", async () => {
  // lez_core keeps a sequencer config of its own in its folder; the backend's is in its folder.
  const copies = filesUnder(join(process.env.BASECAMP_TEST_USER_DIR, "module_data", "phi_lez_wallet_ui_backend"))
    .filter((p) => p.endsWith("sequencer_config.json"));
  if (copies.length !== 1) throw new Error(`the backend's configs: ${JSON.stringify(copies)}`);
  if (!readFileSync(copies[0], "utf8").includes(MARKER)) throw new Error("the backend's config isn't the saved one");
  if (!readFileSync(join(legacy, "sequencer_config.json"), "utf8").includes(MARKER))
    throw new Error("the old config was changed");
});

run();
