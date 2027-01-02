// At a phone's width nothing on any screen of the LEZ app, or in its dialogs, reaches past the
// view's right edge, or past the bordered box it sits in; every dialog, menu and select is a bottom
// sheet; widened again, the dialogs are dialogs. Every test file shares one window size, so this
// narrows the view and its window's overlay itself. A wallet is made on the way, as a person does,
// at that width. The Explorer's pages get their data set on the ExplorerView, as
// tests/explorer-ui.mjs does, so they show without a chain. Run with `nix run .#ui-tests`.
import { resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

// What the app gets in a 390 px window beside Basecamp's sidebar.
const PHONE = 290;
// No two that answer a request are next to each other: with no request held, one closing closes the other.
const DIALOGS = ["selectAccountDialog", "setLabelDialog", "receiveDepositDialog", "nodeOfflineDialog",
  "listTokenDialog", "addTokenDialog"];
const hex = (c) => c.repeat(64);
// Base58 "WWWWWW" + 33 × "2" + "WWWW": the widest an account's shortened address and name get.
const WIDE_ACCOUNT = "078f358a100d571101a2626e40b85741932dab258d8961b8ab475df04830e4bb";

// Tokens at their widest: a u128's 39 digits in base units, and a listed one with a long symbol.
const TOKEN = { definition: "ab".repeat(32), definitionAddress: "WWWWWW" + "2".repeat(33) + "WWWW", program: "cd".repeat(32),
  programAddress: "WWWWWW" + "2".repeat(33) + "WWWW", holding: "ef".repeat(32), holdingProgram: "01".repeat(32),
  holdingProgramAddress: "WWWWWW" + "2".repeat(33) + "WWWW",
  key: "k", symbol: "", name: "W".repeat(64), decimals: -1, balance: "3".repeat(39), addedBy: "" };
const TOKENS = [TOKEN, { ...TOKEN, key: "l", symbol: "W".repeat(16), decimals: 30, addedBy: "a_module_with_a_long_name" }];

// Evaluated in the context of the object, so the ids of the file it is in resolve.
async function evalOn(app, objectName, expression) {
  const matches = (await app.findByProperty("objectName", objectName)).matches ?? [];
  if (!matches.length) throw new Error(`no ${objectName}`);
  const res = await app.inspector.send("evaluate", { objectId: matches[0].id, expression });
  if (res.error) throw new Error(`${objectName}: ${res.error}`);
  return res.result;
}
const view = (app, e) => evalOn(app, "lezWalletRoot", e);
const onboarding = (app, e) => evalOn(app, "lezOnboardingStepTitle", e);  // OnboardingView.qml
const pages = (app, e) => evalOn(app, "lezPageBalance", e);               // AppView.qml
const sendForm = (app, e) => evalOn(app, "lezSendTypeDescription", e);    // TransferTypesPanel.qml
const explorer = (app, e) => evalOn(app, "lezExplorerNav", e);            // ExplorerView.qml
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// The window's overlay, where dialogs, menus and selects open.
const OVERLAY = `(function () {
  function f(it) { for (var i = 0; i < it.children.length; i++) { var c = it.children[i];
    if (String(c).indexOf("QQuickOverlay") === 0) return c; var r = f(c); if (r) return r } return null }
  return f(root.Window.window.contentItem) })()`;

// The outermost visible items under `top` whose right edge passes the view's, or the right edge of
// the bordered box they sit in. A sideways scroller's content is its own, and so are a tab bar's tabs.
const pastTheEdge = (top) => `(function () {
  var out = [];
  function name(it) { return (it.objectName ? it.objectName + " " : "") + String(it).replace(/\\(0x.*$/, "").replace(/_QMLTYPE_\\d+/, ""); }
  function walk(it, limit, box) {
    if (!it || !it.visible || it.width <= 0 || it.opacity === 0) return;
    if (String(it).indexOf("QQuickItem(") === 0 && it.children.length === 0) return;
    var right = it.mapToItem(root, 0, 0).x + it.width;
    if (right > limit + 1) { out.push(name(it) + " to " + Math.round(right) + " past " + box + " at " + Math.round(limit)); return; }
    if (it.contentWidth !== undefined && it.flickableDirection !== undefined && it.contentWidth > it.width + 1) return;
    if (String(it).indexOf("LogosTabBar") === 0 || String(it).indexOf("PillTabBar") === 0) return;
    var bordered = it.border !== undefined && it.border.width > 0;
    for (var i = 0; i < it.children.length; i++)
      walk(it.children[i], bordered ? right : limit, bordered ? name(it) : box);
  }
  walk(${top}, root.width, "the view");
  return JSON.stringify(out);
})()`;

async function nothingPastTheEdge(app, what, top = "root") {
  let past = [];
  await app.waitFor(async () => {
    past = JSON.parse(await view(app, pastTheEdge(top)));
    if (past.length) throw new Error(past.join(", "));
  }, { timeout: 5000, interval: 250, description: `${what} inside the view` });
}

// The view and its window's overlay at `width`; 0 gives them their own widths back.
let full = null;
async function narrow(app, width) {
  if (full === null)
    full = JSON.parse(await view(app, `JSON.stringify({ view: root.width, overlay: ${OVERLAY}.width })`));
  const w = width || full.view, o = width || full.overlay;
  await view(app, `(function () { root.width = ${w}; ${OVERLAY}.width = ${o}; return true })()`);
  await sleep(300);
}

async function opened(app, dialog, sheet) {
  await view(app, `${dialog}.open()`);
  await app.waitFor(async () => {
    if (await view(app, `${dialog}.opened && ${dialog}.sheet === ${sheet}`) !== true)
      throw new Error(`${dialog}: sheet ${await view(app, `${dialog}.sheet`)}`);
  }, { timeout: 5000, interval: 100, description: `${dialog} ${sheet ? "as a sheet" : "as a dialog"}` });
}

async function setDialogsUp(app) {
  // What each needs to show something: a recipient for the name, a requester.
  await view(app, `(function () {
    setLabelDialog.accountId = "${"ab".repeat(32)}"; setLabelDialog.isPublic = true
    receiveDepositDialog.requesterName = "blockchain_ui"
    listTokenDialog.retarget("a_module_with_a_long_name", "${"W".repeat(64)}", "Testnet",
      Object.assign(${JSON.stringify(TOKENS[1])}, { others: ${JSON.stringify([TOKENS[1]])},
        replaces: { symbol: "${"W".repeat(16)}", decimals: 30, addedBy: "a_module_with_a_long_name", holdingProgramAddress: "M".repeat(44) } }))
    return true })()`);
}

test("narrow width: the view is up", async (app) => {
  await app.waitFor(async () => {
    if (await view(app, "root.ready && root.backend.isStartupResolved") !== true) throw new Error("not yet");
  }, { timeout: 60000, interval: 500, description: "the view and its backend" });
});

test("narrow width: beside a wide page the dialogs are dialogs", async (app) => {
  if (await view(app, "root.width") < 840) throw new Error("the test window is not a desktop's");
  await setDialogsUp(app);
  for (const dialog of DIALOGS) {
    await opened(app, dialog, false);
    await view(app, `${dialog}.close()`);
  }
});

test("narrow width: at a phone's width every onboarding step fits", async (app) => {
  await narrow(app, PHONE);
  if (await view(app, "root.backend.isWalletOpen") === true) return;  // a wallet from an earlier test
  await nothingPastTheEdge(app, "the welcome screen");
  for (const [what, set] of [
    ["setup: create", "setupStep.mode = 'new'; d.stepIndex = d.indexOf('setup')"],
    ["setup: open existing", "setupStep.mode = 'existing'"],
    ["setup: open existing, with an error", "root.openError = 'No config file at /home/someone/.local/share/lez/wallet/config.json.'"],
    ["network", "root.openError = ''; setupStep.mode = 'new'; d.goTo('network')"],
    ["password", "d.goTo('password')"],
    ["password, with an error", "root.createError = 'Failed to create the wallet at /home/someone/.local/share/lez/wallet.'"],
  ]) {
    await onboarding(app, `(function () { ${set}; return true })()`);
    await nothingPastTheEdge(app, `onboarding ${what}`);
  }
  await onboarding(app, "root.createError = ''; d.goTo('network'); true");
  await evalOn(app, "lezNetworkCustomCard", "picked()");
  await nothingPastTheEdge(app, "onboarding network, a custom sequencer");
  await evalOn(app, "lezNetworkLocalhostCard", "picked()");
});

test("narrow width: a wallet made at a phone's width, its recovery phrase included", async (app) => {
  if (await view(app, "root.backend.isWalletOpen") !== true) {
    await onboarding(app, "d.goTo('password'); true");
    await evalOn(app, "lezCreatePasswordField", "text = 'narrow-width-pass'");
    await evalOn(app, "lezCreateConfirmField", "text = 'narrow-width-pass'");
    await evalOn(app, "lezOnboardingAdvanceButton", "clicked()");
    await app.waitFor(async () => {
      if (await onboarding(app, "d.step") !== "keys") throw new Error("not yet");
    }, { timeout: 180000, interval: 1000, description: "the recovery phrase" });
    // Checked, then the wallet opened whatever was found, so the tests after this one still run.
    const problems = [];
    for (const [what, step] of [["the recovery phrase", null], ["the recovery phrase, acknowledged", "checked = true"]]) {
      if (step) await evalOn(app, "lezPhraseAcknowledgeCheckbox", step);
      try { await nothingPastTheEdge(app, what); } catch (e) { problems.push(e.message); }
    }
    await evalOn(app, "lezOnboardingAdvanceButton", "clicked()");
    await app.waitFor(async () => {
      if (await view(app, "root.backend.isWalletOpen") !== true) throw new Error("not open");
    }, { timeout: 60000, interval: 500, description: "the wallet open" });
    if (problems.length) throw new Error(problems.join("; "));
  }
  await app.waitFor(async () => {
    if (await view(app, "root.backend.isWalletOpen && root.publicAccountModel.rowCount() > 0") !== true)
      throw new Error("no open wallet with a public account");
  }, { timeout: 60000, interval: 500, description: "the wallet" });
});

test("narrow width: a second public account, so the lists can be searched", async (app) => {
  if (await view(app, "root.publicAccountModel.rowCount()") > 1) return;
  await view(app, "(function () { logos.watch(root.backend.createAccountPublic(), function () {}, function () {}); return true })()");
  await app.waitFor(async () => {
    if (!(await view(app, "root.publicAccountModel.rowCount()") > 1)) throw new Error("not yet");
  }, { timeout: 60000, interval: 500, description: "the second account" });
});

test("narrow width: at a phone's width every tab fits", async (app) => {
  await narrow(app, PHONE);
  await view(app, "root.currentTab = 'balance'; true");
  for (const name of ["lezAccountSearch", "lezAccountSort", "lezAccountHideEmpty"])
    await app.waitFor(async () => {
      if (await evalOn(app, name, "visible && width > 0 && height > 0") !== true) throw new Error("not shown");
    }, { timeout: 5000, interval: 250, description: `${name} on the Accounts tab` });
  await nothingPastTheEdge(app, "Accounts");
  await evalOn(app, "lezAccountSearch", "text = 'no such account'");
  try {
    await app.waitFor(async () => {
      if (await evalOn(app, "lezNoPublicMatch", "visible") !== true) throw new Error("not yet");
    }, { timeout: 5000, interval: 250, description: "No public accounts match." });
    await nothingPastTheEdge(app, "Accounts, nothing found");
  } finally {
    await evalOn(app, "lezAccountSearch", "text = ''");
  }
  // An account whose address is all wide letters (base58 "WWWWWW…WWWW"), in its name too: an
  // address is random, so the rows above may all have narrow ones.
  const original = await evalOn(app, "lezAccountAddress", "root.accountId");
  await evalOn(app, "lezAccountAddress", `root.accountId = "${WIDE_ACCOUNT}"`);
  try {
    if (!/^WWWWWW…WWWW$/.test(await evalOn(app, "lezAccountAddress", "text")))
      throw new Error(`not the wide address: ${await evalOn(app, "lezAccountAddress", "text")}`);
    await nothingPastTheEdge(app, "Accounts, an address of wide letters");
  } finally {
    await evalOn(app, "lezAccountAddress", `root.accountId = "${original}"`);
  }
  const open = "accountsPanel.rowFor(root.publicAccountModel.data(root.publicAccountModel.index(0, 0), 258))";
  await pages(app, `${open}.tokens = ${JSON.stringify([...TOKENS, ...TOKENS, TOKEN])}; true`);
  await nothingPastTheEdge(app, "Accounts, with tokens");
  await pages(app, "root.openAccountId = root.publicAccountModel.data(root.publicAccountModel.index(0, 0), 258); true");
  await nothingPastTheEdge(app, "an account's page");
  await pages(app, `${open}.tokens = []; root.openAccountId = ''; true`);
  await view(app, "root.currentTab = 'send'; true");
  for (let i = 0; i < 4; ++i) {
    await sendForm(app, `transferTypeBar.currentIndex = ${i}; true`);
    await nothingPastTheEdge(app, `Send, type ${i}`);
  }
  await sendForm(app, "transferTypeBar.currentIndex = 0; d.showAdvanced = true; true");
  await nothingPastTheEdge(app, "Send, Advanced");
  await sendForm(app, "d.showAdvanced = false; true");
  await sendForm(app, `(function () {
    var one = Qt.createQmlObject('import QtQml; QtObject { property QtObject row: QtObject { property string name; '
      + 'property string accountId: "${WIDE_ACCOUNT}"; property string balance: "1"; property var tokens: [] } '
      + 'property list<QtObject> rows: [row] }', root)
    one.row.tokens = ${JSON.stringify(TOKENS)}
    fromCombo.model = one.rows
    return true })()`);
  try {
    for (const token of TOKENS) {
      await sendForm(app, `(function () {
        d.assetKey = "${token.key}"; d.ownTo = "${WIDE_ACCOUNT}"; d.makesHolding = true; return true })()`);
      if (await sendForm(app, "d.token !== null && assetCombo.visible") !== true) throw new Error("no asset to send");
      await nothingPastTheEdge(app, `Send, ${token.addedBy ? "a listed" : "an unverified"} token`);
    }
  } finally {
    await sendForm(app, `(function () {
      d.clearTo(); d.makesHolding = false
      fromCombo.model = Qt.binding(function () { return d.fromPrivate ? root.privateAccountModel : root.publicAccountModel })
      return true })()`);
  }
  await view(app, "root.currentTab = 'bridge'; true");
  for (const i of [0, 1]) {
    await evalOn(app, "lezBridgeDirection", `currentIndex = ${i}`);
    await nothingPastTheEdge(app, `Bridge, direction ${i}`);
  }
  await view(app, "root.currentTab = 'settings'; true");
  await nothingPastTheEdge(app, "Settings");
  await evalOn(app, "lezExplorerAdvanced", "d.advancedOpen = true");
  await nothingPastTheEdge(app, "Settings, the Explorer's raw config");
  await evalOn(app, "lezExplorerAdvanced", "d.advancedOpen = false");
  await view(app, "root.currentTab = 'balance'; true");
});

test("narrow width: at a phone's width every Explorer page fits", async (app) => {
  await narrow(app, PHONE);
  await view(app, "(function () { root.showInExplorer(function (ex) { ex.goHome() }); return true })()");
  await app.waitFor(async () => {
    if (await explorer(app, "root.visible") !== true) throw new Error("not yet");
  }, { timeout: 10000, interval: 250, description: "the Explorer" });
  const problems = [];
  const check = async (what) => { try { await nothingPastTheEdge(app, what); } catch (e) { problems.push(e.message); } };
  const blocks = [1236, 1235, 1234].map((id) => ({ blockId: id, hash: hex("a"), txCount: 1,
    timestampText: "2026-12-09 08:01:12", status: "Finalized" }));
  await explorer(app, `(function () { root.recentBlocks = ${JSON.stringify(blocks)}; root.goHome(); return true })()`);
  await check("Explorer home, recent blocks");
  // The node offline, with its way to the Blockchain app.
  await explorer(app, `(function () { root.status = { title: "The Blockchain node isn't answering",
    line: "Start the node in the Blockchain app, then the Explorer follows the chain again.",
    tone: "error", nodeOffline: true }; return true })()`);
  await check("Explorer, the node offline");
  for (const [what, navigate, key, data] of [
    ["a block", "navigateBlock(1234)", "block:1234", { loaded: true, value: { blockId: 1234, hash: hex("a"),
      prevBlockHash: hex("b"), timestampText: "2026-12-09 08:01:12", status: "Finalized", txCount: 1,
      transactions: [{ hash: hex("c"), type: "Public" }] } }],
    ["a transaction", `navigateTx("${hex("c")}")`, `tx:${hex("c")}`, { loaded: true, value: { hash: hex("c"),
      type: "Public", programAccountId: hex("e"), message: "", signatureCount: 1,
      fee: { payer: hex("f"), gasLimit: "100000", tip: "1000", maxFee: "500000" },
      accounts: [{ accountId: hex("1"), nonce: 3, balance: "125000000" }] } }],
    ["a transaction in no block yet", `navigateTx("${hex("9")}")`, `tx:${hex("9")}`, { loaded: true, value: {} }],
    ["an account", `navigateAccount("${hex("1")}")`, `account:${hex("1")}`, { loaded: true,
      value: { accountId: hex("1"), balance: "125000000", balanceValid: true, nonce: "3", actorStates: [] },
      txsLoaded: true, txs: [{ hash: hex("c"), type: "Public" }] }],
  ]) {
    await explorer(app, `(function () { root.${navigate}; root.pageData = Object.assign({ key: "${key}" }, ${JSON.stringify(data)}); return true })()`);
    await check(`Explorer, ${what}`);
  }
  await explorer(app, `(function () { d.navigateTo({ type: "search", query: "12", param: { blocks: ${JSON.stringify(blocks)},
    transactions: [{ hash: "${hex("c")}", type: "Public" }], accounts: [{ accountId: "${hex("1")}" }] } }); return true })()`);
  await check("Explorer, search results");
  // The top view's bindings back.
  await view(app, `(function () {
    explorerLoader.item.status = Qt.binding(function () { return root.explorerWords })
    explorerLoader.item.recentBlocks = Qt.binding(function () { return root.backend ? root.backend.explorerRecentBlocks : [] })
    explorerLoader.item.goHome(); root.currentTab = 'balance'; return true })()`);
  if (problems.length) throw new Error(problems.join("; "));
});

test("narrow width: at a phone's width every dialog is a bottom sheet, and fits", async (app) => {
  await narrow(app, PHONE);
  await setDialogsUp(app);
  for (const dialog of DIALOGS) {
    await opened(app, dialog, true);
    await nothingPastTheEdge(app, dialog, `${dialog}.contentItem.parent`);
    await view(app, `${dialog}.close()`);
  }
});

// The requests the deposit sheet declines, as the view sends them (depositPrompt.shown when it
// declines), noted by an object made for the test; destroying it disconnects it.
const DECLINES = `(function () {
  const log = Qt.createQmlObject('import QtQml; QtObject { objectName: "lezTestDeclines"; property var seen: [] }', root, "declines")
  receiveDepositDialog.declined.connect(log, function () { log.seen = log.seen.concat([depositPrompt.shown]) })
  return true })()`;
const declines = (app) => evalOn(app, "lezTestDeclines", "JSON.stringify(seen)").then(JSON.parse);
const dropDeclines = (app) => evalOn(app, "lezTestDeclines", "(destroy(), true)");

// A sheet slides in. The request it shows can go (answered elsewhere, given up on by
// intents_module) before the slide ends: the sheet goes with it, declining nothing, not left up
// for a request nobody waits for.
test("narrow width: the deposit sheet closes when its request goes while it slides in", async (app) => {
  await narrow(app, PHONE);
  await view(app, DECLINES);
  try {
    // No request waits in the backend: sync() finds the one on screen gone.
    const sliding = await view(app, `(function () {
        depositPrompt.shown = "narrow-gone"
        receiveDepositDialog.open()
        const sliding = receiveDepositDialog.visible && !receiveDepositDialog.opened
        depositPrompt.sync()
        return sliding
    })()`);
    if (sliding !== true) throw new Error("the sheet didn't slide in: this case proves nothing");
    await app.waitFor(async () => {
      if (await view(app, "receiveDepositDialog.visible") !== false) throw new Error("still up");
    }, { timeout: 3000, interval: 100, description: "the sheet to close" });
    const seen = await declines(app);
    if (seen.length) throw new Error(`declined: ${JSON.stringify(seen)}`);
  } finally {
    await view(app, `(function () { receiveDepositDialog.finish(); depositPrompt.shown = ""; return true })()`);
    await dropDeclines(app);
  }
});

// Closing declines the request on screen as the sheet starts to slide out. A newer request that
// takes depositPrompt.shown meanwhile is not the one declined.
test("narrow width: closing the deposit sheet declines the request it showed, not a newer one", async (app) => {
  await narrow(app, PHONE);
  await view(app, DECLINES);
  try {
    await view(app, `(function () { depositPrompt.shown = "narrow-old"; receiveDepositDialog.open(); return true })()`);
    await app.waitFor(async () => {
      if (await view(app, "receiveDepositDialog.opened") !== true) throw new Error("not open");
    }, { timeout: 5000, interval: 100, description: "the sheet" });
    const sliding = await view(app, `(function () {
        receiveDepositDialog.close()
        const sliding = receiveDepositDialog.visible
        depositPrompt.shown = "narrow-new"
        return sliding
    })()`);
    if (sliding !== true) throw new Error("the sheet didn't slide out: this case proves nothing");
    await app.waitFor(async () => {
      if (await view(app, "receiveDepositDialog.visible") !== false) throw new Error("still up");
    }, { timeout: 3000, interval: 100, description: "the sheet to close" });
    const seen = await declines(app);
    if (JSON.stringify(seen) !== JSON.stringify(["narrow-old"])) throw new Error(`declined: ${JSON.stringify(seen)}`);
  } finally {
    await view(app, `(function () { receiveDepositDialog.finish(); depositPrompt.shown = ""; return true })()`);
    await dropDeclines(app);
  }
});

test("narrow width: at a phone's width Send's pickers are bottom sheets", async (app) => {
  await narrow(app, PHONE);
  await view(app, "root.currentTab = 'send'; true");
  await sendForm(app, "transferTypeBar.currentIndex = 0; true");
  try {
    await evalOn(app, "lezSendFrom", "popup.open()");
    await app.waitFor(async () => {
      if (await evalOn(app, "lezSendFrom", "popup.visible && sheet") !== true) throw new Error("not a sheet");
    }, { timeout: 5000, interval: 100, description: "From as a sheet" });
    // Its rows show: the sheet's handle strip and bottom margin leave the list its height.
    await app.waitFor(async () => {
      const list = JSON.parse(await evalOn(app, "lezSendFrom",
        "JSON.stringify({ count: popupListView.count, height: popupListView.height, rows: popupListView.contentHeight })"));
      if (!(list.count > 0 && list.height >= Math.min(list.rows, 40))) throw new Error(JSON.stringify(list));
    }, { timeout: 5000, interval: 200, description: "From's accounts in its sheet" });
  } finally {
    await evalOn(app, "lezSendFrom", "popup.close()");
  }
  try {
    await sendForm(app, "ownAccountsMenu.open(); true");
    await app.waitFor(async () => {
      if (await evalOn(app, "lezSendMyAccountsMenu", "visible && sheet") !== true) throw new Error("not a sheet");
    }, { timeout: 5000, interval: 100, description: "My accounts as a sheet" });
  } finally {
    await sendForm(app, "ownAccountsMenu.close(); true");
  }
});

test("narrow width: widened again, the dialogs are dialogs", async (app) => {
  await narrow(app, 0);
  await view(app, "root.currentTab = 'balance'; true");
  for (const dialog of DIALOGS) {
    await opened(app, dialog, false);
    await view(app, `${dialog}.close()`);
  }
});

run();
