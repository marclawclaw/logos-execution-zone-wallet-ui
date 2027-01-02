// The tokens an account holds besides the native one, as the account model's `tokens` role lists
// them (TokenHoldings). The chain gives a token a name and nothing else, and anyone can make a
// token of any name. So only a token that an app listed and the person approved goes by a symbol
// and has decimals; any other goes by its token id, in base units, and its name is a claim.
.import "Base58.js" as Base58
.import "Format.js" as Format
.import "Units.js" as Units

function isListed(token) {
    return !!token && (token.addedBy || "").length > 0
}

function title(token) {
    if (!token) return ""
    return isListed(token) ? token.symbol : Format.shortenMiddle(token.definitionAddress)
}

// Who vouches for it, in words.
function standing(token) {
    return isListed(token) ? qsTr("Listed by %1").arg(token.addedBy) : qsTr("Unverified")
}

// What its amounts are typed and read in: its own decimals, or whole base units.
function decimals(token) {
    return isListed(token) ? token.decimals : 0
}

function amount(baseUnits, token, locale) {
    const plain = Units.formatPlain(baseUnits, locale, decimals(token))
    if (plain.length === 0) return "—"
    return isListed(token) ? plain + " " + token.symbol : qsTr("%1 base units").arg(plain)
}

// Listed ones first, each group in the wallet's order: made-up tokens don't push real ones down.
function ordered(tokens) {
    const all = tokens || []
    return all.filter(t => isListed(t)).concat(all.filter(t => !isListed(t)))
}
