#pragma once

#include <QDialog>
#include <QStringList>
#include <QJsonArray>

class QListWidget;
class QLineEdit;
class QPlainTextEdit;
class QTabWidget;
class QComboBox;

// Friendly editor for Custom Route JSON (routing->custom + custom_route_global).
// Supports direct/proxy lists plus per-server (p-<id>) app/site split routing.
class SimpleRouteEditor : public QDialog {
    Q_OBJECT

public:
    explicit SimpleRouteEditor(QWidget *parent = nullptr);

    void loadFromJson(const QString &json);
    [[nodiscard]] QString toJson() const;

    // Easy ↔ Advanced: sites live in routing domain lists, apps/split in Custom Route JSON.
    void loadFromDatastore();
    void saveToDatastore() const;

    // Move Easy domain_suffix rules into Advanced Direct/Proxy lists (one store).
    static void MigrateSharedRules();

private:
    struct ListPage {
        QListWidget *list = nullptr;
        QLineEdit *edit = nullptr;
    };

    struct ServerMapPage {
        QListWidget *list = nullptr;
        QLineEdit *edit = nullptr;
        QComboBox *server = nullptr;
    };

    ListPage makeDomainPage(QWidget *parent, const QString &placeholder);
    ListPage makeAppPage(QWidget *parent, const QString &placeholder);
    ServerMapPage makeServerDomainPage(QWidget *parent);
    ServerMapPage makeServerAppPage(QWidget *parent);

    void refillServerCombo(QComboBox *box);
    void addServerMapRow(QListWidget *list, const QString &matcher, int profileId);
    static void removeSelected(QListWidget *list);
    static void addListRow(QListWidget *list, const QString &text);
    static QJsonArray collectList(QListWidget *list);
    static QString profileOutboundTag(int profileId);
    static int profileIdFromOutboundTag(const QString &tag);
    QString displayNameForProfile(int profileId) const;

    void syncJsonFromLists();
    bool syncListsFromJson();
    void parseRulesIntoLists(const QJsonArray &rules);
    void clearFriendlyLists();

    QTabWidget *tabs = nullptr;
    ListPage directSites;
    ListPage proxySites;
    ListPage directApps;
    ListPage proxyApps;
    ServerMapPage serverSites;
    ServerMapPage serverApps;
    QPlainTextEdit *jsonEdit = nullptr;
    QStringList otherRulesJson;
    int lastTabIndex = 0;
    bool syncing = false;
};
