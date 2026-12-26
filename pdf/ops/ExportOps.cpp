#include "pdf/ops/ExportOps.h"

#include "core/Log.h"
#include "core/doc/Attachments.h"
#include "pdf/cos/CosObject.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/DctFilter.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/cos/filters/JpxFilter.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/ImageWriter.h"
#include "pdf/ops/OptimizeOps.h"
#include "pdf/ops/PageOps.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace rawpage::pdf::ops {
namespace {

using cos::CosObject;
using Samples = ImageWriter::Samples;

// What a colour space is to an export: a family we write, or one only the engine converts.
struct Space {
    enum class Family { Grey, Rgb, Cmyk, Indexed, Other };
    Family family = Family::Other;
    int components = 0;          // of a sample as stored: an Indexed space's is 1
    std::string name;            // what it was, for the report
    Family base = Family::Other; // an Indexed space's base
    int baseComponents = 0;
    long long hival = 0;
    std::string palette;
};

std::vector<std::string> filterNames(const CosObject& dict)
{
    std::vector<std::string> out;
    const CosObject& filter = dict.get("Filter");
    if (filter.isName()) out.push_back(filter.text());
    else if (filter.isArray())
        for (const CosObject& item : filter.items())
            if (item.isName()) out.push_back(item.text());
    return out;
}

bool isFilter(const std::string& name, const char* full, const char* abbreviation)
{
    return name == full || (abbreviation != nullptr && name == abbreviation);
}

// A `/Decode` that is not the default for `components` components.
bool decodesOtherwise(const CosObject& dict, int components)
{
    const CosObject* decode = dict.find("Decode");
    if (decode == nullptr || !decode->isArray()) return false;
    const auto& items = decode->items();
    for (std::size_t i = 0; i < items.size() && i < static_cast<std::size_t>(components) * 2; ++i)
        if (std::abs(items[i].numberValue(static_cast<double>(i % 2)) - static_cast<double>(i % 2)) > 1e-9) return true;
    return false;
}

class Exporter {
public:
    Exporter(cos::XrefTable& table, const core::EmbeddedImagesRequest& request, const core::EngineImageDecoder& engine,
             const core::EmbeddedImagesProgress& progress)
        : table_(table), request_(request), engine_(engine), progress_(progress)
    {
    }

    core::Result<core::EmbeddedImagesReport> run()
    {
        const core::Result<PageWalk> pages = PageOps::walk(table_);
        if (!pages) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.unreadable"), QString(pages.error().messageKey)};
        if (!QFileInfo(request_.folder).isDir())
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), request_.folder};

        // The images in the order they are first drawn, page by page.
        ContentWalker walker(table_);
        struct Found {
            UseKey key;
            int page = 0;
            int order = 0;
        };
        std::vector<Found> found;
        std::set<UseKey> seen;
        int index = 0;
        for (const PageEntry& page : pages.value().pages) {
            walker.page(page.number, index);
            int order = 0;
            for (const auto& [key, use] : walker.use().images) {
                if (!seen.insert(key).second) continue;
                found.push_back(Found{key, index, ++order});
            }
            ++index;
        }
        const ContentUse& use = walker.use();
        report_.complete = use.complete();
        const int width = static_cast<int>(QString::number(std::max<std::size_t>(1, pages.value().pages.size())).size());

        // Every decision and every name before any file (the header's last paragraph).
        std::vector<Plan> plans;
        plans.reserve(found.size());
        for (const Found& one : found) {
            Plan plan = decide(one.key, use.images.at(one.key));
            plan.image.page = one.page;
            plan.image.order = one.order;
            if (plan.image.how != core::EmbeddedImageHow::Left) {
                plan.image.file = core::safeFileName(QStringLiteral("%1-p%2-%3%4")
                                                         .arg(request_.stem)
                                                         .arg(one.page + 1, width, 10, QLatin1Char('0'))
                                                         .arg(one.order)
                                                         .arg(plan.suffix));
                if (!request_.overwrite && QFileInfo::exists(path(plan.image.file)))
                    return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), plan.image.file};
            }
            plans.push_back(std::move(plan));
        }

        const int total = static_cast<int>(plans.size());
        for (int done = 0; done < total; ++done) {
            if (progress_ && !progress_(done, total)) {
                report_.cancelled = true;
                return report_;
            }
            Plan& plan = plans[static_cast<std::size_t>(done)];
            if (core::Status written = write(plan, use.images.at(found[static_cast<std::size_t>(done)].key)); !written) {
                core::Error error = written.error();
                error.context = QStringLiteral("%1 (%2)").arg(error.context).arg(report_.written());
                return error;
            }
            report_.images.push_back(plan.image);
        }
        if (progress_) (void)progress_(total, total);
        return report_;
    }

    // Stage 8 T14 (D8-26): each placement on pages `wanted` a picture -- the header's `flowPictures`.
    core::Result<core::FlowPictures> pictures(const std::vector<int>& wanted)
    {
        const core::Result<PageWalk> pages = PageOps::walk(table_);
        if (!pages) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.unreadable"), QString(pages.error().messageKey)};
        ContentWalker walker(table_);
        const std::set<int> asked(wanted.begin(), wanted.end());
        int index = 0;
        for (const PageEntry& page : pages.value().pages) {
            if (asked.count(index) != 0U) walker.page(page.number, index);
            ++index;
        }
        core::FlowPictures out;
        for (const auto& [key, image] : walker.use().images) {
            std::vector<const ImagePlacement*> here;
            for (const ImagePlacement& placement : image.placements)
                if (asked.count(placement.page) != 0U) here.push_back(&placement);
            if (here.empty()) continue;
            if (image.drawn > static_cast<long long>(image.placements.size()))
                out.left += static_cast<int>(std::min<long long>(image.drawn - static_cast<long long>(image.placements.size()), 1 << 20));
            const std::optional<std::pair<std::string, QString>> file = pictureFile(key, image);
            if (!file) {
                out.left += static_cast<int>(here.size());
                continue;
            }
            for (const ImagePlacement* placement : here) {
                core::FlowPicture picture;
                picture.page = placement->page;
                picture.box = boxOf(*placement);
                picture.width = static_cast<int>(image.width);
                picture.height = static_cast<int>(image.height);
                picture.bytes = file->first;
                picture.mime = file->second;
                out.pictures.push_back(std::move(picture));
            }
        }
        // Page by page, and down each page as it reads.
        std::stable_sort(out.pictures.begin(), out.pictures.end(), [](const core::FlowPicture& a, const core::FlowPicture& b) {
            if (a.page != b.page) return a.page < b.page;
            if (std::abs(a.box.top() - b.box.top()) > 0.5) return a.box.top() > b.box.top();
            return a.box.left() < b.box.left();
        });
        return out;
    }

private:
    static core::PdfRect boxOf(const ImagePlacement& placement)
    {
        const auto& m = placement.matrix;
        const double xs[4] = {m[4], m[0] + m[4], m[2] + m[4], m[0] + m[2] + m[4]};
        const double ys[4] = {m[5], m[1] + m[5], m[3] + m[5], m[1] + m[3] + m[5]};
        const double left = *std::min_element(xs, xs + 4), right = *std::max_element(xs, xs + 4);
        const double bottom = *std::min_element(ys, ys + 4), top = *std::max_element(ys, ys + 4);
        return core::PdfRect{{left, bottom}, {right - left, top - bottom}};
    }

    // A file of one image: its JPEG as held, or a PNG of its samples -- nothing when it is left.
    std::optional<std::pair<std::string, QString>> pictureFile(const UseKey& key, const ImageUse& image)
    {
        const Plan plan = decide(key, image);
        if (plan.image.how == core::EmbeddedImageHow::Left) return std::nullopt;
        if (plan.image.how == core::EmbeddedImageHow::Copied && plan.suffix == QLatin1String(".jpg")) {
            std::string bytes = rawData(key, image);
            if (bytes.empty()) return std::nullopt;
            return std::make_pair(std::move(bytes), QStringLiteral("image/jpeg"));
        }
        std::optional<Samples> pixels;
        if (plan.image.how != core::EmbeddedImageHow::Engine) pixels = samples(key, image);
        if (!pixels && !image.isInline) pixels = fromEngine(key, plan.oneBit);
        if (!pixels) return std::nullopt;
        auto png = ImageWriter::pngBytes(*pixels);
        if (!png) return std::nullopt;
        return std::make_pair(std::move(png).value(), QStringLiteral("image/png"));
    }

    struct Plan {
        UseKey key;
        core::EmbeddedImage image;
        QString suffix;
        bool oneBit = false;      // what the engine's pixels become: one bit, or grey and RGB
    };

    QString path(const QString& name) const { return QDir(request_.folder).filePath(name); }

    std::optional<CosObject> fetch(long long number)
    {
        auto fetched = table_.fetch(number);
        if (!fetched) return std::nullopt;
        return std::move(fetched).value().object;
    }
    std::optional<CosObject> resolve(const CosObject& value, int depth = 0)
    {
        if (!value.isReference()) return value;
        if (depth > 8) return std::nullopt;
        std::optional<CosObject> next = fetch(value.reference().number);
        if (!next) return std::nullopt;
        return resolve(*next, depth + 1);
    }

    Space spaceOf(const CosObject& given, int depth = 0)
    {
        Space out;
        if (depth > 4) return out;
        const std::optional<CosObject> resolved = resolve(given);
        if (!resolved) return out;
        const CosObject& value = *resolved;
        const std::string family = value.isName() ? value.text()
                                   : value.isArray() && !value.items().empty() && value.items()[0].isName() ? value.items()[0].text()
                                                                                                         : std::string();
        out.name = family.empty() ? std::string("?") : family;
        if (family == "DeviceGray" || family == "G" || family == "CalGray") {
            out.family = Space::Family::Grey;
            out.components = 1;
        } else if (family == "DeviceRGB" || family == "RGB" || family == "CalRGB") {
            out.family = Space::Family::Rgb;
            out.components = 3;
        } else if (family == "DeviceCMYK" || family == "CMYK") {
            out.family = Space::Family::Cmyk;
            out.components = 4;
        } else if (family == "ICCBased" && value.isArray() && value.items().size() > 1) {
            const std::optional<CosObject> profile = resolve(value.items()[1]);
            const long long n = profile ? profile->get("N").integerValue(0) : 0;
            out.family = n == 1 ? Space::Family::Grey : n == 3 ? Space::Family::Rgb : n == 4 ? Space::Family::Cmyk : Space::Family::Other;
            out.components = out.family == Space::Family::Other ? 0 : static_cast<int>(n);
        } else if ((family == "Indexed" || family == "I") && value.isArray() && value.items().size() >= 4) {
            const Space base = spaceOf(value.items()[1], depth + 1);
            out.name = "Indexed/" + base.name;
            if (base.family != Space::Family::Grey && base.family != Space::Family::Rgb && base.family != Space::Family::Cmyk) return out;
            out.family = Space::Family::Indexed;
            out.components = 1;
            out.base = base.family;
            out.baseComponents = base.components;
            out.hival = std::clamp<long long>(value.items()[2].integerValue(0), 0, 255);
            const CosObject& lookup = value.items()[3];
            if (lookup.isString()) {
                out.palette = lookup.text();
            } else if (lookup.isReference()) {
                if (const std::optional<CosObject> stream = fetch(lookup.reference().number); stream && stream->isStream())
                    if (auto decoded = cos::decodeStream(*stream, table_.sourceOf(lookup.reference().number)))
                        out.palette.assign(decoded.value().begin(), decoded.value().end());
            }
        }
        return out;
    }

    std::string rawData(const UseKey& key, const ImageUse& image)
    {
        if (image.isInline) return image.inlineData;
        const std::optional<CosObject> stream = fetch(key.object);
        if (!stream || !stream->isStream()) return {};
        return std::string(stream->rawStreamData(table_.sourceOf(key.object)));
    }

    Plan decide(const UseKey& key, const ImageUse& image)
    {
        Plan plan;
        plan.key = key;
        plan.image.object = key.object;
        plan.image.isInline = image.isInline;
        plan.image.width = static_cast<int>(std::clamp<long long>(image.width, 0, 1 << 30));
        plan.image.height = static_cast<int>(std::clamp<long long>(image.height, 0, 1 << 30));
        const CosObject& dict = image.dictionary;
        const auto left = [&plan](const char* why) {
            plan.image.how = core::EmbeddedImageHow::Left;
            plan.image.why = QString::fromLatin1(why);
            return plan;
        };
        const auto byEngine = [&](bool oneBit) {
            if (image.isInline || !engine_) return left(image.isInline ? "inlineEngine" : "notDecoded");
            plan.image.how = core::EmbeddedImageHow::Engine;
            plan.oneBit = oneBit;
            plan.suffix = oneBit ? QStringLiteral(".tif") : QStringLiteral(".png");
            return plan;
        };
        if (image.width <= 0 || image.height <= 0) return left("notDecoded");
        if (image.width * image.height > ExportOps::kMaxPixels) return left("tooLarge");

        const std::vector<std::string> filters = filterNames(dict);
        const bool stencil = dict.get("ImageMask").booleanValue(false) || image.stencil;
        if (std::any_of(filters.begin(), filters.end(), [](const std::string& f) { return f == "JBIG2Decode"; })) return byEngine(true);
        const bool onlyDct = filters.size() == 1 && isFilter(filters[0], "DCTDecode", "DCT");
        const bool onlyJpx = filters.size() == 1 && filters[0] == "JPXDecode";
        const bool masked = dict.has("SMask") || dict.get("SMaskInData").integerValue(0) != 0;
        const bool hasSpace = dict.has("ColorSpace");
        const Space space = stencil ? Space{} : hasSpace ? spaceOf(dict.get("ColorSpace")) : Space{};

        if (onlyDct && !stencil) {
            const std::string raw = rawData(key, image);
            auto inspected = cos::filters::dctInspect(raw);
            if (!inspected) return byEngine(false);
            const bool statable = (space.family == Space::Family::Grey && inspected.value().components == 1)
                                  || (space.family == Space::Family::Rgb && inspected.value().components == 3);
            if (statable && !masked && !dict.has("Mask") && !decodesOtherwise(dict, space.components)) {
                plan.image.how = core::EmbeddedImageHow::Copied;
                plan.suffix = QStringLiteral(".jpg");
                return plan;
            }
            if (inspected.value().adobeInverted) return byEngine(false);   // its samples are stored inverted
        }
        if (onlyJpx && !stencil) {
            const bool statable = !hasSpace || space.family == Space::Family::Grey || space.family == Space::Family::Rgb;
            if (statable && !masked && !dict.has("Mask") && !(hasSpace && decodesOtherwise(dict, space.components))) {
                const std::string raw = rawData(key, image);
                static const std::string kJp2Signature("\x00\x00\x00\x0cjP  ", 8);
                plan.image.how = core::EmbeddedImageHow::Copied;
                plan.suffix = raw.compare(0, kJp2Signature.size(), kJp2Signature) == 0 ? QStringLiteral(".jp2") : QStringLiteral(".j2k");
                return plan;
            }
            if (!hasSpace) return byEngine(false);   // the codestream says its own colour, and its mask is in its data
        }
        if (!stencil && (space.family == Space::Family::Other)) return byEngine(false);
        const int bits = stencil ? 1 : static_cast<int>(dict.get("BitsPerComponent").integerValue(onlyJpx ? 8 : 0));
        const bool oneBit = stencil || (space.family == Space::Family::Grey && bits == 1);
        const bool cmyk = space.family == Space::Family::Cmyk || (space.family == Space::Family::Indexed && space.base == Space::Family::Cmyk);
        plan.image.how = core::EmbeddedImageHow::Decoded;
        plan.oneBit = oneBit;
        plan.suffix = oneBit || cmyk ? QStringLiteral(".tif") : QStringLiteral(".png");
        if (dict.has("Mask") || (cmyk && dict.has("SMask"))) plan.image.why = QStringLiteral("maskNotKept");
        return plan;
    }

    // The data of an image, every filter undone.
    core::Result<cos::Bytes> decoded(const UseKey& key, const ImageUse& image)
    {
        if (!image.isInline) {
            const std::optional<CosObject> stream = fetch(key.object);
            if (!stream || !stream->isStream())
                return core::Error{core::ErrorCode::ParseFailure, QLatin1String("error.export.notDecoded"), QString::number(key.object)};
            return cos::decodeStream(*stream, table_.sourceOf(key.object));
        }
        cos::Bytes data(image.inlineData.begin(), image.inlineData.end());
        const std::vector<std::string> filters = filterNames(image.dictionary);
        const CosObject& parms = image.dictionary.get("DecodeParms");
        for (std::size_t i = 0; i < filters.size(); ++i) {
            const std::optional<cos::FilterKind> kind = cos::filterKindFromName(filters[i]);
            if (!kind) return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.export.notDecoded"), QString::fromStdString(filters[i])};
            auto next = cos::decodeFilter(*kind, std::string_view(reinterpret_cast<const char*>(data.data()), data.size()),
                                          cos::decodeParmsFrom(parms, i));
            if (!next) return next.error();
            data = std::move(next).value();
        }
        return data;
    }

    // `components` samples of `bits` each, rows padded to a byte, as eight-bit samples; `decode` applied.
    static std::vector<unsigned char> toEight(const cos::Bytes& in, int width, int height, int components, int bits, const CosObject* decode)
    {
        std::vector<unsigned char> out(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * static_cast<std::size_t>(components));
        const std::size_t stride = (static_cast<std::size_t>(width) * static_cast<std::size_t>(components) * static_cast<std::size_t>(bits) + 7) / 8;
        const int maximum = (1 << std::min(bits, 16)) - 1;
        std::vector<double> low(static_cast<std::size_t>(components), 0.0), high(static_cast<std::size_t>(components), 1.0);
        bool mapped = false;
        if (decode != nullptr && decode->isArray() && decode->items().size() >= static_cast<std::size_t>(components) * 2) {
            for (int c = 0; c < components; ++c) {
                low[static_cast<std::size_t>(c)] = decode->items()[static_cast<std::size_t>(c) * 2].numberValue(0.0);
                high[static_cast<std::size_t>(c)] = decode->items()[static_cast<std::size_t>(c) * 2 + 1].numberValue(1.0);
                if (low[static_cast<std::size_t>(c)] != 0.0 || high[static_cast<std::size_t>(c)] != 1.0) mapped = true;
            }
        }
        for (int y = 0; y < height; ++y) {
            const unsigned char* row = in.data() + static_cast<std::size_t>(y) * stride;
            for (int x = 0; x < width; ++x) {
                for (int c = 0; c < components; ++c) {
                    const std::size_t sample = static_cast<std::size_t>(x) * static_cast<std::size_t>(components) + static_cast<std::size_t>(c);
                    int value = 0;
                    if (bits == 8) value = row[sample];
                    else if (bits == 16) value = (row[sample * 2] << 8) | row[sample * 2 + 1];
                    else {
                        const std::size_t bit = sample * static_cast<std::size_t>(bits);
                        value = (row[bit / 8] >> (8 - bits - static_cast<int>(bit % 8))) & maximum;
                    }
                    double level = static_cast<double>(value) / maximum;
                    if (mapped) level = low[static_cast<std::size_t>(c)] + level * (high[static_cast<std::size_t>(c)] - low[static_cast<std::size_t>(c)]);
                    out[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * static_cast<std::size_t>(components)
                        + static_cast<std::size_t>(c)] = static_cast<unsigned char>(std::lround(std::clamp(level, 0.0, 1.0) * 255.0));
                }
            }
        }
        return out;
    }

    // An image's soft mask as one alpha byte a pixel, at `width` x `height`; empty when it has none we read.
    std::vector<unsigned char> softMask(const CosObject& dict, int width, int height)
    {
        const CosObject* reference = dict.find("SMask");
        if (reference == nullptr || !reference->isReference()) return {};
        const std::optional<CosObject> mask = fetch(reference->reference().number);
        if (!mask || !mask->isStream()) return {};
        const int w = static_cast<int>(mask->get("Width").integerValue(0));
        const int h = static_cast<int>(mask->get("Height").integerValue(0));
        const int bits = static_cast<int>(mask->get("BitsPerComponent").integerValue(8));
        if (w <= 0 || h <= 0 || static_cast<long long>(w) * h > ExportOps::kMaxPixels || (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16)) return {};
        auto data = cos::decodeStream(*mask, table_.sourceOf(reference->reference().number));
        if (!data || data.value().size() < (static_cast<std::size_t>(w) * static_cast<std::size_t>(bits) + 7) / 8 * static_cast<std::size_t>(h)) return {};
        const std::vector<unsigned char> alpha = toEight(data.value(), w, h, 1, bits, mask->find("Decode"));
        if (w == width && h == height) return alpha;
        std::vector<unsigned char> out(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                out[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]
                    = alpha[static_cast<std::size_t>(static_cast<long long>(y) * h / height) * static_cast<std::size_t>(w)
                            + static_cast<std::size_t>(static_cast<long long>(x) * w / width)];
        return out;
    }

    // The samples to write, or nothing when `pdf/cos/` cannot read them as the dictionary says.
    std::optional<Samples> samples(const UseKey& key, const ImageUse& image)
    {
        const CosObject& dict = image.dictionary;
        const int width = static_cast<int>(image.width);
        const int height = static_cast<int>(image.height);
        auto data = decoded(key, image);
        if (!data) return std::nullopt;
        const bool stencil = dict.get("ImageMask").booleanValue(false) || image.stencil;
        const std::vector<std::string> filters = filterNames(dict);
        const bool jpx = filters.size() == 1 && filters[0] == "JPXDecode";
        Space space = stencil ? Space{} : spaceOf(dict.get("ColorSpace"));
        int bits = stencil ? 1 : static_cast<int>(dict.get("BitsPerComponent").integerValue(jpx ? 8 : 0));
        if (jpx) bits = 8;   // the decoder answers eight bits a sample
        if (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16) return std::nullopt;

        Samples out;
        out.width = width;
        out.height = height;
        const std::size_t stride = (static_cast<std::size_t>(width) * static_cast<std::size_t>(std::max(1, space.components)) * static_cast<std::size_t>(bits) + 7) / 8;
        if (stencil || (space.family == Space::Family::Grey && bits == 1)) {
            const std::size_t bitStride = (static_cast<std::size_t>(width) + 7) / 8;
            if (data.value().size() < bitStride * static_cast<std::size_t>(height)) return std::nullopt;
            out.kind = Samples::Kind::Bits;
            out.data.assign(data.value().begin(), data.value().begin() + static_cast<std::ptrdiff_t>(bitStride * static_cast<std::size_t>(height)));
            // 1 is white here. A stencil's 0 paints and a grey 0 is black, each under the default `/Decode`; [1 0] turns both.
            if (decodesOtherwise(dict, 1))
                for (unsigned char& byte : out.data) byte = static_cast<unsigned char>(~byte);
            return out;
        }
        if (data.value().size() < stride * static_cast<std::size_t>(height)) return std::nullopt;
        if (space.family == Space::Family::Indexed) {
            const std::vector<unsigned char> indices = toEight(data.value(), width, height, 1, bits, nullptr);
            const int maximum = (1 << bits) - 1;
            const int base = space.baseComponents;
            out.kind = space.base == Space::Family::Grey ? Samples::Kind::Grey : space.base == Space::Family::Rgb ? Samples::Kind::Rgb : Samples::Kind::Cmyk;
            out.data.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * static_cast<std::size_t>(base));
            for (std::size_t i = 0; i < indices.size(); ++i) {
                // `toEight` scaled the index to 0 ... 255; undo it.
                const long long index = std::min<long long>(std::lround(indices[i] * static_cast<double>(maximum) / 255.0), space.hival);
                for (int c = 0; c < base; ++c) {
                    const std::size_t at = static_cast<std::size_t>(index) * static_cast<std::size_t>(base) + static_cast<std::size_t>(c);
                    out.data[i * static_cast<std::size_t>(base) + static_cast<std::size_t>(c)]
                        = at < space.palette.size() ? static_cast<unsigned char>(space.palette[at]) : 0;
                }
            }
        } else {
            if (space.components != 1 && space.components != 3 && space.components != 4) return std::nullopt;
            out.kind = space.components == 1 ? Samples::Kind::Grey : space.components == 3 ? Samples::Kind::Rgb : Samples::Kind::Cmyk;
            out.data = toEight(data.value(), width, height, space.components, bits, dict.find("Decode"));
        }
        if (out.kind == Samples::Kind::Cmyk) return out;
        const std::vector<unsigned char> alpha = softMask(dict, width, height);
        if (alpha.empty()) return out;
        const int components = out.kind == Samples::Kind::Grey ? 1 : 3;
        std::vector<unsigned char> withAlpha(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * static_cast<std::size_t>(components + 1));
        for (std::size_t i = 0; i < alpha.size(); ++i) {
            for (int c = 0; c < components; ++c)
                withAlpha[i * static_cast<std::size_t>(components + 1) + static_cast<std::size_t>(c)] = out.data[i * static_cast<std::size_t>(components) + static_cast<std::size_t>(c)];
            withAlpha[i * static_cast<std::size_t>(components + 1) + static_cast<std::size_t>(components)] = alpha[i];
        }
        out.kind = components == 1 ? Samples::Kind::GreyAlpha : Samples::Kind::Rgba;
        out.data = std::move(withAlpha);
        return out;
    }

    std::optional<Samples> fromEngine(const UseKey& key, bool oneBit)
    {
        if (!engine_) return std::nullopt;
        const std::string page = OptimizeOps::onePagePdf(table_, key.object);
        if (page.empty()) return std::nullopt;
        auto pixels = engine_(page);
        if (!pixels || pixels.value().width <= 0 || pixels.value().height <= 0) return std::nullopt;
        const core::EnginePixels& got = pixels.value();
        const auto count = static_cast<std::size_t>(got.width) * static_cast<std::size_t>(got.height);
        Samples out;
        out.width = got.width;
        out.height = got.height;
        if (oneBit) {
            if (got.grey.size() < count) return std::nullopt;
            out.kind = Samples::Kind::Bits;
            const std::size_t stride = (static_cast<std::size_t>(got.width) + 7) / 8;
            out.data.assign(stride * static_cast<std::size_t>(got.height), 0);
            for (int y = 0; y < got.height; ++y)
                for (int x = 0; x < got.width; ++x)
                    if (got.grey[static_cast<std::size_t>(y) * static_cast<std::size_t>(got.width) + static_cast<std::size_t>(x)] >= 128)
                        out.data[static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) / 8] |= static_cast<unsigned char>(0x80u >> (x % 8));
        } else if (got.rgb.size() >= count * 3) {
            out.kind = Samples::Kind::Rgb;
            out.data.assign(got.rgb.begin(), got.rgb.begin() + static_cast<std::ptrdiff_t>(count * 3));
        } else if (got.grey.size() >= count) {
            out.kind = Samples::Kind::Grey;
            out.data.assign(got.grey.begin(), got.grey.begin() + static_cast<std::ptrdiff_t>(count));
        } else {
            return std::nullopt;
        }
        return out;
    }

    core::Status writeBytes(const QString& target, const std::string& bytes, qint64& size)
    {
        const QString part = ImageWriter::partName(target);
        QFile file(part);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), target};
        const bool whole = file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size());
        file.close();
        if (!whole || file.error() != QFileDevice::NoError || (QFileInfo::exists(target) && (!request_.overwrite || !QFile::remove(target)))
            || !QFile::rename(part, target)) {
            QFile::remove(part);
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), target};
        }
        size = static_cast<qint64>(bytes.size());
        return {};
    }

    core::Status write(Plan& plan, const ImageUse& image)
    {
        core::EmbeddedImage& out = plan.image;
        if (out.how == core::EmbeddedImageHow::Left) return {};
        const UseKey& real = plan.key;
        const QString target = path(out.file);
        if (out.how == core::EmbeddedImageHow::Copied) return writeBytes(target, rawData(real, image), out.bytes);

        std::optional<Samples> pixels;
        if (out.how == core::EmbeddedImageHow::Decoded) pixels = samples(real, image);
        if (!pixels && !image.isInline) {
            pixels = fromEngine(real, plan.oneBit);
            if (pixels) out.how = core::EmbeddedImageHow::Engine;
        }
        if (!pixels) {
            out.how = core::EmbeddedImageHow::Left;
            out.why = image.isInline ? QStringLiteral("inlineEngine") : QStringLiteral("notDecoded");
            out.file.clear();
            return {};
        }
        // A one-bit plan the engine answered in grey, or a decode that came out otherwise, keeps the planned suffix's format.
        if (ImageWriter::writesTiff(pixels->kind) != plan.suffix.endsWith(QLatin1String(".tif"))) {
            out.how = core::EmbeddedImageHow::Left;
            out.why = QStringLiteral("notDecoded");
            out.file.clear();
            return {};
        }
        out.width = pixels->width;
        out.height = pixels->height;
        auto written = ImageWriter::writeSamples(target, *pixels, request_.overwrite);
        if (!written) return written.error();
        out.bytes = written.value();
        return {};
    }

    cos::XrefTable& table_;
    const core::EmbeddedImagesRequest& request_;
    const core::EngineImageDecoder& engine_;
    const core::EmbeddedImagesProgress& progress_;
    core::EmbeddedImagesReport report_;
};

// One file through a part file, a file already there replaced only when `overwrite`.
core::Status putFile(const QString& target, const std::string& bytes, bool overwrite)
{
    const QString part = ImageWriter::partName(target);
    QFile file(part);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), target};
    const bool whole = file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size());
    file.close();
    if (!whole || file.error() != QFileDevice::NoError || (QFileInfo::exists(target) && (!overwrite || !QFile::remove(target)))
        || !QFile::rename(part, target)) {
        QFile::remove(part);
        return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), target};
    }
    return {};
}

} // namespace

core::Result<core::FlowPictures> ExportOps::flowPictures(std::string_view file, const std::vector<int>& pages,
                                                         const core::EngineImageDecoder& engine)
{
    auto opened = cos::openWithRepair(file);
    if (!opened) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.unreadable"), QString(opened.error().messageKey)};
    cos::XrefTable& table = opened.value().table;
    if (table.isEncrypted()) return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.encrypted"), QString()};
    const core::EmbeddedImagesRequest request;
    const core::EmbeddedImagesProgress progress;
    Exporter exporter(table, request, engine, progress);
    return exporter.pictures(pages);
}

core::Result<core::FlowPictures> ExportOps::pageBackdrops(std::string_view file, const std::vector<int>& pages, int dpi,
                                                          const core::EnginePageRenderer& engine)
{
    core::FlowPictures out;
    if (!engine) {
        out.left = static_cast<int>(pages.size());
        return out;
    }
    const int at = std::clamp(dpi, 72, 600);
    const std::string whole(file);
    for (const int page : pages) {
        auto drawn = engine(whole, page, at, {});
        if (!drawn || drawn.value().width <= 0 || drawn.value().height <= 0) {
            ++out.left;
            continue;
        }
        const core::EnginePage& picture = drawn.value();
        auto jpeg = cos::filters::dctEncode(std::string_view(reinterpret_cast<const char*>(picture.rgb.data()), picture.rgb.size()),
                                            picture.width, picture.height, 3, kBackdropQuality);
        if (!jpeg) {
            ++out.left;
            continue;
        }
        core::FlowPicture one;
        one.page = page;
        one.box = picture.box;
        one.width = picture.width;
        one.height = picture.height;
        one.bytes.assign(reinterpret_cast<const char*>(jpeg.value().data()), jpeg.value().size());
        one.mime = QStringLiteral("image/jpeg");
        out.pictures.push_back(std::move(one));
    }
    return out;
}

core::Result<core::FlowPictures> ExportOps::pageRegions(std::string_view file, const std::vector<core::FlowRegion>& regions, int dpi,
                                                        const core::EnginePageRenderer& engine)
{
    core::FlowPictures out;
    if (!engine) {
        out.left = static_cast<int>(regions.size());
        return out;
    }
    const int at = std::clamp(dpi, 72, 600);
    const std::string whole(file);
    std::map<int, std::vector<core::PdfRect>> byPage;
    for (const core::FlowRegion& region : regions) byPage[region.page].push_back(region.box);
    for (const auto& [page, boxes] : byPage) {
        auto drawn = engine(whole, page, at, {});
        if (!drawn || drawn.value().width <= 0 || drawn.value().height <= 0) {
            out.left += static_cast<int>(boxes.size());
            continue;
        }
        const core::EnginePage& picture = drawn.value();
        // The page's picture is unturned, its top row the crop box's top (`EnginePage`).
        const double scaleX = picture.width / picture.box.size.width;
        const double scaleY = picture.height / picture.box.size.height;
        for (const core::PdfRect& box : boxes) {
            const int x0 = std::clamp(static_cast<int>(std::floor((box.left() - picture.box.left()) * scaleX)), 0, picture.width);
            const int x1 = std::clamp(static_cast<int>(std::ceil((box.right() - picture.box.left()) * scaleX)), 0, picture.width);
            const int y0 = std::clamp(static_cast<int>(std::floor((picture.box.top() - box.top()) * scaleY)), 0, picture.height);
            const int y1 = std::clamp(static_cast<int>(std::ceil((picture.box.top() - box.bottom()) * scaleY)), 0, picture.height);
            if (x1 - x0 < 1 || y1 - y0 < 1) {
                ++out.left;
                continue;
            }
            ImageWriter::Samples samples;
            samples.kind = ImageWriter::Samples::Kind::Rgb;
            samples.width = x1 - x0;
            samples.height = y1 - y0;
            samples.data.reserve(static_cast<std::size_t>(samples.width) * static_cast<std::size_t>(samples.height) * 3u);
            for (int y = y0; y < y1; ++y) {
                const unsigned char* row = picture.rgb.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(picture.width) + static_cast<std::size_t>(x0)) * 3u;
                samples.data.insert(samples.data.end(), row, row + static_cast<std::size_t>(samples.width) * 3u);
            }
            auto png = ImageWriter::pngBytes(samples);
            if (!png) {
                ++out.left;
                continue;
            }
            core::FlowPicture one;
            one.page = page;
            one.box = box;
            one.width = samples.width;
            one.height = samples.height;
            one.bytes = std::move(png.value());
            one.mime = QStringLiteral("image/png");
            out.pictures.push_back(std::move(one));
        }
    }
    return out;
}

core::Result<qint64> ExportOps::writeFlowFiles(const core::FlowFiles& files, const QString& path, bool overwrite)
{
    const QFileInfo target(path);
    if (!target.absoluteDir().exists()) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), path};
    if (!overwrite && target.exists()) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), target.fileName()};
    const QDir folder(target.absoluteDir().filePath(files.folder));
    if (!files.beside.empty()) {
        if (files.folder.isEmpty()) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.writeFailed"), path};
        if (!overwrite)
            for (const auto& [name, bytes] : files.beside)
                if (QFileInfo::exists(folder.filePath(name)))
                    return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), files.folder + QLatin1Char('/') + name};
        if (!folder.exists() && !QDir().mkpath(folder.absolutePath()))
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), folder.absolutePath()};
    }
    qint64 written = 0;
    for (const auto& [name, bytes] : files.beside) {
        if (core::Status put = putFile(folder.filePath(name), bytes, overwrite); !put) return put.error();
        written += static_cast<qint64>(bytes.size());
    }
    if (core::Status put = putFile(target.absoluteFilePath(), files.main, overwrite); !put) return put.error();
    return written + static_cast<qint64>(files.main.size());
}

int ExportOps::sweepOfficeScratch(const QString& root, const QDateTime& olderThan)
{
    int removed = 0;
    const QFileInfoList found = QDir(root).entryInfoList({QString::fromLatin1(kOfficeScratchPrefix) + QLatin1Char('*')},
                                                         QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo& folder : found) {
        if (folder.isSymLink() || !(folder.lastModified() < olderThan)) continue;
        if (QDir(folder.absoluteFilePath()).removeRecursively()) ++removed;
    }
    return removed;
}

core::Result<qint64> ExportOps::convertThroughOffice(core::RewriteSource& source, const core::OfficeConversion& convert,
                                                    const QString& path, bool overwrite)
{
    const QFileInfo target(path);
    if (!target.absoluteDir().exists()) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), path};
    if (!overwrite && target.exists()) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), target.fileName()};
    // Whatever an earlier run could not remove -- its copy held by a converter since ended, or a process killed before it
    // got there (Stage 8 guide I-64) -- once no conversion could still be using it.
    const int swept = sweepOfficeScratch(QDir::tempPath(), QDateTime::currentDateTime().addSecs(-kOfficeScratchStaleSeconds));
    if (swept > 0) {
        RAWPAGE_LOG_INFO(core::LogSubsystem::Batch) << "office: removed" << swept << "scratch folder(s) earlier runs left";
    }
    // Removed when this returns, whatever it returns -- and with it the copy and anything the converter left beside it.
    QTemporaryDir scratch(QDir(QDir::tempPath()).filePath(QString::fromLatin1(kOfficeScratchPrefix) + QStringLiteral("XXXXXX")));
    if (!scratch.isValid()) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), scratch.errorString()};
    // NOT SILENT (I-64): a folder that cannot be removed is said, and the next conversion's sweep takes it.
    struct Said {
        QTemporaryDir& scratch;
        ~Said()
        {
            if (!scratch.remove()) {
                RAWPAGE_LOG_WARNING(core::LogSubsystem::Batch) << "office: scratch folder not removed, something holds a file in it:"
                                                               << scratch.path();
            }
        }
    } said{scratch};
    const QString copy = scratch.filePath(QStringLiteral("document.pdf"));
    const core::Result<core::RewriteReport> written = source.write(core::RewriteOptions{}, copy, {});
    if (!written) return written.error();
    const QString output = scratch.filePath(QStringLiteral("document.") + target.suffix().toLower());
    const core::Result<QString> converted = convert(copy, output);
    if (!converted) return converted.error();
    QFile made(output);
    if (!made.open(QIODevice::ReadOnly)) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.office.notWritten"), output};
    const QByteArray bytes = made.readAll();
    made.close();
    core::FlowFiles files;
    files.main.assign(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    return writeFlowFiles(files, path, overwrite);
}

core::Result<core::EmbeddedImagesReport> ExportOps::exportImages(std::string_view file, const core::EmbeddedImagesRequest& request,
                                                                 const core::EngineImageDecoder& engine,
                                                                 const core::EmbeddedImagesProgress& progress)
{
    auto opened = cos::openWithRepair(file);
    if (!opened) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.unreadable"), QString(opened.error().messageKey)};
    cos::XrefTable& table = opened.value().table;
    if (table.isEncrypted()) return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.encrypted"), QString()};
    Exporter exporter(table, request, engine, progress);
    return exporter.run();
}

} // namespace rawpage::pdf::ops
