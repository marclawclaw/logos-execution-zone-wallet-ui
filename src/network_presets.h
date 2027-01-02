#pragma once

#include <QJsonObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include "explorer/explorer_data.h"

// metadata.json's lez_networks: the networks this release knows. For each, the sequencer the
// network page offers, the channel a deposit to this wallet names, the network's indexer the
// Explorer reads from (JSON-RPC; "" none: it follows the channel through the local Blockchain
// node), the chain id that node reports there ("" not compared) and, where the Associated Token
// Account program is deployed, its id: a token typed by hand doesn't say which program keeps its
// holdings (ata_program; missing: the person is asked).
//
// The backend reads them when it starts, from its own metadata.json (the builder ships it beside
// the plugin). The channel decides where a deposit's funds go, so it is never guessed: a malformed
// one is dropped and the network names no channel. Release process: keep testnet's channel_id
// equal to the Blockchain app's lez_channel_id.
struct NetworkPreset {
    QString sequencer;  // "" when missing: the network isn't offered
    QString channelId;  // 64 hex, lowercase; "" none
    QString indexerUrl; // http(s) URL; "" none
    QString chainId;    // "" not compared
    QString ataProgram; // 64 hex, lowercase (Base58 in metadata.json, as lez-programs publishes it); "" none
};

struct NetworkPresets {
    NetworkPreset testnet;
    NetworkPreset devnet;
};

// One preset, `networks[key]`. What is wrong with it goes to `problems`, field by field.
inline NetworkPreset readNetworkPreset(const QJsonObject& networks, const QString& key, QStringList& problems) {
    NetworkPreset p;
    const QJsonObject net = networks.value(key).toObject();
    if (net.isEmpty()) {
        problems << QStringLiteral("lez_networks.%1 is missing").arg(key);
        return p;
    }
    const auto text = [&net](const char* field) { return net.value(QLatin1String(field)).toString().trimmed(); };

    p.sequencer = text("sequencer");
    if (p.sequencer.isEmpty())
        problems << QStringLiteral("lez_networks.%1.sequencer is missing").arg(key);

    static const QRegularExpression hex64(QStringLiteral("^[0-9a-f]{64}$"));
    const QString channel = text("channel_id");
    if (hex64.match(channel).hasMatch())
        p.channelId = channel;
    else
        problems << QStringLiteral("lez_networks.%1.channel_id is not 64 lowercase hex characters: \"%2\"").arg(key, channel);

    static const QRegularExpression url(QStringLiteral("^https?://[^ \"]+$"));
    const QString indexer = text("indexer");
    if (indexer.isEmpty() || url.match(indexer).hasMatch())
        p.indexerUrl = indexer;
    else
        problems << QStringLiteral("lez_networks.%1.indexer is not an http(s) URL: \"%2\"").arg(key, indexer);

    p.chainId = text("chain_id");

    const QString ata = text("ata_program");
    QByteArray ataId;
    if (explorer::base58Decode(ata, ataId) && ataId.size() == 32)
        p.ataProgram = QString::fromLatin1(ataId.toHex());
    else if (!ata.isEmpty())
        problems << QStringLiteral("lez_networks.%1.ata_program is not a Base58 account id: \"%2\"").arg(key, ata);
    return p;
}

inline NetworkPresets readNetworkPresets(const QJsonObject& metadata, QStringList& problems) {
    const QJsonObject networks = metadata.value(QStringLiteral("lez_networks")).toObject();
    NetworkPresets presets;
    presets.testnet = readNetworkPreset(networks, QStringLiteral("testnet"), problems);
    presets.devnet = readNetworkPreset(networks, QStringLiteral("devnet"), problems);
    return presets;
}
