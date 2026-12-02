#include "platform/ddcbackend.h"
#include "platform/macos/ddcservice.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <algorithm>
#include <chrono>
#include <numeric>
#include <thread>

namespace brightless::ddc {
namespace {

using macos::Direction;
using macos::Status;
using namespace std::chrono_literals;
using Edid = std::array<std::uint8_t, 128>;

struct Target {
    macos::Handle handle;
    std::uint32_t address;
    Edid edid;
};

Status readEdid(const macos::Handle &handle, Edid &edid)
{
    const auto status = macos::transfer(handle, Direction::Read, 0x50, 0, edid);
    if (status != Status::Ok) return status;
    constexpr std::array<std::uint8_t, 8> header{0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0};
    const bool valid = std::ranges::equal(header, std::span(edid).first<8>())
        && (std::accumulate(edid.begin(), edid.end(), 0) & 0xff) == 0;
    return valid ? Status::Ok : Status::Failed;
}

QString productName(const Edid &edid)
{
    for (int offset = 54; offset <= 108; offset += 18) {
        const auto *descriptor = edid.data() + offset;
        if (descriptor[0] == 0 && descriptor[1] == 0 && descriptor[2] == 0 && descriptor[3] == 0xfc) {
            const auto *text = reinterpret_cast<const char *>(descriptor + 5);
            const auto *end = std::find_if(text, text + 13, [](char c) { return c == '\n' || c == '\0'; });
            return QString::fromLatin1(text, end - text).trimmed();
        }
    }
    return {};
}

std::uint8_t checksum(std::span<const std::uint8_t> bytes, std::uint8_t seed)
{
    for (const auto byte : bytes) seed ^= byte;
    return seed;
}

std::uint16_t word(std::span<const std::uint8_t, 2> bytes)
{
    return std::uint16_t((bytes[0] << 8) | bytes[1]);
}

// Match the Apple Silicon I2C addressing used by m1ddc, including the LG 0xf4 input code.
constexpr std::uint32_t sourceAddress(std::uint8_t code)
{
    return code == 0xf4 ? 0x50 : 0x51;
}

Status request(const Target &target, std::uint8_t code, std::span<std::uint8_t> packet)
{
    packet.back() = checksum(packet.first(packet.size() - 1), std::uint8_t(0x6e ^ sourceAddress(code)));
    const auto status = macos::transfer(target.handle, Direction::Write, target.address, sourceAddress(code), packet);
    // The display needs time to prepare a Get reply or finish a Set command.
    if (status != Status::Disconnected) std::this_thread::sleep_for(50ms);
    return status;
}

} // namespace

QStringList availableDevices()
{
    QStringList devices;
    if (!macos::transportAvailable()) return devices;
    for (const auto &service : macos::externalServices()) devices.append(QString::number(service.registryId));
    // Some proxies persist across hotplug. Also watch CoreGraphics for newly online external displays.
    for (const auto &display : macos::onlineDisplays()) devices.append(QStringLiteral("display:") + display);
    devices.sort();
    return devices;
}

std::vector<Device> enumerate(QString &error)
{
    if (!macos::transportAvailable()) {
        error = QCoreApplication::translate("BrightlessController", "DDC transport is unavailable on this version of macOS");
        return {};
    }
    std::vector<Device> devices;
    for (const auto &service : macos::externalServices()) {
        const auto handle = macos::openService(service.registryId);
        Edid edid{};
        if (!handle || readEdid(handle, edid) != Status::Ok) continue;
        QCryptographicHash identity(QCryptographicHash::Sha256);
        identity.addData(service.path.toUtf8());
        identity.addData(QByteArrayView(reinterpret_cast<const char *>(edid.data()), edid.size()));
        const auto id = QStringLiteral("macos:") + QString::fromLatin1(identity.result().toHex());
        devices.push_back({id, productName(edid),
            std::make_shared<Target>(Target{handle, service.hdmiBridge ? 0xb7u : 0x37u, edid}), {}});
    }
    std::ranges::sort(devices, {}, &Device::id);
    return devices;
}

Values read(const Device &device, const Codes &codes)
{
    const auto &target = *static_cast<const Target *>(device.native.get());
    Values values{};
    for (std::size_t i = 0; i < codes.size(); ++i) {
        const auto code = codes[i];
        for (int attempt = 0; attempt < 4; ++attempt) {
            std::array<std::uint8_t, 4> packet{0x82, 0x01, code};
            const auto sent = request(target, code, packet);
            if (sent == Status::Disconnected) return {};
            if (sent != Status::Ok) continue;
            std::array<std::uint8_t, 12> reply{};
            const auto received = macos::transfer(target.handle, Direction::Read, target.address, sourceAddress(code), reply);
            if (received == Status::Disconnected) return {};
            if (received != Status::Ok || reply[0] != 0x6e || reply[1] != 0x88 || reply[2] != 0x02
                || reply[4] != code || checksum(std::span(reply).first<10>(), 0x50) != reply[10]) continue;
            if (reply[3] == 1) break; // The monitor explicitly reports this code as unsupported.
            if (reply[3] != 0) continue;
            const auto bytes = std::span(reply);
            values[i] = Value{word(bytes.subspan<8, 2>()), word(bytes.subspan<6, 2>())};
            break;
        }
    }
    return values;
}

WriteResult write(const Device &device, const Writes &values)
{
    const auto &target = *static_cast<const Target *>(device.native.get());
    Edid current{};
    const auto status = readEdid(target.handle, current);
    // A surviving proxy can point at a different monitor after a cable swap.
    if (status == Status::Disconnected || (status == Status::Ok && current != target.edid)) {
        return {QCoreApplication::translate("BrightlessController", "Monitor disconnected"), true};
    }
    if (status != Status::Ok) {
        return {QCoreApplication::translate("BrightlessController", "Could not verify the connected monitor")};
    }
    QString error;
    for (const auto &[code, value] : values) {
        std::array<std::uint8_t, 6> packet{0x84, 0x03, code, std::uint8_t(value >> 8), std::uint8_t(value)};
        const auto result = request(target, code, packet);
        if (result == Status::Disconnected) {
            return {QCoreApplication::translate("BrightlessController", "Monitor disconnected"), true};
        }
        if (result != Status::Ok) {
            error = QCoreApplication::translate("BrightlessController", "DDC write failed for VCP code 0x%1")
                .arg(code, 2, 16, QLatin1Char('0'));
        }
    }
    return {error};
}

} // namespace brightless::ddc
