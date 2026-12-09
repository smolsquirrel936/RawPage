// core/doc/OptimizeProfile -- implementation. Stage 8 T9, D8-17. The header says what a profile holds and why.

#include "core/doc/OptimizeProfile.h"

#include "core/settings/ProfileStore.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QStringList>

#include <cmath>
#include <utility>

namespace rawpage::core {
namespace {

Error bad(const QString& field)
{
    return Error{ErrorCode::ParseFailure, QLatin1String("error.optimize.badProfile"), field};
}

QJsonObject classToJson(const ImageClassOptions& options)
{
    QJsonObject out;
    out.insert(QStringLiteral("targetPpi"), options.targetPpi);
    out.insert(QStringLiteral("thresholdPpi"), options.thresholdPpi);
    out.insert(QStringLiteral("jpegQuality"), options.jpegQuality);
    return out;
}

// Exactly `keys`, no more and no fewer: a field missing or unknown is a profile this version cannot read whole.
std::optional<QString> unexpectedKeys(const QJsonObject& json, const QStringList& keys, const QString& where)
{
    for (const QString& key : keys) {
        if (!json.contains(key)) return where + key;
    }
    for (auto it = json.begin(); it != json.end(); ++it) {
        if (!keys.contains(it.key())) return where + it.key();
    }
    return std::nullopt;
}

Result<bool> boolean(const QJsonObject& json, const QString& key, const QString& where)
{
    const QJsonValue value = json.value(key);
    if (!value.isBool()) return bad(where + key);
    return value.toBool();
}

Result<ImageClassOptions> classFromJson(const QJsonValue& value, const QString& where, bool monochrome)
{
    if (!value.isObject()) return bad(where);
    const QJsonObject json = value.toObject();
    if (auto unknown = unexpectedKeys(json, {QStringLiteral("targetPpi"), QStringLiteral("thresholdPpi"), QStringLiteral("jpegQuality")},
                                      where + QLatin1Char('.')))
        return bad(*unknown);
    const QJsonValue target = json.value(QStringLiteral("targetPpi"));
    const QJsonValue threshold = json.value(QStringLiteral("thresholdPpi"));
    const QJsonValue quality = json.value(QStringLiteral("jpegQuality"));
    ImageClassOptions out;
    if (!target.isDouble() || !std::isfinite(target.toDouble())) return bad(where + QStringLiteral(".targetPpi"));
    out.targetPpi = target.toDouble();
    if (out.targetPpi != 0.0 && (out.targetPpi < kMinProfilePpi || out.targetPpi > kMaxProfilePpi))
        return bad(where + QStringLiteral(".targetPpi"));
    if (!threshold.isDouble() || !std::isfinite(threshold.toDouble())) return bad(where + QStringLiteral(".thresholdPpi"));
    out.thresholdPpi = threshold.toDouble();
    if (out.thresholdPpi < 0.0 || out.thresholdPpi > 4.0 * kMaxProfilePpi || (out.targetPpi > 0.0 && out.thresholdPpi < out.targetPpi))
        return bad(where + QStringLiteral(".thresholdPpi"));
    if (!quality.isDouble() || quality.toDouble() != std::floor(quality.toDouble())) return bad(where + QStringLiteral(".jpegQuality"));
    const double q = quality.toDouble();
    if (q < 0.0 || q > 100.0 || (monochrome && q != 0.0)) return bad(where + QStringLiteral(".jpegQuality"));
    out.jpegQuality = static_cast<int>(q);
    return out;
}

} // namespace

std::string_view builtInProfileName(BuiltInProfile profile) noexcept
{
    switch (profile) {
    case BuiltInProfile::Lossless: return "lossless";
    case BuiltInProfile::Smallest: return "smallest";
    case BuiltInProfile::Standard: break;
    }
    return "standard";
}

OptimizeProfile builtInProfile(BuiltInProfile profile)
{
    OptimizeProfile out;
    switch (profile) {
    case BuiltInProfile::Lossless: out.optimize = OptimizeOptions::lossless(); break;
    case BuiltInProfile::Standard: out.optimize = OptimizeOptions::standard(); break;
    case BuiltInProfile::Smallest: out.optimize = OptimizeOptions::smallest(); break;
    }
    return out;
}

QString builtInProfileSetting(BuiltInProfile profile)
{
    const std::string_view name = builtInProfileName(profile);
    return QLatin1Char(':') + QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

std::optional<BuiltInProfile> builtInFromSetting(const QString& setting)
{
    for (const BuiltInProfile profile : kBuiltInProfiles) {
        if (setting.trimmed() == builtInProfileSetting(profile)) return profile;
    }
    return std::nullopt;
}

bool isReservedProfileName(const QString& name)
{
    return name.trimmed().startsWith(QLatin1Char(':'));
}

std::string_view discardName(Discard flag) noexcept
{
    switch (flag) {
    case DiscardFormFields: return "formFields";
    case DiscardScripts: return "scripts";
    case DiscardThumbnails: return "thumbnails";
    case DiscardAlternateImages: return "alternateImages";
    case DiscardLinks: return "links";
    case DiscardComments: return "comments";
    case DiscardBookmarks: return "bookmarks";
    case DiscardMetadata: return "metadata";
    case DiscardAttachments: return "attachments";
    case DiscardPrivateData: return "privateData";
    case DiscardStructureTree: return "structureTree";
    }
    return {};
}

QJsonObject profileToJson(const OptimizeProfile& profile)
{
    const OptimizeOptions& o = profile.optimize;
    QJsonObject images;
    images.insert(QStringLiteral("enabled"), o.images.enabled);
    images.insert(QStringLiteral("colour"), classToJson(o.images.colour));
    images.insert(QStringLiteral("grey"), classToJson(o.images.grey));
    images.insert(QStringLiteral("monochrome"), classToJson(o.images.monochrome));
    QJsonObject fonts;
    fonts.insert(QStringLiteral("subset"), o.fonts.subset);
    fonts.insert(QStringLiteral("unembedStandard"), o.fonts.unembedStandard);
    QJsonArray discard;
    for (const Discard flag : kDiscards) {
        if ((o.discard & flag) == 0u) continue;
        const std::string_view name = discardName(flag);
        discard.append(QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size())));
    }
    QJsonObject out;
    out.insert(QStringLiteral("images"), images);
    out.insert(QStringLiteral("fonts"), fonts);
    out.insert(QStringLiteral("discard"), discard);
    out.insert(QStringLiteral("flateWasteful"), o.flateWasteful);
    out.insert(QStringLiteral("balancePageTree"), o.balancePageTree);
    out.insert(QStringLiteral("objectStreams"), profile.objectStreams);
    out.insert(QStringLiteral("renumber"), profile.renumber);
    return out;
}

Result<OptimizeProfile> profileFromJson(const QJsonObject& json)
{
    if (auto unknown = unexpectedKeys(json,
                                      {QStringLiteral("images"), QStringLiteral("fonts"), QStringLiteral("discard"),
                                       QStringLiteral("flateWasteful"), QStringLiteral("balancePageTree"),
                                       QStringLiteral("objectStreams"), QStringLiteral("renumber")},
                                      QString()))
        return bad(*unknown);
    OptimizeProfile out;
    OptimizeOptions& o = out.optimize;

    const QJsonValue imagesValue = json.value(QStringLiteral("images"));
    if (!imagesValue.isObject()) return bad(QStringLiteral("images"));
    const QJsonObject images = imagesValue.toObject();
    if (auto unknown = unexpectedKeys(images, {QStringLiteral("enabled"), QStringLiteral("colour"), QStringLiteral("grey"), QStringLiteral("monochrome")},
                                      QStringLiteral("images.")))
        return bad(*unknown);
    auto enabled = boolean(images, QStringLiteral("enabled"), QStringLiteral("images."));
    if (!enabled) return enabled.error();
    o.images.enabled = enabled.value();
    auto colour = classFromJson(images.value(QStringLiteral("colour")), QStringLiteral("images.colour"), false);
    if (!colour) return colour.error();
    auto grey = classFromJson(images.value(QStringLiteral("grey")), QStringLiteral("images.grey"), false);
    if (!grey) return grey.error();
    auto monochrome = classFromJson(images.value(QStringLiteral("monochrome")), QStringLiteral("images.monochrome"), true);
    if (!monochrome) return monochrome.error();
    o.images.colour = colour.value();
    o.images.grey = grey.value();
    o.images.monochrome = monochrome.value();

    const QJsonValue fontsValue = json.value(QStringLiteral("fonts"));
    if (!fontsValue.isObject()) return bad(QStringLiteral("fonts"));
    const QJsonObject fonts = fontsValue.toObject();
    if (auto unknown = unexpectedKeys(fonts, {QStringLiteral("subset"), QStringLiteral("unembedStandard")}, QStringLiteral("fonts.")))
        return bad(*unknown);
    auto subset = boolean(fonts, QStringLiteral("subset"), QStringLiteral("fonts."));
    if (!subset) return subset.error();
    auto unembed = boolean(fonts, QStringLiteral("unembedStandard"), QStringLiteral("fonts."));
    if (!unembed) return unembed.error();
    o.fonts.subset = subset.value();
    o.fonts.unembedStandard = unembed.value();

    const QJsonValue discardValue = json.value(QStringLiteral("discard"));
    if (!discardValue.isArray()) return bad(QStringLiteral("discard"));
    for (const QJsonValue& item : discardValue.toArray()) {
        if (!item.isString()) return bad(QStringLiteral("discard"));
        unsigned found = 0;
        for (const Discard flag : kDiscards) {
            const std::string_view name = discardName(flag);
            if (item.toString() == QLatin1String(name.data(), static_cast<qsizetype>(name.size()))) found = flag;
        }
        if (found == 0u) return bad(QStringLiteral("discard.") + item.toString());
        o.discard |= found;
    }

    for (const auto& [key, into] : {std::pair<QString, bool*>{QStringLiteral("flateWasteful"), &o.flateWasteful},
                                    {QStringLiteral("balancePageTree"), &o.balancePageTree},
                                    {QStringLiteral("objectStreams"), &out.objectStreams},
                                    {QStringLiteral("renumber"), &out.renumber}}) {
        auto value = boolean(json, key, QString());
        if (!value) return value.error();
        *into = value.value();
    }
    return out;
}

ResolvedProfile resolveProfile(const QString& setting, const ProfileStore* store)
{
    ResolvedProfile out;
    out.name = setting;
    if (const std::optional<BuiltInProfile> builtIn = builtInFromSetting(setting)) {
        out.profile = builtInProfile(*builtIn);
        return out;
    }
    if (store != nullptr && !isReservedProfileName(setting)) {
        if (Result<QJsonObject> json = store->profile(ProfileKind::Optimize, setting)) {
            if (Result<OptimizeProfile> read = profileFromJson(json.value())) {
                out.profile = read.value();
                return out;
            }
        }
    }
    out.profile = builtInProfile(BuiltInProfile::Standard);
    out.fellBack = true;
    return out;
}

RewriteOptions copyOptions(const OptimizeProfile& profile, PdfVersionTarget version, bool linearize)
{
    RewriteOptions out;
    out.objectStreams = profile.objectStreams;
    out.renumber = profile.renumber || linearize;
    out.linearize = linearize;
    out.version = pdfVersionNumber(version);
    out.optimize = profile.optimize;
    return out;
}

} // namespace rawpage::core
