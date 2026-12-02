#include "platform/ddcbackend.h"
#include "platform/macos/ddcservice.h"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <numeric>

namespace {
using namespace brightless::ddc;
using macos::Direction;
using macos::Status;

struct Transfer {
    std::uint64_t id;
    Direction direction;
    std::uint32_t address;
    std::uint32_t offset;
    std::vector<std::uint8_t> data;
    Status result;
};

std::vector<macos::Service> services;
QStringList displays;
std::deque<Transfer> transfers;
bool available = true;

void check(bool condition, const char *description)
{
    if (condition) return;
    std::cerr << "macOS DDC check failed: " << description << '\n';
    std::exit(1);
}

std::vector<std::uint8_t> edid(std::uint8_t serial)
{
    std::vector<std::uint8_t> bytes(128);
    std::fill_n(bytes.begin() + 1, 6, 0xff);
    bytes[12] = serial;
    bytes[57] = 0xfc;
    std::copy_n("Test Panel \n", 12, bytes.begin() + 59);
    bytes.back() = std::uint8_t(-std::accumulate(bytes.begin(), bytes.end(), 0));
    return bytes;
}

void expectEdid(std::uint64_t id, const std::vector<std::uint8_t> &bytes, Status result = Status::Ok)
{
    transfers.push_back({id, Direction::Read, 0x50, 0, bytes, result});
}

void expectQuery(std::uint8_t code, std::uint8_t checksum, Status result = Status::Ok)
{
    transfers.push_back({10, Direction::Write, 0x37, 0x51, {0x82, 0x01, code, checksum}, result});
}

void expectReply(std::uint8_t code, std::uint16_t maximum, std::uint16_t current,
                 std::uint8_t result = 0, bool corrupt = false, Status status = Status::Ok)
{
    std::vector<std::uint8_t> packet{0x6e, 0x88, 0x02, result, code, 0,
        std::uint8_t(maximum >> 8), std::uint8_t(maximum), std::uint8_t(current >> 8), std::uint8_t(current), 0, 0};
    packet[10] = std::accumulate(packet.begin(), packet.begin() + 10, std::uint8_t(0x50),
        [](std::uint8_t sum, std::uint8_t byte) { return sum ^ byte; });
    if (corrupt) packet[10] ^= 1;
    transfers.push_back({10, Direction::Read, 0x37, 0x51, std::move(packet), status});
}

void checkValue(const Values &values, std::size_t index, std::uint16_t current, std::uint16_t maximum)
{
    const auto &value = values[index];
    check(value && value->current == current && value->maximum == maximum, "wrong decoded VCP value");
}
}

namespace brightless::ddc::macos {
bool transportAvailable() { return available; }
std::vector<Service> externalServices() { return services; }
QStringList onlineDisplays() { return displays; }

Handle openService(std::uint64_t id)
{
    return id == 30 ? Handle{} : std::make_shared<std::uint64_t>(id);
}

Status transfer(const Handle &handle, Direction direction, std::uint32_t address,
                std::uint32_t offset, std::span<std::uint8_t> bytes)
{
    check(!transfers.empty(), "unexpected I2C traffic");
    const auto expected = std::move(transfers.front());
    transfers.pop_front();
    check(*static_cast<const std::uint64_t *>(handle.get()) == expected.id, "wrong target monitor");
    check(direction == expected.direction && address == expected.address && offset == expected.offset,
          "wrong I2C direction or address");
    check(bytes.size() == expected.data.size(), "wrong I2C packet length");
    if (direction == Direction::Read) {
        std::ranges::copy(expected.data, bytes.begin());
    } else {
        check(std::ranges::equal(bytes, expected.data), "wrong DDC request packet");
    }
    return expected.result;
}
}

int main()
{
    QString error;
    available = false;
    check(availableDevices().isEmpty() && enumerate(error).empty() && !error.isEmpty(),
          "missing private API must disable discovery");
    available = true;
    error.clear();
    check(availableDevices().isEmpty() && enumerate(error).empty() && error.isEmpty(),
          "an empty registry is a valid result");

    const auto panel = edid(3);
    auto invalid = panel;
    invalid.back() ^= 1;
    services = {{10, QStringLiteral("port-one"), false}, {20, QStringLiteral("port-two"), true},
                {30, QStringLiteral("cannot-open"), false}, {40, QStringLiteral("bad-edid"), false}};
    displays = {QStringLiteral("900"), QStringLiteral("800")};
    check(availableDevices() == QStringList{"10", "20", "30", "40", "display:800", "display:900"},
          "reconnect must see both registry and CoreGraphics changes without opening a monitor");
    expectEdid(10, panel);
    expectEdid(20, panel);
    expectEdid(40, invalid);
    auto devices = enumerate(error);
    check(devices.size() == 2 && error.isEmpty() && transfers.empty(), "filter unusable displays");
    check(devices[0].name == "Test Panel" && devices[1].name == "Test Panel"
          && devices[0].id != devices[1].id, "decode EDID name and distinguish identical displays");
    const auto firstId = devices[0].id;
    const auto secondId = devices[1].id;
    const auto original = std::move(devices);
    services = {{21, QStringLiteral("port-two"), true}, {11, QStringLiteral("port-one"), false}};
    expectEdid(21, panel);
    expectEdid(11, panel);
    devices = enumerate(error);
    check(devices.size() == 2 && devices[0].id == firstId && devices[1].id == secondId,
          "device order and fresh registry IDs must preserve settings identity");

    // Locate the original DP device by checking which enumerated ID moved to the new single service.
    services = {{11, QStringLiteral("port-one"), false}};
    expectEdid(11, panel);
    const auto displayPort = enumerate(error);
    check(displayPort.size() == 1, "find the first port by its stable identity");
    const bool dpFirst = original[0].id == displayPort[0].id;
    const auto &dp = original[dpFirst ? 0 : 1];
    const auto &hdmi = original[dpFirst ? 1 : 0];
    constexpr Codes codes{0x10, 0x12, 0x62, 0x60, 0xd6};
    expectQuery(0x10, 0xac, Status::Failed);
    expectQuery(0x10, 0xac);
    expectReply(0x10, 0xffff, 0, 0, true);
    expectQuery(0x10, 0xac);
    expectReply(0x10, 0x1234, 0x0102);
    expectQuery(0x12, 0xae);
    expectReply(0x12, 100, 25);
    expectQuery(0x62, 0xde);
    expectReply(0x62, 100, 9);
    expectQuery(0x60, 0xdc);
    expectReply(0x60, 0, 17);
    expectQuery(0xd6, 0x6a);
    expectReply(0xd6, 0, 4);
    const auto values = read(dp, codes);
    checkValue(values, 0, 0x0102, 0x1234);
    checkValue(values, 1, 25, 100);
    checkValue(values, 2, 9, 100);
    checkValue(values, 3, 17, 0);
    checkValue(values, 4, 4, 0);

    expectQuery(0x10, 0xac);
    expectReply(0x10, 100, 21);
    expectQuery(0x12, 0xae);
    expectReply(0x12, 0, 0, 1);
    for (int attempt = 0; attempt < 4; ++attempt) {
        expectQuery(0x62, 0xde);
        expectReply(0x60, 100, 66);
    }
    expectQuery(0x60, 0xdc);
    expectReply(0x60, 0, 0, 0, false, Status::Disconnected);
    const auto hasValue = [](const auto &value) { return value.has_value(); };
    check(std::ranges::none_of(read(dp, codes), hasValue),
          "abort and discard stale readings on disconnect");
    check(transfers.empty(), "unsupported codes must not be retried; invalid replies are bounded");
    transfers.push_back({20, Direction::Write, 0xb7, 0x50, {0x82, 0x01, 0xf4, 0x49}, Status::Disconnected});
    check(std::ranges::none_of(read(hdmi, {0xf4, 0x12, 0x62, 0x60, 0xd6}), hasValue),
          "use the bridge and alternate addresses when querying custom VCP codes");

    expectEdid(10, panel);
    transfers.push_back({10, Direction::Write, 0x37, 0x51, {0x84, 0x03, 0x10, 0x12, 0x34, 0x8e}, Status::Ok});
    transfers.push_back({10, Direction::Write, 0x37, 0x51, {0x84, 0x03, 0x12, 0, 40, 0x82}, Status::Ok});
    transfers.push_back({10, Direction::Write, 0x37, 0x51, {0x84, 0x03, 0x60, 0, 17, 0xc9}, Status::Ok});
    transfers.push_back({10, Direction::Write, 0x37, 0x51, {0x84, 0x03, 0x62, 0, 15, 0xd5}, Status::Ok});
    transfers.push_back({10, Direction::Write, 0x37, 0x51, {0x84, 0x03, 0xd6, 0, 4, 0x6a}, Status::Ok});
    const auto written = write(dp, {{0x10, 0x1234}, {0x12, 40}, {0x60, 17}, {0x62, 15}, {0xd6, 4}});
    check(!written.disconnected && written.error.isEmpty(), "write all five controls, including a 16-bit value");
    expectEdid(20, panel);
    transfers.push_back({20, Direction::Write, 0xb7, 0x51, {0x84, 0x03, 0x12, 0, 40, 0x82}, Status::Failed});
    transfers.push_back({20, Direction::Write, 0xb7, 0x50, {0x84, 0x03, 0xf4, 0, 17, 0x5c}, Status::Ok});
    const auto failed = write(hdmi, {{0x12, 40}, {0xf4, 17}});
    check(!failed.disconnected && failed.error.contains("0x12"), "ordinary failure keeps independent writes running");
    expectEdid(20, panel);
    transfers.push_back({20, Direction::Write, 0xb7, 0x51, {0x84, 0x03, 0xd6, 0, 4, 0x6a}, Status::Disconnected});
    check(write(hdmi, {{0xd6, 4}, {0xf4, 17}}).disconnected, "stop writing after loss of the display");
    expectEdid(10, panel, Status::Disconnected);
    check(write(dp, {{0x10, 5}}).disconnected, "disconnect while verifying identity");
    expectEdid(10, edid(4));
    check(write(dp, {{0x10, 5}}).disconnected, "block writes to a swapped display");
    expectEdid(10, invalid);
    const auto unknown = write(dp, {{0x10, 5}});
    check(!unknown.disconnected && !unknown.error.isEmpty(), "block writes when identity cannot be verified");
    check(transfers.empty(), "consume every expected I2C operation");
}
