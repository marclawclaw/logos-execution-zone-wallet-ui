#include "automation_grants.h"

#include <algorithm>
#include <optional>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace automation_grants {

namespace {

constexpr int kVersion = 1;
constexpr int kMaxEnded = 20;

bool samePair(const Grant& a, const Grant& b) { return a.module == b.module && a.account == b.account; }

QJsonObject toJson(const Grant& g) {
    return {{QStringLiteral("id"), g.id},
            {QStringLiteral("module"), g.module},
            {QStringLiteral("account"), g.account},
            {QStringLiteral("program"), g.program},
            {QStringLiteral("instructions"), QJsonArray::fromStringList(g.instructions)},
            {QStringLiteral("requester"), g.requester},
            {QStringLiteral("grantedAt"), g.grantedAt},
            {QStringLiteral("expiresAt"), g.expiresAt},
            {QStringLiteral("state"), stateName(g.state)}};
}

std::optional<Grant> fromJson(const QJsonObject& o) {
    Grant g;
    for (const auto& [key, field] : {std::pair{"id", &g.id}, {"module", &g.module}, {"account", &g.account},
                                     {"program", &g.program}}) {
        *field = o.value(QLatin1String(key)).toString();
        if (field->isEmpty())
            return std::nullopt;
    }
    for (const QJsonValue& name : o.value(QStringLiteral("instructions")).toArray())
        g.instructions << name.toString();
    g.requester = o.value(QStringLiteral("requester")).toString();
    // Without its end, a grant would read as one that never ends.
    g.grantedAt = o.value(QStringLiteral("grantedAt")).toInteger(-1);
    g.expiresAt = o.value(QStringLiteral("expiresAt")).toInteger(-1);
    if (g.grantedAt < 0 || g.expiresAt < 0)
        return std::nullopt;
    for (const State state : {State::Live, State::Revoking, State::Ended}) {
        if (o.value(QStringLiteral("state")).toString() == stateName(state)) {
            g.state = state;
            return g;
        }
    }
    return std::nullopt;
}

// The file's grants, or nothing when any of it can't be read.
std::optional<QVector<Grant>> read(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
    if (saved.value(QStringLiteral("version")).toInt() != kVersion || !saved.value(QStringLiteral("grants")).isArray())
        return std::nullopt;
    QVector<Grant> grants;
    for (const QJsonValue& v : saved.value(QStringLiteral("grants")).toArray()) {
        const std::optional<Grant> g = fromJson(v.toObject());
        if (!g)
            return std::nullopt;
        grants.append(*g);
    }
    return grants;
}

}  // namespace

QString stateName(State state) {
    switch (state) {
    case State::Live: return QStringLiteral("live");
    case State::Revoking: return QStringLiteral("revoking");
    case State::Ended: return QStringLiteral("ended");
    }
    return {};
}

void Store::load(const QString& path) {
    m_path = path;
    m_blocked = false;
    m_grants.clear();
    if (!QFileInfo::exists(path))
        return;
    const std::optional<QVector<Grant>> saved = read(path);
    if (!saved) {
        QString aside = path + QStringLiteral(".unreadable");
        for (int n = 2; QFileInfo::exists(aside); ++n)
            aside = path + QStringLiteral(".unreadable-%1").arg(n);
        m_blocked = !QFile::rename(path, aside);
        return;
    }
    m_grants = *saved;
    // One that was on its way when the app stopped may have replaced the live one before it.
    for (const Grant& later : *saved)
        if (later.state == State::Revoking)
            revokeReplacedBy(later.id);
}

bool Store::save() const {
    if (m_path.isEmpty() || m_blocked || !QDir().mkpath(QFileInfo(m_path).absolutePath()))
        return false;
    QJsonArray grants;
    for (const Grant& g : m_grants)
        grants.append(toJson(g));
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("version"), kVersion}, {QStringLiteral("grants"), grants}}).toJson());
    return file.commit();
}

QStringList Store::keptAside() const {
    if (m_path.isEmpty())
        return {};
    if (m_blocked)
        return {m_path};
    const QFileInfo file(m_path);
    QStringList kept;
    for (const QFileInfo& f : file.dir().entryInfoList({file.fileName() + QStringLiteral(".unreadable*")}, QDir::Files))
        kept << f.filePath();
    return kept;
}

void Store::add(Grant grant) {
    grant.state = State::Revoking;
    m_grants.append(grant);
}

void Store::confirm(const QString& id) {
    Grant* g = find(id, State::Revoking);
    if (!g)
        return;
    g->state = State::Live;
    // Not one sent after it: that one replaces this, once the module answers.
    const Grant live = *g;
    const auto older = std::remove_if(m_grants.begin(), m_grants.begin() + (g - m_grants.data()),
                                      [&](const Grant& other) { return samePair(other, live); });
    m_grants.erase(older, std::find_if(older, m_grants.end(), [&](const Grant& other) { return other.id == live.id; }));
}

void Store::revoke(const QString& id) {
    if (Grant* g = find(id, State::Live))
        g->state = State::Revoking;
}

void Store::revokeReplacedBy(const QString& id) {
    const auto by = std::find_if(m_grants.begin(), m_grants.end(), [&](const Grant& g) { return g.id == id; });
    if (by == m_grants.end())
        return;
    for (auto g = m_grants.begin(); g != by; ++g)
        if (g->state == State::Live && samePair(*g, *by))
            g->state = State::Revoking;
}

void Store::acknowledge(const QString& id) { remove(id, State::Revoking); }

void Store::dismiss(const QString& id) { remove(id, State::Ended); }

bool Store::expire(qint64 nowSecs) {
    bool ended = false;
    for (Grant& g : m_grants) {
        // One taken back and never confirmed (its module may be gone) ends like any other.
        if (g.state != State::Ended && g.expiresAt != 0 && nowSecs >= g.expiresAt) {
            g.state = State::Ended;
            ended = true;
        }
    }
    qsizetype over = std::count_if(m_grants.cbegin(), m_grants.cend(),
                                   [](const Grant& g) { return g.state == State::Ended; }) - kMaxEnded;
    m_grants.removeIf([&](const Grant& g) { return g.state == State::Ended && over-- > 0; });
    return ended;
}

Grant* Store::find(const QString& id, State state) {
    for (Grant& g : m_grants)
        if (g.id == id && g.state == state)
            return &g;
    return nullptr;
}

void Store::remove(const QString& id, State state) {
    m_grants.removeIf([&](const Grant& g) { return g.id == id && g.state == state; });
}

}  // namespace automation_grants
