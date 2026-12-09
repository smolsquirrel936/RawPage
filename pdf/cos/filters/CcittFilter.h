// pdf/cos/filters/CcittFilter -- `/CCITTFaxDecode`. ISO 32000-1 7.4.6, ITU-T T.4 and T.6.
// Stage 2 T7.
//
// FIRST-PARTY, AND THAT IS FORCED RATHER THAN CHOSEN. The obvious library is libtiff, which is
// already in the tree -- but its fax decoder is reachable only through a `TIFF*` handle over a real
// or fabricated TIFF file, not as a function from bytes to bytes, and fabricating a TIFF header
// around every PDF image stream to borrow a decoder is more code than the decoder. So T.4 and T.6
// are implemented here, against the same code tables `corpus/ccitt.py` encodes with -- which is why
// the corpus generator carries an INDEPENDENT decoder of its own for its self-check: two
// implementations that agree because one was written by inverting the other prove nothing
// (CLAUDE.md convention 7).
//
// A scanned page is the most common thing a PDF reader is handed that is not text, so this is not
// an exotic path.
//
// -------------------------------------------------------------------------------------------
// THE THREE CODINGS `/K` SELECTS, and which have a corpus fixture
// -------------------------------------------------------------------------------------------
//   K  < 0   Group 4 (T.6, Modified Modified READ). Every row coded against the row above in pass,
//            horizontal and vertical modes. What real fax and scanner output uses.
//            → `corpus/ordinary/image-ccitt-g4.pdf`
//   K == 0   Group 3 one-dimensional (T.4, Modified Huffman). Every row independent.
//            → `corpus/ordinary/image-ccitt-g3.pdf`
//   K  > 0   Group 3 mixed: a one-dimensional row, then up to K-1 rows that are each 1-D or 2-D
//            according to a flag bit after the EOL. No fixture reached it until Stage 8 T1 (Stage 2's
//            I-06). → `corpus/export/images-every-kind.pdf`, the same drawing in Group 4 beside it
//
// -------------------------------------------------------------------------------------------
// `/BlackIs1` IS A POLARITY, AND ITS DEFAULT IS THE SURPRISING ONE
// -------------------------------------------------------------------------------------------
// The default is **false**, which means a BLACK pixel comes out as a **0** bit and white as 1 --
// the opposite of what "1 means ink" intuition suggests, and the opposite of what
// `corpus/ordinary/image-ccitt-g4.pdf` asks for (it sets `/BlackIs1 true`). Getting this backwards
// produces a perfect photographic negative, which looks like a colour-space bug and is not one.
//
// OUTPUT. One bit per pixel, packed MSB-first, **each row padded to a byte boundary** -- so a
// 1728-pixel row is 216 bytes and a 100-pixel row is 13, not 12.5 rounded somewhere later.
//
// DECODE ONLY until Stage 8 T7, which gave it its first caller: the optimizer's monochrome images are written in
// Group 4 (D8-14), by `ccittEncodeG4` below -- T.6's coding procedure over the same tables, held to an exact round
// trip with this decoder and with libtiff's (`Stage8-SaveExport-Testing-Guide.md` A-49). Group 4 only: nothing writes
// Group 3. The generic `encodeFilter(Ccitt, ...)` still refuses by name, because a `DecodeParms` alone does not say
// how many rows the samples hold, and Stage 2's A-18 asserts the filters' round trip over `isLossless`.

#ifndef RAWPAGE_PDF_COS_FILTERS_CCITTFILTER_H
#define RAWPAGE_PDF_COS_FILTERS_CCITTFILTER_H

#include "pdf/cos/filters/Filter.h"

namespace rawpage::pdf::cos::filters {

// Uses `parms.k`, `parms.columnsCcitt`, `parms.rows`, `parms.blackIs1` and `parms.byteAlign`.
//
// TOLERANT, in the same sense the rest of `pdf/cos/` is: a row that cannot be decoded ends the
// image rather than failing it, because the rows that DID decode are worth more than nothing --
// which is the whole argument `FlateFilter` makes about truncation, and the reason a damaged scan
// still shows its top half.
core::Result<Bytes> ccittDecode(std::string_view input, const DecodeParms& parms);

// Group 4 (`/K -1`) of `height` rows of `width` one-bit samples, packed MSB-first, each row padded to a byte -- what
// `ccittDecode` gives back. A sample is BLACK where its bit is 1 under `blackIs1` and 0 without it, so the stream
// decodes with that `/BlackIs1` to exactly these samples. Ends with an EOFB, padded to a byte. Refused: no pixels, or
// fewer samples than the rows hold.
core::Result<Bytes> ccittEncodeG4(std::string_view samples, int width, int height, bool blackIs1);

} // namespace rawpage::pdf::cos::filters

#endif // RAWPAGE_PDF_COS_FILTERS_CCITTFILTER_H
