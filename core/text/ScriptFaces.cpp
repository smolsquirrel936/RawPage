// core/text/ScriptFaces -- see the header. Stage 8c T2 (D8c-3a).

#include "core/text/ScriptFaces.h"

#include "core/text/FaceLibrary.h"

#include <unicode/uchar.h>
#include <unicode/uscript.h>

#include <array>

namespace rawpage::core::text {

namespace {

QString family(const char* name) { return QString::fromLatin1(name); }

std::vector<QString> families(std::initializer_list<const char*> names)
{
    std::vector<QString> list;
    list.reserve(names.size());
    for (const char* name : names) list.push_back(family(name));
    return list;
}

struct Table {
    std::vector<QString> western = families({"Segoe UI", "Arial", "Tahoma", "Sylfaen"});
    std::vector<QString> indic = families({"Nirmala UI"});
    std::vector<QString> thai = families({"Leelawadee UI", "Tahoma"});
    std::vector<QString> laoKhmer = families({"Leelawadee UI"});
    std::vector<QString> ethiopic = families({"Ebrima"});
    std::vector<QString> myanmar = families({"Myanmar Text"});
    std::vector<QString> tibetan = families({"Microsoft Himalaya"});
    std::vector<QString> simplified = families({"Microsoft YaHei"});
    std::vector<QString> traditional = families({"Microsoft JhengHei"});
    std::vector<QString> japanese = families({"Yu Gothic", "Meiryo"});
    std::vector<QString> korean = families({"Malgun Gothic"});
    std::vector<QString> common = families({"Segoe UI", "Segoe UI Symbol", "Arial", "Tahoma", "Sylfaen"});
    std::vector<QString> none;
    // The last resort, each family once: the header's order, but Segoe UI Symbol straight after the Western families.
    std::vector<QString> all = families({"Segoe UI", "Arial", "Tahoma", "Sylfaen", "Segoe UI Symbol", "Nirmala UI",
                                         "Leelawadee UI", "Ebrima", "Myanmar Text", "Microsoft Himalaya",
                                         "Microsoft YaHei", "Microsoft JhengHei", "Yu Gothic", "Meiryo",
                                         "Malgun Gothic"});
};

const Table& table()
{
    static const Table built;
    return built;
}

const std::vector<QString>& hanFamilies(HanLanguage han)
{
    switch (han) {
    case HanLanguage::Simplified:  return table().simplified;
    case HanLanguage::Traditional: return table().traditional;
    case HanLanguage::Japanese:    return table().japanese;
    case HanLanguage::Korean:      return table().korean;
    }
    return table().simplified;
}

} // namespace

const char* scriptName(Script script) noexcept
{
    static constexpr std::array<const char*, kScriptCount> names{
        "Common", "Inherited",
        "Latin", "Greek", "Cyrillic", "Armenian", "Georgian", "Hebrew", "Arabic",
        "Devanagari", "Bengali", "Gurmukhi", "Gujarati", "Oriya", "Tamil", "Telugu", "Kannada", "Malayalam", "Sinhala",
        "Thai", "Lao", "Khmer", "Ethiopic", "Myanmar", "Tibetan",
        "Han", "Hiragana", "Katakana", "Hangul", "Bopomofo",
        "Other"};
    const auto index = static_cast<std::size_t>(script);
    return index < names.size() ? names[index] : "?";
}

Script scriptOf(char32_t c) noexcept
{
    UErrorCode status = U_ZERO_ERROR;
    const UScriptCode code = uscript_getScript(static_cast<UChar32>(c), &status);
    if (U_FAILURE(status)) return Script::Other;
    switch (code) {
    case USCRIPT_COMMON:     return Script::Common;
    case USCRIPT_INHERITED:  return Script::Inherited;
    case USCRIPT_LATIN:      return Script::Latin;
    case USCRIPT_GREEK:      return Script::Greek;
    case USCRIPT_CYRILLIC:   return Script::Cyrillic;
    case USCRIPT_ARMENIAN:   return Script::Armenian;
    case USCRIPT_GEORGIAN:   return Script::Georgian;
    case USCRIPT_HEBREW:     return Script::Hebrew;
    case USCRIPT_ARABIC:     return Script::Arabic;
    case USCRIPT_DEVANAGARI: return Script::Devanagari;
    case USCRIPT_BENGALI:    return Script::Bengali;
    case USCRIPT_GURMUKHI:   return Script::Gurmukhi;
    case USCRIPT_GUJARATI:   return Script::Gujarati;
    case USCRIPT_ORIYA:      return Script::Oriya;
    case USCRIPT_TAMIL:      return Script::Tamil;
    case USCRIPT_TELUGU:     return Script::Telugu;
    case USCRIPT_KANNADA:    return Script::Kannada;
    case USCRIPT_MALAYALAM:  return Script::Malayalam;
    case USCRIPT_SINHALA:    return Script::Sinhala;
    case USCRIPT_THAI:       return Script::Thai;
    case USCRIPT_LAO:        return Script::Lao;
    case USCRIPT_KHMER:      return Script::Khmer;
    case USCRIPT_ETHIOPIC:   return Script::Ethiopic;
    case USCRIPT_MYANMAR:    return Script::Myanmar;
    case USCRIPT_TIBETAN:    return Script::Tibetan;
    case USCRIPT_HAN:        return Script::Han;
    case USCRIPT_HIRAGANA:   return Script::Hiragana;
    case USCRIPT_KATAKANA:   return Script::Katakana;
    case USCRIPT_HANGUL:     return Script::Hangul;
    case USCRIPT_BOPOMOFO:   return Script::Bopomofo;
    default:                 return Script::Other;
    }
}

const std::vector<QString>& familiesFor(Script script, HanLanguage han)
{
    const Table& t = table();
    switch (script) {
    case Script::Common:
    case Script::Inherited:  return t.common;
    case Script::Latin:
    case Script::Greek:
    case Script::Cyrillic:
    case Script::Armenian:
    case Script::Georgian:
    case Script::Hebrew:
    case Script::Arabic:     return t.western;
    case Script::Devanagari:
    case Script::Bengali:
    case Script::Gurmukhi:
    case Script::Gujarati:
    case Script::Oriya:
    case Script::Tamil:
    case Script::Telugu:
    case Script::Kannada:
    case Script::Malayalam:
    case Script::Sinhala:    return t.indic;
    case Script::Thai:       return t.thai;
    case Script::Lao:
    case Script::Khmer:      return t.laoKhmer;
    case Script::Ethiopic:   return t.ethiopic;
    case Script::Myanmar:    return t.myanmar;
    case Script::Tibetan:    return t.tibetan;
    case Script::Han:        return hanFamilies(han);
    case Script::Hiragana:
    case Script::Katakana:   return t.japanese;
    case Script::Hangul:     return t.korean;
    case Script::Bopomofo:   return t.traditional;
    case Script::Other:      return t.none;
    }
    return t.none;
}

const std::vector<QString>& allFamilies() { return table().all; }

std::shared_ptr<const Face> faceFor(char32_t c, Script script, HanLanguage han, FaceLibrary& faces)
{
    for (const QString& name : familiesFor(script, han)) {
        auto face = faces.face(name);
        if (face && face->covers(c)) return face;
    }
    for (const QString& name : allFamilies()) {
        auto face = faces.face(name);
        if (face && face->covers(c)) return face;
    }
    return nullptr;
}

bool defaultIgnorable(char32_t c) noexcept
{
    return u_hasBinaryProperty(static_cast<UChar32>(c), UCHAR_DEFAULT_IGNORABLE_CODE_POINT) != 0;
}

std::shared_ptr<const Face> faceFor(std::u32string_view cluster, Script script, HanLanguage han, FaceLibrary& faces)
{
    const auto drawsAll = [cluster](const Face& face) {
        bool any = false;
        for (const char32_t c : cluster) {
            if (defaultIgnorable(c)) continue;
            if (!face.covers(c)) return false;
            any = true;
        }
        return any;
    };
    for (const QString& name : familiesFor(script, han)) {
        auto face = faces.face(name);
        if (face && drawsAll(*face)) return face;
    }
    for (const QString& name : allFamilies()) {
        auto face = faces.face(name);
        if (face && drawsAll(*face)) return face;
    }
    return nullptr;
}

} // namespace rawpage::core::text
