#include "SimpleRouteEditor.h"

#include "db/Database.hpp"
#include "db/ConfigBuilder.hpp"
#include "main/NekoGui.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QAbstractItemView>
#include <QLineEdit>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QTabWidget>
#include <QPlainTextEdit>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QFontDatabase>
#include <QComboBox>
#include <QMap>

namespace {
constexpr int kRoleMatcher = Qt::UserRole;
constexpr int kRoleProfileId = Qt::UserRole + 1;
constexpr int kRoleOutbound = Qt::UserRole + 2;
} // namespace

void SimpleRouteEditor::addListRow(QListWidget *list, const QString &text) {
    auto t = text.trimmed();
    if (t.isEmpty() || !list) return;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->text().compare(t, Qt::CaseInsensitive) == 0) return;
    }
    list->addItem(t);
}

void SimpleRouteEditor::removeSelected(QListWidget *list) {
    if (!list) return;
    const auto items = list->selectedItems();
    for (auto *item: items) {
        delete list->takeItem(list->row(item));
    }
}

QJsonArray SimpleRouteEditor::collectList(QListWidget *list) {
    QJsonArray arr;
    if (!list) return arr;
    for (int i = 0; i < list->count(); ++i) arr += list->item(i)->text();
    return arr;
}

QString SimpleRouteEditor::profileOutboundTag(int profileId) {
    return NekoGui::ProfileOutboundTag(profileId);
}

int SimpleRouteEditor::profileIdFromOutboundTag(const QString &tag) {
    if (!tag.startsWith(QStringLiteral("p-"))) return -1;
    bool ok = false;
    const int id = tag.mid(2).toInt(&ok);
    return ok ? id : -1;
}

QString SimpleRouteEditor::displayNameForProfile(int profileId) const {
    auto pf = NekoGui::profileManager->GetProfile(profileId);
    if (pf && pf->bean) return pf->bean->DisplayName();
    return QStringLiteral("#%1").arg(profileId);
}

void SimpleRouteEditor::refillServerCombo(QComboBox *box) {
    if (!box) return;
    const int prev = box->currentData().toInt();
    box->clear();
    auto group = NekoGui::profileManager->CurrentGroup();
    if (!group) return;
    for (const auto &pf: group->ProfilesWithOrder()) {
        if (!pf || !pf->bean) continue;
        box->addItem(pf->bean->DisplayName(), pf->id);
    }
    if (prev >= 0) {
        const int idx = box->findData(prev);
        if (idx >= 0) box->setCurrentIndex(idx);
    }
}

void SimpleRouteEditor::addServerMapRow(QListWidget *list, const QString &matcher, int profileId) {
    auto t = matcher.trimmed();
    if (t.isEmpty() || !list || profileId < 0) return;
    const QString outbound = profileOutboundTag(profileId);
    for (int i = 0; i < list->count(); ++i) {
        auto *it = list->item(i);
        if (it->data(kRoleMatcher).toString().compare(t, Qt::CaseInsensitive) == 0 &&
            it->data(kRoleProfileId).toInt() == profileId) {
            return;
        }
    }
    auto *item = new QListWidgetItem(
        QStringLiteral("%1  →  %2").arg(t, displayNameForProfile(profileId)), list);
    item->setData(kRoleMatcher, t);
    item->setData(kRoleProfileId, profileId);
    item->setData(kRoleOutbound, outbound);
    list->addItem(item);
}

SimpleRouteEditor::ListPage SimpleRouteEditor::makeDomainPage(QWidget *parent, const QString &placeholder) {
    ListPage page;
    auto *lay = new QVBoxLayout(parent);
    page.list = new QListWidget(parent);
    page.list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    lay->addWidget(page.list, 1);
    auto *row = new QHBoxLayout;
    page.edit = new QLineEdit(parent);
    page.edit->setPlaceholderText(placeholder);
    auto *addBtn = new QPushButton(tr("Add"), parent);
    auto *delBtn = new QPushButton(tr("Remove"), parent);
    row->addWidget(page.edit, 1);
    row->addWidget(addBtn);
    row->addWidget(delBtn);
    lay->addLayout(row);
    connect(addBtn, &QPushButton::clicked, this, [=] {
        addListRow(page.list, page.edit->text());
        page.edit->clear();
    });
    connect(delBtn, &QPushButton::clicked, this, [=] { removeSelected(page.list); });
    connect(page.edit, &QLineEdit::returnPressed, this, [=] {
        addListRow(page.list, page.edit->text());
        page.edit->clear();
    });
    return page;
}

SimpleRouteEditor::ListPage SimpleRouteEditor::makeAppPage(QWidget *parent, const QString &placeholder) {
    ListPage page;
    auto *lay = new QVBoxLayout(parent);
    page.list = new QListWidget(parent);
    page.list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    lay->addWidget(page.list, 1);
    auto *row = new QHBoxLayout;
    page.edit = new QLineEdit(parent);
    page.edit->setPlaceholderText(placeholder);
    auto *addBtn = new QPushButton(tr("Add"), parent);
    auto *browseBtn = new QPushButton(tr("Browse…"), parent);
    auto *delBtn = new QPushButton(tr("Remove"), parent);
    row->addWidget(page.edit, 1);
    row->addWidget(addBtn);
    row->addWidget(browseBtn);
    row->addWidget(delBtn);
    lay->addLayout(row);
    connect(addBtn, &QPushButton::clicked, this, [=] {
        addListRow(page.list, page.edit->text());
        page.edit->clear();
    });
    connect(delBtn, &QPushButton::clicked, this, [=] { removeSelected(page.list); });
    connect(page.edit, &QLineEdit::returnPressed, this, [=] {
        addListRow(page.list, page.edit->text());
        page.edit->clear();
    });
    connect(browseBtn, &QPushButton::clicked, this, [=] {
        auto path = QFileDialog::getOpenFileName(this, tr("Select application"), QString(),
#ifdef Q_OS_WIN
                                                 tr("Programs (*.exe);;All (*.*)")
#else
                                                 tr("All (*.*)")
#endif
        );
        if (path.isEmpty()) return;
        addListRow(page.list, QFileInfo(path).fileName());
    });
    return page;
}

SimpleRouteEditor::ServerMapPage SimpleRouteEditor::makeServerDomainPage(QWidget *parent) {
    ServerMapPage page;
    auto *lay = new QVBoxLayout(parent);
    auto *hint = new QLabel(tr("Route specific sites through a chosen server "
                               "(even if another server is currently connected)."),
                            parent);
    hint->setWordWrap(true);
    hint->setStyleSheet("color:#666;");
    lay->addWidget(hint);

    page.list = new QListWidget(parent);
    page.list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    lay->addWidget(page.list, 1);

    auto *row = new QHBoxLayout;
    page.server = new QComboBox(parent);
    page.server->setMinimumWidth(140);
    refillServerCombo(page.server);
    page.edit = new QLineEdit(parent);
    page.edit->setPlaceholderText(tr("2ip.ru  or  .example.com"));
    auto *addBtn = new QPushButton(tr("Add"), parent);
    auto *delBtn = new QPushButton(tr("Remove"), parent);
    row->addWidget(page.server);
    row->addWidget(page.edit, 1);
    row->addWidget(addBtn);
    row->addWidget(delBtn);
    lay->addLayout(row);

    connect(addBtn, &QPushButton::clicked, this, [=] {
        if (page.server->currentIndex() < 0) {
            QMessageBox::warning(this, tr("Sites by server"), tr("Select a server first."));
            return;
        }
        addServerMapRow(page.list, page.edit->text(), page.server->currentData().toInt());
        page.edit->clear();
    });
    connect(delBtn, &QPushButton::clicked, this, [=] { removeSelected(page.list); });
    connect(page.edit, &QLineEdit::returnPressed, this, [=] {
        if (page.server->currentIndex() < 0) return;
        addServerMapRow(page.list, page.edit->text(), page.server->currentData().toInt());
        page.edit->clear();
    });
    return page;
}

SimpleRouteEditor::ServerMapPage SimpleRouteEditor::makeServerAppPage(QWidget *parent) {
    ServerMapPage page;
    auto *lay = new QVBoxLayout(parent);
    auto *hint = new QLabel(tr("Route specific apps through a chosen server. "
                               "Requires Tun/VPN mode (process matching)."),
                            parent);
    hint->setWordWrap(true);
    hint->setStyleSheet("color:#666;");
    lay->addWidget(hint);

    page.list = new QListWidget(parent);
    page.list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    lay->addWidget(page.list, 1);

    auto *row = new QHBoxLayout;
    page.server = new QComboBox(parent);
    page.server->setMinimumWidth(140);
    refillServerCombo(page.server);
    page.edit = new QLineEdit(parent);
    page.edit->setPlaceholderText(tr("opera.exe"));
    auto *addBtn = new QPushButton(tr("Add"), parent);
    auto *browseBtn = new QPushButton(tr("Browse…"), parent);
    auto *delBtn = new QPushButton(tr("Remove"), parent);
    row->addWidget(page.server);
    row->addWidget(page.edit, 1);
    row->addWidget(addBtn);
    row->addWidget(browseBtn);
    row->addWidget(delBtn);
    lay->addLayout(row);

    auto addCurrent = [=] {
        if (page.server->currentIndex() < 0) {
            QMessageBox::warning(this, tr("Apps by server"), tr("Select a server first."));
            return;
        }
        addServerMapRow(page.list, page.edit->text(), page.server->currentData().toInt());
        page.edit->clear();
    };
    connect(addBtn, &QPushButton::clicked, this, addCurrent);
    connect(delBtn, &QPushButton::clicked, this, [=] { removeSelected(page.list); });
    connect(page.edit, &QLineEdit::returnPressed, this, addCurrent);
    connect(browseBtn, &QPushButton::clicked, this, [=] {
        auto path = QFileDialog::getOpenFileName(this, tr("Select application"), QString(),
#ifdef Q_OS_WIN
                                                 tr("Programs (*.exe);;All (*.*)")
#else
                                                 tr("All (*.*)")
#endif
        );
        if (path.isEmpty()) return;
        page.edit->setText(QFileInfo(path).fileName());
        addCurrent();
    });
    return page;
}

SimpleRouteEditor::SimpleRouteEditor(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Connection Rules"));
    resize(560, 640);

    auto *root = new QVBoxLayout(this);
    auto *hint = new QLabel(
        tr("Sites are the same lists as Advanced → Direct / Proxy domains.\n"
           "Apps and per-server rules are Advanced → Custom Route JSON.\n"
           "Priority (highest first): Sites/Apps by server → Sites → Apps."),
        this);
    hint->setWordWrap(true);
    hint->setStyleSheet("color:#666; margin-bottom:6px;");
    root->addWidget(hint);

    tabs = new QTabWidget(this);

    auto *ds = new QWidget;
    directSites = makeDomainPage(ds, tr(".ru  or  example.com"));
    tabs->addTab(ds, tr("Direct sites"));

    auto *ps = new QWidget;
    proxySites = makeDomainPage(ps, tr(".ru  or  example.com"));
    tabs->addTab(ps, tr("Proxy sites"));

    auto *da = new QWidget;
    directApps = makeAppPage(da, tr("chrome.exe"));
    tabs->addTab(da, tr("Direct apps"));

    auto *pa = new QWidget;
    proxyApps = makeAppPage(pa, tr("Discord.exe"));
    tabs->addTab(pa, tr("Proxy apps"));

    auto *ss = new QWidget;
    serverSites = makeServerDomainPage(ss);
    tabs->addTab(ss, tr("Sites by server"));

    auto *sa = new QWidget;
    serverApps = makeServerAppPage(sa);
    tabs->addTab(sa, tr("Apps by server"));

    auto *jsonPage = new QWidget;
    auto *jsonLay = new QVBoxLayout(jsonPage);
    jsonEdit = new QPlainTextEdit(jsonPage);
    jsonEdit->setPlaceholderText(QStringLiteral("{\n  \"rules\": []\n}"));
    jsonEdit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    jsonLay->addWidget(jsonEdit, 1);
    tabs->addTab(jsonPage, tr("Custom Route JSON"));

    root->addWidget(tabs, 1);

    auto *box = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    root->addWidget(box);

    connect(tabs, &QTabWidget::currentChanged, this, [=](int index) {
        if (syncing) return;
        const int jsonIndex = tabs->count() - 1;
        if (lastTabIndex == jsonIndex && index != jsonIndex) {
            if (!syncListsFromJson()) {
                syncing = true;
                tabs->setCurrentIndex(jsonIndex);
                syncing = false;
                return;
            }
        } else if (index == jsonIndex) {
            syncJsonFromLists();
        }
        // Refresh server lists when opening split-routing tabs
        if (index == 4) refillServerCombo(serverSites.server);
        if (index == 5) refillServerCombo(serverApps.server);
        lastTabIndex = index;
    });

    connect(box, &QDialogButtonBox::accepted, this, [=] {
        if (tabs->currentIndex() == tabs->count() - 1) {
            if (!syncListsFromJson()) return;
        } else {
            syncJsonFromLists();
        }
        accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void SimpleRouteEditor::clearFriendlyLists() {
    for (auto *list: {directSites.list, proxySites.list, directApps.list, proxyApps.list,
                      serverSites.list, serverApps.list}) {
        if (list) list->clear();
    }
}

void SimpleRouteEditor::parseRulesIntoLists(const QJsonArray &rules) {
    for (const auto &v: rules) {
        if (!v.isObject()) {
            otherRulesJson << QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
            continue;
        }
        auto rule = v.toObject();
        const auto outbound = rule.value("outbound").toString();
        const bool hasDomain = rule.contains("domain_suffix");
        const bool hasProc = rule.contains("process_name");
        const auto keys = rule.keys();
        const QStringList known{"domain_suffix", "process_name", "outbound"};
        bool extra = false;
        for (const auto &k: keys) {
            if (!known.contains(k)) {
                extra = true;
                break;
            }
        }
        if (extra || (hasDomain && hasProc)) {
            otherRulesJson << QString::fromUtf8(QJsonDocument(rule).toJson(QJsonDocument::Compact));
            continue;
        }

        const int splitId = profileIdFromOutboundTag(outbound);

        if (hasDomain) {
            if (splitId >= 0) {
                for (const auto &d: rule.value("domain_suffix").toArray()) {
                    addServerMapRow(serverSites.list, d.toString(), splitId);
                }
                continue;
            }
            if (outbound != "proxy" && outbound != "direct" && !outbound.isEmpty()) {
                otherRulesJson << QString::fromUtf8(QJsonDocument(rule).toJson(QJsonDocument::Compact));
                continue;
            }
            auto *target = (outbound == "proxy") ? proxySites.list : directSites.list;
            for (const auto &d: rule.value("domain_suffix").toArray()) {
                addListRow(target, d.toString());
            }
            continue;
        }
        if (hasProc) {
            if (splitId >= 0) {
                for (const auto &p: rule.value("process_name").toArray()) {
                    addServerMapRow(serverApps.list, p.toString(), splitId);
                }
                continue;
            }
            if (outbound != "proxy" && outbound != "direct" && !outbound.isEmpty()) {
                otherRulesJson << QString::fromUtf8(QJsonDocument(rule).toJson(QJsonDocument::Compact));
                continue;
            }
            auto *target = (outbound == "direct") ? directApps.list : proxyApps.list;
            for (const auto &p: rule.value("process_name").toArray()) {
                addListRow(target, p.toString());
            }
            continue;
        }
        otherRulesJson << QString::fromUtf8(QJsonDocument(rule).toJson(QJsonDocument::Compact));
    }
}

void SimpleRouteEditor::loadFromJson(const QString &json) {
    clearFriendlyLists();
    otherRulesJson.clear();
    refillServerCombo(serverSites.server);
    refillServerCombo(serverApps.server);

    QByteArray raw = json.trimmed().toUtf8();
    if (raw.startsWith("\xEF\xBB\xBF")) raw = raw.mid(3);

    QJsonParseError err{};
    auto doc = QJsonDocument::fromJson(raw, &err);
    QJsonArray rules;
    if (doc.isObject()) {
        rules = doc.object().value("rules").toArray();
    } else if (doc.isArray()) {
        rules = doc.array();
    }
    parseRulesIntoLists(rules);
    syncJsonFromLists();
}

void SimpleRouteEditor::syncJsonFromLists() {
    if (!jsonEdit) return;
    syncing = true;
    jsonEdit->setPlainText(toJson());
    syncing = false;
}

bool SimpleRouteEditor::syncListsFromJson() {
    if (!jsonEdit) return true;
    auto text = jsonEdit->toPlainText().trimmed();
    if (text.isEmpty()) text = QStringLiteral("{\"rules\":[]}");

    QJsonParseError err{};
    auto doc = QJsonDocument::fromJson(text.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || (!doc.isObject() && !doc.isArray())) {
        QMessageBox::warning(this, tr("Custom Route JSON"),
                             tr("Invalid JSON: %1").arg(err.errorString()));
        return false;
    }

    clearFriendlyLists();
    otherRulesJson.clear();
    if (doc.isObject()) {
        parseRulesIntoLists(doc.object().value("rules").toArray());
    } else {
        parseRulesIntoLists(doc.array());
    }
    return true;
}

void SimpleRouteEditor::MigrateSharedRules() {
    auto *r = NekoGui::dataStore->routing.get();
    if (!r) return;

    auto addUnique = [](QStringList *list, const QString &d) {
        auto t = d.trimmed();
        if (!list || t.isEmpty()) return;
        for (const auto &x: *list) {
            if (x.compare(t, Qt::CaseInsensitive) == 0) return;
        }
        *list << t;
    };
    QStringList direct = SplitLinesSkipSharp(r->direct_domain);
    QStringList proxy = SplitLinesSkipSharp(r->proxy_domain);
    QJsonArray kept;
    bool stripped = false;

    auto consume = [&](const QString &raw) {
        auto t = raw.trimmed();
        if (t.isEmpty()) return;
        auto obj = QString2QJsonObject(t);
        for (const auto &v: obj.value("rules").toArray()) {
            if (!v.isObject()) {
                kept += v;
                continue;
            }
            auto rule = v.toObject();
            const auto outbound = rule.value("outbound").toString();
            const auto keys = rule.keys();
            const QStringList known{QStringLiteral("domain_suffix"), QStringLiteral("outbound")};
            bool extra = false;
            for (const auto &k: keys) {
                if (!known.contains(k)) {
                    extra = true;
                    break;
                }
            }
            if (!extra && rule.contains("domain_suffix") &&
                (outbound == QStringLiteral("proxy") || outbound == QStringLiteral("direct") || outbound == QStringLiteral("bypass"))) {
                auto *dst = (outbound == QStringLiteral("proxy")) ? &proxy : &direct;
                for (const auto &d: rule.value("domain_suffix").toArray()) addUnique(dst, d.toString());
                stripped = true;
                continue;
            }
            kept += rule;
        }
    };
    consume(r->custom);
    consume(NekoGui::dataStore->custom_route_global);

    const bool globalWasUsed = !QString2QJsonObject(NekoGui::dataStore->custom_route_global).value("rules").toArray().isEmpty();
    if (!stripped && !globalWasUsed) return;

    r->direct_domain = direct.join('\n');
    r->proxy_domain = proxy.join('\n');
    r->custom = QString::fromUtf8(QJsonDocument(QJsonObject{{"rules", kept}}).toJson(QJsonDocument::Indented));
    NekoGui::dataStore->custom_route_global = QStringLiteral("{\"rules\": []}");
    r->Save();
    NekoGui::dataStore->Save();
}

void SimpleRouteEditor::loadFromDatastore() {
    clearFriendlyLists();
    otherRulesJson.clear();
    refillServerCombo(serverSites.server);
    refillServerCombo(serverApps.server);

    auto *r = NekoGui::dataStore->routing.get();
    auto loadLines = [](QListWidget *list, const QString &text) {
        if (!list) return;
        for (const auto &line: SplitLines(text)) {
            auto t = line.trimmed();
            if (t.isEmpty() || t.startsWith('#')) continue;
            addListRow(list, t);
        }
    };
    if (r) {
        loadLines(directSites.list, r->direct_domain);
        loadLines(proxySites.list, r->proxy_domain);
    }

    auto mergeJson = [](const QString &a, const QString &b) -> QJsonArray {
        QJsonArray rules;
        auto take = [&](const QString &raw) {
            auto t = raw.trimmed();
            if (t.isEmpty()) return;
            auto obj = QString2QJsonObject(t);
            for (const auto &v: obj.value("rules").toArray()) rules += v;
        };
        take(a);
        take(b);
        return rules;
    };
    parseRulesIntoLists(mergeJson(r ? r->custom : QString(), NekoGui::dataStore->custom_route_global));
    syncJsonFromLists();
}

void SimpleRouteEditor::saveToDatastore() const {
    auto *r = NekoGui::dataStore->routing.get();
    if (!r) return;

    auto joinList = [](QListWidget *list) -> QString {
        if (!list) return {};
        QStringList lines;
        for (int i = 0; i < list->count(); ++i) {
            auto t = list->item(i)->text().trimmed();
            if (!t.isEmpty()) lines << t;
        }
        return lines.join('\n');
    };
    r->direct_domain = joinList(directSites.list);
    r->proxy_domain = joinList(proxySites.list);
    r->custom = toJson();
    NekoGui::dataStore->custom_route_global = QStringLiteral("{\"rules\": []}");
    r->Save();
    NekoGui::dataStore->Save();
}

QString SimpleRouteEditor::toJson() const {
    QJsonArray rules;

    auto pushProc = [&](QListWidget *list, const char *outbound) {
        auto arr = collectList(list);
        if (!arr.isEmpty()) {
            rules += QJsonObject{{"outbound", QString::fromUtf8(outbound)}, {"process_name", arr}};
        }
    };

    // Sites (direct/proxy domain) are stored in routing->direct_domain / proxy_domain,
    // not here — otherwise Advanced text boxes and Easy lists diverge.
    // sing-box: first matching rule wins. Priority (highest → lowest):
    // 1) Sites by server  2) Apps by server  3) Direct/Proxy apps  (+ Advanced domain lists)
    auto pushServerMap = [&](QListWidget *list, bool isDomain) {
        if (!list) return;
        QMap<QString, QJsonArray> byOutbound;
        for (int i = 0; i < list->count(); ++i) {
            auto *it = list->item(i);
            const QString matcher = it->data(kRoleMatcher).toString();
            QString outbound = it->data(kRoleOutbound).toString();
            if (outbound.isEmpty()) {
                outbound = profileOutboundTag(it->data(kRoleProfileId).toInt());
            }
            if (matcher.isEmpty() || outbound.isEmpty()) continue;
            byOutbound[outbound] += matcher;
        }
        for (auto it = byOutbound.begin(); it != byOutbound.end(); ++it) {
            if (isDomain) {
                rules += QJsonObject{{"domain_suffix", it.value()}, {"outbound", it.key()}};
            } else {
                rules += QJsonObject{{"outbound", it.key()}, {"process_name", it.value()}};
            }
        }
    };
    pushServerMap(serverSites.list, true);
    pushServerMap(serverApps.list, false);
    pushProc(directApps.list, "direct");
    pushProc(proxyApps.list, "proxy");

    for (const auto &raw: otherRulesJson) {
        auto d = QJsonDocument::fromJson(raw.toUtf8());
        if (d.isObject()) rules += d.object();
    }
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"rules", rules}}).toJson(QJsonDocument::Indented));
}
