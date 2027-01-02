// The tokens under an account (src/qml/Tokens.js, TokenLine, TokenRow, AccountPage) and Add token:
// what a token is shown to be, above all one nobody vouches for. Run as
// tst_select_account_dialog.qml says.
import QtQuick
import QtTest

import "../../src/qml/controls"
import "../../src/qml/popups"
import "../../src/qml/views"
import "../../src/qml/Tokens.js" as Tokens
import "../../src/qml/Units.js" as Units

Item {
    id: host
    width: 700
    height: 900

    readonly property string owner: "a3".repeat(32)
    // 2^128 - 1: no amount here may go through a double.
    readonly property string most: "340282366920938463463374607431768211455"

    function token(fields) {
        return Object.assign({ key: "k", definition: "22".repeat(32), definitionAddress: "3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy9x2Zu5Nz5o",
                               program: "d7".repeat(32), programAddress: "FWX7CEBW3fkYDYgrJUVvuhDgEP1XEk7QmnVkAjAbaK2Y",
                               holding: "33".repeat(32), holdingProgram: "b1".repeat(32), symbol: "", name: "zXMR-1",
                               decimals: -1, balance: host.most, addedBy: "" }, fields || {})
    }
    function listed(fields) {
        return token(Object.assign({ symbol: "zXMR-1", decimals: 12, addedBy: "zXMR", name: "zXMR market 1" }, fields || {}))
    }

    Component { id: rowComponent; AccountRow { width: 500; accountId: host.owner; isPublic: true; balance: "1" } }
    Component { id: pageComponent; AccountPage { width: 500; height: 900 } }
    Component { id: dialogComponent; AddTokenDialog {} }
    SignalSpy { id: addRequests; signalName: "addRequested" }

    TestCase {
        name: "Tokens"
        when: windowShown

        readonly property var us: Qt.locale("en_US")

        function init() { failOnWarning(/.?/) }

        function all(item, objectName) {
            let found = []
            for (const child of item.children) {
                if (child.objectName === objectName && child.visible) found.push(child)
                found = found.concat(all(child, objectName))
            }
            return found
        }
        function textOf(item, objectName) { return all(item, objectName).map(t => t.text).join("|") }

        function test_tokens_of_one_id_read_differently() {
            const keeper = "CvZx4rWpfZ4hFsoUxsDNzH7ZN9R4xX8hgzdyegMoGMeQ"
            const fakeProgram = { programAddress: "9xQeWvG816bUx9EPjHmaT23yvVM2ZWbrrpZb9PusVFin" }
            const real = host.listed({ holdingProgramAddress: keeper })
            const fake = host.listed(Object.assign({ holdingProgramAddress: keeper }, fakeProgram))
            compare(Tokens.whereKept(real), "")
            compare(Tokens.whereKept(host.listed({ twins: [host.token(fakeProgram)] })), "")     // the only listed one
            // On its own account's row too: the other may be another account's.
            compare(Tokens.whereKept(host.token(fakeProgram)), "program 9xQeWv…VFin")
            compare(Tokens.whereKept(Object.assign({ twins: [real] }, fake)), "program 9xQeWv…VFin")
            compare(Tokens.whereKept(Object.assign({ twins: [fake] }, real)), "program FWX7CE…aK2Y")
            compare(Tokens.whereKept(host.token({ twins: [real], holdingProgramAddress: keeper })), "program FWX7CE…aK2Y  ·  kept by CvZx4r…GMeQ")
            compare(Tokens.whereKept(host.listed({ twins: [real], holdingProgramAddress: "" })), "in the account itself")
            const row = createTemporaryObject(rowComponent, host, { tokens: [Object.assign({ twins: [fake] }, real), Object.assign({ twins: [real] }, fake)] })
            compare(textOf(row, "lezTokenWhere"), "program FWX7CE…aK2Y|program 9xQeWv…VFin")
        }

        function test_what_is_said_of_an_account_not_on_chain_holds_if_it_has_the_token() {
            const said = Tokens.recipientProblem("unseen")
            verify(said.includes("no public account at this address") && said.includes("received some " + Units.SYMBOL), said)
            verify(!said.includes("received anything"), said)
        }

        function test_every_refusal_has_its_own_words() {
            const states = ["unseen", "program", "program_owned", "other_token", "token", "private", "self", "no_program", "bad_address", "gone", "unreadable"]
            compare(new Set(states.map(Tokens.recipientProblem)).size, states.length)
        }

        function test_amounts_are_exact_at_any_size() {
            compare(Tokens.amount(host.most, host.listed(), us), "340,282,366,920,938,463,463,374,607.431768211455 zXMR-1")
            compare(Tokens.amount(host.most, host.token(), us), "340,282,366,920,938,463,463,374,607,431,768,211,455 base units")
            compare(Tokens.amount("9007199254740993", host.listed({ decimals: 0 }), us), "9,007,199,254,740,993 zXMR-1")
            compare(Tokens.amount("1", host.listed({ decimals: 30 }), us), "0.000000000000000000000000000001 zXMR-1")
            compare(Tokens.amount("", host.listed(), us), "—")
        }

        function test_units_scale_by_the_tokens_decimals() {
            compare(Units.toLepta("1.5", 12), "1500000000000")
            compare(Units.toLepta("1.5", 0), "")
            compare(Units.toLepta("15", 0), "15")
            compare(Units.toLepta("0.0000000000001", 12), "")
            compare(Units.canonical("1500000000000", 12), "1.5")
            verify(Units.inputRegExp(us, 12).test("1.123456789012"))
            verify(!Units.inputRegExp(us, 12).test("1.1234567890123"))
            verify(!Units.inputRegExp(us, 0).test("1."))
            compare(Units.toLepta("1.5"), "1500000000")
            verify(!Units.inputRegExp(us).test("1.1234567890"))
        }

        // Its name is the listed token's symbol, and it says so itself: nothing else may.
        function test_an_unverified_token_never_looks_verified() {
            const page = createTemporaryObject(pageComponent, host,
                { row: createTemporaryObject(rowComponent, host, { tokens: [host.token(), host.listed()] }) })
            for (const shown of [page, page.row]) {
                tryCompare(all(shown, "lezTokenTitle"), "length", 2)
                compare(textOf(shown, "lezTokenTitle"), "zXMR-1|3J98t1…Nz5o")
                compare(textOf(shown, "lezTokenStanding"), "Listed by zXMR|Unverified")
                verify(/ zXMR-1\|.* base units$/.test(textOf(shown, "lezTokenAmount")), textOf(shown, "lezTokenAmount"))
                const standings = all(shown, "lezTokenStanding")
                verify(!Qt.colorEqual(standings[0].color, standings[1].color))
            }
            compare(textOf(page, "lezTokenName"), "Calls itself “zXMR market 1”|Calls itself “zXMR-1”")
            compare(all(page, "lezTokenMint").map(m => m.value).join("|"), host.token().definitionAddress + "|" + host.token().definitionAddress)
        }

        function test_what_the_chain_says_is_plain_text() {
            const row = createTemporaryObject(rowComponent, host, { tokens: [host.listed({ symbol: "<b>x</b>" }), host.token()] })
            const page = createTemporaryObject(pageComponent, host, { row: row })
            for (const name of ["lezTokenTitle", "lezTokenStanding", "lezTokenAmount", "lezTokenName"])
                for (const text of all(page, name).concat(all(row, name)))
                    compare(text.textFormat, Text.PlainText, name)
        }

        function test_a_row_shows_a_few_and_counts_the_rest() {
            const row = createTemporaryObject(rowComponent, host, { tokens: [1, 2, 3, 4, 5, 6].map(() => host.token()) })
            compare(all(row, "lezAccountToken").length, 4)
            compare(textOf(row, "lezAccountMoreTokens"), "and 2 more")
            row.tokens = [host.token()]
            compare(all(row, "lezAccountToken").length, 1)
            compare(textOf(row, "lezAccountMoreTokens"), "")
        }

        function test_a_private_accounts_page_has_no_tokens() {
            const page = createTemporaryObject(pageComponent, host, { row: createTemporaryObject(rowComponent, host, { isPublic: false }) })
            compare(all(page, "lezAccountPageTokens").length, 0)
            page.row = createTemporaryObject(rowComponent, host)
            compare(all(page, "lezNoTokens").length, 1)
        }

        // Every part ends inside a phone-wide row, the longest amount included.
        function test_it_fits_a_phone() {
            const row = createTemporaryObject(rowComponent, host, { width: 258, tokens: [host.token(), host.listed({ symbol: "W".repeat(16), decimals: 30 })] })
            const page = createTemporaryObject(pageComponent, host, { width: 290, row: row })
            compare(all(page, "lezTokenAmount").length, 2)
            for (const shown of [row, page])
                for (const name of ["lezTokenTitle", "lezTokenStanding", "lezTokenAmount", "lezTokenName", "lezTokenMint"])
                    for (const text of all(shown, name))
                        tryVerify(() => text.mapToItem(shown, text.width, 0).x <= shown.width, 1000, name)
        }

        function test_add_token_asks_for_the_program_only_when_it_must() {
            const dialog = createTemporaryObject(dialogComponent, host)
            addRequests.target = dialog
            addRequests.clear()
            dialog.open()
            tryVerify(() => dialog.opened)
            const mint = findChild(dialog.contentItem, "addTokenMint"), program = findChild(dialog.contentItem, "addTokenProgram")
            const add = dialog.rightActions[1]
            verify(!add.enabled)
            verify(!program.visible)
            mint.text = " abc "
            add.clicked()
            compare(addRequests.signalArguments[0][0], "abc")
            compare(addRequests.signalArguments[0][1], "")
            verify(dialog.busy && !add.enabled)
            dialog.answered("not_token")
            verify(!dialog.busy)
            verify(findChild(dialog.contentItem, "addTokenError").text.length > 0)
            dialog.answered("need_program")
            verify(program.visible)
            compare(findChild(dialog.contentItem, "addTokenError").text, "")
            verify(!add.enabled)
            program.text = "def"
            add.clicked()
            compare(addRequests.signalArguments[1][1], "def")
            dialog.answered("")
            tryVerify(() => !dialog.visible)
        }
    }
}
