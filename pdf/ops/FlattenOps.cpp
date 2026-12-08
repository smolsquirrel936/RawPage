// pdf/ops/FlattenOps -- implementation. Stage 8 T6. The header says the matrix's rule and the fields'.

#include "pdf/ops/FlattenOps.h"

#include "pdf/cos/ContentStreamBuilder.h"
#include "pdf/ops/AnnotationOps.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace rawpage::pdf::ops {
namespace {

using cos::CosObject;

std::optional<std::array<double, 4>> numbers4(const CosObject& value)
{
    if (!value.isArray() || value.items().size() != 4) return std::nullopt;
    std::array<double, 4> out{};
    for (std::size_t i = 0; i < 4; ++i) {
        if (!value.items()[i].isNumber()) return std::nullopt;
        out[i] = value.items()[i].numberValue();
        if (!std::isfinite(out[i])) return std::nullopt;
    }
    return out;
}

} // namespace

std::optional<FlattenOps::FormGeometry> FlattenOps::geometryOf(const CosObject& form)
{
    if (!form.isDictionary()) return std::nullopt;
    const std::optional<std::array<double, 4>> box = numbers4(form.get("BBox"));
    if (!box) return std::nullopt;
    FormGeometry out;
    out.bbox = *box;
    const CosObject& matrix = form.get("Matrix");
    if (matrix.isArray() && matrix.items().size() == 6) {
        for (std::size_t i = 0; i < 6; ++i) {
            if (!matrix.items()[i].isNumber() || !std::isfinite(matrix.items()[i].numberValue())) return std::nullopt;
            out.matrix[i] = matrix.items()[i].numberValue();
        }
    }
    return out;
}

std::optional<std::array<double, 6>> FlattenOps::placement(const FormGeometry& form, const core::PdfRect& rect)
{
    const auto& m = form.matrix;
    if (std::fabs(m[0] * m[3] - m[1] * m[2]) < 1e-12) return std::nullopt;   // not invertible: draws nothing
    // The box's corners through `/Matrix`, and their bounding box.
    const double xs[2] = {std::min(form.bbox[0], form.bbox[2]), std::max(form.bbox[0], form.bbox[2])};
    const double ys[2] = {std::min(form.bbox[1], form.bbox[3]), std::max(form.bbox[1], form.bbox[3])};
    double left = 0, right = 0, bottom = 0, top = 0;
    bool first = true;
    for (const double x : xs) {
        for (const double y : ys) {
            const double tx = m[0] * x + m[2] * y + m[4];
            const double ty = m[1] * x + m[3] * y + m[5];
            if (first) {
                left = right = tx;
                bottom = top = ty;
                first = false;
            } else {
                left = std::min(left, tx);
                right = std::max(right, tx);
                bottom = std::min(bottom, ty);
                top = std::max(top, ty);
            }
        }
    }
    const double width = right - left;
    const double height = top - bottom;
    if (width <= 0.0 || height <= 0.0 || rect.size.width <= 0.0 || rect.size.height <= 0.0) return std::nullopt;
    const double sx = rect.size.width / width;
    const double sy = rect.size.height / height;
    return std::array<double, 6>{sx, 0.0, 0.0, sy, rect.left() - left * sx, rect.bottom() - bottom * sy};
}

namespace {

std::string precise(double value)
{
    if (std::fabs(value) < 5e-10) return "0";
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.9f", value);
    std::string text(buffer);
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text;
}

std::string concat(const std::array<double, 6>& m)
{
    std::string out;
    for (const double v : m) out += precise(v) + ' ';
    return out + "cm ";
}

} // namespace

std::string FlattenOps::drawing(const std::string& resource, const std::array<double, 6>& a,
                                const std::optional<std::array<double, 6>>& upright)
{
    std::string out = "q ";
    if (upright) out += concat(*upright);
    return out + concat(a) + "/" + resource + " Do Q\n";
}

std::optional<std::array<double, 6>> FlattenOps::upright(const core::PdfRect& rect, int rotation)
{
    const int quarters = ((rotation % 360) + 360) % 360 / 90;
    if (quarters == 0) return std::nullopt;
    // Counter-clockwise by the page's turn, about (left, top): the page turns it clockwise again on the way to the eye.
    static const double cosines[4] = {1, 0, -1, 0};
    static const double sines[4] = {0, 1, 0, -1};
    const double c = cosines[quarters];
    const double s = sines[quarters];
    const double x = rect.left();
    const double y = rect.top();
    return std::array<double, 6>{c, s, -s, c, x - c * x + s * y, y - s * x - c * y};
}

std::string FlattenOps::resourceName(int index)
{
    return "RawPageFl" + std::to_string(index);
}

std::map<long long, CosObject> FlattenOps::withoutFields(const std::map<long long, CosObject>& ledger, long long holder,
                                                         const std::set<long long>& baked)
{
    std::map<long long, CosObject> out = ledger;
    const auto holderAt = ledger.find(holder);
    if (holderAt == ledger.end()) return out;
    const bool direct = !holderAt->second.has("Fields") && holderAt->second.get("AcroForm").isDictionary();
    const CosObject form = direct ? holderAt->second.get("AcroForm") : holderAt->second;

    std::set<long long> dropped;
    std::set<long long> visiting;
    // Whether the field at `number` stays -- writing it with fewer kids where some went.
    std::function<bool(long long, int)> keep = [&](long long number, int depth) -> bool {
        if (baked.count(number) != 0) {
            dropped.insert(number);
            return false;
        }
        const auto node = ledger.find(number);
        if (node == ledger.end() || depth > 64 || !visiting.insert(number).second) return true;
        const CosObject& kids = node->second.get("Kids");
        if (!kids.isArray()) return true;
        std::vector<CosObject> left;
        for (const CosObject& kid : kids.items()) {
            if (!kid.isReference() || keep(kid.reference().number, depth + 1)) left.push_back(kid);
        }
        if (left.size() == kids.items().size()) return true;
        if (left.empty()) {
            dropped.insert(number);
            return false;
        }
        out[number] = AnnotationOps::withEntry(node->second, "Kids", CosObject::makeArray(std::move(left)));
        return true;
    };

    CosObject newForm = form;
    const CosObject& fields = form.get("Fields");
    if (fields.isArray()) {
        std::vector<CosObject> left;
        for (const CosObject& field : fields.items()) {
            if (!field.isReference() || keep(field.reference().number, 0)) left.push_back(field);
        }
        if (left.size() != fields.items().size()) newForm = AnnotationOps::withEntry(newForm, "Fields", CosObject::makeArray(std::move(left)));
    }
    const CosObject& order = form.get("CO");
    if (order.isArray()) {
        std::vector<CosObject> left;
        for (const CosObject& field : order.items()) {
            if (!field.isReference() || dropped.count(field.reference().number) == 0) left.push_back(field);
        }
        if (left.size() != order.items().size()) newForm = AnnotationOps::withEntry(newForm, "CO", CosObject::makeArray(std::move(left)));
    }
    out[holder] = direct ? AnnotationOps::withEntry(holderAt->second, "AcroForm", newForm) : newForm;
    return out;
}

} // namespace rawpage::pdf::ops
