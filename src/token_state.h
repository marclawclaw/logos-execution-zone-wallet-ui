#pragma once

#include <optional>

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

// Tokens on LEZ v0.4.1, as the token and ATA programs of logos-blockchain/lez-programs write them:
// decoding their borsh state, where a person's holding is, and the messages that create and spend
// one. Qt Core only, so tests/backend/token_state_test.cpp checks it alone.
//
// Ids (accounts, and programs, which are accounts too) are 64 lowercase hex digits here, and
// amounts are decimal strings of the token's base units: a u128 runs far past 2^53.
//
// The chain says nothing of a token's symbol or decimals, and anyone can create a token of any
// name: what is decoded here is a claim, whatever it says.
namespace token_state {

// A token (its "mint"): TokenState::Definition.
struct Definition {
    QString name;
};

// One account's balance of one token: TokenState::Holding.
struct Holding {
    QString definition;
    QString balance;
};

// Strict: the whole of `state` must be the one value, or the result is empty.
std::optional<Definition> decodeDefinition(const QByteArray& state);
std::optional<Holding> decodeHolding(const QByteArray& state);

// LEZ's program loader: an account with a state under it is a deployed program.
inline const QString PROGRAM_LOADER = QStringLiteral("fe").repeated(32);

// An account as lez_core's get_account_public returns it. `found` is false for "", which is its
// answer both for an account that isn't on chain and for a read that failed.
struct ActorState {
    QString program;
    QByteArray data;
};
struct Account {
    bool found = false;
    bool signedOnce = false;     // its nonce isn't 0: somebody has signed for it with a key
    QVector<ActorState> states;  // without the native token program's

    std::optional<Definition> definitionUnder(const QString& program) const;
    std::optional<Holding> holdingUnder(const QString& program) const;
    // Under any program, whether or not it is a token program the wallet knows.
    bool isProgram() const;
    bool isSomeDefinition() const;
    bool isSomeHolding() const;
    // A program has data on it and no key has ever signed for it: a pool, a vault or the like, or
    // somebody's unused account that a program wrote on, which looks the same.
    bool looksProgramOwned() const;
};
Account readAccount(const QString& json);

// An id typed or pasted, in Base58 or hex, as 64 lowercase hex digits; "" when it is neither.
QString idFromText(const QString& text);

// Where the ATA program `holdingProgram` keeps `owner`'s holding of `definition`, a public PDA:
// pda(holdingProgram, sha256(tokenProgram || owner || definition)). "" when an id isn't one.
QString holdingAddress(const QString& holdingProgram, const QString& tokenProgram, const QString& owner,
                       const QString& definition);

// The programs' messages, borsh; empty when an id or the amount isn't one.
// token_core::Message::Transfer, sent to the paying holding.
QByteArray transferMessage(const QString& toHolding, const QString& amount);
// ata_core::Message::Transfer, sent to the owner's ATA actor.
QByteArray ataTransferMessage(const QString& tokenProgram, const QString& definition, const QString& toHolding,
                              const QString& amount);
// ata_core::Message::Create, which anyone may send and which keeps a holding that exists.
QByteArray ataCreateMessage(const QString& tokenProgram, const QString& owner, const QString& definition);

// The native token's name, as src/qml/Units.js has it.
inline const QString NATIVE_SYMBOL = QStringLiteral("TestToken");

// A symbol an app may give a token: a letter, then up to 15 of letters, digits, "-", "_" and ".", all
// ASCII. One that started with a digit would read as part of the amount. None that reads as the
// native token's.
bool validSymbol(const QString& symbol);
// Whether two symbols are the same but for case, "-", "_" and ".".
bool sameSymbol(const QString& a, const QString& b);
bool validDecimals(int decimals);

// A name from the chain, fit to show on one line: no control, format or line-breaking characters,
// and at most 64 characters.
QString shownName(const QString& name);

}  // namespace token_state
