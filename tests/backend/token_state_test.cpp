// The token and ATA programs' borsh state, holding addresses and messages (src/token_state.h).
// The bytes and the address below were made by lez-programs' own token_core and ata_core (73b901e)
// with LEZ v0.4.1's lee_core, for testnet's token and ATA programs.
#include <QtTest>

#include "token_state.h"

using namespace token_state;

namespace {
const QString kToken = QStringLiteral("d7938095a321baf0b3acfd5837434c0694e32afeb3a948f1725fe3215997d6c9");
const QString kAta = QStringLiteral("b1299858809b9be2983f9bb716da31c376bcc5057fb3b6ff22a30ea6e79a5541");
const QString kOwner = QStringLiteral("11").repeated(32);
const QString kMint = QStringLiteral("22").repeated(32);
const QString kTo = QStringLiteral("33").repeated(32);
// 2^64 + 12345678901234567890.
const QString kBig = QStringLiteral("30792422974944119506");
const QString kBigLe = QStringLiteral("d20a1feb8ca954ab0100000000000000");
const QString kName = QStringLiteral("0d0000007a584d52206d61726b65742031");  // "zXMR market 1"
const QString kDefinition = "00" + kName + kBigLe + "00";
const QString kMintable = "00" + kName + kBigLe + "01" + kMint;
const QString kHolding = "01" + kMint + kBigLe;

QByteArray bytes(const QString &hex) { return QByteArray::fromHex(hex.toLatin1()); }
QString hexOf(const QByteArray &b) { return QString::fromLatin1(b.toHex()); }
QString accountJson(const QString &program, const QString &data) {
    return QStringLiteral(R"({"nonce":"0","actor_states":[{"program":"%1","data":"%2"}]})").arg(program, data);
}
}  // namespace

class TokenStateTest : public QObject {
    Q_OBJECT
private slots:
    void aDefinitionGivesItsName() {
        for (const QString &state : {kDefinition, kMintable}) {
            const auto d = decodeDefinition(bytes(state));
            QVERIFY(d);
            QCOMPARE(d->name, QStringLiteral("zXMR market 1"));
            QVERIFY(!decodeHolding(bytes(state)));
        }
    }

    void aHoldingGivesItsMintAndExactBalance() {
        const auto h = decodeHolding(bytes(kHolding));
        QVERIFY(h);
        QCOMPARE(h->definition, kMint);
        QCOMPARE(h->balance, kBig);
        QVERIFY(!decodeDefinition(bytes(kHolding)));
        QCOMPARE(decodeHolding(bytes("01" + kMint + QString(32, 'f')))->balance,
                 QStringLiteral("340282366920938463463374607431768211455"));
        QCOMPARE(decodeHolding(bytes("01" + kMint + QString(32, '0')))->balance, QStringLiteral("0"));
    }

    void everyTruncationIsRefused() {
        for (const QString &state : {kDefinition, kMintable, kHolding}) {
            const QByteArray whole = bytes(state);
            for (int n = 0; n < whole.size(); ++n) {
                QVERIFY2(!decodeDefinition(whole.left(n)), qPrintable(QString::number(n)));
                QVERIFY2(!decodeHolding(whole.left(n)), qPrintable(QString::number(n)));
            }
        }
    }

    void whatIsNotExactlyOneValueIsRefused() {
        QVERIFY(!decodeDefinition(bytes(kDefinition + "00")));
        QVERIFY(!decodeDefinition(bytes(kMintable + "00")));
        QVERIFY(!decodeHolding(bytes(kHolding + "00")));
        // No such tag, and an Option that is neither 0 nor 1.
        QVERIFY(!decodeHolding(bytes("02" + kHolding.mid(2))));
        QVERIFY(!decodeDefinition(bytes("00" + kName + kBigLe + "02" + kMint)));
        // A name longer than the state, up to u32's largest, and one that isn't UTF-8.
        QVERIFY(!decodeDefinition(bytes("00ffffffff" + kDefinition.mid(10))));
        QVERIFY(!decodeDefinition(bytes("0001000000ff" + kBigLe + "00")));
    }

    void anAccountsStatesAreReadUnderTheirOwnProgram() {
        const Account a = readAccount(accountJson(kToken.toUpper(), kHolding));
        QVERIFY(a.found);
        QCOMPARE(a.holdingUnder(kToken)->balance, kBig);
        QVERIFY(!a.holdingUnder(kAta));
        QVERIFY(!a.definitionUnder(kToken));
        // The native token's state is never a token's, whatever its bytes.
        QVERIFY(readAccount(accountJson(QString(64, '0'), kHolding)).states.isEmpty());
        QVERIFY(readAccount(accountJson("nope", kHolding)).states.isEmpty());
        QVERIFY(!readAccount(QString()).found);
        QVERIFY(!readAccount("[]").found);
        QVERIFY(readAccount("{}").found);
    }

    void aHoldingAddressIsLezsPublicPda() {
        QCOMPARE(holdingAddress(kAta, kToken, kOwner, kMint),
                 QStringLiteral("1e1338279949ca8296ebbadb99c6aa5a1d2efde38b8a01f8a2afeba56352e08a"));
        QCOMPARE(idFromText("32QEG6uD4nSP9yXwNtPSi9L33AcZwBdeaZqrpX9QFBGV"), holdingAddress(kAta, kToken, kOwner, kMint));
        QVERIFY(holdingAddress(QString(), kToken, kOwner, kMint).isEmpty());
        QVERIFY(holdingAddress(kAta, kToken, kOwner.left(62), kMint).isEmpty());
    }

    void theMessagesAreTheProgramsOwn() {
        QCOMPARE(hexOf(transferMessage(kTo, kBig)), "02" + kTo + kBigLe);
        QCOMPARE(hexOf(ataTransferMessage(kToken, kMint, kTo, kBig)), "01" + kToken + kMint + kTo + kBigLe);
        QCOMPARE(hexOf(ataCreateMessage(kToken, kOwner, kMint)), "00" + kToken + kOwner + kMint);
    }

    void anAmountThatIsNoU128MakesNoMessage() {
        QCOMPARE(hexOf(transferMessage(kTo, "340282366920938463463374607431768211455")), "02" + kTo + QString(32, 'f'));
        for (const char *amount : {"", "-1", "1.5", "1e3", " 1", "340282366920938463463374607431768211456",
                                   "3402823669209384634633746074317682114550"})
            QVERIFY2(transferMessage(kTo, amount).isEmpty(), amount);
        QVERIFY(transferMessage("33", "1").isEmpty());
        QVERIFY(ataCreateMessage(kToken, QString(), kMint).isEmpty());
    }

    void anIdIsTakenInBase58OrHex() {
        QCOMPARE(idFromText("  CvZx4rWpfZ4hFsoUxsDNzH7ZN9R4xX8hgzdyegMoGMeQ "), kAta);
        QCOMPARE(idFromText(kAta.toUpper()), kAta);
        for (const char *text : {"", "nope", "CvZx4rWpfZ4hFsoUxsDNzH7ZN9R4xX8hgzdyegMo", "0OIl"})
            QVERIFY2(idFromText(text).isEmpty(), text);
        QVERIFY(idFromText(QString(100000, 'z')).isEmpty());
    }

    void aSymbolIsAShortAsciiWord() {
        for (const QString &good : {QStringLiteral("zXMR-1"), QStringLiteral("X"), QString(16, 'a'), QStringLiteral("a.B_9-")})
            QVERIFY2(validSymbol(good), qPrintable(good));
        for (const QString &bad : {QString(), QString(17, 'a'), QStringLiteral(" X"), QStringLiteral("X "),
                                   QStringLiteral("a\nb"), QStringLiteral("a\u202eb"), QStringLiteral("a\u200bb"),
                                   QStringLiteral("a  b"), QStringLiteral("€uro"), QStringLiteral("_X")})
            QVERIFY2(!validSymbol(bad), qPrintable(bad));
        QVERIFY(sameSymbol(QStringLiteral("zXMR-1"), QStringLiteral("ZX.MR_1")));
        QVERIFY(!sameSymbol(QStringLiteral("zXMR-1"), QStringLiteral("zXMR-2")));
        QVERIFY(validDecimals(0) && validDecimals(30));
        QVERIFY(!validDecimals(-1) && !validDecimals(31));
    }

    // A token's name is anyone's text: it stays on its line and can't reorder what is around it.
    void aNameIsShownOnOneLine() {
        QCOMPARE(shownName("zXMR\u202e\n market\t1\u2028!\u0007"), QStringLiteral("zXMR market 1 !"));
        QCOMPARE(shownName(QString(1000, 'a')).size(), 64);
    }
};

QTEST_GUILESS_MAIN(TokenStateTest)
#include "token_state_test.moc"
