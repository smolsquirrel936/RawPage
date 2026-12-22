#include "core/export/OpcPackage.h"

#include <QByteArray>

#include <algorithm>
#include <array>
#include <limits>

namespace rawpage::core {
namespace {

void put16(std::string& out, std::uint32_t value)
{
    out += static_cast<char>(value & 0xFFU);
    out += static_cast<char>((value >> 8) & 0xFFU);
}

void put32(std::string& out, std::uint32_t value)
{
    put16(out, value & 0xFFFFU);
    put16(out, value >> 16);
}

constexpr std::uint32_t kDosTime = 0;                          // 00:00:00
constexpr std::uint32_t kDosDate = (0U << 9) | (1U << 5) | 1U;  // 1980-01-01: years from 1980, month, day
constexpr std::uint32_t kUtf8Names = 1U << 11;                  // general purpose bit 11: the name is UTF-8

std::string rawDeflate(const std::string& bytes)
{
    const QByteArray zlib = qCompress(QByteArray::fromRawData(bytes.data(), static_cast<qsizetype>(bytes.size())), 9);
    // Four bytes of length, two of zlib header, the deflate stream, four of Adler-32.
    if (zlib.size() < 10) return {};
    return std::string(zlib.constData() + 6, static_cast<std::size_t>(zlib.size() - 10));
}

} // namespace

void OpcPackage::add(const QString& name, std::string bytes, Compression compression)
{
    for (Part& part : parts_)
        if (part.name == name) {
            part.bytes = std::move(bytes);
            part.compression = compression;
            return;
        }
    parts_.push_back(Part{name, std::move(bytes), compression});
}

const std::string* OpcPackage::part(const QString& name) const noexcept
{
    for (const Part& each : parts_)
        if (each.name == name) return &each.bytes;
    return nullptr;
}

std::uint32_t OpcPackage::crc32(const std::string& bytes) noexcept
{
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1U) != 0U ? 0xEDB88320U ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }();
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const char byte : bytes) crc = table[(crc ^ static_cast<unsigned char>(byte)) & 0xFFU] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFU;
}

Result<std::string> OpcPackage::bytes() const
{
    constexpr std::size_t kLimit = std::numeric_limits<std::uint32_t>::max();
    const auto tooLarge = [] { return Error{ErrorCode::Unsupported, QLatin1String("error.export.packageTooLarge"), QString()}; };
    if (parts_.size() >= 0xFFFFU) return tooLarge();

    std::vector<const Part*> sorted;
    sorted.reserve(parts_.size());
    for (const Part& part : parts_) sorted.push_back(&part);
    std::sort(sorted.begin(), sorted.end(), [](const Part* a, const Part* b) { return a->name.toUtf8() < b->name.toUtf8(); });

    std::string out;
    std::string directory;
    for (const Part* part : sorted) {
        const QByteArray name = part->name.toUtf8();
        std::string data = part->compression == Compression::Deflate ? rawDeflate(part->bytes) : part->bytes;
        // A part deflate would not shrink is stored: the ZIP is still a ZIP, and smaller.
        const bool deflated = part->compression == Compression::Deflate && !data.empty() && data.size() < part->bytes.size();
        if (!deflated) data = part->bytes;
        if (part->bytes.size() >= kLimit || data.size() >= kLimit || out.size() >= kLimit - data.size() - 30U - static_cast<std::size_t>(name.size()))
            return tooLarge();
        const std::uint32_t crc = crc32(part->bytes);
        const auto offset = static_cast<std::uint32_t>(out.size());
        const std::uint32_t method = deflated ? 8U : 0U;
        const std::uint32_t version = deflated ? 20U : 10U;

        put32(out, 0x04034B50U);
        put16(out, version);
        put16(out, kUtf8Names);
        put16(out, method);
        put16(out, kDosTime);
        put16(out, kDosDate);
        put32(out, crc);
        put32(out, static_cast<std::uint32_t>(data.size()));
        put32(out, static_cast<std::uint32_t>(part->bytes.size()));
        put16(out, static_cast<std::uint32_t>(name.size()));
        put16(out, 0);
        out.append(name.constData(), static_cast<std::size_t>(name.size()));
        out += data;

        put32(directory, 0x02014B50U);
        put16(directory, version);   // made by: MS-DOS, the version needed
        put16(directory, version);
        put16(directory, kUtf8Names);
        put16(directory, method);
        put16(directory, kDosTime);
        put16(directory, kDosDate);
        put32(directory, crc);
        put32(directory, static_cast<std::uint32_t>(data.size()));
        put32(directory, static_cast<std::uint32_t>(part->bytes.size()));
        put16(directory, static_cast<std::uint32_t>(name.size()));
        put16(directory, 0);         // extra
        put16(directory, 0);         // comment
        put16(directory, 0);         // disk
        put16(directory, 0);         // internal attributes
        put32(directory, 0);         // external attributes
        put32(directory, offset);
        directory.append(name.constData(), static_cast<std::size_t>(name.size()));
    }
    if (out.size() + directory.size() >= kLimit) return tooLarge();
    const auto directoryAt = static_cast<std::uint32_t>(out.size());
    out += directory;
    put32(out, 0x06054B50U);
    put16(out, 0);
    put16(out, 0);
    put16(out, static_cast<std::uint32_t>(sorted.size()));
    put16(out, static_cast<std::uint32_t>(sorted.size()));
    put32(out, static_cast<std::uint32_t>(directory.size()));
    put32(out, directoryAt);
    put16(out, 0);
    return out;
}

} // namespace rawpage::core
