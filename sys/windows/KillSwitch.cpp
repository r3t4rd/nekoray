#include "KillSwitch.hpp"

#include <QMutex>
#include <QMutexLocker>
#include <QSet>

#ifdef Q_OS_WIN

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <fwpmu.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <vector>

namespace NekoGui_sys {

namespace {

QMutex mu;
bool armed = false;
bool tunUp = false;
bool emulating = false;
HANDLE engine = nullptr;
std::vector<UINT64> filterIds;
QStringList processNames;
QString statusText;

void setStatus(const QString &text) {
    statusText = text;
}

bool openEngine() {
    if (engine) return true;
    FWPM_SESSION0 session{};
    session.flags = FWPM_SESSION_FLAG_DYNAMIC;
    session.displayData.name = const_cast<wchar_t *>(L"NekoBox kill switch");
    DWORD err = FwpmEngineOpen0(nullptr, RPC_C_AUTHN_WINNT, nullptr, &session, &engine);
    if (err != ERROR_SUCCESS) {
        engine = nullptr;
        setStatus(QStringLiteral("WFP open failed: 0x%1").arg(err, 0, 16));
        return false;
    }
    return true;
}

void deleteFilters() {
    if (!engine) {
        filterIds.clear();
        return;
    }
    for (auto id: filterIds) FwpmFilterDeleteById0(engine, id);
    filterIds.clear();
}

bool addFilter(const FWPM_FILTER0 &filter) {
    UINT64 id = 0;
    DWORD err = FwpmFilterAdd0(engine, &filter, nullptr, &id);
    if (err != ERROR_SUCCESS) {
        setStatus(QStringLiteral("WFP filter failed: 0x%1").arg(err, 0, 16));
        return false;
    }
    filterIds.push_back(id);
    return true;
}

bool runningPaths(const QStringList &names, QStringList &paths) {
    QSet<QString> wanted;
    QSet<QString> executables;
    for (const auto &name: names) {
        auto key = name.trimmed().toLower();
        if (key.isEmpty()) continue;
        key.replace('/', '\\');
        wanted.insert(key);
        executables.insert(key.section('\\', -1));
    }
    if (wanted.isEmpty()) return true;
    QSet<QString> seen;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            const QString exe = QString::fromWCharArray(pe.szExeFile).toLower();
            if (!executables.contains(exe)) continue;
            HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!proc) {
                CloseHandle(snap);
                return false;
            }
            wchar_t buf[4096];
            DWORD size = 4096;
            const bool got = QueryFullProcessImageNameW(proc, 0, buf, &size);
            CloseHandle(proc);
            if (!got) {
                CloseHandle(snap);
                return false;
            }
            const QString path = QString::fromWCharArray(buf);
            if (!wanted.contains(exe) && !wanted.contains(path.toLower())) continue;
            if (seen.contains(path.toLower())) continue;
            seen.insert(path.toLower());
            paths << path;
        } while (Process32NextW(snap, &pe));
    }
    const bool complete = GetLastError() == ERROR_NO_MORE_FILES;
    CloseHandle(snap);
    return complete;
}

std::vector<UINT64> physicalLuids(bool *haveTun) {
    *haveTun = false;
    std::vector<UINT64> luids;
    ULONG size = 0;
    GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_ALL_INTERFACES, nullptr, nullptr, &size);
    if (size == 0) return luids;
    std::vector<unsigned char> buf(size);
    auto *list = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buf.data());
    if (GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_ALL_INTERFACES, nullptr, list, &size) != NO_ERROR) {
        return luids;
    }
    for (auto *it = list; it != nullptr; it = it->Next) {
        if (it->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (it->FriendlyName != nullptr && _wcsicmp(it->FriendlyName, L"neko-tun") == 0) {
            *haveTun = true;
            continue;
        }
        luids.push_back(it->Luid.Value);
    }
    return luids;
}

bool addAppBlock(FWP_BYTE_BLOB *appId, UINT64 luid, bool anyInterface, const GUID &layer) {
    FWPM_FILTER_CONDITION0 cond[2]{};
    cond[0].fieldKey = FWPM_CONDITION_ALE_APP_ID;
    cond[0].matchType = FWP_MATCH_EQUAL;
    cond[0].conditionValue.type = FWP_BYTE_BLOB_TYPE;
    cond[0].conditionValue.byteBlob = appId;
    UINT32 n = 1;
    UINT64 luidValue = luid;
    if (!anyInterface) {
        cond[1].fieldKey = FWPM_CONDITION_IP_LOCAL_INTERFACE;
        cond[1].matchType = FWP_MATCH_EQUAL;
        cond[1].conditionValue.type = FWP_UINT64;
        cond[1].conditionValue.uint64 = &luidValue;
        n = 2;
    }
    FWPM_FILTER0 filter{};
    filter.layerKey = layer;
    filter.displayData.name = const_cast<wchar_t *>(L"NekoBox kill switch");
    filter.action.type = FWP_ACTION_BLOCK;
    filter.weight.type = FWP_UINT8;
    filter.weight.uint8 = 14;
    filter.numFilterConditions = n;
    filter.filterCondition = cond;
    return addFilter(filter);
}

bool applyLocked() {
    if (!openEngine()) return false;
    QStringList paths;
    if (!runningPaths(processNames, paths)) {
        setStatus(QStringLiteral("Kill switch: failed to enumerate processes. Keeping previous filters."));
        return false;
    }
    std::vector<UINT64> previous = filterIds;
    filterIds.clear();

    bool haveTun = false;
    auto luids = physicalLuids(&haveTun);
    const bool anyInterface = emulating || luids.empty();
    if (anyInterface) luids.push_back(0);

    bool ok = true;
    for (const auto &path: paths) {
        FWP_BYTE_BLOB *appId = nullptr;
        DWORD err = FwpmGetAppIdFromFileName0(reinterpret_cast<const wchar_t *>(path.utf16()), &appId);
        if (err != ERROR_SUCCESS || appId == nullptr) {
            setStatus(QStringLiteral("WFP app ID failed for %1: 0x%2").arg(path).arg(err, 0, 16));
            ok = false;
            break;
        }
        for (auto luid: luids) {
            ok = addAppBlock(appId, luid, anyInterface, FWPM_LAYER_ALE_AUTH_CONNECT_V4) && ok;
            ok = addAppBlock(appId, luid, anyInterface, FWPM_LAYER_ALE_AUTH_CONNECT_V6) && ok;
        }
        FwpmFreeMemory0(reinterpret_cast<void **>(&appId));
    }

    if (!ok) {
        deleteFilters();
        filterIds = previous;
        return false;
    }
    auto added = filterIds;
    filterIds = previous;
    deleteFilters();
    filterIds = added;
    tunUp = haveTun;

    QString tunState = haveTun ? QStringLiteral("neko-tun up, proxied apps flow through it")
                               : QStringLiteral("neko-tun missing, proxied apps blocked on physical NICs");
    if (emulating) tunState = QStringLiteral("drill: proxied apps blocked on every interface, tunnel still up");
    setStatus(QStringLiteral("Kill switch: %1. Rules %2, running %3.")
                  .arg(tunState)
                  .arg(processNames.join(", "))
                  .arg(paths.join(", ")));
    if (processNames.isEmpty()) {
        setStatus(QStringLiteral("Kill switch armed, but no proxied process rules. Direct traffic is unchanged."));
    }
    return true;
}

} // namespace

KillSwitch::Result KillSwitch::Arm(const QStringList &names) {
    QMutexLocker lock(&mu);
    Result result;
    const auto previousNames = processNames;
    processNames = names;
    processNames.removeDuplicates();
    if (!applyLocked()) {
        processNames = previousNames;
        result.message = statusText;
        return result;
    }
    armed = true;
    result.ok = true;
    result.message = statusText;
    return result;
}

void KillSwitch::Disarm() {
    QMutexLocker lock(&mu);
    armed = false;
    tunUp = false;
    emulating = false;
    processNames.clear();
    deleteFilters();
    if (engine) {
        FwpmEngineClose0(engine);
        engine = nullptr;
    }
    setStatus({});
}

void KillSwitch::Refresh() {
    QMutexLocker lock(&mu);
    if (!armed) return;
    applyLocked();
}

bool KillSwitch::IsArmed() {
    QMutexLocker lock(&mu);
    return armed;
}

bool KillSwitch::BlocksNow() {
    QMutexLocker lock(&mu);
    return armed && !processNames.isEmpty() && (emulating || !tunUp);
}

void KillSwitch::SetEmulating(bool on) {
    QMutexLocker lock(&mu);
    if (!armed) return;
    emulating = on;
    applyLocked();
}

bool KillSwitch::IsEmulating() {
    QMutexLocker lock(&mu);
    return emulating;
}

QString KillSwitch::Status() {
    QMutexLocker lock(&mu);
    return statusText;
}

} // namespace NekoGui_sys

#else

namespace NekoGui_sys {
KillSwitch::Result KillSwitch::Arm(const QStringList &) { return {}; }
void KillSwitch::Disarm() {}
void KillSwitch::Refresh() {}
bool KillSwitch::IsArmed() { return false; }
bool KillSwitch::BlocksNow() { return false; }
void KillSwitch::SetEmulating(bool) {}
bool KillSwitch::IsEmulating() { return false; }
QString KillSwitch::Status() { return {}; }
} // namespace NekoGui_sys

#endif
