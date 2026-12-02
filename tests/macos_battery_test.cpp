#include "platform/battery.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPSKeys.h>
#include <cstdlib>
#include <iostream>

namespace {
CFMutableArrayRef sources;
bool failSnapshot;
bool failList;

void addSource(CFStringRef type, Boolean present, int current, int maximum)
{
    const auto remaining = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &current);
    const auto full = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &maximum);
    const void *keys[]{CFSTR(kIOPSTypeKey), CFSTR(kIOPSIsPresentKey),
                      CFSTR(kIOPSCurrentCapacityKey), CFSTR(kIOPSMaxCapacityKey)};
    const void *values[]{type, present ? kCFBooleanTrue : kCFBooleanFalse, remaining, full};
    const auto description = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 4,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayAppendValue(sources, description);
    CFRelease(description);
    CFRelease(full);
    CFRelease(remaining);
}

void expect(std::optional<int> expected, const char *description)
{
    int calls = 0;
    brightless::battery::readPercentage(nullptr, [&](std::optional<int> actual) {
        if (actual != expected) {
            std::cerr << "Unexpected battery percentage: " << description << '\n';
            std::exit(1);
        }
        ++calls;
    });
    if (calls != 1) {
        std::cerr << "Battery callback did not run exactly once: " << description << '\n';
        std::exit(1);
    }
}
}

CFTypeRef copyPowerSourcesInfoForTest()
{
    return failSnapshot ? nullptr : CFRetain(kCFBooleanTrue);
}

CFArrayRef copyPowerSourcesListForTest(CFTypeRef)
{
    return failList ? nullptr : CFArrayCreateCopy(kCFAllocatorDefault, sources);
}

CFDictionaryRef getPowerSourceDescriptionForTest(CFTypeRef, CFTypeRef source)
{
    return static_cast<CFDictionaryRef>(source);
}

int main()
{
    sources = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    failSnapshot = true;
    expect(std::nullopt, "missing snapshot");
    failSnapshot = false;
    failList = true;
    expect(std::nullopt, "missing source list");
    failList = false;
    expect(std::nullopt, "no power source");
    addSource(CFSTR(kIOPSUPSType), true, 5, 10);
    addSource(CFSTR(kIOPSInternalBatteryType), false, 5, 10);
    addSource(CFSTR(kIOPSInternalBatteryType), true, 0, 0);
    addSource(CFSTR(kIOPSInternalBatteryType), true, -1, 10);
    addSource(CFSTR(kIOPSInternalBatteryType), true, 11, 10);
    expect(std::nullopt, "UPS, absent battery and invalid capacities");
    addSource(CFSTR(kIOPSInternalBatteryType), true, 750, 2000);
    expect(37, "first valid internal battery");
    CFArrayRemoveAllValues(sources);
    addSource(CFSTR(kIOPSInternalBatteryType), true, 0, 10);
    expect(0, "empty battery");
    CFArrayRemoveAllValues(sources);
    addSource(CFSTR(kIOPSInternalBatteryType), true, 10, 10);
    expect(100, "full battery");
    CFRelease(sources);
}
