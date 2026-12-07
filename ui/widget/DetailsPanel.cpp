#include "DetailsPanel.h"

#include "main/NekoGui.hpp"

#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QHeaderView>
#include <QDateTime>
#include <QFileInfo>
#include <QMap>
#include <QSet>
#include <QScrollBar>
#include <QAbstractItemView>
#include <QJsonObject>
#include <QJsonDocument>
#include <QColor>
#include <QBrush>
#include <algorithm>
#include <functional>

namespace {

struct AggNode {
    QString key;
    QString title;
    qint64 upload = 0;
    qint64 download = 0;
    qint64 lastSeen = 0;
    int active = 0;
    int total = 0;
    QString tag;
    int fail = 0;
    int wait = 0;
    int ok = 0;
    QString error;
    QMap<QString, AggNode> children;
};

QString fmtTraffic(qint64 up, qint64 down) {
    return QStringLiteral("%1↑ %2↓").arg(ReadableSize(up), ReadableSize(down));
}

QString fmtLast(qint64 ts) {
    if (ts <= 0) return QObject::tr("n/a");
    return QDateTime::fromSecsSinceEpoch(ts).toString("HH:mm:ss");
}

void mergeTag(AggNode *node, const QString &tag) {
    if (tag.isEmpty() || node == nullptr) return;
    if (node->tag.isEmpty()) {
        node->tag = tag;
        return;
    }
    if (node->tag == tag) return;
    const auto parts = node->tag.split('/');
    if (!parts.contains(tag)) node->tag += "/" + tag;
}

void addConn(AggNode &root, const QStringList &path, const QJsonObject &obj) {
    AggNode *cur = &root;
    const QString tag = obj["Tag"].toString();
    for (int i = 0; i < path.size(); ++i) {
        const QString &k = path[i];
        if (!cur->children.contains(k)) {
            AggNode n;
            n.key = k;
            n.title = k;
            cur->children.insert(k, n);
        }
        cur = &cur->children[k];
        cur->upload += obj["Upload"].toVariant().toLongLong();
        cur->download += obj["Download"].toVariant().toLongLong();
        qint64 start = obj["Start"].toVariant().toLongLong();
        qint64 end = obj["End"].toVariant().toLongLong();
        qint64 last = end > 0 ? end : start;
        if (last > cur->lastSeen) cur->lastSeen = last;
        cur->total += 1;
        if (obj["Active"].toBool()) cur->active += 1;
        mergeTag(cur, tag);

        QString state = obj.value("State").toString();
        if (state.isEmpty()) {
            const qint64 up = obj["Upload"].toVariant().toLongLong();
            const qint64 down = obj["Download"].toVariant().toLongLong();
            const bool active = obj["Active"].toBool();
            const auto net = obj.value("Network").toString().toLower();
            if (up + down > 0) state = QStringLiteral("ok");
            else if (active) state = QStringLiteral("wait");
            else if (net == QStringLiteral("tcp")) {
                const qint64 start = obj["Start"].toVariant().toLongLong();
                qint64 end = obj["End"].toVariant().toLongLong();
                if (end <= 0) end = QDateTime::currentSecsSinceEpoch();
                state = (end - start <= 12) ? QStringLiteral("fail") : QStringLiteral("idle");
            } else {
                state = QStringLiteral("idle");
            }
        }
        if (state == QStringLiteral("fail")) cur->fail += 1;
        else if (state == QStringLiteral("wait")) cur->wait += 1;
        else if (state == QStringLiteral("ok")) cur->ok += 1;
        auto err = obj.value("Error").toString();
        if (err.isEmpty() && state == QStringLiteral("fail")) err = QObject::tr("no response");
        if (!err.isEmpty()) cur->error = err;
    }
}

QList<AggNode *> sortedChildren(AggNode &node, int sortMode) {
    QList<AggNode *> list;
    for (auto it = node.children.begin(); it != node.children.end(); ++it) {
        list << &it.value();
    }
    std::sort(list.begin(), list.end(), [sortMode](AggNode *a, AggNode *b) {
        if (sortMode == 1) { // last
            if (a->lastSeen != b->lastSeen) return a->lastSeen > b->lastSeen;
        } else if (sortMode == 2) { // traffic
            auto ta = a->upload + a->download;
            auto tb = b->upload + b->download;
            if (ta != tb) return ta > tb;
        }
        return QString::compare(a->title, b->title, Qt::CaseInsensitive) < 0;
    });
    return list;
}

void fillTree(QTreeWidget *tree, QTreeWidgetItem *parent, AggNode &node, int sortMode, int depth,
              const QString &parentPath, const QSet<QString> &expandedKeys, bool hadSavedState) {
    auto kids = sortedChildren(node, sortMode);
    for (AggNode *c: kids) {
        auto *item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
        QString prefix;
        if (depth == 0) prefix = "";
        else if (depth == 1) prefix = QObject::tr("FQDN: ");
        else prefix = QObject::tr("IP: ");

        QString status;
        QColor color(180, 180, 180);
        if (c->fail > 0 && c->ok == 0) {
            status = c->error.isEmpty() ? QObject::tr("error") : c->error;
            color = QColor(232, 80, 80);
        } else if (c->wait > 0 && c->ok == 0) {
            status = QObject::tr("connecting");
            color = QColor(240, 200, 74);
        } else if (c->active > 0 || c->ok > 0) {
            status = c->active > 0 ? QObject::tr("%1 active").arg(c->active) : QObject::tr("ok");
            color = QColor(62, 207, 142);
        } else {
            status = QObject::tr("idle");
        }

        const QString pathKey = parentPath.isEmpty() ? c->key : (parentPath + QChar(1) + c->key);
        item->setData(0, Qt::UserRole, pathKey);
        item->setText(0, prefix + c->title);
        item->setText(1, c->tag);
        item->setText(2, status);
        item->setText(3, fmtLast(c->lastSeen));
        item->setText(4, fmtTraffic(c->upload, c->download));
        item->setToolTip(0, c->error.isEmpty() ? c->title : (c->title + QStringLiteral("\n") + c->error));
        item->setForeground(0, color);
        item->setForeground(2, color);

        if (expandedKeys.contains(pathKey)) {
            item->setExpanded(true);
        } else if (!hadSavedState && depth < 1) {
            item->setExpanded(true);
        } else {
            item->setExpanded(false);
        }

        fillTree(tree, item, *c, sortMode, depth + 1, pathKey, expandedKeys, hadSavedState);
    }
}

bool nodeMatches(const AggNode &node, const QString &q) {
    if (q.isEmpty()) return true;
    if (node.title.contains(q, Qt::CaseInsensitive)) return true;
    for (auto it = node.children.begin(); it != node.children.end(); ++it) {
        if (nodeMatches(it.value(), q)) return true;
    }
    return false;
}

void filterNode(AggNode &node, const QString &q) {
    if (q.isEmpty()) return;
    QStringList remove;
    for (auto it = node.children.begin(); it != node.children.end(); ++it) {
        if (!nodeMatches(it.value(), q)) remove << it.key();
        else filterNode(it.value(), q);
    }
    for (const auto &k: remove) node.children.remove(k);
}

QSet<QString> collectExpandedKeys(QTreeWidget *tree) {
    QSet<QString> keys;
    std::function<void(QTreeWidgetItem *)> walk = [&](QTreeWidgetItem *it) {
        if (it == nullptr) return;
        if (it->isExpanded()) {
            const auto k = it->data(0, Qt::UserRole).toString();
            if (!k.isEmpty()) keys.insert(k);
        }
        for (int i = 0; i < it->childCount(); ++i) walk(it->child(i));
    };
    for (int i = 0; i < tree->topLevelItemCount(); ++i) walk(tree->topLevelItem(i));
    return keys;
}

} // namespace

DetailsPanel::DetailsPanel(QWidget *parent, const QString &persistKey_) : QWidget(parent), persistKey(persistKey_) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    searchEdit = new QLineEdit(this);
    searchEdit->setPlaceholderText(tr("Search process / FQDN / IP…"));
    searchEdit->setClearButtonEnabled(true);

    groupCombo = new QComboBox(this);
    groupCombo->addItem(tr("Process → FQDN → IP"), ByProcessHostIp);
    groupCombo->addItem(tr("FQDN → IP"), ByHostIp);
    groupCombo->addItem(tr("Process → IP"), ByProcessIp);

    sortCombo = new QComboBox(this);
    sortCombo->addItem(tr("Sort: Name"), SortByName);
    sortCombo->addItem(tr("Sort: Last seen"), SortByLast);
    sortCombo->addItem(tr("Sort: Traffic"), SortByTraffic);

    activeOnly = new QCheckBox(tr("Active only"), this);

    auto *row2 = new QHBoxLayout;
    row2->setContentsMargins(0, 0, 0, 0);
    row2->setSpacing(4);
    row2->addWidget(groupCombo, 1);
    row2->addWidget(sortCombo, 1);
    row2->addWidget(activeOnly);
    layout->addWidget(searchEdit);
    layout->addLayout(row2);

    tree = new QTreeWidget(this);
    tree->setHeaderLabels({tr("Name"), tr("Outbound"), tr("Status"), tr("Last"), tr("Traffic")});
    tree->setUniformRowHeights(true);
    tree->setAlternatingRowColors(true);
    tree->setRootIsDecorated(true);
    tree->setAnimated(true);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    auto *hdr = tree->header();
    hdr->setStretchLastSection(false);
    hdr->setSectionsMovable(true);
    hdr->setSectionsClickable(true);
    hdr->setFirstSectionMovable(true);
    hdr->setMinimumSectionSize(40);
    hdr->setDefaultSectionSize(88);
    for (int i = 0; i < 5; ++i) {
        hdr->setSectionResizeMode(i, QHeaderView::Interactive);
    }
    tree->setColumnWidth(0, 170);
    tree->setColumnWidth(1, 80);
    tree->setColumnWidth(2, 90);
    tree->setColumnWidth(3, 64);
    tree->setColumnWidth(4, 110);
    layout->addWidget(tree, 1);

    summary = new QLabel(this);
    summary->setWordWrap(true);
    layout->addWidget(summary);

    connect(searchEdit, &QLineEdit::textChanged, this, &DetailsPanel::rebuildTree);
    connect(groupCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [=] {
        schedulePersist();
        rebuildTree();
    });
    connect(sortCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [=] {
        schedulePersist();
        rebuildTree();
    });
    connect(activeOnly, &QCheckBox::toggled, this, [=] {
        schedulePersist();
        rebuildTree();
    });
    persistTimer = new QTimer(this);
    persistTimer->setSingleShot(true);
    persistTimer->setInterval(400);
    connect(persistTimer, &QTimer::timeout, this, &DetailsPanel::persistUi);
    connect(hdr, &QHeaderView::sectionResized, this, &DetailsPanel::schedulePersist);
    connect(hdr, &QHeaderView::sectionMoved, this, &DetailsPanel::schedulePersist);

    restoreUi();
}

void DetailsPanel::schedulePersist() {
    if (restoringUi) return;
    persistTimer->start();
}

void DetailsPanel::restoreUi() {
    if (persistKey.isEmpty() || !NekoGui::dataStore) return;
    QString raw;
    if (persistKey == QStringLiteral("simple_details_ui")) raw = NekoGui::dataStore->simple_details_ui;
    else raw = NekoGui::dataStore->details_ui;
    if (raw.trimmed().isEmpty()) return;

    restoringUi = true;
    auto obj = QString2QJsonObject(raw);
    const int g = obj.value("group").toInt(-1);
    const int s = obj.value("sort").toInt(-1);
    if (g >= 0 && g < groupCombo->count()) groupCombo->setCurrentIndex(g);
    if (s >= 0 && s < sortCombo->count()) sortCombo->setCurrentIndex(s);
    if (obj.contains("active")) activeOnly->setChecked(obj.value("active").toBool());
    const auto hdrB64 = obj.value("header").toString();
    if (!hdrB64.isEmpty()) {
        tree->header()->restoreState(QByteArray::fromBase64(hdrB64.toUtf8()));
    }
    restoringUi = false;
}

void DetailsPanel::persistUi() {
    if (restoringUi || persistKey.isEmpty() || !NekoGui::dataStore) return;
    QJsonObject obj;
    obj["group"] = groupCombo->currentIndex();
    obj["sort"] = sortCombo->currentIndex();
    obj["active"] = activeOnly->isChecked();
    obj["header"] = QString::fromUtf8(tree->header()->saveState().toBase64());
    const auto json = QJsonObject2QString(obj, true);
    if (persistKey == QStringLiteral("simple_details_ui")) {
        if (NekoGui::dataStore->simple_details_ui == json) return;
        NekoGui::dataStore->simple_details_ui = json;
    } else {
        if (NekoGui::dataStore->details_ui == json) return;
        NekoGui::dataStore->details_ui = json;
    }
    NekoGui::dataStore->Save();
}

void DetailsPanel::updateConnections(const QJsonArray &arr) {
    lastConnections = arr;
    rebuildTree();
}

void DetailsPanel::rebuildTree() {
    const QSet<QString> expandedKeys = collectExpandedKeys(tree);
    const bool hadSavedState = !expandedKeys.isEmpty();
    const int scrollPos = tree->verticalScrollBar() ? tree->verticalScrollBar()->value() : 0;
    QString selectedKey;
    if (auto *sel = tree->currentItem()) selectedKey = sel->data(0, Qt::UserRole).toString();

    tree->clear();
    AggNode root;
    root.title = "root";

    auto mode = (GroupMode) groupCombo->currentData().toInt();
    auto sortMode = sortCombo->currentData().toInt();
    auto onlyActive = activeOnly->isChecked();
    auto query = searchEdit->text().trimmed();

    int connCount = 0;
    int activeCount = 0;
    qint64 totalUp = 0, totalDown = 0;

    for (const auto &v: lastConnections) {
        auto obj = v.toObject();
        bool active = obj["Active"].toBool();
        if (onlyActive && !active) continue;

        QString process = obj["Process"].toString();
        if (process.isEmpty()) process = "(unknown)";
        QString host = obj["Host"].toString();
        if (host.isEmpty()) host = obj["Dest"].toString();
        QString ip = obj["DestIP"].toString();
        if (ip.isEmpty()) ip = host;
        if (obj["DestPort"].toInt() > 0) {
            ip = QStringLiteral("%1:%2").arg(ip).arg(obj["DestPort"].toInt());
        }

        QStringList path;
        switch (mode) {
            case ByHostIp:
                path = {host, ip};
                break;
            case ByProcessIp:
                path = {process, ip};
                break;
            case ByProcessHostIp:
            default:
                path = {process, host, ip};
                break;
        }
        addConn(root, path, obj);
        connCount++;
        if (active) activeCount++;
        totalUp += obj["Upload"].toVariant().toLongLong();
        totalDown += obj["Download"].toVariant().toLongLong();
    }

    filterNode(root, query);
    fillTree(tree, nullptr, root, sortMode, 0, {}, expandedKeys, hadSavedState);

    if (!selectedKey.isEmpty()) {
        std::function<QTreeWidgetItem *(QTreeWidgetItem *)> find = [&](QTreeWidgetItem *it) -> QTreeWidgetItem * {
            if (it == nullptr) return nullptr;
            if (it->data(0, Qt::UserRole).toString() == selectedKey) return it;
            for (int i = 0; i < it->childCount(); ++i) {
                if (auto *f = find(it->child(i))) return f;
            }
            return nullptr;
        };
        QTreeWidgetItem *found = nullptr;
        for (int i = 0; i < tree->topLevelItemCount() && !found; ++i) found = find(tree->topLevelItem(i));
        if (found) tree->setCurrentItem(found);
    }
    if (tree->verticalScrollBar()) tree->verticalScrollBar()->setValue(scrollPos);

    summary->setText(tr("Connections: %1 (%2 active)  •  %3")
                         .arg(connCount)
                         .arg(activeCount)
                         .arg(fmtTraffic(totalUp, totalDown)));
}
