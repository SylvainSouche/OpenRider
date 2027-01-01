// Reading FIT files, built here byte by byte.

#include <atf-c++.hpp>

#include <openrider/sdk/fit.h>

#include <cmath>
#include <cstdint>
#include <string>

namespace {

using openrider::sdk::DecodeFit;

std::string Le(uint64_t value, int size)
{
    std::string out;
    for (int i = 0; i < size; ++i)
        out += static_cast<char>(value >> (8 * i) & 0xff);
    return out;
}

std::string Be(uint64_t value, int size)
{
    const std::string le = Le(value, size);
    return std::string(le.rbegin(), le.rend());
}

// `messages` as a whole file.
std::string File(const std::string &messages)
{
    return std::string("\x0e\x10", 2) + Le(2132, 2) + Le(messages.size(), 4) + ".FIT" + Le(0, 2) + messages + Le(0, 2);
}

// Local message 0: record with time, lat, lon, altitude, distance, speed, hr, temperature.
const std::string kRecord = std::string("\x40\x00\x00", 3) + Le(20, 2) + "\x08" +
                            std::string("\xfd\x04\x86\x00\x04\x85\x01\x04\x85\x02\x02\x84\x05\x04\x86\x06\x02\x84"
                                        "\x03\x01\x02\x0d\x01\x01", 24);

std::string Record(uint32_t time, uint32_t lat, uint16_t altitude, int hr, int temperature)
{
    return std::string(1, '\0') + Le(time, 4) + Le(lat, 4) + Le(0xE0000000u, 4) + Le(altitude, 2) + Le(12345, 4) +
           Le(2500, 2) + Le(static_cast<uint64_t>(hr), 1) + Le(static_cast<uint64_t>(temperature), 1);
}

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(records_converted);
ATF_TEST_CASE_BODY(records_converted)
{
    const auto fit = DecodeFit(File(kRecord + Record(1000, 0x20000000u, 3000, 140, 0xfb) +
                                    Record(1003, 0x7fffffffu, 0xffff, 0xff, 0x7f)));
    ATF_REQUIRE_EQ(fit.error, "");
    ATF_REQUIRE_EQ(fit.value.points.size(), 2u);
    const or_point &p = fit.value.points[0], &absent = fit.value.points[1];
    ATF_REQUIRE_EQ(p.t_s, 0.0);
    ATF_REQUIRE_EQ(p.lat, 45.0);
    ATF_REQUIRE_EQ(p.lon, -45.0);
    ATF_REQUIRE_EQ(p.alt_m, 100.0);
    ATF_REQUIRE(std::fabs(p.dist_m - 123.45) < 1e-9);
    ATF_REQUIRE_EQ(p.speed_ms, 2.5);
    ATF_REQUIRE_EQ(p.hr, 140.0);
    ATF_REQUIRE_EQ(p.temp_c, -5.0);
    ATF_REQUIRE(std::isnan(p.cadence));
    ATF_REQUIRE_EQ(absent.t_s, 3.0);
    ATF_REQUIRE(std::isnan(absent.lat) && std::isnan(absent.alt_m) && std::isnan(absent.hr) && std::isnan(absent.temp_c));
}

// Big-endian, developer fields skipped, the finer "enhanced" altitude, and
// times given as offsets from the last whole one.
ATF_TEST_CASE_WITHOUT_HEAD(other_layouts);
ATF_TEST_CASE_BODY(other_layouts)
{
    const std::string timed = std::string("\x61\x00\x01", 3) + Be(20, 2) + "\x03" +
                              std::string("\xfd\x04\x86\x02\x02\x84\x4e\x04\x86", 9) + std::string("\x01\x07\x03\x00", 4);
    const std::string untimed = std::string("\x42\x00\x00", 3) + Le(20, 2) + std::string("\x01\x03\x01\x02", 4);
    const auto fit = DecodeFit(File(timed + "\x01" + Be(1000, 4) + Be(3000, 2) + Be(3005, 4) + "abc" + untimed +
                                    std::string("\xCA\x64", 2) +    // 1000 % 32 = 8; offset 10: 1002
                                    std::string("\xC1\x65", 2)));   // offset 1: 32 s round, 1025
    ATF_REQUIRE_EQ(fit.value.points.size(), 3u);
    ATF_REQUIRE_EQ(fit.value.points[0].alt_m, 101.0);
    ATF_REQUIRE_EQ(fit.value.points[1].t_s, 2.0);
    ATF_REQUIRE_EQ(fit.value.points[1].hr, 100.0);
    ATF_REQUIRE_EQ(fit.value.points[2].t_s, 25.0);
}

ATF_TEST_CASE_WITHOUT_HEAD(sport_of_the_first_session);
ATF_TEST_CASE_BODY(sport_of_the_first_session)
{
    const std::string session = std::string("\x40\x00\x00", 3) + Le(18, 2) + std::string("\x03\x05\x01\x00\x06\x01\x00\x39\x01\x01", 10);
    const std::string file = File(session + std::string("\x00\x01\x03\xf9", 4));
    ATF_REQUIRE_EQ(DecodeFit(file).value.avg_temp_c, -7.0);
    ATF_REQUIRE_EQ(DecodeFit(file).value.sport, "running");
    ATF_REQUIRE_EQ(DecodeFit(file).value.sub_sport, "trail");
    // Chained with another file: both are read.
    const auto both = DecodeFit(file + File(session + std::string("\x00\x02\x08\x7f", 4) + kRecord + Record(5, 0, 0, 1, 1)));
    ATF_REQUIRE_EQ(both.value.sport, "running");
    ATF_REQUIRE_EQ(both.value.points.size(), 1u);
}

// Whatever the bytes, no crash; a file cut short gives its beginning.
ATF_TEST_CASE_WITHOUT_HEAD(damaged_files);
ATF_TEST_CASE_BODY(damaged_files)
{
    ATF_REQUIRE(!DecodeFit("").Ok());
    ATF_REQUIRE(!DecodeFit("<?xml version=\"1.0\"?><gpx/>").Ok());
    const std::string file = File(kRecord + Record(1000, 1, 1, 1, 1) + Record(1001, 1, 1, 1, 1));
    for (size_t length = 0; length < file.size(); ++length)
        ATF_REQUIRE(DecodeFit(file.substr(0, length)).value.points.size() <= 2);
    ATF_REQUIRE_EQ(DecodeFit(file.substr(0, file.size() - 6)).value.points.size(), 1u);
    uint32_t random = 1;
    for (int round = 0; round < 20000; ++round) {
        std::string damaged = file;
        for (int i = 0; i < 3; ++i) {
            random = random * 1664525u + 1013904223u;
            damaged[(random >> 8) % damaged.size()] = static_cast<char>(random >> 24);
        }
        DecodeFit(damaged);
    }
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, records_converted);
    ATF_ADD_TEST_CASE(tcs, other_layouts);
    ATF_ADD_TEST_CASE(tcs, sport_of_the_first_session);
    ATF_ADD_TEST_CASE(tcs, damaged_files);
}
