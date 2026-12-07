#pragma once

#include <QString>
#include <QStringList>

namespace NekoGui_sys {

// While a TUN session is armed, proxied executables may connect only through
// neko-tun. Their sockets on a physical NIC are blocked, so a dead tunnel
// leaves those apps with no internet. Direct apps are not filtered.
// A core crash does not disarm this. Disconnecting does.
class KillSwitch {
public:
    struct Result {
        bool ok = false;
        QString message;
    };

    static Result Arm(const QStringList &processNames);
    static void Disarm();
    static void Refresh();
    static bool IsArmed();
    // Armed, tunnel interface is gone, and there is at least one proxied app.
    static bool BlocksNow();
    static void SetEmulating(bool on);
    static bool IsEmulating();
    static QString Status();
};

} // namespace NekoGui_sys
