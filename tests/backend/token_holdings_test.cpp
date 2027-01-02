// TokenBook, TokenHoldings and TokenSend against a fake lez_core (fakes/logos_sdk.h): what an
// account is shown to hold, what is never asked, what a read that fails or lies leaves on screen, and
// who a token is sent to.
#include <QtTest>

#include "LEZWalletAccountModel.h"
#include "explorer/explorer_data.h"
#include "logos_sdk.h"
#include "token_book.h"
#include "token_holdings.h"
#include "token_send.h"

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
    TokenSend *sender = nullptr;
    QString foundHolding;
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

    // kOwner holds kMint, in its associated holding or as the account itself.
    void hold(const QString &address) {
        mint();
        book->follow(kMint, kToken, kAta, TokenBook::Source::Typed);
        lez().accounts[address] = account({state(kToken, holdingData(kMint))});
        readAll();
        QCOMPARE(rows().size(), 1);
        lez().accountReads.clear();
    }
    QString key() const { return row()["key"].toString(); }
    // What findRecipient says of `to`, with the holding in foundHolding.
    QString recipient(const QString &to) {
        QSignalSpy spy(sender, &TokenSend::recipientFound);
        sender->findRecipient(5, kOwner, key(), to);
        if (spy.isEmpty() && !spy.wait(1000))
            return QStringLiteral("no answer");
        foundHolding = spy.first().at(2).toString();
        return spy.size() == 1 && spy.first().at(0).toInt() == 5 ? spy.first().at(1).toString() : QStringLiteral("answered twice");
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
        sender = new TokenSend(model, tokens);
        sender->attach(m);
    }
    void cleanup() {
        // A private account, or the holding a private account would have, is never asked about.
        QVERIFY(!lez().accountReads.contains(kPrivate));
        QVERIFY(!lez().accountReads.contains(ata(kPrivate)));
        delete sender;
        delete tokens;
        delete book;
        delete model;
        delete m;
    }

    // ---- the book ----

    void theBookIsKeptPerNetwork() {
        QVERIFY(book->follow(kMint, kToken, kAta, TokenBook::Source::Typed));
        QVERIFY(!book->follow(kMint, kToken, kAta, TokenBook::Source::Typed));
        TokenBook again(kOrg, kApp);
        QVERIFY(!again.follow(kMint, kToken, kAta, TokenBook::Source::Typed));  // no network, no tokens
        again.setNetwork(QStringLiteral("http://127.0.0.1:3040"));
        QVERIFY(again.tokens().isEmpty());
        again.setNetwork(kNetwork);
        QCOMPARE(again.tokens().size(), 1);
        QVERIFY(!again.tokens().first().listed());
    }

    void aListingReplacesTheOneBefore() {
        QVERIFY(book->follow(kMint, kToken, kAta, TokenBook::Source::Typed));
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
        QVERIFY(!book->follow(QStringLiteral("zz"), kToken, kAta, TokenBook::Source::Typed));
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
        QVERIFY(book->follow(kMint, kToken, kAta, TokenBook::Source::Typed));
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
        QVERIFY(book->follow(kMint, kToken, id("b2"), TokenBook::Source::Typed));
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
        QVERIFY(book->follow(kMint, kToken, kAta, TokenBook::Source::Typed));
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
        QVERIFY(book->follow(kMint, kToken, kAta, TokenBook::Source::Typed));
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
        QVERIFY(book->follow(kMint, kToken, kAta, TokenBook::Source::Typed));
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
        QCOMPARE(book->holdingProgramFor(kToken, kMint), kAta);
        // Nor is it taken for another token without the person seeing it.
        lez().accounts[id("23")] = account({state(kToken, definitionData("another"))});
        tokens->add(3, id("23"), QString());
        QTRY_COMPARE(added.size(), 3);
        QCOMPARE(added.last().second, QStringLiteral("need_program"));
        QCOMPARE(book->tokens().size(), 1);
    }

    // ---- whose holding program is used ----

    void aHoldingProgramOnlyFoundOnChainIsNeverTheDefault() {
        const QString theirs = id("b9");
        tokens->setNetwork(QStringLiteral("http://custom"), QString());
        mint();
        lez().accounts[id("23")] = account({state(kToken, definitionData("another"))});
        lez().accounts[ata(kOwner, kMint, theirs)] = account({state(kToken, holdingData(kMint))});
        txs[explorer::accountHexToBase58(kOwner)] = {
            QVariantMap{{"accounts", QVariantList{touched(kOwner, theirs), touched(ata(kOwner, kMint, theirs), kToken)}}}};
        explorerReady = true;
        tokens->discover();
        readAll();
        QCOMPARE(row()["holdingProgram"].toString(), theirs);
        QCOMPARE(book->holdingProgramFor(kToken, kMint), QString());
        tokens->add(1, id("23"), QString());
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.last().second, QStringLiteral("need_program"));
        // Nor does it keep what the recipient gets.
        lez().accounts[kOther] = account({});
        QCOMPARE(recipient(kOther), QStringLiteral("no_program"));
        QVERIFY(!sender->createHolding(kOwner, key(), kOther, QString(), false).contains("success"));
        QVERIFY(lez().sent.isEmpty());
        // Typed, it is the person's choice, and it stays so.
        tokens->add(2, kMint, theirs);
        QTRY_COMPARE(added.size(), 2);
        QCOMPARE(added.last().second, QString());
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
        TokenBook again(kOrg, kApp);
        again.setNetwork(QStringLiteral("http://custom"));
        QCOMPARE(again.holdingProgramFor(kToken, kMint), theirs);
    }

    void aFoundHoldingIsSpentByItsProgramAndPaidIntoTheNetworks() {
        const QString theirs = id("b9");
        mint();
        QVERIFY(book->follow(kMint, kToken, theirs, TokenBook::Source::Discovered));
        lez().accounts[ata(kOwner, kMint, theirs)] = account({state(kToken, holdingData(kMint))});
        readAll();
        lez().accounts[kOther] = account({});
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
        sender->createHolding(kOwner, key(), kOther, QString(), false);
        QCOMPARE(lez().sent.last().programs.first(), kAta);
        QCOMPARE(lez().sent.last().accounts.at(1), ata(kOther));
        sender->transfer(kOwner, key(), ata(kOther), QStringLiteral("1"), QString(), false);
        QCOMPARE(lez().sent.last().programs.first(), theirs);
        // One the recipient has there already is paid, with nothing made.
        lez().accounts[ata(kOther, kMint, theirs)] = account({state(kToken, holdingData(kMint))});
        QCOMPARE(recipient(kOther), QStringLiteral("ready"));
        QCOMPARE(foundHolding, ata(kOther, kMint, theirs));
        lez().accounts[ata(kOther)] = account({state(kToken, holdingData(kMint))});
        QCOMPARE(recipient(kOther), QStringLiteral("ready"));
        QCOMPARE(foundHolding, ata(kOther));
    }

    void theHoldingProgramOfOneTokenIsNotAnothers_data() {
        QTest::addColumn<bool>("approved");
        QTest::addColumn<QString>("bad");
        QTest::newRow("typed") << false << id("bb");
        QTest::newRow("approved") << true << id("bb");
        QTest::newRow("the one this token was found under") << true << id("b9");
    }
    void theHoldingProgramOfOneTokenIsNotAnothers() {
        QFETCH(bool, approved);
        QFETCH(QString, bad);
        const QString theirs = id("b9");
        tokens->setNetwork(QStringLiteral("http://custom"), QString());
        mint();
        QVERIFY(book->follow(kMint, kToken, theirs, TokenBook::Source::Discovered));
        TokenBook::Token junk = listing(QStringLiteral("JUNK"));
        junk.definition = id("23");
        junk.holdingProgram = bad;
        QVERIFY(approved ? book->list(junk) : book->follow(junk.definition, kToken, bad, TokenBook::Source::Typed));
        lez().accounts[ata(kOwner, kMint, theirs)] = account({state(kToken, holdingData(kMint))});
        readAll();
        lez().accounts[kOther] = account({});
        QCOMPARE(recipient(kOther), QStringLiteral("no_program"));
        lez().accounts[ata(kOther, kMint, theirs)] = account({state(kToken, holdingData(kMint))});
        QCOMPARE(recipient(kOther), QStringLiteral("ready"));
        QCOMPARE(foundHolding, ata(kOther, kMint, theirs));
        QVERIFY(bad == theirs || !lez().accountReads.contains(ata(kOther, kMint, bad)));
    }

    void aListingsOwnHoldingProgramIsUsed_data() {
        QTest::addColumn<QString>("preset");
        QTest::newRow("no preset") << QString();
        QTest::newRow("before the network's") << id("b2");
    }
    void aListingsOwnHoldingProgramIsUsed() {
        QFETCH(QString, preset);
        tokens->setNetwork(QStringLiteral("http://custom"), preset);
        mint();
        QVERIFY(book->follow(id("23"), kToken, id("bb"), TokenBook::Source::Typed));
        QVERIFY(book->list(listing()));
        lez().accounts[kOwner] = account({state(kToken, holdingData(kMint))});
        readAll();
        lez().accounts[kOther] = account({});
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
        sender->createHolding(kOwner, key(), kOther, QString(), false);
        QCOMPARE(lez().sent.last().programs.first(), kAta);
        // Not when the sender's holding is under the network's: a listing doesn't move those.
        if (preset.isEmpty())
            return;
        lez().accounts.remove(kOwner);
        QVERIFY(book->follow(kMint, kToken, preset, TokenBook::Source::Discovered));
        lez().accounts[ata(kOwner, kMint, preset)] = account({state(kToken, holdingData(kMint))});
        tokens->setNetwork(QStringLiteral("http://another"), preset);
        tokens->setNetwork(QStringLiteral("http://custom"), preset);
        readAll();
        sender->createHolding(kOwner, key(), kOther, QString(), false);
        QCOMPARE(lez().sent.last().programs.first(), preset);
    }

    void anOfferNamesTheNetworksHoldingProgramWhenItIsAnother() {
        const auto named = [this] {
            return tokens->offer(listing(), QString()).value(QStringLiteral("networkHoldingProgramAddress")).toString();
        };
        tokens->setNetwork(QStringLiteral("http://custom"), id("b7"));
        QCOMPARE(named(), explorer::accountHexToBase58(id("b7")));
        tokens->setNetwork(QStringLiteral("http://custom"), kAta);
        QCOMPARE(named(), QString());
        tokens->setNetwork(QStringLiteral("http://custom"), QString());
        QCOMPARE(named(), QString());
    }

    void theProgramTypedLastIsUsed() {
        QVERIFY(book->follow(kMint, kToken, id("b2"), TokenBook::Source::Discovered));
        QVERIFY(book->follow(kMint, kToken, id("b3"), TokenBook::Source::Typed));
        QVERIFY(book->follow(kMint, kToken, id("b2"), TokenBook::Source::Typed));
        QCOMPARE(book->holdingProgramFor(kToken, kMint), id("b2"));
    }

    void theNetworksProgramIsNotTheOneTyped() {
        mint();
        tokens->add(1, kMint, QString());
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.last().second, QString());
        QCOMPARE(book->tokens().first().holdingProgram, kAta);
        QCOMPARE(book->holdingProgramFor(kToken, kMint), QString());
    }

    void theSourceIsKeptAndAReplacedListingLosesItsSay() {
        const QString found = id("b9");
        QVERIFY(book->follow(kMint, kToken, found, TokenBook::Source::Discovered));
        QCOMPARE(book->holdingProgramFor(kToken, kMint), QString());
        QVERIFY(book->list(listing()));
        QCOMPARE(book->holdingProgramFor(kToken, kMint), kAta);
        TokenBook again(kOrg, kApp);
        again.setNetwork(kNetwork);
        QCOMPARE(again.holdingProgramFor(kToken, kMint), kAta);
        QVERIFY(!again.trusts(kToken, kMint, found));
        TokenBook::Token moved = listing();
        moved.holdingProgram = id("b2");
        QVERIFY(book->list(moved));
        QCOMPARE(book->holdingProgramFor(kToken, kMint), id("b2"));
        QVERIFY(!book->trusts(kToken, kMint, kAta));
    }

    // ---- what the person is asked ----

    void anOfferNamesItsProgramsAndTheOtherEntriesOfItsMint() {
        hold(ata(kOwner));
        QVERIFY(book->list(listing()));
        const auto b58 = [](const QString &hex) { return explorer::accountHexToBase58(hex); };
        TokenBook::Token fake = listing();
        fake.program = id("d8");
        QVariantMap offer = tokens->offer(fake, QStringLiteral("zXMR market 1"));
        QCOMPARE(offer["programAddress"].toString(), b58(id("d8")));
        QCOMPARE(offer["holdingProgramAddress"].toString(), b58(kAta));
        QVERIFY(offer["replaces"].toMap().isEmpty());
        QCOMPARE(offer["others"].toList().size(), 1);
        QCOMPARE(offer["others"].toList().first().toMap()["programAddress"].toString(), b58(kToken));
        QCOMPARE(offer["others"].toList().first().toMap()["addedBy"].toString(), QStringLiteral("zXMR"));

        TokenBook::Token moved = listing();
        moved.holdingProgram = id("b2");
        offer = tokens->offer(moved, QString());
        QCOMPARE(offer["replaces"].toMap()["holdingProgramAddress"].toString(), b58(kAta));
        QCOMPARE(offer["holdingProgramAddress"].toString(), b58(id("b2")));
        QVERIFY(offer["others"].toList().isEmpty());

        // The row of a held one names them too, whichever accounts hold those.
        QVERIFY(book->list(fake));
        readAll();
        QCOMPARE(row()["holdingProgramAddress"].toString(), b58(kAta));
        QCOMPARE(row()["twins"].toList().size(), 1);
        QCOMPARE(row()["twins"].toList().first().toMap()["programAddress"].toString(), b58(id("d8")));
        QCOMPARE(row()["twins"].toList().first().toMap()["addedBy"].toString(), QStringLiteral("zXMR"));

        QVERIFY(book->follow(kMint, kToken, id("b3"), TokenBook::Source::Discovered));
        QCOMPARE(tokens->offer(moved, QString())["others"].toList().size(), 2);
    }

    void anOfferNamesAnotherTokenListedByItsSymbol() {
        TokenBook::Token other = listing(QStringLiteral("ZX.MR_1"));
        other.definition = id("23");
        QVERIFY(book->list(other));
        const QVariantList same = tokens->offer(listing(), QString())["sameSymbol"].toList();
        QCOMPARE(same.size(), 1);
        QCOMPARE(same.first().toMap()["symbol"].toString(), QStringLiteral("ZX.MR_1"));
        QCOMPARE(same.first().toMap()["definitionAddress"].toString(), explorer::accountHexToBase58(id("23")));
        QVERIFY(tokens->offer(listing(QStringLiteral("zXMR-2")), QString())["sameSymbol"].toList().isEmpty());
        QVERIFY(tokens->offer(other, QString())["sameSymbol"].toList().isEmpty());  // itself
    }

    void anOfferNamesATokenThatAnAccountItselfHolds() {
        mint();
        lez().accounts[kOwner] = account({state(kToken, holdingData(kMint))});
        readAll();
        QVERIFY(book->tokens().isEmpty());
        TokenBook::Token fake = listing();
        fake.program = id("d8");
        const QVariantList others = tokens->offer(fake, QString())["others"].toList();
        QCOMPARE(others.size(), 1);
        QCOMPARE(others.first().toMap()["programAddress"].toString(), explorer::accountHexToBase58(kToken));
        QCOMPARE(others.first().toMap()["holdingProgramAddress"].toString(), QString());
        QVERIFY(tokens->offer(listing(), QString())["others"].toList().isEmpty());  // the same token
        // Named once when the book has it too.
        QVERIFY(book->follow(kMint, kToken, kAta, TokenBook::Source::Typed));
        QCOMPARE(tokens->offer(fake, QString())["others"].toList().size(), 1);
    }

    // ---- sent ----

    void theRecipientsAssociatedHoldingIsPaid() {
        hold(ata(kOwner));
        lez().accounts[kOther] = account({});
        lez().accounts[ata(kOther)] = account({state(kToken, holdingData(kMint))});
        QCOMPARE(recipient(explorer::accountHexToBase58(kOther)), QStringLiteral("ready"));
        QCOMPARE(foundHolding, ata(kOther));
    }

    void aRecipientThatIsAHoldingIsPaidItself() {
        hold(ata(kOwner));
        lez().accounts[ata(kOther)] = account({state(kToken, holdingData(kMint))});
        QCOMPARE(recipient(ata(kOther)), QStringLiteral("ready"));
        QCOMPARE(foundHolding, ata(kOther));
        QCOMPARE(lez().accountReads, QStringList{ata(kOther)});
    }

    void aRecipientWithoutAHoldingNeedsOneMade() {
        hold(ata(kOwner));
        lez().accounts[kOther] = account({});
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
        QCOMPARE(foundHolding, QString());
        // Another program's state on the address is no holding of this token's.
        lez().accounts[ata(kOther)] = account({state(id("d8"), holdingData(kMint))});
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
    }

    void aHoldingOfAnotherTokenIsNotPaid() {
        hold(ata(kOwner));
        const QString another = account({state(kToken, holdingData(id("23")))});
        lez().accounts[kOther] = another;
        QCOMPARE(recipient(kOther), QStringLiteral("other_token"));
        lez().accounts[kOther] = account({});
        lez().accounts[ata(kOther)] = another;
        QCOMPARE(recipient(kOther), QStringLiteral("other_token"));
        QCOMPARE(foundHolding, QString());
    }

    void aWalletAccountThatHoldsAnotherTokenHasAnAssociatedHolding() {
        model->replaceFromVariantList({QVariantMap{{"account_id", kOwner}, {"is_public", true}},
                                       QVariantMap{{"account_id", kOther}, {"is_public", true}}});
        hold(ata(kOwner));
        lez().accounts[kOther] = account({state(kToken, holdingData(id("23")))});
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
        // Nor need it be on chain yet: the wallet holds its key.
        lez().accounts.remove(kOther);
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
    }

    void anAccountTheChainHasNeverSeenIsNotPaid() {
        hold(ata(kOwner));
        QCOMPARE(recipient(kOther), QStringLiteral("unseen"));
        QVERIFY(!lez().accountReads.contains(ata(kOther)));
        // Nor if somebody made a holding for it: anyone can.
        lez().accounts[ata(kOther)] = account({state(kToken, holdingData(kMint))});
        QCOMPARE(recipient(kOther), QStringLiteral("unseen"));
    }

    void aHoldingUnderAnyProgramIsNotPaid() {
        hold(ata(kOwner));
        lez().accounts[kOther] = account({state(id("d8"), holdingData(id("23")))});
        QCOMPARE(recipient(kOther), QStringLiteral("other_token"));
        // The same mint under another program is another token.
        lez().accounts[kOther] = account({state(id("d8"), holdingData(kMint))});
        QCOMPARE(recipient(kOther), QStringLiteral("other_token"));
    }

    void aMintUnderAnyProgramIsNotPaid() {
        hold(ata(kOwner));
        lez().accounts[kOther] = account({state(id("d8"), definitionData("x"))});
        QCOMPARE(recipient(kOther), QStringLiteral("token"));
    }

    void anAccountAProgramControlsIsNotPaid() {
        hold(ata(kOwner));
        const QString pool = account({state(id("d8"), "0102")});
        lez().accounts[kOther] = pool;
        QCOMPARE(recipient(kOther), QStringLiteral("program_owned"));
        // A key has signed for it, so it can spend.
        lez().accounts[kOther] = QString(pool).replace(R"("nonce":"0")", R"("nonce":"1")");
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
        // It has only got native coins.
        lez().accounts[kOther] = account({state(QString(64, '0'), "05" + QString(30, '0'))});
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
        // It is the wallet's own, which has the key.
        lez().accounts[kOther] = pool;
        model->replaceFromVariantList({QVariantMap{{"account_id", kOwner}, {"is_public", true}},
                                       QVariantMap{{"account_id", kOther}, {"is_public", true}}});
        QCOMPARE(recipient(kOther), QStringLiteral("create"));
    }

    void aProgramIsNotPaid() {
        hold(ata(kOwner));
        lez().accounts[kOther] = account({state(id("fe"), "0102")});
        QCOMPARE(recipient(kOther), QStringLiteral("program"));
    }

    void whoCannotBePaid() {
        hold(ata(kOwner));
        QCOMPARE(recipient(kMint), QStringLiteral("token"));
        lez().accountReads.clear();
        QCOMPARE(recipient(kPrivate), QStringLiteral("private"));
        QCOMPARE(recipient(kOwner), QStringLiteral("self"));
        QCOMPARE(recipient(ata(kOwner)), QStringLiteral("self"));
        QCOMPARE(recipient(QStringLiteral("nope")), QStringLiteral("bad_address"));
        QVERIFY(lez().accountReads.isEmpty());
    }

    void aRecipientThatCannotBeReadIsNotTakenForANewOne() {
        hold(ata(kOwner));
        const QHash<QString, QString> chain = lez().accounts;
        lez().accounts.clear();
        QCOMPARE(recipient(kOther), QStringLiteral("unreadable"));
        lez().accounts = chain;
        lez().accountCallError = "timeout";
        QCOMPARE(recipient(kOther), QStringLiteral("unreadable"));
    }

    void aTokenNobodyKeepsForOthersPaysHoldingsOnly() {
        tokens->setNetwork(QStringLiteral("http://custom"), QString());
        mint();
        lez().accounts[kOwner] = account({state(kToken, holdingData(kMint))});
        readAll();
        lez().accounts[kOther] = account({});
        QCOMPARE(recipient(kOther), QStringLiteral("no_program"));
        lez().accounts[kOther] = account({state(kToken, holdingData(kMint))});
        QCOMPARE(recipient(kOther), QStringLiteral("ready"));
        QCOMPARE(foundHolding, kOther);
    }

    void anAssociatedHoldingIsSpentThroughItsProgram() {
        hold(ata(kOwner));
        QVERIFY(sender->transfer(kOwner, key(), ata(kOther), kBig, QStringLiteral("{\"tip\":\"1\"}"), true).contains("success"));
        const FakeLezCore::Sent &tx = lez().sent.first();
        QCOMPARE(tx.accounts, (QStringList{kOwner, ata(kOwner), ata(kOther)}));
        QCOMPARE(tx.programs, (QStringList{kAta, kToken, kToken}));
        QCOMPARE(tx.signers, (QList<bool>{true, false, false}));
        QCOMPARE(tx.root, 0);
        QCOMPARE(tx.payer, kOwner);
        QCOMPARE(tx.message, token_state::ataTransferMessage(kToken, kMint, ata(kOther), kBig));
        QCOMPARE(tx.feeParams, QStringLiteral("{\"tip\":\"1\"}"));
        QVERIFY(tx.dryRun);
    }

    void anAccountThatIsAHoldingSpendsItItself() {
        hold(kOwner);
        sender->transfer(kOwner, key(), kOther, QStringLiteral("9007199254740993"), QString(), false);
        const FakeLezCore::Sent &tx = lez().sent.first();
        QCOMPARE(tx.accounts, (QStringList{kOwner, kOther}));
        QCOMPARE(tx.programs, (QStringList{kToken, kToken}));
        QCOMPARE(tx.signers, (QList<bool>{true, false}));
        QCOMPARE(tx.message, token_state::transferMessage(kOther, QStringLiteral("9007199254740993")));
        QVERIFY(!tx.dryRun);
    }

    void theRecipientsHoldingIsMadeAtTheSendersCost() {
        hold(ata(kOwner));
        sender->createHolding(kOwner, key(), kOther, QString(), false);
        const FakeLezCore::Sent &tx = lez().sent.first();
        QCOMPARE(tx.accounts, (QStringList{kOwner, ata(kOther), kMint}));
        QCOMPARE(tx.programs, (QStringList{kAta, kToken, kToken}));
        QCOMPARE(tx.signers, (QList<bool>{true, false, false}));
        QCOMPARE(tx.payer, kOwner);
        QCOMPARE(tx.message, token_state::ataCreateMessage(kToken, kOther, kMint));
    }

    void whatIsNotAPaymentIsNotSent() {
        hold(ata(kOwner));
        for (const QString &amount : {QString(), QStringLiteral("-1"), QStringLiteral("1.5"), kBig + "0"})
            QVERIFY(!sender->transfer(kOwner, key(), ata(kOther), amount, QString(), false).contains("success"));
        sender->transfer(kOwner, key(), QStringLiteral("nope"), QStringLiteral("1"), QString(), false);
        sender->transfer(kPrivate, key(), ata(kOther), QStringLiteral("1"), QString(), false);
        sender->transfer(kOwner, QStringLiteral("another"), ata(kOther), QStringLiteral("1"), QString(), false);
        sender->createHolding(kOwner, key(), QStringLiteral("nope"), QString(), false);
        QVERIFY(lez().sent.isEmpty());
    }

    void aSendThatGetsNoAnswerMayHaveGoneOut() {
        hold(ata(kOwner));
        lez().sendCallError = "timeout";
        QVERIFY(sender->transfer(kOwner, key(), ata(kOther), QStringLiteral("1"), QString(), false).contains("look at the balance"));
        QVERIFY(!sender->transfer(kOwner, key(), ata(kOther), QStringLiteral("1"), QString(), true).contains("look at the balance"));
    }
};

QTEST_GUILESS_MAIN(TokenHoldingsTest)
#include "token_holdings_test.moc"
