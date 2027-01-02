# logos-execution-zone-wallet-ui

A QML + C++ backend UI module for the [Logos](https://logos.co) platform that provides a graphical interface to manage execution zone wallet accounts and transfers.

Built with [`logos-module-builder`](https://github.com/logos-co/logos-module-builder) using the `mkLogosQmlModule` pattern (QML frontend + C++ backend with Qt Remote Objects).

## Features

- Create and list public/private accounts
- View account balances
- Search accounts by name or address, sort them (named accounts first, by balance, or in the wallet's order), and hide the empty ones
- Sync to block height
- Public and private transfers (shielded, deshielded, private-owned)
- First-time onboarding (config path, storage path, password)
- Account key management

## Supported Platforms

- **Linux**: x86_64, aarch64
- **macOS**: aarch64 (Apple Silicon)

## How to Run

### Standalone (recommended for development)

```bash
# Run directly
nix run

# With local workspace overrides
nix run --override-input lez_wallet_module path:../logos-execution-zone-module \
        --override-input logos-module-builder path:../logos-module-builder
```

`nix run` starts Basecamp with this app: the `lez_core` core module (flake input name must match `metadata.json` `dependencies`), the app's backend as the core module `phi_lez_wallet_ui_backend`, and the QML view.

#### Building on macOS

The wallet core (`core_ffi`, from the LEZ repository) normally comes prebuilt from the Logos Nix cache, which `flake.nix` declares. Nix applies a flake's cache settings only for trusted users, so if `nix run` starts compiling `core_ffi`, add the cache to your Nix config (`/etc/nix/nix.conf`, or `/etc/nix/nix.custom.conf` with Determinate Nix) and restart the Nix daemon:

```
extra-substituters = https://cache.nix.logos.co/public
extra-trusted-public-keys = public:zaDAOkd+E3cQyFm9J7qejQYd9HoLJc1SJvnk68hNWeI=
```

Compiling `core_ffi` yourself on macOS needs full Xcode and its Metal toolchain, a separate download: risc0 compiles Metal kernels for the prover. Without it the build stops with `xcrun: error: unable to find utility "metal"`.

```bash
xcodebuild -downloadComponent MetalToolchain
```

If `xcode-select -p` points at the Command Line Tools, select Xcode first (`sudo xcode-select -s /Applications/Xcode.app`) or prefix the command with `DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer`.

### In Basecamp

```bash
# Build LGX
nix build .#lgx

# Install into Basecamp's plugin directory
lgpm --ui-plugins-dir ~/Library/Application\ Support/Logos/LogosBasecampDev/plugins \
     install --file result/*.lgx
```

Or from the workspace:

```bash
ws bundle logos-execution-zone-wallet-ui --auto-local
```

### Build Targets

```bash
nix build            # default — combined plugin + QML output
nix build .#lgx      # .lgx package for distribution
nix build .#install  # lgpm-installed output (modules/ + plugins/)
nix run              # standalone app with wallet module
nix develop          # enter development shell
```

### Tests

`nix run .#ui-tests` runs `tests/*.mjs` against the app in Basecamp, among them
`tests/narrow-width.mjs`: at a phone's width (the 290 px the app gets in a 390 px window)
every screen and dialog fits, and every dialog, menu and select opens as a bottom sheet.

`tests/qml` tests single components without the app. It needs Qt's `qmltestrunner` and a checkout
of the [design system](https://github.com/logos-co/logos-design-system):

```bash
QT_QPA_PLATFORM=offscreen qmltestrunner -import <logos-design-system>/src/qml -input tests/qml
```

CI lints the QML against the design system of the oldest Basecamp the app supports
(0.4.1), and fails on any finding.

## Module Structure

```
logos-execution-zone-wallet-ui/
├── flake.nix                          # mkLogosQmlModule
├── metadata.json                      # Module config (ui_qml type)
├── CMakeLists.txt                     # logos_module() macro
└── src/
    ├── LEZWalletBackend.rep           # RemoteObject interface
    ├── LEZWalletBackend.h/cpp         # Business logic, run as the core module phi_lez_wallet_ui_backend
    ├── LEZWalletAccountModel.h/cpp    # QAbstractListModel for accounts
    ├── LEZAccountFilterModel.h/cpp    # Proxy model for account filtering
    └── qml/
        └── ExecutionZoneWalletView.qml  # QML frontend (+ sub-views)
```

## Intents

The app asks and answers other apps through `intents_module`, from its backend
(`phi_lez_wallet_ui_backend`); its view never uses Basecamp's QML intent path.

**Provides `lez.choose_deposit_account`.** Another app (the Blockchain app's Bridge)
asks where a deposit from the Logos Blockchain should land. The request waits until the
wallet is open and the app shown, then the person picks one of the wallet's public accounts
in the *Receive a deposit* dialog. One request at a time: a newer one takes the dialog and
the older is answered `cancelled`. A requester gets back:

- `ok` with `{account_id (base58), account_id_hex, key_commitment_hex, deposit_code,
  channel_id, sequencer?}`: `deposit_code` is base58 of `01 00 00` + the account's key
  commitment (LEZ's `DepositMetadata`); `channel_id` is the wallet's network's deposit
  channel: the one this release ships for a preset (`metadata.json`'s `lez_networks`), or
  the one set in Settings for Local and Custom;
- `failed` when the network has no deposit channel: a deposit without one goes
  wherever the Blockchain app's own channel points, which on any network but its own never
  arrives here. The app says where to set it. (`unavailable` is intents_module's own: it
  means nothing provides the intent, and a provider's is turned into `failed`);
- `cancelled` when the person closes the dialog, a newer request replaces it, or the app
  closes. A request intents_module gives up on (after 10 minutes) is dropped unanswered.

**Provides `lez.accounts.select`** ([LIP 601](https://github.com/logos-co/logos-lips/pull/601),
LEZ-WALLET-INTENTS on ACTION-INTENTS). Another app asks the person to choose which of their
accounts it may name: `{purpose, effect: {schema: "lez.accounts.v1", chain: "lez:<network>",
kinds?, count?, id?}}`. It waits like the deposit request, and the person sees *Choose an
account for <app>* with the app's `purpose` (shown as its words), the wallet's public accounts
(name and short address) and nothing chosen; *Choose* is off until one is (`count: "many"`:
at least one). The receipt is `{state: "done", effect (the effect's digest), accounts: [{ref,
kind: "public", label?}], disclosed: [], refs}`: only what was picked, `ref` the account as
`<chain>:<base58 id>` on the chain as the request wrote it, `label` the account's name here.
Never how many accounts there are.

- `bad_request` for what doesn't parse (no `purpose` of up to 256 characters, another
  `schema`, a chain that isn't `lez:<reference>`, an `expect.effect` that isn't the digest);
  `failed` for what this wallet doesn't offer (`kinds` with no `public`, `legs`) and for a
  chain that isn't the wallet's network; `cancelled` when the person closes the dialog, a newer
  request replaces it, `expiresAt` passes, or the app closes. None of these shows a dialog,
  except the person's own cancel;
- the chain is `lez:` and the wallet's network: `testnet`, `devnet`, `local` or `custom`. zXMR
  names its chain by its own network, so `lez:regtest` is also `local`'s. Only a wallet that is
  open can answer, so a request waits for an unlock;
- only public accounts are offered: a private account's handle is derived from the wallet's
  seed, which this app doesn't hold. `kinds: ["private"]` alone is `failed`; with `"public"`
  too, the public ones are offered.

**Provides `lez.accounts.automate`.** Another app asks the person to let a module sign some
steps of one program with one public account, by itself: `{purpose, module, account (64 lowercase
hex), program (64 lowercase hex), instructions: [1 to 16 names]}`, nothing missing and nothing more.
It waits like the others, and the person sees *Let <module> sign by itself?*: who asks, the
account and its balance, the steps, the purpose as the requester's words, and how long (90
days, or no end date). On *Allow* the app calls `lez_automation_grant(json)` on that module, with
`{id, account, program, instructions, grantedAt, expiresAt}`, and answers `{state: "granted", id,
module, account, expiresAt (unix seconds, or null)}` once the module returned `{"ok":true}`.

- `bad_request` for what isn't exactly that; `failed` when the account isn't a public one of this
  wallet, and when the module refuses or doesn't answer within 10 seconds; `cancelled` as for
  `lez.accounts.select`;
- **the wallet does not enforce a grant.** `lez_core` checks no caller, so the module keeps to the
  grant itself, and the sheet says so. The account reads *Hot* while a grant is live;
- Settings lists the grants with *Revoke*. A revoke (`lez_automation_revoke(id)`), and a grant the
  module didn't take, are sent again every 30 seconds while the app is open, and after a restart, until
  the module returns `{"ok":true}`; until then the grant reads *not confirmed yet*. When a renewal gets
  no answer, the grant before it is taken back too, as the module may have replaced it;
- a grant ends at `expiresAt`. The Accounts tab says so from 14 days before, and after;
- the record is `automation.json` in the app's own data folder. One that can't be read is kept
  beside it as `automation.json.unreadable`, and the app says so until that file is deleted.

**Asks**, each from the person's click:

- `blockchain.bridge` (Bridge → L1 → LEZ): the same object as above, as params, with the
  account's name as `label`, so the Blockchain app opens its Bridge with this account as
  the recipient. Not asked while the network has no deposit channel;
- `blockchain.receive_address` (Bridge → LEZ → L1, *Choose in Blockchain app*): the answer
  is used only when `address` is 64 hex characters;
- `basecamp.apps.launch` with `{app: "blockchain_ui"}` (the Explorer's node-offline help).

Release together with the Blockchain app's version that asks and answers through its
backend too: a provider that only answers on the QML path no longer hears this app, and
the other way round.

## Configuration

Config path and storage path are persisted via QSettings (`Logos`, `ExecutionZoneWalletUI`). On first run, if opening the wallet fails, the onboarding screen is shown to create a new wallet.

### Resetting saved paths and onboarding

Saved config path, storage path, and related UI state come from **QSettings** (organization `Logos`, application `ExecutionZoneWalletUI`), in addition to whatever files live on disk under your chosen storage path.

To fully reset onboarding and drop old paths:

1. **Quit** the app.
2. **Remove wallet data** on disk if you no longer need it (your storage directory).
3. **Clear persisted settings** for this app so QSettings does not immediately repopulate the old paths. Where that store lives is **platform-specific** (Qt native format per OS).

**macOS** — preferences are under the domain `com.logos.ExecutionZoneWalletUI`. After quitting the app:

```bash
defaults delete com.logos.ExecutionZoneWalletUI 2>/dev/null
rm -f ~/Library/Preferences/com.logos.ExecutionZoneWalletUI.plist
killall cfprefsd
```

Restarting `cfprefsd` (it comes back automatically) avoids stale in-memory preference cache.

On **Linux** and **Windows**, use your platform’s usual way to clear app settings (e.g. delete the Qt settings file under `~/.config` / registry / `%AppData%` for `Logos` / `ExecutionZoneWalletUI`, or an equivalent tool), following [QSettings](https://doc.qt.io/qt-6/qsettings.html#locations) locations for the native format on that OS.

### QML Hot Reload

Build the dev launcher once, then edit QML and save — the view re-renders
without a rebuild or relaunch:

```bash
nix build .#ui-dev
./result/bin/run-logos-standalone-ui
```

Run from the repo root and it finds `src/qml` automatically; set `DEV_QML_PATH`
to override. See
[logos-module-builder's README](https://github.com/logos-co/logos-module-builder#ui-modules-the-dev-loop).

## Dependencies

| Dependency | Purpose |
|---|---|
| Qt6 Core, RemoteObjects, Declarative | UI framework + IPC |
| [`logos-module-builder`](https://github.com/logos-co/logos-module-builder) | Build system (mkLogosQmlModule) |
| [`logos-execution-zone-module`](https://github.com/logos-blockchain/logos-execution-zone-module) | Wallet backend module |

## Related Repositories

| Repository | Role |
|---|---|
| [`logos-execution-zone-module`](https://github.com/logos-blockchain/logos-execution-zone-module) | Wallet backend — this UI's required dependency |
| [`logos-module-builder`](https://github.com/logos-co/logos-module-builder) | Module build system |
| [`logos-liblogos`](https://github.com/logos-co/logos-liblogos) | Logos Core platform |
