// The LEZ app's own flows, driven through its views: the deposit channel, Settings, the Send
// form's From pick and fee retry, account creation and the account page. Run with `nix run .#ui-tests`.
//
// The run opens a wallet on a sequencer nothing answers at (127.0.0.1:3999): it is a
// "custom" network, so it has no deposit channel until one is set, and every chain call
// fails, which is what the refusal and retry cases need. The testnet path (the channel
// from metadata.json) is covered by doctests/wallet-ui-receive-deposit.test.yaml.
//
// The app keeps settings in QSettings (XDG_CONFIG_HOME): run it with HOME and the XDG
// directories pointed at a scratch folder.
import { resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

const SEQUENCER = "http://127.0.0.1:3999";
const CHANNEL = "01".repeat(32);

// Evaluated in the context of the object found, so that file's ids resolve. The top
// view sets no objectName: it is found by a property only it has (tabKeys).
async function evalOn(app, property, value, expression) {
  const res0 = value === undefined ? await app.findByProperty(property)
                                   : await app.inspector.send("findByProperty", { property, value });
  const match = (res0.matches ?? [])[0];
  if (!match) throw new Error(`no object with ${property}${value === undefined ? "" : "=" + value}`);
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(res.error);
  return res.result;
}
const onView = (app, expression) => evalOn(app, "tabKeys", undefined, expression);
const onNamed = (app, name, expression) => evalOn(app, "objectName", name, expression);
// The AppView instance, evaluated where the top view declares it: `appView` and the top
// view's ids resolve there.
const onAppView = (app, expression) => evalOn(app, "openAccountId", undefined, expression);

function expectEqual(actual, expected, what) {
  if (actual !== expected) throw new Error(`${what}: expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`);
}

async function until(app, what, fn, timeout = 60000) {
  await app.waitFor(async () => { if (!(await fn())) throw new Error(`not yet: ${what}`); },
                    { timeout, interval: 500, description: what });
}

// A wallet open on SEQUENCER, made once per run.
async function walletOpen(app) {
  await until(app, "the view and its backend", async () =>
    (await onView(app, "root.backend !== null && root.backend.isStartupResolved")) === true);
  if ((await onView(app, "d.isWalletOpen")) !== true) {
    await onView(app, `(function () {
        logos.watch(root.backend.createNew("ui-test-passphrase", "${SEQUENCER}", ""), function () {}, function () {})
        return true
    })()`);
    await until(app, "the wallet to open", async () => (await onView(app, "d.isWalletOpen")) === true, 120000);
  }
  // Opened behind the welcome screen's back: show the app, as its own create flow does.
  await onView(app, "(function () { d.updateStack(d.isWalletOpen); return true })()");
  await until(app, "the app's pages", async () => (await app.findByProperty("openAccountId")).matches?.length > 0);
  await until(app, "the network key", async () => (await onView(app, "root.networkKey")) === "custom");
}

// The first public account's id (hex), once the list has one.
async function firstPublicAccount(app) {
  await onView(app, `root.currentTab = "send"`);
  let id = "";
  await until(app, "a public account", async () => {
    id = await onNamed(app, "lezSendFrom", "fromCombo.count > 0 ? String(fromCombo.valueAt(0)) : ''");
    return /^[0-9a-f]{64}$/.test(id);
  });
  return id;
}

test("onboarding: a new wallet's recovery phrase stays full screen until it is acknowledged", async (app) => {
  await until(app, "the view and its backend", async () =>
    (await onView(app, "root.backend !== null && root.backend.isStartupResolved")) === true);
  if ((await onView(app, "d.isWalletOpen")) === true) return; // made by an earlier run: nothing to see
  await onView(app, `(function () {
      logos.watch(root.backend.createNew("ui-test-passphrase", "${SEQUENCER}", ""), function () {}, function () {})
      return true
  })()`);
  await until(app, "the wallet to open", async () => (await onView(app, "d.isWalletOpen")) === true, 120000);
  // Open, but the way in (where the phrase is shown) is still on screen: no frame, no app tabs.
  const before = JSON.parse(await onView(app, `JSON.stringify({ frame: root.frameShown, tabs: root.tabKeys })`));
  expectEqual(before.frame, false, "the frame before the phrase is acknowledged");
  expectEqual(before.tabs.join(","), "wallet,explorer", "the tabs before the phrase is acknowledged");
  await onView(app, "(function () { d.updateStack(d.isWalletOpen); return true })()");
  const after = JSON.parse(await onView(app, `JSON.stringify({ frame: root.frameShown, tab: root.currentTab })`));
  expectEqual(after.frame, true, "the frame once the app is shown");
  expectEqual(after.tab, "balance", "the tab once the app is shown");
});

test("networks: a custom sequencer has no deposit channel, and sync says why in words", async (app) => {
  await walletOpen(app);
  expectEqual(await onView(app, "root.backend.depositChannelId"), "", "the deposit channel");
  await until(app, "the unreachable sequencer to be reported", async () =>
    (await onView(app, "root.backend.syncProblem")) === 1);
  const words = await onView(app, "root.syncProblemShown");
  if (!words.includes(`Can't reach the sequencer at ${SEQUENCER}`)) throw new Error(`sync problem: ${words}`);
});

// The deposit intent's refusal without a channel, and what blockchain.bridge carries once one is
// set, are asked through intents_module: tests/intents.mjs.
test("bridge: without a channel there is no deposit target", async (app) => {
  await walletOpen(app);
  const account = await firstPublicAccount(app);
  await onView(app, `(function () { bridgeIn.request("${account}", "Savings"); return true })()`);
  await until(app, "the no-target note", async () =>
    /Couldn't read this account's key or the deposit channel yet/.test(await onView(app, "bridgeIn.note")), 10000);
  expectEqual(await onView(app, "bridgeIn.noteIsError"), true, "the note is an error");
});

test("settings: a malformed channel can't be saved; a valid one is kept and used", async (app) => {
  await walletOpen(app);
  await onView(app, `root.currentTab = "settings"`);
  await onNamed(app, "lezSettingsChannelField", `channelField.text = "not-a-channel"`);
  expectEqual(await onNamed(app, "lezSettingsChannelSave", "enabled"), false, "Save with a malformed channel");
  await onNamed(app, "lezSettingsChannelField", `channelField.text = "${CHANNEL.toUpperCase()}"`);
  expectEqual(await onNamed(app, "lezSettingsChannelSave", "enabled"), true, "Save with a valid channel");
  await onNamed(app, "lezSettingsChannelField", "root.depositChannelSaveRequested(d.typed)");
  await until(app, "the saved channel", async () => (await onView(app, "root.backend.depositChannelId")) === CHANNEL);
  await until(app, "the Saved line", async () => (await onNamed(app, "lezSettingsChannelSaved", "visible")) === true);
  const help = await onNamed(app, "lezSettingsChannel", "help");
  if (/off until it is set/.test(help)) throw new Error(`help still says the channel is unset: ${help}`);
  await onNamed(app, "lezSettingsChannelField", `channelField.text = "${"ab".repeat(32)}"`);
  expectEqual(await onNamed(app, "lezSettingsChannelSaved", "visible"), false, "Saved after editing again");
  await onNamed(app, "lezSettingsChannelField", `channelField.text = "${CHANNEL}"`);
});

test("send: a failed fee estimate is tried again on the refresh timer", async (app) => {
  await walletOpen(app);
  await onView(app, `root.currentTab = "send"`);
  await firstPublicAccount(app);
  // Any well-formed public address: the dry run fails at the unreachable sequencer.
  await onNamed(app, "lezSendTo", `toField.text = "${"1".repeat(32)}"`);
  await onNamed(app, "lezSendAmount", `amountField.text = "1"`);
  await until(app, "the estimate to fail", async () => (await onNamed(app, "lezSendFeeBlock", "d.estimateFailed")) === true, 90000);
  expectEqual(await onNamed(app, "lezSendFeeBlock", "feeRefreshTimer.running"), true, "the refresh after a failure");
  expectEqual(await onNamed(app, "lezSendButton", "enabled"), false, "Send without a clean estimate");
});

test("accounts: a new public account appears and Creating… clears; a failed one says so", async (app) => {
  await walletOpen(app);
  await onView(app, `root.currentTab = "balance"`);
  const before = await onView(app, "d.countOf(root.publicAccountModel)");
  await onAppView(app, "appView.createPublicAccountRequested()");
  expectEqual(await onView(app, "d.creatingPublicAccount"), true, "Creating… after the press");
  await until(app, "the new account", async () =>
    (await onView(app, "d.countOf(root.publicAccountModel)")) > before && (await onView(app, "d.creatingPublicAccount")) === false);
  // lez_core's "" for a create it couldn't make.
  const r = JSON.parse(await onView(app, `(function () {
      d.creatingPublicAccount = true
      d.createFailed(true, "")
      return JSON.stringify({ creating: d.creatingPublicAccount, notice: d.noticeMessage })
  })()`));
  expectEqual(r.creating, false, "Creating… after a failure");
  if (!/Couldn't create a public account/.test(r.notice)) throw new Error(`no failure shown: ${r.notice}`);
});

test("accounts: the search and the order find an account, and clearing brings the list back", async (app) => {
  await walletOpen(app);
  await onView(app, `root.currentTab = "balance"`);
  while ((await onView(app, "d.countOf(root.publicAccountModel)")) < 2) {
    const before = await onView(app, "d.countOf(root.publicAccountModel)");
    await onAppView(app, "appView.createPublicAccountRequested()");
    await until(app, "another account", async () => (await onView(app, "d.countOf(root.publicAccountModel)")) > before);
  }
  const onPanel = (expression) => onNamed(app, "lezAccountListBar", expression); // AccountsPanel.qml
  // The public accounts on screen, top to bottom.
  const shown = () => onPanel(`publicCard.list.children.filter(c => c.visible && c.accountId)
      .sort((a, b) => a.y - b.y).map(row => row.accountId).join(",")`);
  const shows = (what, ids) => until(app, what, async () => (await shown()) === ids.join(","), 10000);
  let wallet = [];
  await until(app, "the accounts", async () => {
    wallet = (await shown()).split(",").filter((id) => id);
    return wallet.length >= 2;
  });
  const first = wallet[0], last = wallet[wallet.length - 1];
  const between = wallet.slice(1, -1);
  const row = (id) => `publicCard.list.rowFor("${id}")`;
  const balances = JSON.parse(await onPanel(`JSON.stringify([${row(first)}.balance, ${row(last)}.balance])`));
  try {
    const address = await onPanel(`${row(last)}.address`);
    await onNamed(app, "lezAccountSearch", `text = "${address}"`);
    await shows("only the account searched for", [last]);
    await onNamed(app, "lezAccountSearch", `text = "no such account"`);
    await until(app, "No public accounts match.", async () => (await onNamed(app, "lezNoPublicMatch", "visible")) === true, 10000);
    await onNamed(app, "lezPublicClearFilters", "clicked()");
    await shows("every account again", wallet);
    // No chain answers here, so these two get balances of their own, one lepton apart.
    await onPanel(`(function () { ${row(first)}.balance = "9007199254740992"; ${row(last)}.balance = "9007199254740993"; return true })()`);
    await onNamed(app, "lezAccountSort", "currentIndex = 2");
    expectEqual(await onNamed(app, "lezAccountSort", "displayText"), "Balance", "the order");
    await shows("the largest balance first", [last, first, ...between]);
  } finally {
    await onPanel(`(function () { listBar.reset(); ${row(first)}.balance = "${balances[0]}"; ${row(last)}.balance = "${balances[1]}"; return true })()`);
  }
  await shows("the wallet's order again", wallet);
});

test("accounts: the account page's way back is the page header", async (app) => {
  await walletOpen(app);
  const account = await firstPublicAccount(app);
  await onAppView(app, `(function () { root.currentTab = "balance"; appView.openAccountId = "${account}"; return true })()`);
  await until(app, "the account page", async () => (await onNamed(app, "lezAccountPage", "visible")) === true);
  expectEqual(await onNamed(app, "lezAccountBack", "canGoBack"), true, "the header's back button");
  await onNamed(app, "lezAccountBack", "backRequested()");
  await until(app, "the list again", async () => (await onAppView(app, "appView.openAccountId")) === "");
});

// The texts under an item that say when a deposit arrives, each once, joined by newlines.
const textsUnder = (item) => `(function () {
  var out = [];
  function walk(it) {
    if (!it) return;
    if (typeof it.text === "string" && /arrive/i.test(it.text) && out.indexOf(it.text) < 0) out.push(it.text);
    for (var i = 0; i < it.children.length; i++) walk(it.children[i]);
  }
  walk(${item});
  return out.join("\\n");
})()`;

// LEZ credits a deposit once it sees it in a block, before L1 finality: the wait is minutes,
// and the 10 hours is when the deposit is final.
function saysMinutesThenFinal(texts, where) {
  if (!/within minutes/.test(texts)) throw new Error(`${where} doesn't say "within minutes": ${texts}`);
  if (!/final on the Logos Blockchain after about 10 hours/.test(texts))
    throw new Error(`${where} doesn't say when the deposit is final: ${texts}`);
  if (/several hours|about 10 hours\. Bridged tokens are credited only/.test(texts))
    throw new Error(`${where} still says the deposit takes hours: ${texts}`);
}

test("bridge: L1 → LEZ says LEZ usually credits a deposit within minutes", async (app) => {
  await walletOpen(app);
  await onView(app, `root.currentTab = "bridge"`);
  await onNamed(app, "lezBridgeDirection", "currentIndex = 1");
  await until(app, "the L1 → LEZ panel", async () => (await onNamed(app, "lezBridgeDeposit", "visible")) === true, 10000);
  saysMinutesThenFinal(await onNamed(app, "lezBridgeDeposit", textsUnder("root")), "L1 → LEZ");
});

test("bridge: the deposit account dialog says deposits usually arrive within minutes", async (app) => {
  await walletOpen(app);
  saysMinutesThenFinal(await onView(app, textsUnder("receiveDepositDialog.contentItem")), "the deposit account dialog");
});

// Last: it replaces the From list with a test model.
test("send: From is picked by balance once, and never moved after", async (app) => {
  await walletOpen(app);
  const A = "aa".repeat(32), B = "bb".repeat(32);
  const model = `Qt.createQmlObject('import QtQuick; ListModel { ListElement { accountId: "${A}"; name: "A"; balance: "" } ListElement { accountId: "${B}"; name: "B"; balance: "" } }', fromCombo)`;
  // Balances arrive: the larger one is picked, once.
  await onNamed(app, "lezSendFeeBlock", `(function () {
      toField.text = ""; amountField.text = ""
      fromCombo.model = ${model}
      fromCombo.model.setProperty(0, "balance", "5000")
      fromCombo.model.setProperty(1, "balance", "9000")
      return true
  })()`);
  await until(app, "the funded pick", async () => (await onNamed(app, "lezSendFeeBlock", "fromCombo.currentIndex")) === 1);
  // A later balance change makes A the largest: From stays on B.
  await onNamed(app, "lezSendFeeBlock", `fromCombo.model.setProperty(0, "balance", "90000")`);
  await new Promise((r) => setTimeout(r, 1000));
  expectEqual(await onNamed(app, "lezSendFeeBlock", "fromCombo.currentIndex"), 1, "From after a balance change");
  // A form that already has a recipient keeps the account shown, even before any balance.
  await onNamed(app, "lezSendFeeBlock", `(function () {
      toField.text = "someone"
      fromCombo.model = ${model}
      fromCombo.model.setProperty(1, "balance", "9000")
      return true
  })()`);
  await new Promise((r) => setTimeout(r, 1000));
  expectEqual(await onNamed(app, "lezSendFeeBlock", "fromCombo.currentIndex"), 0, "From with a recipient typed");
});

await run();
