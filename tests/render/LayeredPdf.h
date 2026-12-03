// tests/render/LayeredPdf -- a PDF whose pages hold, for every kind of layer membership, ONE BOX OF PAGE CONTENT AND ONE
// ANNOTATION on the same membership, side by side. Stage 8 guide I-01.
//
// The content box is the oracle: PDFium judges marked content's `/OC` itself, on screen and in print, under every view --
// so an annotation beside it is right exactly when it is drawn as its twin is, and nothing of ours is asked.
//
// Built here rather than in `corpus/`: it is a case's table, not a document anybody opens, and a corpus file costs a
// baseline a page for a picture no one reads. `corpus/export/flatten-annots.pdf` is the corpus's annotation on a layer.

#ifndef RAWPAGE_TESTS_RENDER_LAYEREDPDF_H
#define RAWPAGE_TESTS_RENDER_LAYEREDPDF_H

#include <QByteArray>

#include <string>
#include <vector>

namespace rawpage::layered_pdf {

// The groups, by object number: on; off in `/D /OFF`; print only; screen only -- the last two by a usage `/AS` applies.
inline constexpr long long kOn = 3, kOff = 4, kPrintOnly = 5, kScreenOnly = 6;

struct Row {
    const char* name;
    const char* membership;   // what both `/OC`s say
    bool widget = false;      // the annotation is a form field
};

inline const std::vector<Row>& rows()
{
    static const std::vector<Row> all = {
        {"on", "3 0 R"},
        {"off", "4 0 R"},
        {"print only", "5 0 R"},
        {"screen only", "6 0 R"},
        {"any on, by default", "<< /Type /OCMD /OCGs [3 0 R 4 0 R] >>"},
        {"all on", "<< /Type /OCMD /OCGs [3 0 R 4 0 R] /P /AllOn >>"},
        {"any off", "<< /Type /OCMD /OCGs [3 0 R 4 0 R] /P /AnyOff >>"},
        {"all off", "<< /Type /OCMD /OCGs [4 0 R 5 0 R] /P /AllOff >>"},
        {"one group in a membership", "<< /Type /OCMD /OCGs 4 0 R >>"},
        {"not", "<< /Type /OCMD /VE [/Not 4 0 R] >>"},
        {"and of not", "<< /Type /OCMD /OCGs [4 0 R] /VE [/And 3 0 R [/Not 4 0 R]] >>"},
        {"or", "<< /Type /OCMD /VE [/Or 4 0 R 6 0 R] >>"},
        {"a field, on", "3 0 R", true},
        {"a field, off", "4 0 R", true},
        {"a field, print only", "5 0 R", true},
        {"a field, screen only", "6 0 R", true},
    };
    return all;
}

inline constexpr double kPageHeight = 700.0;
inline double rowBottom(int row) { return 640.0 - 40.0 * row; }
inline constexpr double kContentLeft = 40.0, kAnnotLeft = 200.0, kBoxWidth = 30.0, kBoxHeight = 20.0;

// How the SECOND page holds its annotations (Stage 8 guide I-02): by reference; as direct dictionaries in its own `/Annots`;
// as direct dictionaries in an array object of its own; or in one the third page lists too. A field, which an AcroForm must
// name, is by reference in every one of them.
enum class Second { Referenced, Direct, OwnArray, SharedArray };

// Three pages with the same content: the first lists its annotations by reference, the second holds them as `second` says,
// and the third lists the first's again -- or the second's array.
inline QByteArray build(Second second = Second::Direct)
{
    const auto number = [](double v) { return std::to_string(static_cast<int>(v)); };
    std::vector<std::string> objects(1);   // [n] is object n
    const auto add = [&objects](std::string body) {
        objects.push_back(std::move(body));
        return static_cast<int>(objects.size()) - 1;
    };
    const auto stream = [](const std::string& dictionary, const std::string& data) {
        return "<< " + dictionary + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
    };
    objects.resize(3);   // 1 the catalog, 2 the pages: written last
    add("<< /Type /OCG /Name (On) >>");
    add("<< /Type /OCG /Name (Off) >>");
    add("<< /Type /OCG /Name (Print only) /Usage << /Print << /PrintState /ON >> /View << /ViewState /OFF >> >> >>");
    add("<< /Type /OCG /Name (Screen only) /Usage << /Print << /PrintState /OFF >> /View << /ViewState /ON >> >> >>");
    const int appearance = add(stream("/Type /XObject /Subtype /Form /BBox [0 0 30 20]", "0 0 1 rg 0 0 30 20 re f"));

    std::string content, memberships, byReference, direct, fields;
    for (std::size_t at = 0; at < rows().size(); ++at) {
        const Row& row = rows()[at];
        const int y = static_cast<int>(rowBottom(static_cast<int>(at)));
        const std::string name = "/M" + std::to_string(at);
        // A membership dictionary is indirect, as ISO 32000-1 8.11.3.2 has what `/Properties` names.
        const std::string membership = row.membership[0] == '<' ? std::to_string(add(row.membership)) + " 0 R" : std::string(row.membership);
        memberships += name + " " + membership + " ";
        content += "/OC " + name + " BDC 1 0 0 rg " + number(kContentLeft) + " " + std::to_string(y) + " 30 20 re f EMC\n";
        const std::string body = std::string("<< /Type /Annot ")
                                 + (row.widget ? "/Subtype /Widget /FT /Tx /T (f" + std::to_string(at) + ") " : std::string("/Subtype /Square "))
                                 + "/Contents (" + row.name + ") /F 4 /Rect [" + number(kAnnotLeft) + " " + std::to_string(y) + " "
                                 + number(kAnnotLeft + kBoxWidth) + " " + std::to_string(y + 20) + "] /AP << /N " + std::to_string(appearance)
                                 + " 0 R >> /OC " + membership + " >>";
        const std::string reference = std::to_string(add(body)) + " 0 R ";
        byReference += reference;
        direct += row.widget ? reference : body + " ";
        if (row.widget) fields += reference;
    }
    const int contents = add(stream("", content));
    const std::string inPage = "[" + byReference + "]";
    const bool array = second == Second::OwnArray || second == Second::SharedArray;
    const std::string held = second == Second::Referenced ? inPage
                             : array                      ? std::to_string(add("[" + direct + "]")) + " 0 R"
                                                          : "[" + direct + "]";
    std::string kids;
    for (const std::string& annots : {inPage, held, second == Second::SharedArray ? held : inPage}) {
        kids += std::to_string(add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 700] /Contents " + std::to_string(contents)
                                   + " 0 R /Resources << /Properties << " + memberships + ">> >> /Annots " + annots + " >>"))
                + " 0 R ";
    }
    objects[1] = "<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [" + fields + "] >> /OCProperties << /OCGs [3 0 R 4 0 R 5 0 R 6 0 R] "
                 "/D << /Order [3 0 R 4 0 R 5 0 R 6 0 R] /OFF [4 0 R] /AS ["
                 "<< /Event /View /OCGs [5 0 R 6 0 R] /Category [/View] >> << /Event /Print /OCGs [5 0 R 6 0 R] /Category [/Print] >>] >> >> >>";
    objects[2] = "<< /Type /Pages /Kids [" + kids + "] /Count 3 >>";

    std::string out = "%PDF-1.7\n";
    std::vector<std::size_t> offsets(objects.size());
    for (std::size_t n = 1; n < objects.size(); ++n) {
        offsets[n] = out.size();
        out += std::to_string(n) + " 0 obj\n" + objects[n] + "\nendobj\n";
    }
    const std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objects.size()) + "\n0000000000 65535 f \n";
    for (std::size_t n = 1; n < objects.size(); ++n) {
        std::string offset = std::to_string(offsets[n]);
        out += std::string(10 - offset.size(), '0') + offset + " 00000 n \n";
    }
    out += "trailer\n<< /Size " + std::to_string(objects.size()) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return QByteArray(out.data(), static_cast<qsizetype>(out.size()));
}

} // namespace rawpage::layered_pdf

#endif // RAWPAGE_TESTS_RENDER_LAYEREDPDF_H
