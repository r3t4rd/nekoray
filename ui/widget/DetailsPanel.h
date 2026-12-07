#pragma once

#include <QWidget>
#include <QJsonArray>
#include <QTreeWidget>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QLabel>
#include <QTimer>

class DetailsPanel : public QWidget {
    Q_OBJECT

public:
    explicit DetailsPanel(QWidget *parent = nullptr, const QString &persistKey = QStringLiteral("details_ui"));

    void updateConnections(const QJsonArray &arr);

private slots:
    void rebuildTree();
    void persistUi();

private:
    enum GroupMode {
        ByProcessHostIp = 0,
        ByHostIp = 1,
        ByProcessIp = 2,
    };

    enum SortMode {
        SortByName = 0,
        SortByLast = 1,
        SortByTraffic = 2,
    };

    QLineEdit *searchEdit = nullptr;
    QComboBox *groupCombo = nullptr;
    QComboBox *sortCombo = nullptr;
    QCheckBox *activeOnly = nullptr;
    QTreeWidget *tree = nullptr;
    QLabel *summary = nullptr;
    QJsonArray lastConnections;
    QString persistKey;
    bool restoringUi = false;
    QTimer *persistTimer = nullptr;

    void restoreUi();
    void schedulePersist();
};
