#include "RouteAutoTuner.h"

#include "main/NekoGui.hpp"

#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QHostAddress>
#include <QAbstractSocket>
#include <QDateTime>

namespace {
constexpr int kFailNeed = 1;
constexpr int kCooldownMs = 30000;
constexpr int kMaxRules = 80;
constexpr int kApplyDebounceMs = 1800;
constexpr int kMinApplyGapMs = 6000;

bool listContains(const QStringList &list, const QString &h) {
    return list.contains(h, Qt::CaseInsensitive);
}

void listAddCap(QStringList *list, const QString &h) {
    if (!list || h.isEmpty() || listContains(*list, h)) return;
    while (list->size() >= kMaxRules) list->removeFirst();
    list->append(h);
}
} // namespace

RouteAutoTuner::RouteAutoTuner(QObject *parent) : QObject(parent) {
    applyTimer = new QTimer(this);
    applyTimer->setSingleShot(true);
    connect(applyTimer, &QTimer::timeout, this, &RouteAutoTuner::saveRulesAndApply);
    lastApply.start();
}

void RouteAutoTuner::loadRules() {
    auto obj = QString2QJsonObject(NekoGui::dataStore->auto_route_rules);
    proxyHosts.clear();
    proxyIps.clear();
    for (const auto &v: obj.value("proxy").toArray()) {
        auto s = v.toString().trimmed().toLower();
        if (!s.isEmpty()) proxyHosts << s;
    }
    for (const auto &v: obj.value("proxy_ip").toArray()) {
        auto s = v.toString().trimmed().toLower();
        if (!s.isEmpty()) proxyIps << s;
    }
    loaded = true;
}

QString RouteAutoTuner::normalizeHost(const QString &host) {
    auto h = host.trimmed().toLower();
    if (h.startsWith('[')) {
        const int end = h.indexOf(']');
        if (end > 0) h = h.mid(1, end - 1);
    } else {
        const int colon = h.lastIndexOf(':');
        if (colon > 0 && h.count(':') == 1) h = h.left(colon);
    }
    while (h.endsWith('.')) h.chop(1);
    if (h.startsWith("www.") && h.size() > 4) h = h.mid(4);
    return h;
}

bool RouteAutoTuner::isIpLiteral(const QString &host) {
    QHostAddress addr(host);
    return !addr.isNull();
}

bool RouteAutoTuner::isPrivateOrLocal(const QString &host) {
    if (host.isEmpty() || host == QStringLiteral("(unknown)")) return true;
    if (host.endsWith(QStringLiteral(".local")) || host.endsWith(QStringLiteral(".lan")) ||
        host == QStringLiteral("localhost") || host.endsWith(QStringLiteral(".localhost"))) {
        return true;
    }
    QHostAddress addr(host);
    if (addr.isNull()) return false;
    if (addr.isLoopback() || addr.isLinkLocal() || addr.isMulticast()) return true;
    if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
        const quint32 a = addr.toIPv4Address();
        if ((a & 0xFF000000) == 0x0A000000) return true;      // 10.0.0.0/8
        if ((a & 0xFFF00000) == 0xAC100000) return true;      // 172.16.0.0/12
        if ((a & 0xFFFF0000) == 0xC0A80000) return true;      // 192.168.0.0/16
        if ((a & 0xFF000000) == 0x7F000000) return true;      // 127.0.0.0/8
        if ((a & 0xFFFF0000) == 0xA9FE0000) return true;      // 169.254.0.0/16
        if ((a & 0xFF000000) == 0x00000000) return true;      // 0.0.0.0/8
    } else if (addr.protocol() == QAbstractSocket::IPv6Protocol) {
        const auto v6 = addr.toIPv6Address();
        if ((v6[0] & 0xFE) == 0xFC) return true; // fc00::/7 unique local
    }
    return false;
}

bool RouteAutoTuner::isDirectTag(const QString &tag) {
    return tag == QStringLiteral("bypass") || tag == QStringLiteral("direct");
}

bool RouteAutoTuner::isProxyTag(const QString &tag) {
    return tag == QStringLiteral("proxy") || tag.startsWith(QStringLiteral("p-")) ||
           tag.startsWith(QStringLiteral("g-"));
}

QString RouteAutoTuner::inferState(const QJsonObject &obj) {
    auto s = obj.value("State").toString();
    if (!s.isEmpty()) return s;
    const bool active = obj.value("Active").toBool();
    const qint64 up = obj.value("Upload").toVariant().toLongLong();
    const qint64 down = obj.value("Download").toVariant().toLongLong();
    const auto net = obj.value("Network").toString().toLower();
    if (up + down > 0) return QStringLiteral("ok");
    if (net != QStringLiteral("tcp")) return QStringLiteral("idle");
    if (active) return QStringLiteral("wait");
    const qint64 start = obj.value("Start").toVariant().toLongLong();
    qint64 end = obj.value("End").toVariant().toLongLong();
    if (end <= 0) end = QDateTime::currentSecsSinceEpoch();
    if (end - start <= 12) return QStringLiteral("fail");
    return QStringLiteral("idle");
}

void RouteAutoTuner::ingest(const QJsonArray &connections) {
    if (!NekoGui::dataStore->route_auto_debug) return;
    if (!loaded) loadRules();

    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    for (const auto &v: connections) {
        auto obj = v.toObject();
        if (obj.value("Network").toString().compare(QStringLiteral("tcp"), Qt::CaseInsensitive) != 0) continue;

        const auto proc = obj.value("Process").toString().toLower();
        if (proc.contains(QStringLiteral("nekobox"))) continue;

        auto host = normalizeHost(obj.value("Host").toString());
        if (host.isEmpty()) host = normalizeHost(obj.value("Dest").toString());
        if (isPrivateOrLocal(host)) continue;

        const int port = obj.value("DestPort").toInt();
        if (port == 53 || port == 5353 || port == 123 || port == 137 || port == 138) continue;

        const auto state = inferState(obj);
        const auto tag = obj.value("Tag").toString();
        const auto id = obj.value("ID").toString();

        if (tag.isEmpty()) continue;

        auto &st = stats[host];
        if (!id.isEmpty() && st.seenId == id) continue;
        if (!id.isEmpty()) st.seenId = id;
        st.lastTag = tag;

        if (state == QStringLiteral("ok")) {
            st.failStreak = 0;
            continue;
        }
        if (state != QStringLiteral("fail")) continue;
        if (now < st.cooldownUntilMs) continue;

        // Already going through proxy: nothing to flip. Direct/unknown fail → proxy.
        if (isProxyTag(tag) || listContains(proxyHosts, host) || listContains(proxyIps, host)) {
            st.failStreak = 0;
            st.cooldownUntilMs = now + kCooldownMs;
            continue;
        }
        if (!isDirectTag(tag)) continue;

        st.failStreak += 1;
        if (st.failStreak < kFailNeed) continue;

        if (isIpLiteral(host)) {
            listAddCap(&proxyIps, host);
        } else {
            listAddCap(&proxyHosts, host);
        }

        st.failStreak = 0;
        st.cooldownUntilMs = now + kCooldownMs;
        dirty = true;
        emit logLine(tr("%1 unreachable via Direct → Proxy").arg(host));
    }

    if (dirty && !applyTimer->isActive()) {
        applyTimer->start(kApplyDebounceMs);
    }
}

void RouteAutoTuner::saveRulesAndApply() {
    if (!dirty) return;
    if (lastApply.isValid() && lastApply.elapsed() < kMinApplyGapMs) {
        applyTimer->start(kMinApplyGapMs - lastApply.elapsed() + 200);
        return;
    }
    dirty = false;
    lastApply.restart();

    QJsonArray px, pxIp;
    for (const auto &h: proxyHosts) px += h;
    for (const auto &h: proxyIps) pxIp += h;
    NekoGui::dataStore->auto_route_rules =
        QJsonObject2QString(QJsonObject{{"proxy", px}, {"proxy_ip", pxIp}}, false);
    NekoGui::dataStore->Save();
    emit rulesApplied();
}
