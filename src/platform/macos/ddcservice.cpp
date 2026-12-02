#include "platform/macos/ddcservice.h"

#include <CoreGraphics/CoreGraphics.h>
#include <IOKit/IOKitLib.h>
#include <dlfcn.h>

namespace brightless::ddc::macos {
namespace {

// Apple Silicon DDC uses private IOKit symbols. Resolve them at runtime so an OS
// update that removes them leaves the app usable and discovery reports the error.
struct AvServiceApi {
    using Open = CFTypeRef (*)(CFAllocatorRef, io_service_t);
    using Transfer = IOReturn (*)(CFTypeRef, std::uint32_t, std::uint32_t, void *, std::uint32_t);
    Open open = reinterpret_cast<Open>(dlsym(RTLD_DEFAULT, "IOAVServiceCreateWithService"));
    Transfer read = reinterpret_cast<Transfer>(dlsym(RTLD_DEFAULT, "IOAVServiceReadI2C"));
    Transfer write = reinterpret_cast<Transfer>(dlsym(RTLD_DEFAULT, "IOAVServiceWriteI2C"));
};

const AvServiceApi &api()
{
    static const AvServiceApi symbols;
    return symbols;
}

bool hasProperty(io_registry_entry_t entry, CFStringRef key, CFStringRef expected)
{
    const auto value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (!value) return false;
    const auto matches = CFEqual(value, expected);
    CFRelease(value);
    return matches;
}

} // namespace

bool transportAvailable()
{
    return api().open && api().read && api().write;
}

std::vector<Service> externalServices()
{
    std::vector<Service> services;
    io_iterator_t iterator = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("DCPAVServiceProxy"),
                                    &iterator) != KERN_SUCCESS) return services;
    while (const auto proxy = IOIteratorNext(iterator)) {
        std::uint64_t registryId = 0;
        if (hasProperty(proxy, CFSTR("Location"), CFSTR("External"))
            && IORegistryEntryGetRegistryEntryID(proxy, &registryId) == KERN_SUCCESS) {
            QString path;
            if (const auto servicePath = IORegistryEntryCopyPath(proxy, kIOServicePlane)) {
                path = QString::fromCFString(servicePath);
                CFRelease(servicePath);
            }
            bool hdmiBridge = false;
            io_registry_entry_t parent = IO_OBJECT_NULL;
            if (IORegistryEntryGetParentEntry(proxy, kIOServicePlane, &parent) == KERN_SUCCESS) {
                hdmiBridge = hasProperty(parent, CFSTR("EPICProviderClass"), CFSTR("AppleDCPMCDP29XX"));
                IOObjectRelease(parent);
            }
            // A stable port path distinguishes identical EDIDs across restarts.
            if (!path.isEmpty()) services.push_back({registryId, path, hdmiBridge});
        }
        IOObjectRelease(proxy);
    }
    IOObjectRelease(iterator);
    return services;
}

QStringList onlineDisplays()
{
    std::uint32_t count = 0;
    if (CGGetOnlineDisplayList(0, nullptr, &count) != kCGErrorSuccess || count == 0) return {};
    std::vector<CGDirectDisplayID> displays(count);
    if (CGGetOnlineDisplayList(count, displays.data(), &count) != kCGErrorSuccess) return {};
    QStringList online;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (!CGDisplayIsBuiltin(displays[i])) online.append(QString::number(displays[i]));
    }
    return online;
}

Handle openService(std::uint64_t registryId)
{
    const auto proxy = IOServiceGetMatchingService(kIOMainPortDefault, IORegistryEntryIDMatching(registryId));
    if (!proxy) return {};
    const auto handle = api().open(kCFAllocatorDefault, proxy);
    IOObjectRelease(proxy);
    return handle ? Handle(handle, CFRelease) : Handle{};
}

Status transfer(const Handle &handle, Direction direction, std::uint32_t address,
                std::uint32_t offset, std::span<std::uint8_t> bytes)
{
    const auto operation = direction == Direction::Read ? api().read : api().write;
    switch (operation(handle.get(), address, offset, bytes.data(), std::uint32_t(bytes.size()))) {
    case kIOReturnSuccess: return Status::Ok;
    case kIOReturnNoDevice:
    case kIOReturnNotAttached:
    case kIOReturnOffline: return Status::Disconnected;
    default: return Status::Failed;
    }
}

} // namespace brightless::ddc::macos
