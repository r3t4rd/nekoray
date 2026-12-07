#pragma once

#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <QStringList>
#include <QElapsedTimer>
#include <QTimer>

class RouteAutoTuner : public QObject {
    Q_OBJECT

public:
    explicit RouteAutoTuner(QObject *parent = nullptr);

    void ingest(const QJsonArray &connections);

signals:
    void logLine(const QString &line);
    void rulesApplied();

private:
    struct HostStat {
        QString lastTag;
        int failStreak = 0;
        qint64 cooldownUntilMs = 0;
        QString seenId;
    };

    void loadRules();
    void saveRulesAndApply();
    static QString normalizeHost(const QString &host);
    static bool isIpLiteral(const QString &host);
    static bool isPrivateOrLocal(const QString &host);
    static bool isDirectTag(const QString &tag);
    static bool isProxyTag(const QString &tag);
    static QString inferState(const QJsonObject &obj);

    QHash<QString, HostStat> stats;
    QStringList proxyHosts;
    QStringList proxyIps;
    QTimer *applyTimer = nullptr;
    QElapsedTimer lastApply;
    bool loaded = false;
    bool dirty = false;
};
