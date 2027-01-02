// The LEZ app's intents through intents_module, from its backend (phi_lez_wallet_ui_backend). The
// fixture app lez_intent_probe (tests/fixtures/intent-probe) asks for lez.choose_deposit_account;
// the chooser offers the LEZ app, it is picked, the person picks an account in the app's dialog,
// and the probe reads the answer; without a deposit channel it is refused. The same for
// lez.accounts.select (LIP 601): nothing is chosen to start with, the receipt names only the account
// picked, and a request for another network, or one that is malformed, is refused. And for
// lez.accounts.automate: the sheet says what is asked, and with no module there to take the grant nothing is
// granted, which Settings keeps saying until the module confirms. lez.tokens.watch is
// refused the same way, and for a token that isn't on the chain. The other way round,
// the LEZ app's backend asks for blockchain.receive_address and blockchain.bridge, the probe
// answers them, and the view shows the outcome; basecamp.apps.launch goes to Basecamp itself. ui-tests open the probe beside this
// app with --intents-attention immediate (see flake.nix), so a request opens without a click.
// Run with `nix run .#ui-tests`.
import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

const APP = "phi_lez_wallet_ui";
const PROBE = "lez_intent_probe";
const HEX = "ab".repeat(32);
// The deposit channel set for Local in the tests that need one: Local ships none.
const CHANNEL = "01".repeat(32);
// The public account the person picked in the deposit test, for the bridge test.
let picked = "";

function sessionLog() {
  const logs = join(process.env.BASECAMP_TEST_USER_DIR, "logs");
  const file = readdirSync(logs).filter((f) => /^basecamp_.*\.log$/.test(f)).sort().pop();
  if (!file) throw new Error(`no session log in ${logs}`);
  return readFileSync(join(logs, file), "utf8");
}

// Base58 as the deposit code is spelled (Bitcoin's alphabet), to check the answer independently.
function base58(hex) {
  const A = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
  let n = BigInt("0x" + hex);
  let out = "";
  while (n > 0n) { out = A[Number(n % 58n)] + out; n /= 58n; }
  for (let i = 0; i < hex.length && hex.slice(i, i + 2) === "00"; i += 2) out = "1" + out;
  return out;
}

// Evaluated in the context of the object, so the ids of its file resolve.
async function evalOn(app, property, value, expression) {
  const res0 = value === undefined ? await app.findByProperty(property)
                                   : await app.inspector.send("findByProperty", { property, value });
  const match = (res0.matches ?? [])[0];
  if (!match) throw new Error(`no object with ${property}${value === undefined ? "" : "=" + value}`);
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(res.error);
  return res.result;
}
const probe = (app, expression) => evalOn(app, "objectName", "probe.root", expression);
// The LEZ view's root, found by its own property: it sets no objectName.
const wallet = (app, expression) => evalOn(app, "publicAccountModel", undefined, expression);
const named = (app, name, expression) => evalOn(app, "objectName", name, expression);

function expectEqual(actual, expected, what) {
  if (actual !== expected) throw new Error(`${what}: expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`);
}

// The chooser for `intent` offers `provider`, and it is picked.
async function choose(app, intent, provider) {
  await app.waitFor(async () => {
    const shown = await named(app, "intentChooserConfirm",
      `JSON.stringify({ visible: root.visible, intent: d.intentName, offered: d.providers.map(function (p) { return p.moduleName }) })`);
    const s = JSON.parse(shown);
    if (!s.visible || s.intent !== intent || !s.offered.includes(provider))
      throw new Error(`${shown}; the probe: ${await probe(app, "backend.outcome")}`);
  }, { timeout: 20000, interval: 250, description: `the chooser for ${intent} offering ${provider}` });
  await named(app, "intentChooserConfirm", `d.answer("${provider}")`);
}

// What the probe was delivered, once it has `n` deliveries.
async function delivered(app, n) {
  let d = {};
  await app.waitFor(async () => {
    d = JSON.parse((await probe(app, "backend.deliveredJson")) || "{}");
    if ((d.n || 0) < n) throw new Error(JSON.stringify(d));
  }, { timeout: 20000, interval: 250, description: `delivery ${n} to the probe` });
  return d;
}
async function deliveries(app) {
  return JSON.parse((await probe(app, "backend.deliveredJson")) || "{}").n || 0;
}

// The probe's answer, once it has one.
async function probeAnswer(app) {
  let outcome = "";
  await app.waitFor(async () => {
    outcome = await probe(app, "backend.outcome");
    if (outcome === "asking" || outcome === "waiting") throw new Error(outcome);
  }, { timeout: 30000, interval: 250, description: "the probe's answer" });
  return { outcome, data: JSON.parse((await probe(app, "backend.resultJson")) || "{}") };
}

// The view's Choose in Blockchain app answer, once its count passes `after`.
async function receiveAddressAnswer(app, after) {
  let a = null;
  await app.waitFor(async () => {
    a = JSON.parse(await wallet(app, "JSON.stringify(root.receiveAddressAnswer)") || "null");
    if (!a || a.n <= after) throw new Error(JSON.stringify(a));
  }, { timeout: 20000, interval: 250, description: "the view to hear the answer" });
  return a;
}
const answersSoFar = async (app) =>
  (JSON.parse(await wallet(app, "JSON.stringify(root.receiveAddressAnswer)") || "null") || { n: 0 }).n;

test("intents: the LEZ app and the probe are up", async (app) => {
  await app.waitFor(async () => {
    if (await wallet(app, "root.ready && root.backend.isStartupResolved") !== true) throw new Error("the LEZ app");
    if (await probe(app, "ready") !== true) throw new Error("the probe");
  }, { timeout: 60000, interval: 500, description: "both views and their backends" });
});

test("intents: blockchain.receive_address asked by the backend; the key reaches the view", async (app) => {
  const before = await answersSoFar(app);
  const n = await deliveries(app);
  await probe(app, `backend.answerWith("", ${JSON.stringify(JSON.stringify({ address: "0x" + HEX.toUpperCase(), label: "Mining" }))})`);
  await wallet(app, "root.backend.askReceiveAddress()");
  await choose(app, "blockchain.receive_address", PROBE);
  const d = await delivered(app, n + 1);
  expectEqual(d.intent, "blockchain.receive_address", "the intent delivered");
  expectEqual(d.requester, `${APP}_backend`, "the requester: the app's backend, not its view");
  const a = await receiveAddressAnswer(app, before);
  expectEqual(a.outcome, "ok", "the outcome");
  expectEqual(a.address, HEX, "the key, lowercase without 0x");
  expectEqual(a.label, "Mining", "the label");
});

test("intents: blockchain.receive_address answered with something that isn't a key is refused", async (app) => {
  const before = await answersSoFar(app);
  await probe(app, `backend.answerWith("", ${JSON.stringify(JSON.stringify({ address: "not a key" }))})`);
  await wallet(app, "root.backend.askReceiveAddress()");
  await choose(app, "blockchain.receive_address", PROBE);
  const a = await receiveAddressAnswer(app, before);
  expectEqual(a.outcome, "bad_answer", "the outcome");
  expectEqual(a.address, "", "no key");
});

test("intents: blockchain.receive_address cancelled by the provider", async (app) => {
  const before = await answersSoFar(app);
  await probe(app, `backend.answerWith("cancelled", "")`);
  await wallet(app, "root.backend.askReceiveAddress()");
  await choose(app, "blockchain.receive_address", PROBE);
  expectEqual((await receiveAddressAnswer(app, before)).outcome, "cancelled", "the outcome");
});

// The view outlives a connection to the backend. Connected again, an outcome that ended meanwhile
// shows; to a backend that came back and counts from 1 again, its outcomes show. What the backend
// held before the view was first connected doesn't.
test("intents: ask outcomes show after the view is connected again", async (app) => {
  const r = JSON.parse(await wallet(app, `(function () {
      const out = {}
      const held = root.backend.askOutcomes
      if (!held.instance) return JSON.stringify({ error: "no instance in askOutcomes" })
      const last = held["blockchain.receive_address"] || { n: 0 }
      const before = root.receiveAddressAnswer ? root.receiveAddressAnswer.n : 0
      // The same backend: one more ended while the view wasn't connected.
      const meanwhile = Object.assign({}, held)
      meanwhile["blockchain.receive_address"] = { n: last.n + 1, outcome: "cancelled", data: {} }
      asks.attach(meanwhile)
      out.meanwhile = (root.receiveAddressAnswer ? root.receiveAddressAnswer.n : 0) - before
      out.outcome = root.receiveAddressAnswer ? root.receiveAddressAnswer.outcome : ""
      // A backend that came back: its first outcome.
      bridgeIn.setNote("", false)
      asks.attach({ instance: "a-backend-that-came-back", "blockchain.bridge": { n: 1, outcome: "unavailable", data: {} } })
      out.cameBack = bridgeIn.note
      // A view connected for the first time.
      bridgeIn.setNote("", false)
      asks.connectedBefore = false
      asks.attach({ instance: "another-backend", "blockchain.bridge": { n: 5, outcome: "cancelled", data: {} } })
      out.first = bridgeIn.note
      out.firstShown = asks.shown["blockchain.bridge"]
      // The real backend's again, as found.
      asks.connectedBefore = false
      asks.attach(root.backend.askOutcomes)
      return JSON.stringify(out)
  })()`));
  if (r.error) throw new Error(r.error);
  expectEqual(r.meanwhile, 1, "outcomes shown that ended meanwhile");
  expectEqual(r.outcome, "cancelled", "the outcome that ended meanwhile");
  if (!/isn't installed/.test(r.cameBack)) throw new Error(`a backend that came back: "${r.cameBack}"`);
  expectEqual(r.first, "", "an outcome from before the view");
  expectEqual(r.firstShown, 5, "the outcome counted as shown");
});

test("intents: blockchain.bridge isn't asked for an account this wallet doesn't hold", async (app) => {
  const n = await deliveries(app);
  await wallet(app, `bridgeIn.request("${HEX}", "")`);
  await app.waitFor(async () => {
    const note = await wallet(app, "bridgeIn.note");
    if (!/Couldn't read this account's key/.test(note)) throw new Error(note);
  }, { timeout: 10000, interval: 250, description: "the no-target note" });
  await new Promise((r) => setTimeout(r, 1000));
  expectEqual(await deliveries(app), n, "deliveries to the probe");
});

test("intents: basecamp.apps.launch goes to Basecamp from the backend", async (app) => {
  await wallet(app, "explorerStore.launchBlockchainApp()");
  await app.waitFor(async () => {
    if (!/basecamp\.apps\.launch asked: ok/.test(sessionLog())) throw new Error("not answered yet");
  }, { timeout: 20000, interval: 500, description: "Basecamp to answer basecamp.apps.launch" });
});

// lez_core makes it offline; the sequencer (localhost) needn't answer. It opens once made.
// A request that comes before the wallet is open waits for it. The view shows it as soon as the
// wallet reads as open, as after an unlock, so by then the network and its deposit channel are
// known: on testnet the wallet's first reads take seconds, and the request was refused for want
// of a channel. The wallet is made here, on Local, with a channel.
test("intents: lez.choose_deposit_account asked before the wallet is open is shown once it opens", async (app) => {
  await wallet(app, `(function () {
    const seen = Qt.createQmlObject('import QtQuick; QtObject { objectName: "lezTestAtOpen"; property string atOpen: "" }', root, "lezTestAtOpen")
    root.backend.isWalletOpenChanged.connect(seen, function () {
      if (!root.backend.isWalletOpen || seen.atOpen !== "") return
      seen.atOpen = JSON.stringify({ network: root.backend.networkKey, channel: root.backend.depositChannelId })
      d.updateStack(true)
    })
    return true
  })()`);
  await probe(app, `backend.ask("lez.choose_deposit_account", "{}")`);
  await choose(app, "lez.choose_deposit_account", APP);
  await app.waitFor(async () => {
    if (await wallet(app, "root.backend.depositRequest") === "") throw new Error("not taken yet");
  }, { timeout: 20000, interval: 250, description: "the request, held" });
  expectEqual(await wallet(app, "receiveDepositDialog.visible"), false, "the dialog with no wallet open");

  await wallet(app, `root.backend.createNew("ui-tests-passphrase", root.backend.localhostUrl, "${CHANNEL}"), true`);
  let atOpen = "";
  await app.waitFor(async () => {
    atOpen = await named(app, "lezTestAtOpen", "atOpen");
    if (!atOpen) throw new Error("not open yet");
  }, { timeout: 180000, interval: 500, description: "the wallet made and open" });
  const s = JSON.parse(atOpen);
  expectEqual(s.network, "local", "the network when the wallet read as open");
  expectEqual(s.channel, CHANNEL, "the deposit channel when the wallet read as open");
  await app.waitFor(async () => {
    if (await wallet(app, "receiveDepositDialog.visible") !== true)
      throw new Error(`not shown; the probe: ${await probe(app, "backend.outcome")}`);
  }, { timeout: 20000, interval: 250, description: "the Receive a deposit dialog" });
  await named(app, "receiveDepositCancel", "clicked()");
  expectEqual((await probeAnswer(app)).outcome, "error: cancelled", "the probe's outcome");
});

test("intents: a new wallet, with a public account", async (app) => {
  await app.waitFor(async () => {
    if (await wallet(app, "root.backend.isWalletOpen && root.publicAccountModel.rowCount() > 0") !== true)
      throw new Error("no open wallet with a public account");
  }, { timeout: 180000, interval: 1000, description: "the wallet made and open, with a public account" });
  // Made behind the welcome screen's back: show the app, as its own create flow does once the
  // phrase is acknowledged. A deposit request waits until then.
  await wallet(app, "(function () { d.updateStack(d.isWalletOpen); return true })()");
  await app.waitFor(async () => {
    if (await wallet(app, "d.appShown && root.networkKey === 'local'") !== true) throw new Error("not shown yet");
  }, { timeout: 20000, interval: 250, description: "the app shown, on Local" });
  // Local ships no deposit channel; one an earlier run saved is cleared.
  await wallet(app, `(root.backend.setDepositChannel(""), true)`);
  await app.waitFor(async () => {
    if (await wallet(app, "root.backend.depositChannelId") !== "") throw new Error("a channel is set");
  }, { timeout: 10000, interval: 250, description: "no channel for Local" });
});

// The first public account's id (hex), from Send's From list.
async function firstPublicAccount(app) {
  await wallet(app, `root.currentTab = "send"`);
  let id = "";
  await app.waitFor(async () => {
    id = await named(app, "lezSendFrom", "fromCombo.count > 0 ? String(fromCombo.valueAt(0)) : ''");
    if (!/^[0-9a-f]{64}$/.test(id)) throw new Error(`no public account yet: ${id}`);
  }, { timeout: 20000, interval: 250, description: "a public account" });
  return id;
}

// A deposit without a channel goes wherever the Blockchain app's own channel points, which on
// any network but its own never arrives here: the request is refused, and the view says why.
// Refused failed: a provider can't answer unavailable, which intents_module keeps for itself.
test("intents: lez.choose_deposit_account without a deposit channel is refused, and a notice says so", async (app) => {
  await probe(app, `backend.ask("lez.choose_deposit_account", "{}")`);
  await choose(app, "lez.choose_deposit_account", APP);
  expectEqual((await probeAnswer(app)).outcome, "error: failed", "the probe's outcome");
  expectEqual(await wallet(app, "receiveDepositDialog.opened"), false, "the account dialog");
  expectEqual(await wallet(app, "root.backend.depositRequest"), "", "nothing left waiting");
  const notice = await wallet(app, "d.noticeMessage");
  if (!new RegExp(`${PROBE} asked for an account to deposit into, but no deposit channel is set for Local`).test(notice))
    throw new Error(`no refusal shown: ${notice}`);
});

test("intents: blockchain.bridge isn't asked without a deposit channel", async (app) => {
  const n = await deliveries(app);
  const account = await firstPublicAccount(app);
  await wallet(app, `bridgeIn.request("${account}", "Savings")`);
  await app.waitFor(async () => {
    const note = await wallet(app, "bridgeIn.note");
    if (!/the deposit channel/.test(note)) throw new Error(note);
  }, { timeout: 10000, interval: 250, description: "the no-target note" });
  await new Promise((r) => setTimeout(r, 1000));
  expectEqual(await deliveries(app), n, "deliveries to the probe");
});

test("intents: Local's deposit channel, set in Settings", async (app) => {
  await wallet(app, `(root.backend.setDepositChannel("${CHANNEL}"), true)`);
  await app.waitFor(async () => {
    if (await wallet(app, "root.backend.depositChannelId") !== CHANNEL) throw new Error("not yet");
  }, { timeout: 10000, interval: 250, description: "the channel" });
});

// The first public account's id (hex), from the dialog's own picker.
async function pickerAccount(app) {
  return named(app, "receiveDepositAccount", "String(currentValue || '')");
}

test("intents: lez.choose_deposit_account, the person picks an account, the answer carries its deposit code", async (app) => {
  await probe(app, `backend.ask("lez.choose_deposit_account", "{}")`);
  await choose(app, "lez.choose_deposit_account", APP);
  await app.waitFor(async () => {
    const s = JSON.parse(await wallet(app, `JSON.stringify({ shown: depositPrompt.shown, opened: receiveDepositDialog.opened, who: receiveDepositDialog.requesterName })`));
    if (!s.opened || !s.shown) throw new Error(JSON.stringify(s));
    expectEqual(s.who, PROBE, "the asking app, named without _backend");
  }, { timeout: 20000, interval: 250, description: "the Receive a deposit dialog" });
  const account = await pickerAccount(app);
  if (!/^[0-9a-f]{64}$/.test(account)) throw new Error(`the picker's account: ${account}`);
  picked = account;
  await named(app, "receiveDepositConfirm", "clicked()");
  const { outcome, data } = await probeAnswer(app);
  expectEqual(outcome, "ok", "the probe's outcome");
  expectEqual(data.account_id_hex, account, "the account picked");
  expectEqual(data.account_id, base58(account), "its base58 id");
  if (!/^[0-9a-f]{64}$/.test(data.key_commitment_hex)) throw new Error(`key commitment: ${data.key_commitment_hex}`);
  expectEqual(data.deposit_code, base58("010000" + data.key_commitment_hex), "the deposit code");
  // Local's channel, as set in Settings.
  expectEqual(data.channel_id, CHANNEL, "the channel");
  await app.waitFor(async () => {
    if (await wallet(app, "receiveDepositDialog.opened || depositPrompt.shown.length > 0") !== false)
      throw new Error("still on screen");
  }, { timeout: 10000, interval: 250, description: "the dialog to close" });
});

test("intents: lez.choose_deposit_account, closing the dialog answers cancelled", async (app) => {
  await probe(app, `backend.ask("lez.choose_deposit_account", "{}")`);
  await choose(app, "lez.choose_deposit_account", APP);
  await app.waitFor(async () => {
    if (await wallet(app, "receiveDepositDialog.opened") !== true) throw new Error("not open");
  }, { timeout: 20000, interval: 250, description: "the dialog" });
  await named(app, "receiveDepositCancel", "clicked()");
  expectEqual((await probeAnswer(app)).outcome, "error: cancelled", "the probe's outcome");
  expectEqual(await wallet(app, "root.backend.depositRequest"), "", "nothing left waiting");
});

test("intents: blockchain.bridge carries this wallet's public account, its name, its deposit code and the channel", async (app) => {
  const n = await deliveries(app);
  await probe(app, `backend.answerWith("", "{}")`);
  const account = picked;
  if (!/^[0-9a-f]{64}$/.test(account)) throw new Error(`no public account from the deposit test: ${account}`);
  await wallet(app, `bridgeIn.request("${account}", "Savings")`);
  await choose(app, "blockchain.bridge", PROBE);
  const d = await delivered(app, n + 1);
  expectEqual(d.intent, "blockchain.bridge", "the intent delivered");
  expectEqual(d.requester, `${APP}_backend`, "the requester");
  expectEqual(d.params.account_id_hex, account, "the recipient");
  expectEqual(d.params.deposit_code, base58("010000" + d.params.key_commitment_hex), "the deposit code");
  expectEqual(d.params.label, "Savings", "the account's name");
  expectEqual(d.params.channel_id, CHANNEL, "the channel");
  await app.waitFor(async () => {
    const note = await wallet(app, "bridgeIn.note");
    if (!/Opened in the Blockchain app/.test(note)) throw new Error(note);
  }, { timeout: 20000, interval: 250, description: "the opened note" });
});

// ---- lez.accounts.select ----

const selectParams = (chain, effect = {}) => JSON.stringify({
  purpose: "Choose the account the curator acts as.",
  effect: { schema: "lez.accounts.v1", chain, kinds: ["public"], count: "one", ...effect },
});

// The Choose an account dialog, up for a request the probe asked.
async function selectDialogUp(app) {
  await app.waitFor(async () => {
    const s = JSON.parse(await wallet(app, `JSON.stringify({ shown: selectPrompt.shown, opened: selectAccountDialog.opened })`));
    if (!s.opened || !s.shown) throw new Error(`${JSON.stringify(s)}; the probe: ${await probe(app, "backend.outcome")}`);
  }, { timeout: 20000, interval: 250, description: "the Choose an account dialog" });
}
async function askSelect(app, params) {
  await probe(app, `backend.ask("lez.accounts.select", ${JSON.stringify(params)})`);
  await choose(app, "lez.accounts.select", APP);
}

test("intents: lez.accounts.select, nothing is chosen to start with, the receipt names only the account picked", async (app) => {
  await askSelect(app, selectParams("lez:local"));
  await selectDialogUp(app);
  expectEqual(await wallet(app, "selectAccountDialog.title"), `Choose an account for ${PROBE}`, "the title");
  expectEqual(await named(app, "selectAccountPurpose", "text"), `${PROBE} says: Choose the account the curator acts as.`, "the requester's words");
  expectEqual(await wallet(app, "selectAccountDialog.chosen.length"), 0, "accounts chosen before a pick");
  expectEqual(await named(app, "selectAccountConfirm", "enabled"), false, "Choose before a pick");
  const account = await named(app, "selectAccountRow0", "accountId");
  if (!/^[0-9a-f]{64}$/.test(account)) throw new Error(`the first row's account: ${account}`);
  await named(app, "selectAccountRow0", "clicked()");
  expectEqual(await named(app, "selectAccountConfirm", "enabled"), true, "Choose after a pick");
  await named(app, "selectAccountConfirm", "clicked()");
  const { outcome, data } = await probeAnswer(app);
  expectEqual(outcome, "ok", "the probe's outcome");
  expectEqual(data.state, "done", "the receipt's state");
  expectEqual(data.accounts.length, 1, "the accounts in the receipt");
  expectEqual(data.accounts[0].ref, `lez:local:${base58(account)}`, "the account's ref");
  expectEqual(data.accounts[0].kind, "public", "its kind");
  if (!/^[0-9a-f]{64}$/.test(data.effect)) throw new Error(`the effect digest: ${data.effect}`);
  expectEqual(JSON.stringify(data.disclosed), "[]", "disclosed");
  await app.waitFor(async () => {
    if (await wallet(app, "selectAccountDialog.opened || selectPrompt.shown.length > 0") !== false)
      throw new Error("still on screen");
  }, { timeout: 10000, interval: 250, description: "the dialog to close" });
});

// zXMR names its chain by its own network, and its regtest is a local chain.
test("intents: lez.accounts.select for lez:regtest is answered on that chain", async (app) => {
  await askSelect(app, selectParams("lez:regtest"));
  await selectDialogUp(app);
  const account = await named(app, "selectAccountRow0", "accountId");
  await named(app, "selectAccountRow0", "clicked()");
  await named(app, "selectAccountConfirm", "clicked()");
  const { outcome, data } = await probeAnswer(app);
  expectEqual(outcome, "ok", "the probe's outcome");
  expectEqual(data.accounts[0].ref, `lez:regtest:${base58(account)}`, "the account's ref");
});

test("intents: lez.accounts.select, closing the dialog answers cancelled", async (app) => {
  await askSelect(app, selectParams("lez:local"));
  await selectDialogUp(app);
  await named(app, "selectAccountCancel", "clicked()");
  expectEqual((await probeAnswer(app)).outcome, "error: cancelled", "the probe's outcome");
  expectEqual(await wallet(app, "root.backend.selectRequest"), "", "nothing left waiting");
});

test("intents: lez.accounts.select for another network is refused, and a notice says so", async (app) => {
  await askSelect(app, selectParams("lez:testnet"));
  expectEqual((await probeAnswer(app)).outcome, "error: failed", "the probe's outcome");
  expectEqual(await wallet(app, "selectAccountDialog.opened"), false, "the dialog");
  expectEqual(await wallet(app, "root.backend.selectRequest"), "", "nothing left waiting");
  const notice = await wallet(app, "d.noticeMessage");
  if (!new RegExp(`${PROBE} asked for an account on another network than Local`).test(notice))
    throw new Error(`no refusal shown: ${notice}`);
});

test("intents: lez.accounts.select for something else is a bad request, and never shown", async (app) => {
  await askSelect(app, selectParams("lez:local", { schema: "lez.address.v1" }));
  expectEqual((await probeAnswer(app)).outcome, "error: bad_request", "the probe's outcome");
  expectEqual(await wallet(app, "selectAccountDialog.opened"), false, "the dialog");
});

const automateParams = (account, more = {}) => JSON.stringify({
  purpose: "Register key images on time.", module: "no_such_module", account, program: HEX,
  instructions: ["register_deposit_key_image", "open_justification"], ...more });
async function askAutomate(app, params) {
  await probe(app, `backend.ask("lez.accounts.automate", ${JSON.stringify(params)})`);
  await choose(app, "lez.accounts.automate", APP);
}
async function automateSheetUp(app) {
  await app.waitFor(async () => {
    const s = JSON.parse(await wallet(app, `JSON.stringify({ shown: automatePrompt.shown, opened: automateAccountDialog.opened })`));
    if (!s.opened || !s.shown) throw new Error(`${JSON.stringify(s)}; the probe: ${await probe(app, "backend.outcome")}`);
  }, { timeout: 20000, interval: 250, description: "the automatic signing sheet" });
}

test("intents: lez.accounts.automate says what is asked, and Decline answers cancelled", async (app) => {
  const account = await firstPublicAccount(app);
  await askAutomate(app, automateParams(account));
  await automateSheetUp(app);
  expectEqual(await wallet(app, "automateAccountDialog.title"), "Let no_such_module sign by itself?", "the title");
  expectEqual(await named(app, "automateRequester", "text"), PROBE, "who asks");
  expectEqual(await named(app, "automateSteps", "text"), "register deposit key image, open justification", "the steps");
  expectEqual(await wallet(app, "automateAccountDialog.account.accountId"), account, "the account shown");
  await named(app, "automateDecline", "clicked()");
  expectEqual((await probeAnswer(app)).outcome, "error: cancelled", "the probe's outcome");
  expectEqual(await wallet(app, "root.backend.automationGrants.length"), 0, "grants");
});

test("intents: lez.accounts.automate, a module that isn't there is granted nothing, and is asked to confirm it", async (app) => {
  const account = await firstPublicAccount(app);
  await askAutomate(app, automateParams(account));
  await automateSheetUp(app);
  await named(app, "automateAllow", "clicked()");
  expectEqual((await probeAnswer(app)).outcome, "error: failed", "the probe's outcome");
  const grants = JSON.parse(await wallet(app, "JSON.stringify(root.backend.automationGrants)"));
  expectEqual(grants.length, 1, "grants listed");
  expectEqual(grants[0].state, "revoking", "its state");
  expectEqual(grants[0].account, account, "its account");
  await app.waitFor(async () => {
    if (await wallet(app, "automateAccountDialog.visible") !== false) throw new Error("still on screen");
    const notice = await wallet(app, "d.noticeMessage");
    if (!/no_such_module didn't answer, so this was taken back/.test(notice)) throw new Error(notice);
  }, { timeout: 10000, interval: 250, description: "the sheet to close, and the notice" });
});

test("intents: lez.accounts.automate for an account that isn't here is refused, and a notice says so", async (app) => {
  await askAutomate(app, automateParams("0f".repeat(32)));
  expectEqual((await probeAnswer(app)).outcome, "error: failed", "the probe's outcome");
  expectEqual(await wallet(app, "automateAccountDialog.visible"), false, "the sheet");
  const notice = await wallet(app, "d.noticeMessage");
  if (!new RegExp(`${PROBE} asked to sign with an account this wallet doesn't have`).test(notice))
    throw new Error(`no refusal shown: ${notice}`);
});

test("intents: lez.accounts.automate with a field it doesn't have is a bad request, and never shown", async (app) => {
  await askAutomate(app, automateParams(HEX, { expiresAt: 1 }));
  expectEqual((await probeAnswer(app)).outcome, "error: bad_request", "the probe's outcome");
  expectEqual(await wallet(app, "automateAccountDialog.visible"), false, "the sheet");
});

// ---- lez.tokens.watch ----

// Its dialog needs a token on a chain: tests/qml/tst_request_prompt.qml shows it without one.
const tokenParams = (fields = {}) => JSON.stringify({
  purpose: "Show your tokens by name.",
  token: { schema: "lez.token.v1", chain: "lez:local", definition: HEX, program: "cd".repeat(32),
    holdingProgram: "ef".repeat(32), symbol: "zXMR-1", decimals: 12, ...fields },
});
async function refusedToken(app, params, outcome, notice) {
  await probe(app, `backend.ask("lez.tokens.watch", ${JSON.stringify(params)})`);
  await choose(app, "lez.tokens.watch", APP);
  expectEqual((await probeAnswer(app)).outcome, `error: ${outcome}`, "the probe's outcome");
  expectEqual(await wallet(app, "listTokenDialog.opened"), false, "the dialog");
  expectEqual(await wallet(app, "root.backend.tokenRequest"), "", "nothing left waiting");
  if (notice) await app.waitFor(async () => {
    const shown = await wallet(app, "d.noticeMessage");
    if (!notice.test(shown)) throw new Error(`no refusal shown: ${shown}`);
  }, { timeout: 5000, interval: 250, description: "the notice" });
}

test("intents: lez.tokens.watch for a token that isn't on the chain is refused, and a notice says so", async (app) => {
  await refusedToken(app, tokenParams(), "failed", new RegExp(`${PROBE} asked to list zXMR-1, but there is no such token`));
});

test("intents: lez.tokens.watch for another network is refused, and a notice says so", async (app) => {
  await refusedToken(app, tokenParams({ chain: "lez:testnet" }), "failed",
    new RegExp(`${PROBE} asked to list a token on another network than Local`));
});

test("intents: lez.tokens.watch with half a decimal is a bad request, and never shown", async (app) => {
  await refusedToken(app, tokenParams({ decimals: 1.5 }), "bad_request");
});

run();
