// TokenBook and TokenHoldings against a fake lez_core (fakes/logos_sdk.h): what an account is shown
// to hold, what is never asked, and what a read that fails or lies leaves on screen.
#include <QtTest>

#include "LEZWalletAccountModel.h"
#include "explorer/explorer_data.h"
#include "logos_sdk.h"
#include "token_book.h"
#include "token_holdings.h"

namespace {
const QString kOrg = QStringLiteral("LogosTest");
const QString kApp = QStringLiteral("TokenHoldingsTest");
const QString kNetwork = QStringLiteral("https://testnet.example");
QString id(const char *byte) { return QString::fromLatin1(byte).repeated(32); }
const QString kOwner = id("11"), kOther = id("12"), kPrivate = id("99");
const QString kMint = id("22"), kToken = id("d7"), kAta = id("b1");
const QString kBig = QStringLiteral("340282366920938463463374607431768211455");

QString state(const QString &program, const QString &data) {
    return QStringLiteral(R"({"program":"%1","data":"%2"})").arg(program, data);
}
QString account(const QStringList &states) {
    return QStringLiteral(R"({"nonce":"0","actor_states":[%1]})").arg(states.join(','));
}
QString definitionData(const QString &name) {
    const QByteArray utf8 = name.toUtf8();
    const QByteArray size(1, static_cast<char>(utf8.size()));
    return "00" + size.toHex() + "000000" + utf8.toHex() + QString(32, '0') + "00";
}
QString holdingData(const QString &mint, const QString &balanceLe = QString(32, 'f')) { return "01" + mint + balanceLe; }
QString ata(const QString &owner, const QString &mint = kMint, const QString &ataProgram = kAta) {
    return token_state::holdingAddress(ataProgram, kToken, owner, mint);
}
QVariantMap touched(const QString &accountId, const QString &program) {
    return {{"accountId", explorer::accountHexToBase58(accountId)}, {"programAccountId", explorer::accountHexToBase58(program)}};
}
TokenBook::Token listing(const QString &symbol = QStringLiteral("zXMR-1")) { return {kMint, kToken, kAta, symbol, 12, "zXMR"}; }
}  // namespace

class TokenHoldingsTest : public QObject {
    Q_OBJECT

    QTemporaryDir settings;
    LogosModules *m = nullptr;
    LEZWalletAccountModel *model = nullptr;
    TokenBook *book = nullptr;
    TokenHoldings *tokens = nullptr;
    QList<QPair<int, QString>> added;
    bool explorerReady = false;
    QHash<QString, QVariantList> txs;  // by Base58 account
    QStringList txReads;

    FakeLezCore &lez() { return m->lez_core; }
    QVariantList rows(const QString &accountId = kOwner) const { return model->tokensOf(accountId); }
    QVariantMap row(const QString &accountId = kOwner) const {
        return rows(accountId).size() == 1 ? rows(accountId).first().toMap() : QVariantMap();
    }
    void readAll() {
        tokens->read();
        QTest::qWait(30);
    }
    void mint(const QString &name = QStringLiteral("zXMR market 1")) {
        lez().accounts[kMint] = account({state(kToken, definitionData(name))});
    }

private slots:
    void initTestCase() {
        QVERIFY(settings.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settings.path());
    }
    void init() {
        QSettings(kOrg, kApp).clear();
        m = new LogosModules;
        model = new LEZWalletAccountModel;
        model->replaceFromVariantList({QVariantMap{{"account_id", kOwner}, {"is_public", true}},
                                       QVariantMap{{"account_id", kPrivate}, {"is_public", false}, {"npk", "k"}}});
        book = new TokenBook(kOrg, kApp);
        added.clear();
        txs.clear();
        txReads.clear();
        explorerReady = false;
        tokens = new TokenHoldings(model, book,
                                   {[this] { return explorerReady; },
                                    [this](const QString &a, std::function<void(const QVariantList &)> done) {
                                        txReads << a;
                                        QTimer::singleShot(0, this, [this, a, done] { done(txs.value(a)); });
                                    }});
        connect(tokens, &TokenHoldings::added, this, [this](int ticket, const QString &code) { added << qMakePair(ticket, code); });
        tokens->attach(m);
        tokens->setNetwork(kNetwork, kAta);
    }
    void cleanup() {
        // A private account, or the holding a private account would have, is never asked about.
        QVERIFY(!lez().accountReads.contains(kPrivate));
        QVERIFY(!lez().accountReads.contains(ata(kPrivate)));
        delete tokens;
        delete book;
        delete model;
        delete m;
    }

    // ---- the book ----

    void theBookIsKeptPerNetwork() {
        QVERIFY(book->follow(kMint, kToken, kAta));
        QVERIFY(!book->follow(kMint, kToken, kAta));
        TokenBook again(kOrg, kApp);
        QVERIFY(!again.follow(kMint, kToken, kAta));  // no network, no tokens
        again.setNetwork(QStringLiteral("http://127.0.0.1:3040"));
        QVERIFY(again.tokens().isEmpty());
        again.setNetwork(kNetwork);
        QCOMPARE(again.tokens().size(), 1);
        QVERIFY(!again.tokens().first().listed());
    }

    void aListingReplacesTheOneBefore() {
        QVERIFY(book->follow(kMint, kToken, kAta));
        QVERIFY(book->list(listing()));
        QCOMPARE(book->tokens().size(), 1);
        QCOMPARE(book->listing(kToken, kMint)->symbol, QStringLiteral("zXMR-1"));
        QVERIFY(book->lists(listing()));
        QVERIFY(!book->lists(listing(QStringLiteral("NEW"))));
        TokenBook::Token moved = listing(QStringLiteral("NEW"));
        moved.holdingProgram = id("b2");
        QVERIFY(book->list(moved));
        QCOMPARE(book->tokens().size(), 2);  // what the old holding program keeps is still looked for
        QCOMPARE(book->listing(kToken, kMint)->symbol, QStringLiteral("NEW"));
        QVERIFY(!book->tokens().first().listed());
        TokenBook again(kOrg, kApp);
        again.setNetwork(kNetwork);
        QCOMPARE(again.listing(kToken, kMint)->symbol, QStringLiteral("NEW"));
        QCOMPARE(again.listing(kToken, kMint)->decimals, 12);
    }

    void whatIsNotAListingIsRefused() {
        TokenBook::Token t = listing();
        t.addedBy.clear();
        QVERIFY(!book->list(t));
        t = listing(QStringLiteral(" X"));
        QVERIFY(!book->list(t));
        t = listing();
        t.decimals = 31;
        QVERIFY(!book->list(t));
        t = listing();
        t.definition = t.definition.toUpper().replace('2', 'A');
        QVERIFY(!book->list(t));
        QVERIFY(!book->follow(QStringLiteral("zz"), kToken, kAta));
        QVERIFY(book->tokens().isEmpty());
    }

    void savedEntriesAreCheckedOnTheWayIn() {
        QSettings s(kOrg, kApp);
        s.beginGroup("tokens");
        const QJsonObject good{{"definition", kMint}, {"program", kToken}, {"holdingProgram", kAta}};
        QJsonObject halfListed = good;
        halfListed.insert("symbol", "zXMR-1");
        s.setValue(QString::fromLatin1(QUrl::toPercentEncoding("http://edited")),
                   QJsonDocument(QJsonArray{QJsonObject(), 7, halfListed, good, good}).toJson());
        s.sync();
        book->setNetwork(QStringLiteral("http://edited"));
        QCOMPARE(book->tokens().size(), 1);
        QVERIFY(!book->tokens().first().listed());
    }

    // ---- the reads ----

    void aListedTokenShowsWhatTheAppSaid() {
        mint();
        QVERIFY(book->list(listing()));
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint))});
        readAll();
        QCOMPARE(row()["symbol"].toString(), QStringLiteral("zXMR-1"));
        QCOMPARE(row()["decimals"].toInt(), 12);
        QCOMPARE(row()["addedBy"].toString(), QStringLiteral("zXMR"));
        QCOMPARE(row()["name"].toString(), QStringLiteral("zXMR market 1"));
        QCOMPARE(row()["balance"].toString(), kBig);
        QCOMPARE(row()["holding"].toString(), ata(kOwner));
        QCOMPARE(row()["holdingProgram"].toString(), kAta);
        QCOMPARE(row()["definitionAddress"].toString(), explorer::accountHexToBase58(kMint));
    }

    void anUnlistedTokenClaimsNothing() {
        // Its name is the listed token's symbol: still no symbol, no decimals, nobody to vouch for it.
        mint(QStringLiteral("zXMR-1"));
        QVERIFY(book->follow(kMint, kToken, kAta));
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint))});
        readAll();
        QCOMPARE(row()["name"].toString(), QStringLiteral("zXMR-1"));
        QCOMPARE(row()["symbol"].toString(), QString());
        QCOMPARE(row()["decimals"].toInt(), -1);
        QCOMPARE(row()["addedBy"].toString(), QString());
    }

    void aListedTokenInAnotherProgramsKeepingIsUnverified() {
        mint();
        QVERIFY(book->list(listing()));
        QVERIFY(book->follow(kMint, kToken, id("b2")));
        lez().accounts[ata(kOwner, kMint, id("b2"))] = account({state(kToken, holdingData(kMint))});
        readAll();
        QCOMPARE(row()["holdingProgram"].toString(), id("b2"));
        QCOMPARE(row()["addedBy"].toString(), QString());
        QCOMPARE(row()["symbol"].toString(), QString());
    }

    void anAccountThatIsItselfAHolding() {
        mint();
        lez().accounts[kOwner] = account({state(kToken, holdingData(kMint))});
        readAll();
        QCOMPARE(row()["holding"].toString(), kOwner);
        QCOMPARE(row()["holdingProgram"].toString(), QString());
    }

    void aHoldingOfWhatIsNotATokenIsNotShown() {
        const QStringList mints{QString(), account({state(kToken, holdingData(kMint))}), account({state(id("d8"), definitionData("x"))}),
                                account({state(kToken, definitionData("x") + "00")}), account({state(kToken, definitionData("x").chopped(2))})};
        for (const QString &mintAccount : mints) {
            lez().accounts[kMint] = mintAccount;
            lez().accounts[kOwner] = account({state(kToken, holdingData(kMint))});
            readAll();
            QVERIFY2(rows().isEmpty(), qPrintable(mintAccount));
        }
    }

    void hostileStateAtAHoldingsAddressIsNotABalance() {
        mint();
        QVERIFY(book->follow(kMint, kToken, kAta));
        const QStringList states{state(kToken, holdingData(kMint).chopped(2)), state(kToken, holdingData(kMint) + "00"),
                                 state(id("d8"), holdingData(kMint)), state(kToken, holdingData(id("23"))), state(kToken, "zz")};
        for (const QString &s : states) {
            lez().accounts[ata(kOwner)] = account({s});
            readAll();
            QVERIFY2(rows().isEmpty(), qPrintable(s));
        }
    }

    void aFailedReadKeepsTheLastValue() {
        mint();
        QVERIFY(book->list(listing()));
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint))});
        lez().accounts[kOwner] = account({state(kToken, holdingData(kMint, "05" + QString(30, '0')))});
        readAll();
        const QVariantList before = rows();
        QCOMPARE(before.size(), 2);

        const auto chain = lez().accounts;
        lez().accounts.clear();  // read, and "" for everything
        readAll();
        QCOMPARE(rows(), before);
        lez().accountCallError = "timeout";
        const qsizetype asked = lez().accountReads.size();
        readAll();
        QCOMPARE(rows(), before);
        QCOMPARE(lez().accountReads.size(), asked + 1);  // the rest waits for the next poll

        lez().accountCallError.clear();
        lez().accounts = chain;
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint, QString(32, '0')))});
        readAll();
        QCOMPARE(rows().at(1).toMap()["balance"].toString(), QStringLiteral("0"));
    }

    void tokensSurviveARelisting() {
        mint();
        QVERIFY(book->follow(kMint, kToken, kAta));
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint))});
        readAll();
        model->replaceFromVariantList({QVariantMap{{"account_id", kOther}, {"is_public", true}},
                                       QVariantMap{{"account_id", kOwner}, {"is_public", true}}});
        QCOMPARE(rows().size(), 1);
        QVERIFY(rows(kOther).isEmpty());
    }

    void oneReadAtATime() {
        lez().holdCalls << "get_account_public";
        tokens->read();
        tokens->read();
        QCOMPARE(lez().accountReads.size(), 1);
        tokens->readAgain();
        lez().holdCalls.clear();
        lez().release();
        QTest::qWait(30);
        QCOMPARE(lez().accountReads.size(), 2);
    }

    void anotherNetworkDropsWhatIsShownAndAskedFor() {
        mint();
        QVERIFY(book->follow(kMint, kToken, kAta));
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint))});
        readAll();
        QCOMPARE(rows().size(), 1);
        lez().holdCalls << "get_account_public";
        tokens->read();
        tokens->setNetwork(QStringLiteral("http://127.0.0.1:3040"), QString());
        QVERIFY(rows().isEmpty());
        lez().holdCalls.clear();
        lez().release();
        readAll();
        QVERIFY(rows().isEmpty());
    }

    void nothingIsAskedOnceStopped() {
        tokens->stop();
        readAll();
        QVERIFY(lez().accountReads.isEmpty());
    }

    // ---- found in transactions ----

    void aHoldingInATransactionIsFoundOnce() {
        mint();
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint))});
        const QString owner58 = explorer::accountHexToBase58(kOwner);
        txs[owner58] = {QVariantMap{{"accounts", QVariantList{touched(kOwner, kAta), touched(ata(kOwner), kToken), touched(kMint, kToken)}}}};
        tokens->setNetwork(QStringLiteral("http://custom"), QString());  // no ATA program is known
        tokens->discover();
        readAll();
        QVERIFY(txReads.isEmpty());  // the Explorer isn't there yet
        explorerReady = true;
        readAll();
        QCOMPARE(row()["balance"].toString(), kBig);
        QCOMPARE(row()["holdingProgram"].toString(), kAta);
        QCOMPARE(row()["addedBy"].toString(), QString());
        readAll();
        QCOMPARE(txReads, QStringList{owner58});
        QCOMPARE(book->tokens().size(), 1);
    }

    void someoneElsesHoldingIsNotTaken() {
        mint();
        lez().accounts[ata(kOther)] = account({state(kToken, holdingData(kMint))});
        txs[explorer::accountHexToBase58(kOwner)] = {
            QVariantMap{{"accounts", QVariantList{touched(kOwner, kAta), touched(ata(kOther), kToken)}}}};
        explorerReady = true;
        tokens->discover();
        readAll();
        QVERIFY(book->tokens().isEmpty());
        QVERIFY(rows().isEmpty());
    }

    void aFoundHoldingWhoseMintIsNotATokenIsNotTaken() {
        lez().accounts[kMint] = account({state(kToken, holdingData(kMint))});
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint))});
        txs[explorer::accountHexToBase58(kOwner)] = {
            QVariantMap{{"accounts", QVariantList{touched(kOwner, kAta), touched(ata(kOwner), kToken)}}}};
        explorerReady = true;
        tokens->discover();
        readAll();
        QVERIFY(book->tokens().isEmpty());
        QVERIFY(rows().isEmpty());
    }

    // ---- added by hand ----

    void addedByMintId() {
        mint();
        lez().accounts[ata(kOwner)] = account({state(kToken, holdingData(kMint))});
        tokens->add(1, " " + explorer::accountHexToBase58(kMint) + " ", QString());
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.last(), qMakePair(1, QString()));
        QTRY_COMPARE(rows().size(), 1);
        QCOMPARE(row()["addedBy"].toString(), QString());
        tokens->add(2, kMint, QString());
        QTRY_COMPARE(added.size(), 2);
        QCOMPARE(added.last().second, QStringLiteral("known"));
    }

    void whatCannotBeAdded() {
        mint();
        lez().accounts[kOther] = account({state(kToken, holdingData(kMint))});
        const QList<QStringList> cases{{"nope", "", "bad_mint"}, {kPrivate, "", "missing"}, {id("77"), "", "missing"},
                                       {kOther, "", "not_token"}, {kMint, "nope", "bad_program"}};
        for (const QStringList &c : cases) {
            added.clear();
            tokens->add(1, c.at(0), c.at(1));
            QTRY_COMPARE(added.size(), 1);
            QCOMPARE(added.last().second, c.at(2));
        }
        QVERIFY(book->tokens().isEmpty());
    }

    void theHoldingProgramIsAskedForWhenNoneIsKnown() {
        mint();
        tokens->setNetwork(QStringLiteral("http://custom"), QString());
        tokens->add(1, kMint, QString());
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.last().second, QStringLiteral("need_program"));
        tokens->add(2, kMint, explorer::accountHexToBase58(kAta));
        QTRY_COMPARE(added.size(), 2);
        QCOMPARE(added.last().second, QString());
        QCOMPARE(book->tokens().first().holdingProgram, kAta);
        QCOMPARE(book->holdingProgramFor(id("d8")), kAta);
    }
};

QTEST_GUILESS_MAIN(TokenHoldingsTest)
#include "token_holdings_test.moc"
