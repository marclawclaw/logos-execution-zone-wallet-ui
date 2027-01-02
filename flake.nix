{
  description = "Logos Execution Zone Wallet UI - QML view + C++ backend module";

  # Pull pre-built artifacts from the self-hosted Logos Attic cache(Nix binary cache).
  nixConfig = {
    extra-substituters = [ "https://cache.nix.logos.co/public" ];
    extra-trusted-public-keys = [ "public:zaDAOkd+E3cQyFm9J7qejQYd9HoLJc1SJvnk68hNWeI=" ];
  };

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder";
    nix-bundle-lgx.url = "github:logos-co/nix-bundle-lgx";
    lez_core.url = "github:logos-blockchain/logos-execution-zone-module?ref=main";
    # Optional: only its contract is read, for the typed client the Explorer's node check uses.
    blockchain_module.url = "github:logos-blockchain/logos-blockchain-module?ref=0.4.0";
    blockchain_module.inputs.logos-module-builder.follows = "logos-module-builder";
    # contracts/intents.lidl, for the backend's modules().bind_intents(): the
    # file only, so nothing of intents_module is built or bundled.
    logos-intents-module = {
      url = "github:logos-co/logos-intents-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
  };

  outputs = inputs@{ logos-module-builder, logos-intents-module, ... }:
    let
      module = logos-module-builder.lib.mkLogosQmlModule {
        src = ./.;
        configFile = ./metadata.json;
        flakeInputs = inputs;
      };

      # An app whose backend asks for lez.choose_deposit_account through intents_module and
      # answers what this app asks (blockchain.bridge, blockchain.receive_address), for
      # tests/intents.mjs and the receive-deposit doc-test. Not shipped.
      probe = logos-module-builder.lib.mkLogosQmlModule {
        src = ./tests/fixtures/intent-probe;
        configFile = ./tests/fixtures/intent-probe/metadata.json;
        flakeInputs = { inherit logos-module-builder logos-intents-module; };
      };

      # No Windows outputs: lez_core has no Windows package to run on, and blockchain_module
      # (optional) publishes no Windows contract, so that build stops anyway.
      systemsOf = attrs: builtins.removeAttrs attrs [ "x86_64-windows" ];

      pkgsFor = system: logos-module-builder.inputs.nixpkgs.legacyPackages.${system};

      # `nix run .#ui-tests` also opens the probe beside the app, every request opened at once
      # (no click in the probe's screen to wait for).
      withProbe = system: apps:
        apps // {
          ui-tests = {
            type = "app";
            program = toString ((pkgsFor system).writeShellScript "lez-wallet-ui-tests" ''
              exec ${apps.ui-tests.program} --module ${probe.packages.${system}.install} --intents-attention immediate "$@"
            '');
          };
        };

      # lez.choose_deposit_account through intents_module: the backend module takes deliveries
      # (the glue refuses them all when the backend class has no deliver()), and its own
      # metadata.json, which intents_module reads, provides it and asks for what the app asks.
      intentProvider = system:
        let
          pkgs = pkgsFor system;
          lm = logos-module-builder.inputs.logos-module.packages.${system}.default;
          app = module.packages.${system}.default;
          ext = if pkgs.stdenv.hostPlatform.isDarwin then "dylib" else "so";
        in pkgs.runCommand "lez-wallet-ui-intent-provider" { nativeBuildInputs = [ pkgs.jq lm ]; } ''
          set -euo pipefail
          plugin=${app}/lib/phi_lez_wallet_ui_backend_plugin.${ext}
          methods=$(lm methods "$plugin" --json | jq -c '[.[].name]')
          test "$methods" = '["view_endpoint","deliver"]' \
            || { echo "FAIL: the backend module's methods are $methods"; exit 1; }
          # grep: 0 found it, 1 didn't, anything else couldn't read the plugin, which proves nothing.
          rc=0; grep -aq "has no QString deliver" "$plugin" || rc=$?
          case $rc in
            0) echo "FAIL: LEZWalletBackend has no deliver(), so every delivery is refused"; exit 1 ;;
            1) ;;
            *) echo "FAIL: could not read $plugin (grep exit $rc)"; exit 1 ;;
          esac
          echo "PASS: the backend module hands deliveries to LEZWalletBackend::deliver()"
          meta=${app}/lib/phi_lez_wallet_ui_backend/metadata.json
          jq -e '.provides | any(.intent == "lez.choose_deposit_account")' "$meta" > /dev/null \
            || { echo "FAIL: the backend's metadata.json does not provide lez.choose_deposit_account"; exit 1; }
          for intent in blockchain.bridge blockchain.receive_address basecamp.apps.launch; do
            jq -e --arg i "$intent" '.uses | any(.intent == $i)' "$meta" > /dev/null \
              || { echo "FAIL: the backend's metadata.json does not ask for $intent"; exit 1; }
          done
          # lez.accounts.select, which a requester checks the shape of before it asks: params it needs, the receipt it gets.
          jq -e '.provides | any(.intent == "lez.accounts.select"
                   and (.params | any(.name == "purpose" and .required))
                   and (.params | any(.name == "effect" and .required))
                   and (.result | any(.name == "accounts" and .required)))' "$meta" > /dev/null \
            || { echo "FAIL: the backend's metadata.json does not provide lez.accounts.select with its params and result"; exit 1; }
          # lez.accounts.automate, whose expiresAt is a number or null: intents_module refuses an answer that
          # isn't of its declared type, so it declares none.
          jq -e '.provides | any(.intent == "lez.accounts.automate"
                   and ([.params[] | select(.required) | .name] == ["purpose", "module", "account", "program", "instructions"])
                   and ([.result[] | select(.required) | .name] == ["state", "id", "module", "account", "expiresAt"])
                   and (.result | any(.name == "expiresAt" and (has("type") | not))))' "$meta" > /dev/null \
            || { echo "FAIL: the backend's metadata.json does not provide lez.accounts.automate with its params and result"; exit 1; }
          jq -e '.provides | any(.intent == "lez.tokens.watch"
                   and (.params | any(.name == "purpose" and .required))
                   and (.params | any(.name == "token" and .required))
                   and (.result | any(.name == "state" and .required)))' "$meta" > /dev/null \
            || { echo "FAIL: the backend's metadata.json does not provide lez.tokens.watch with its params and result"; exit 1; }
          echo "PASS: the backend's metadata.json provides lez.choose_deposit_account, lez.accounts.select, lez.accounts.automate and lez.tokens.watch, and asks for what the app asks"
          touch $out
        '';

      # Plain C++, without Qt or Basecamp: lez.choose_deposit_account's bookkeeping, the deposit
      # target's code, and what intents_module's replies to the backend's own asks mean.
      unitTest = system: name: test: sources:
        (pkgsFor system).runCommandCC "lez-wallet-ui-${name}" { } ''
          $CXX -std=c++17 -Wall -Wextra -Werror -I${./src} ${test} ${builtins.concatStringsSep " " (map (s: "${s}") sources)} -o test
          ./test
          touch $out
        '';

      # LezIntents, LezAutomation and ExplorerService end to end, against fake modules (tests/backend).
      backendTest = system:
        let pkgs = pkgsFor system;
        in pkgs.stdenv.mkDerivation {
          name = "lez-wallet-ui-backend-test";
          src = pkgs.lib.fileset.toSource {
            root = ./.;
            fileset = pkgs.lib.fileset.unions [ ./src ./tests/backend ];
          };
          nativeBuildInputs = [ pkgs.cmake pkgs.qt6.qtbase ];
          buildInputs = [ pkgs.qt6.qtbase ];
          dontWrapQtApps = true;
          cmakeDir = "../tests/backend";
          cmakeFlags = [ "-DLOGOS_SDK_INCLUDE=${logos-module-builder.inputs.logos-cpp-sdk}/cpp" ];
          doCheck = true;
          checkPhase = ''
            export QT_QPA_PLATFORM=offscreen
            for t in backend_test accounts_select_test accounts_automate_test automation_grants_test automation_test wallet_request_test token_state_test token_holdings_test explorer_service_test; do
              ./$t || exit 1
            done
          '';
          installPhase = "touch $out";
        };
    in
    module // {
      packages = builtins.mapAttrs (system: packages:
        packages // { intent-probe = probe.packages.${system}.install; })
        (systemsOf module.packages);
      apps = builtins.mapAttrs (system: apps:
        if apps ? ui-tests then withProbe system apps else apps)
        (systemsOf module.apps);
      checks = builtins.mapAttrs (system: checks: checks // {
          intent-provider = intentProvider system;
          deposit-requests = unitTest system "deposit-requests" ./tests/deposit_requests_test.cpp [ ./src/deposit_requests.cpp ];
          deposit-target = unitTest system "deposit-target" ./tests/deposit_target_test.cpp [ ];
          sync-chunks = unitTest system "sync-chunks" ./tests/sync_chunks_test.cpp [ ];
          intent-replies = unitTest system "intent-replies" ./tests/intent_replies_test.cpp [ ];
          backend = backendTest system;
        })
        (systemsOf module.checks);
    } // builtins.listToAttrs (map (name: { inherit name; value = systemsOf module.${name}; })
      (builtins.filter (name: module ? ${name}) [ "devShells" "configFor" ]));
}
