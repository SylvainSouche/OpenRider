#include <openrider/sdk/fit.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace openrider::sdk {

namespace {

// Messages and fields used, by their numbers in the FIT profile.
constexpr int kSessionMessage = 18, kRecordMessage = 20;
constexpr int kTimestampField = 253;
constexpr int kSessionSport = 5, kSessionSubSport = 6, kSessionAvgTemperature = 57;

// One field of a message: where it is and what it holds.
struct Field {
    int number = 0;      // in its message
    size_t size = 0;     // bytes
    uint8_t type = 0;    // FIT base type
};

// The layout of the messages of one local type, until redefined.
struct Definition {
    bool known = false;
    bool big_endian = false;
    int message = 0;             // its number in the profile
    std::vector<Field> fields;
    size_t extra = 0;            // bytes of developer fields, after the others
};

// `size` bytes at `data` as an unsigned integer.
uint64_t Unsigned(const uint8_t *data, size_t size, bool big_endian)
{
    uint64_t value = 0;
    for (size_t i = 0; i < size; ++i)
        value = value << 8 | data[big_endian ? i : size - 1 - i];
    return value;
}

// The number a field holds (the first, for an array); NaN if it is absent,
// which FIT writes as the largest value of its type, or not an integer.
double Value(const uint8_t *data, const Field &field, bool big_endian)
{
    size_t size = 0;
    bool is_signed = false, zero_invalid = false;
    switch (field.type & 0x1f) {
    case 0x00: case 0x02: case 0x0d: size = 1; break;            // enum, uint8, byte
    case 0x01: size = 1; is_signed = true; break;                // sint8
    case 0x0a: size = 1; zero_invalid = true; break;             // uint8z
    case 0x03: size = 2; is_signed = true; break;                // sint16
    case 0x04: size = 2; break;                                  // uint16
    case 0x0b: size = 2; zero_invalid = true; break;             // uint16z
    case 0x05: size = 4; is_signed = true; break;                // sint32
    case 0x06: size = 4; break;                                  // uint32
    case 0x0c: size = 4; zero_invalid = true; break;             // uint32z
    default: return NAN;                                         // text, floats, 64 bits: none used
    }
    if (field.size < size)
        return NAN;
    const uint64_t raw = Unsigned(data, size, big_endian);
    const uint64_t top = uint64_t{1} << (8 * size - 1);
    if (is_signed)
        return raw == top - 1 ? NAN : static_cast<double>(raw) - (raw & top ? 2.0 * static_cast<double>(top) : 0.0);
    return raw == (zero_invalid ? 0 : 2 * top - 1) ? NAN : static_cast<double>(raw);
}

// A field of a "record" message: its number, and how to convert it.
struct Channel {
    int field;
    double or_point::*value;
    double multiplier, divisor, offset;
};

constexpr double kHalfTurn = 2147483648.0;  // in semicircles, the unit of angles

// The later ones win: the "enhanced" ones are the same measure, finer.
constexpr Channel kChannels[] = {{0, &or_point::lat, 180.0, kHalfTurn, 0.0}, {1, &or_point::lon, 180.0, kHalfTurn, 0.0},
                                 {2, &or_point::alt_m, 1.0, 5.0, -500.0},    {78, &or_point::alt_m, 1.0, 5.0, -500.0},
                                 {3, &or_point::hr, 1.0, 1.0, 0.0},          {4, &or_point::cadence, 1.0, 1.0, 0.0},
                                 {5, &or_point::dist_m, 1.0, 100.0, 0.0},    {6, &or_point::speed_ms, 1.0, 1000.0, 0.0},
                                 {73, &or_point::speed_ms, 1.0, 1000.0, 0.0}, {13, &or_point::temp_c, 1.0, 1.0, 0.0}};

// Decodes the messages of one file, one at a time.
class Decoder {
public:
    explicit Decoder(FitActivity &activity) : activity_(activity) {}

    // Reads the messages at data[0, size), up to a damaged one.
    void Read(const uint8_t *data, size_t size)
    {
        size_t at = 0;
        while (at < size) {
            const uint8_t header = data[at++];
            size_t used = 0;
            if (header & 0x80) {  // data, its time as an offset from the last one
                const int offset = header & 0x1f;
                time_ += static_cast<uint32_t>((offset - static_cast<int>(time_ & 0x1f)) & 0x1f);
                used = Data(definitions_[header >> 5 & 3], data + at, size - at);
            } else if (header & 0x40) {
                used = Define(definitions_[header & 0x0f], data + at, size - at, (header & 0x20) != 0);
            } else {
                used = Data(definitions_[header & 0x0f], data + at, size - at);
            }
            if (used == 0)
                return;
            at += used;
        }
    }

private:
    // Reads a definition message; returns its length, 0 if it is cut short.
    size_t Define(Definition &definition, const uint8_t *data, size_t size, bool developer)
    {
        if (size < 5)
            return 0;
        Definition read;
        read.big_endian = data[1] != 0;
        read.message = static_cast<int>(Unsigned(data + 2, 2, read.big_endian));
        size_t at = 5 + size_t{3} * data[4];
        if (size < at)
            return 0;
        for (size_t f = 5; f < at; f += 3)
            read.fields.push_back({data[f], data[f + 1], data[f + 2]});
        if (developer) {
            if (size < at + 1 || size < at + 1 + size_t{3} * data[at])
                return 0;
            const size_t end = at + 1 + size_t{3} * data[at];
            for (size_t f = at + 1; f < end; f += 3)
                read.extra += data[f + 1];
            at = end;
        }
        read.known = true;
        definition = std::move(read);
        return at;
    }

    // Reads a data message; returns its length, 0 if it is cut short or has
    // no definition.
    size_t Data(const Definition &definition, const uint8_t *data, size_t size)
    {
        size_t length = definition.extra;
        for (const Field &field : definition.fields)
            length += field.size;
        if (!definition.known || length == 0 || size < length)
            return 0;
        or_point point = {NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN};
        size_t at = 0;
        for (const Field &field : definition.fields) {
            const double value = Value(data + at, field, definition.big_endian);
            at += field.size;
            if (std::isnan(value))
                continue;
            if (field.number == kTimestampField)
                time_ = static_cast<uint32_t>(static_cast<int64_t>(value));
            else if (definition.message == kSessionMessage)
                Session(field.number, static_cast<int>(value));
            else if (definition.message == kRecordMessage)
                for (const Channel &channel : kChannels)
                    if (channel.field == field.number)
                        point.*channel.value = value * channel.multiplier / channel.divisor + channel.offset;
        }
        if (definition.message == kRecordMessage) {
            point.t_s = time_;
            activity_.points.push_back(point);
        }
        return length;
    }

    void Session(int field, int value)
    {
        if (field == kSessionSport && activity_.sport.empty())
            activity_.sport = FitSportName(value);
        else if (field == kSessionSubSport && activity_.sub_sport.empty())
            activity_.sub_sport = FitSubSportName(value);
        else if (field == kSessionAvgTemperature && std::isnan(activity_.avg_temp_c))
            activity_.avg_temp_c = value;
    }

    FitActivity &activity_;
    Definition definitions_[16];
    uint32_t time_ = 0;  // of the last message having one, s since 1989-12-31
};

} // namespace

Result<FitActivity> DecodeFit(const std::string &bytes)
{
    FitActivity activity;
    activity.avg_temp_c = NAN;
    const uint8_t *data = reinterpret_cast<const uint8_t *>(bytes.data());
    size_t at = 0;
    bool found = false;
    while (bytes.size() - at >= 12 && std::memcmp(data + at + 8, ".FIT", 4) == 0) {
        const size_t header = data[at];
        const uint64_t length = Unsigned(data + at + 4, 4, false);
        if (header < 12 || header > bytes.size() - at)
            break;
        found = true;
        at += header;
        const size_t held = static_cast<size_t>(std::min<uint64_t>(length, bytes.size() - at));
        Decoder(activity).Read(data + at, held);
        at = std::min(at + held + 2, bytes.size());  // and its checksum
    }
    if (!found)
        return Result<FitActivity>::Failure("not a FIT file");
    std::stable_sort(activity.points.begin(), activity.points.end(),
                     [](const or_point &a, const or_point &b) { return a.t_s < b.t_s; });
    if (!activity.points.empty()) {
        const double start = activity.points.front().t_s;
        for (or_point &point : activity.points)
            point.t_s -= start;
    }
    return Result<FitActivity>::Success(std::move(activity));
}

std::string FitSportName(int sport)
{
    static const char *const names[] = {
        "generic",       "running",          "cycling",      "transition",
        "fitness_equipment", "swimming",     "basketball",   "soccer",
        "tennis",        "american_football", "training",    "walking",
        "cross_country_skiing", "alpine_skiing", "snowboarding", "rowing",
        "mountaineering", "hiking",          "multisport",   "paddling",
        "flying",        "e_biking",         "motorcycling", "boating",
        "driving",       "golf",             "hang_gliding", "horseback_riding",
        "hunting",       "fishing",          "inline_skating", "rock_climbing",
        "sailing",       "ice_skating",      "sky_diving",   "snowshoeing",
        "snowmobiling",  "stand_up_paddleboarding", "surfing", "wakeboarding",
        "water_skiing",  "kayaking",         "rafting",      "windsurfing",
        "kitesurfing",   "tactical",         "jumpmaster",   "boxing",
        "floor_climbing"};
    return sport >= 0 && sport < static_cast<int>(std::size(names)) ? names[sport] : "";
}

std::string FitSubSportName(int sub_sport)
{
    static const char *const names[] = {
        "generic",          "treadmill",        "street",          "trail",
        "track",            "spin",             "indoor_cycling",  "road",
        "mountain",         "downhill",         "recumbent",       "cyclocross",
        "hand_cycling",     "track_cycling",    "indoor_rowing",   "elliptical",
        "stair_climbing",   "lap_swimming",     "open_water",      "flexibility_training",
        "strength_training", "warm_up",         "match",           "exercise",
        "challenge",        "indoor_skiing",    "cardio_training", "indoor_walking",
        "e_bike_fitness",   "bmx",              "casual_walking",  "speed_walking",
        "bike_to_run_transition", "run_to_bike_transition", "swim_to_bike_transition", "atv",
        "motocross",        "backcountry",      "resort",          "rc_drone",
        "wingsuit",         "whitewater",       "skate_skiing",    "yoga",
        "pilates",          "indoor_running",   "gravel_cycling",  "e_bike_mountain",
        "commuting",        "mixed_surface",    "navigate",        "track_me",
        "map"};
    return sub_sport >= 0 && sub_sport < static_cast<int>(std::size(names)) ? names[sub_sport] : "";
}

} // namespace openrider::sdk
