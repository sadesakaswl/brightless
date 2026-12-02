#include "platform/autostart.h"
#include <QCoreApplication>

namespace brightless {

bool autostartEnabled() { return false; }

QString setAutostartEnabled(bool enabled)
{
    return enabled ? QCoreApplication::translate("BrightlessController", "Failed to update autostart") : QString{};
}

} // namespace brightless
