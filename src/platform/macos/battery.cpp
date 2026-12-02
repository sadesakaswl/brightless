#include "platform/battery.h"

#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>
#include <cstdint>

#ifdef BRIGHTLESS_TESTING
CFTypeRef copyPowerSourcesInfoForTest();
CFArrayRef copyPowerSourcesListForTest(CFTypeRef);
CFDictionaryRef getPowerSourceDescriptionForTest(CFTypeRef, CFTypeRef);
#define IOPSCopyPowerSourcesInfo copyPowerSourcesInfoForTest
#define IOPSCopyPowerSourcesList copyPowerSourcesListForTest
#define IOPSGetPowerSourceDescription getPowerSourceDescriptionForTest
#endif

namespace brightless::battery {
namespace {

bool readCapacity(CFDictionaryRef description, CFStringRef key, int &capacity)
{
    const auto value = CFDictionaryGetValue(description, key);
    return value && CFGetTypeID(value) == CFNumberGetTypeID()
        && CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberIntType, &capacity);
}

std::optional<int> internalBatteryPercentage(CFTypeRef info, CFArrayRef sources)
{
    for (CFIndex i = 0; i < CFArrayGetCount(sources); ++i) {
        const auto description = IOPSGetPowerSourceDescription(info, CFArrayGetValueAtIndex(sources, i));
        if (!description || CFDictionaryGetValue(description, CFSTR(kIOPSIsPresentKey)) != kCFBooleanTrue) continue;
        const auto type = CFDictionaryGetValue(description, CFSTR(kIOPSTypeKey));
        if (!type || !CFEqual(type, CFSTR(kIOPSInternalBatteryType))) continue;
        int current = 0;
        int maximum = 0;
        if (readCapacity(description, CFSTR(kIOPSCurrentCapacityKey), current)
            && readCapacity(description, CFSTR(kIOPSMaxCapacityKey), maximum)
            && maximum > 0 && current >= 0 && current <= maximum) {
            return int(std::int64_t(current) * 100 / maximum);
        }
    }
    return std::nullopt;
}

} // namespace

void readPercentage(QObject *, std::function<void(std::optional<int>)> completion)
{
    std::optional<int> percentage;
    if (const auto info = IOPSCopyPowerSourcesInfo()) {
        if (const auto sources = IOPSCopyPowerSourcesList(info)) {
            percentage = internalBatteryPercentage(info, sources);
            CFRelease(sources);
        }
        CFRelease(info);
    }
    completion(percentage);
}

} // namespace brightless::battery
