#pragma once

#include <QStringList>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace brightless::ddc::macos {

struct Service {
    std::uint64_t registryId;
    QString path;
    bool hdmiBridge;
};

using Handle = std::shared_ptr<const void>;
enum class Direction { Read, Write };
enum class Status { Ok, Failed, Disconnected };

bool transportAvailable();
std::vector<Service> externalServices();
QStringList onlineDisplays();
Handle openService(std::uint64_t registryId);
Status transfer(const Handle &handle, Direction direction, std::uint32_t address,
                std::uint32_t offset, std::span<std::uint8_t> bytes);

} // namespace brightless::ddc::macos
