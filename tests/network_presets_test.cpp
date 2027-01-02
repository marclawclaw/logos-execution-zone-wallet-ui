// Unit tests for src/network_presets.h: metadata.json's lez_networks, as the backend reads it when
// it starts. Also checks the metadata.json this release ships: what CMake refused at build time
// before the backend read it at run time. Qt Core only; run with tests/run-unit.sh.
#include "network_presets.h"

#include <QFile>
#include <QJsonDocument>

#include <cstdio>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { const QString va = (a); const QString vb = (b); if (va != vb) { ++failures; \
    std::fprintf(stderr, "FAIL %s:%d: %s == %s\n  got:  %s\n  want: %s\n", __FILE__, __LINE__, #a, #b, qPrintable(va), qPrintable(vb)); } } while (0)

static const QString kChannel = QStringLiteral("0404040404040404040404040404040404040404040404040404040404040404");

static QJsonObject metadataWith(const QJsonObject& testnet, const QJsonObject& devnet) {
    return QJsonObject{{QStringLiteral("lez_networks"), QJsonObject{{QStringLiteral("testnet"), testnet},
                                                                    {QStringLiteral("devnet"), devnet}}}};
}

static QJsonObject net(const QString& sequencer, const QString& channel, const QString& indexer, const QString& chainId) {
    return QJsonObject{{QStringLiteral("sequencer"), sequencer}, {QStringLiteral("channel_id"), channel},
                       {QStringLiteral("indexer"), indexer}, {QStringLiteral("chain_id"), chainId}};
}

static void wellFormed() {
    QStringList problems;
    const NetworkPresets p = readNetworkPresets(
        metadataWith(net(" https://testnet.example/ ", kChannel, "", "0.3.1"),
                     net("http://10.0.0.1:3040", QString(64, QLatin1Char('b')), "http://10.0.0.1:8779", "")),
        problems);
    CHECK(problems.isEmpty());
    CHECK_EQ(p.testnet.sequencer, QStringLiteral("https://testnet.example/"));
    CHECK_EQ(p.testnet.channelId, kChannel);
    CHECK_EQ(p.testnet.indexerUrl, QString());
    CHECK_EQ(p.testnet.chainId, QStringLiteral("0.3.1"));
    CHECK_EQ(p.devnet.indexerUrl, QStringLiteral("http://10.0.0.1:8779"));
    CHECK_EQ(p.devnet.channelId, QString(64, QLatin1Char('b')));
}

// A channel decides where a deposit's funds go: a malformed one is dropped, never repaired.
static void malformedChannelNamesNone() {
    for (const QString& bad : {kChannel.left(63), kChannel + QLatin1Char('0'), QString(64, QLatin1Char('B')),
                               QStringLiteral("0x") + kChannel.left(62), QString()}) {
        QStringList problems;
        const NetworkPresets p = readNetworkPresets(metadataWith(net("https://t", bad, "", ""), net("http://d", kChannel, "", "")), problems);
        CHECK_EQ(p.testnet.channelId, QString());
        CHECK_EQ(p.testnet.sequencer, QStringLiteral("https://t"));
        CHECK(problems.size() == 1 && problems.first().startsWith(QStringLiteral("lez_networks.testnet.channel_id")));
        CHECK_EQ(p.devnet.channelId, kChannel);
    }
}

static void badIndexerIsDropped() {
    QStringList problems;
    const NetworkPresets p = readNetworkPresets(
        metadataWith(net("https://t", kChannel, "ftp://indexer", ""), net("http://d", kChannel, "http://a b", "")), problems);
    CHECK_EQ(p.testnet.indexerUrl, QString());
    CHECK_EQ(p.devnet.indexerUrl, QString());
    CHECK(problems.size() == 2);
}

// A wrong ATA program would send a person's tokens nowhere they can find: dropped, and said.
static void ataProgramIsOptional() {
    const auto withAta = [](const QString& ata) {
        QJsonObject testnet = net("https://t", kChannel, "", "");
        testnet.insert(QStringLiteral("ata_program"), ata);
        return metadataWith(testnet, net("http://d", kChannel, "", ""));
    };
    QStringList problems;
    const NetworkPresets p = readNetworkPresets(withAta("CvZx4rWpfZ4hFsoUxsDNzH7ZN9R4xX8hgzdyegMoGMeQ"), problems);
    CHECK_EQ(p.testnet.ataProgram, QStringLiteral("b1299858809b9be2983f9bb716da31c376bcc5057fb3b6ff22a30ea6e79a5541"));
    CHECK_EQ(p.devnet.ataProgram, QString());
    CHECK(problems.isEmpty());
    for (const QString& bad : {QStringLiteral("CvZx"), QStringLiteral("0OIl"), QString(64, QLatin1Char('a'))}) {
        problems.clear();
        CHECK_EQ(readNetworkPresets(withAta(bad), problems).testnet.ataProgram, QString());
        CHECK(problems.size() == 1 && problems.first().startsWith(QStringLiteral("lez_networks.testnet.ata_program")));
    }
}

static void missingNetworks() {
    QStringList problems;
    const NetworkPresets p = readNetworkPresets(QJsonObject{}, problems);
    CHECK_EQ(p.testnet.sequencer, QString());
    CHECK_EQ(p.devnet.channelId, QString());
    CHECK(problems == QStringList({QStringLiteral("lez_networks.testnet is missing"), QStringLiteral("lez_networks.devnet is missing")}));

    problems.clear();
    const NetworkPresets q = readNetworkPresets(metadataWith(net("", kChannel, "", ""), net("http://d", kChannel, "", "")), problems);
    CHECK_EQ(q.testnet.sequencer, QString());
    CHECK(problems == QStringList({QStringLiteral("lez_networks.testnet.sequencer is missing")}));
}

// The release's own metadata.json: both presets complete.
static void shippedMetadata(const char* path) {
    QFile f(QString::fromLocal8Bit(path));
    CHECK(f.open(QIODevice::ReadOnly));
    QStringList problems;
    const NetworkPresets p = readNetworkPresets(QJsonDocument::fromJson(f.readAll()).object(), problems);
    for (const QString& problem : problems)
        std::fprintf(stderr, "FAIL metadata.json: %s\n", qPrintable(problem));
    CHECK(problems.isEmpty());
    CHECK(!p.testnet.sequencer.isEmpty() && !p.testnet.channelId.isEmpty());
    CHECK(!p.testnet.ataProgram.isEmpty());
    CHECK(!p.devnet.sequencer.isEmpty() && !p.devnet.channelId.isEmpty());
}

int main(int argc, char** argv) {
    wellFormed();
    malformedChannelNamesNone();
    badIndexerIsDropped();
    ataProgramIsOptional();
    missingNetworks();
    shippedMetadata(argc > 1 ? argv[1] : "metadata.json");
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("network_presets_test: all checks passed\n");
    return 0;
}
