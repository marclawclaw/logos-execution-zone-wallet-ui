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

// What tells it from another token with the same id, where its programs aren't shown: any program can
// have a token of that id. "" for the only listed one. `twins` is every other the wallet follows.
function whereKept(token) {
    const twins = (token && token.twins) || []
    const listed = isListed(token)
    if (!token || (listed && !twins.some(isListed))) return ""
    const parts = []
    if (!listed || twins.some(t => t.programAddress !== token.programAddress))
        parts.push(qsTr("program %1").arg(Format.shortenMiddle(token.programAddress)))
    if (twins.some(t => t.programAddress === token.programAddress))
        parts.push(token.holdingProgramAddress
                   ? qsTr("kept by %1").arg(Format.shortenMiddle(token.holdingProgramAddress)) : qsTr("in the account itself"))
    return parts.join("  ·  ")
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

// Why an account can't be sent a token, for a state of the backend's tokenRecipientFound.
function recipientProblem(state) {
    switch (state) {
    case "ready": return ""
    case "create": return qsTr("The recipient has no account for this token yet. Check the fee, then send again.")
    case "unseen": return qsTr("The chain has no public account at this address, so it may be a private one, which can't be paid this way. It can be paid once it has received some %1.").arg(Units.SYMBOL)
    case "program": return qsTr("That is a program, not an account anyone can spend from.")
    case "program_owned": return qsTr("This account has a program's data and has never sent anything, so a program may control it, as with a pool or a vault. Tokens sent to it could be lost.")
    case "other_token": return qsTr("That account holds another token, so it can't get this one.")
    case "token": return qsTr("That is a token's id, not an account.")
    case "private": return qsTr("That is one of your private accounts. Only public accounts can get tokens.")
    case "self": return qsTr("That is the account it's sent from.")
    case "no_program": return qsTr("This token can only go to an account that is a holding of it itself: the program that keeps people's holdings of it isn't known here. Add the token with that program to send it to others.")
    case "bad_address": return qsTr("That isn't a whole LEZ address. Check that all of it was copied.")
    case "gone": return qsTr("This account doesn't hold that token any more.")
    default: return qsTr("Couldn't look up the recipient: the sequencer didn't answer.")
    }
}
