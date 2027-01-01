#include "garmin/archive.h"

#include <stb_image.h>

#include <algorithm>
#include <cctype>
#include <cstdint>

namespace garmin {

namespace {

using Extracted = openrider::sdk::Result<std::string>;

// The largest file extracted, whatever the archive claims.
constexpr uint32_t kLargestFile = uint32_t{128} << 20;

// Lengths of ZIP's fixed parts.
constexpr size_t kEndLength = 22, kEntryLength = 46, kLocalLength = 30;

// The `size`-byte little-endian number at `at`, which must be inside.
uint32_t Number(const std::string &bytes, size_t at, size_t size)
{
    uint32_t value = 0;
    for (size_t i = size; i-- > 0;)
        value = value << 8 | static_cast<unsigned char>(bytes[at + i]);
    return value;
}

// ZIP's checksum of `bytes`.
uint32_t Crc32(const std::string &bytes)
{
    uint32_t crc = 0xffffffffu;
    for (const char c : bytes) {
        crc ^= static_cast<unsigned char>(c);
        for (int bit = 0; bit < 8; ++bit)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0u);
    }
    return ~crc;
}

bool IsFit(const std::string &bytes) { return bytes.size() >= 12 && bytes.compare(8, 4, ".FIT") == 0; }

// Extracts the file whose entry in the archive's directory is at `entry`.
Extracted Extract(const std::string &zip, size_t entry)
{
    const Extracted damaged = Extracted::Failure("damaged archive");
    const uint32_t method = Number(zip, entry + 10, 2), crc = Number(zip, entry + 16, 4);
    const uint32_t packed = Number(zip, entry + 20, 4), size = Number(zip, entry + 24, 4);
    const size_t local = Number(zip, entry + 42, 4);
    if (size > kLargestFile || local > zip.size() || zip.size() - local < kLocalLength ||
        Number(zip, local, 4) != 0x04034b50u)
        return damaged;
    const size_t start = local + kLocalLength + Number(zip, local + 26, 2) + Number(zip, local + 28, 2);
    if (start > zip.size() || packed > zip.size() - start)
        return damaged;
    std::string file;
    if (method == 0) {
        file = zip.substr(start, packed);
    } else if (method == 8) {
        file.resize(size);
        if (stbi_zlib_decode_noheader_buffer(file.data(), static_cast<int>(size), zip.data() + start,
                                             static_cast<int>(packed)) != static_cast<int>(size))
            return damaged;
    } else {
        return Extracted::Failure("archive packed in an unknown way");
    }
    return file.size() == size && Crc32(file) == crc ? Extracted::Success(std::move(file)) : damaged;
}

} // namespace

Extracted FitFileOf(const std::string &bytes)
{
    if (IsFit(bytes))
        return Extracted::Success(bytes);
    const size_t end = bytes.rfind("PK\x05\x06");
    if (end == std::string::npos || bytes.size() - end < kEndLength || bytes.size() > size_t{1} << 30)
        return Extracted::Failure("not an archive");
    size_t at = Number(bytes, end + 16, 4);
    for (uint32_t left = Number(bytes, end + 10, 2); left > 0; --left) {
        if (at > bytes.size() || bytes.size() - at < kEntryLength || Number(bytes, at, 4) != 0x02014b50u)
            return Extracted::Failure("damaged archive");
        std::string name = bytes.substr(at + kEntryLength, Number(bytes, at + 28, 2));
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".fit") == 0) {
            Extracted file = Extract(bytes, at);
            if (!file.Ok() || IsFit(file.value))
                return file;
        }
        at += kEntryLength + Number(bytes, at + 28, 2) + Number(bytes, at + 30, 2) + Number(bytes, at + 32, 2);
    }
    return Extracted::Success("");
}

} // namespace garmin
