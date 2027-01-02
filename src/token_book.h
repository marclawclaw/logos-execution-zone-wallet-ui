#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

// The tokens this wallet follows: the sequencer has no list of an account's holdings, so the
// wallet looks for the ones it knows of. One list per network, by its sequencer, kept in QSettings
// beside the other per-network settings. Nothing in it is checked against the chain, and nothing
// makes a token genuine: `addedBy` says which app asked for it and the person agreed.
class TokenBook {
public:
    // Where an entry came from. Anyone can put a holding on chain that is found under an account, so
    // what was only found there never decides which program keeps a token.
    // Discovered is also an entry added with the network's holding program, which nobody typed.
    enum class Source { Discovered, Typed, Approved };
    struct Token {
        QString definition;      // the mint, 64 hex, as every id here
        QString program;         // the token program it lives under
        QString holdingProgram;  // the ATA program that derives a person's holding of it
        // Only for a token an app listed and the person approved.
        QString symbol;
        int decimals = -1;  // -1 unknown
        QString addedBy;
        Source source = Source::Discovered;  // Approved for a listing, and only for one

        bool listed() const { return !addedBy.isEmpty(); }
        bool isToken(const QString& otherProgram, const QString& otherDefinition) const {
            return program == otherProgram && definition == otherDefinition;
        }
        // The same token kept by the same holding program.
        bool sameAs(const Token& t) const { return isToken(t.program, t.definition) && holdingProgram == t.holdingProgram; }
    };

    TokenBook(const QString& organization, const QString& application);

    // `sequencer`: its URL without trailing slashes; "" for none, which has no tokens and keeps none.
    void setNetwork(const QString& sequencer);

    const QVector<Token>& tokens() const { return m_tokens; }
    // The token is listed with these values already, whichever app asked.
    bool lists(const Token& token) const;
    // What an app listed `definition` as, or null. At most one listing per token.
    const Token* listing(const QString& program, const QString& definition) const;
    // The holding program the person chose for this token, never for another of its program: its
    // listing's, else the one typed last; "" for none.
    QString holdingProgramFor(const QString& program, const QString& definition) const;
    // Whether the person typed or approved `holdingProgram` for this token.
    bool trusts(const QString& program, const QString& definition, const QString& holdingProgram) const;
    // The same mint id under another token program or in another holding program's keeping.
    QVector<Token> others(const Token& token) const;

    // Follow a token Typed or Discovered: no symbol, nobody to vouch for it. False when the book has
    // it or an id isn't one; typing one that was only found makes it a typed one, and is true.
    bool follow(const QString& definition, const QString& program, const QString& holdingProgram, Source source);
    // A listing the person approved; takes the place of the token's previous one, whose holding
    // program is still followed. False when the token isn't a valid listing.
    bool list(const Token& token);

private:
    static QJsonObject toJson(const Token& token);
    static Token fromJson(const QJsonObject& json);
    static bool valid(const Token& token);
    bool has(const Token& token) const;
    void save() const;

    QString m_organization, m_application;
    QString m_network;
    QVector<Token> m_tokens;
};
