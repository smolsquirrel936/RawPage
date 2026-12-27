
## 2026-09-05T16:34:03Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 198
- **Reason** Stage 2 T17: the first capture. PDFium 153.0.8009.0, font bridge installed with I-13 base-14 decline in place.

## 2026-09-06T07:58:12Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 3 (filtered on `forms-acroform`)
- **Reason** I-21: widget annotations now rasterize. PDFium draws every annotation except /Subtype /Widget from FPDF_RenderPageBitmap; widgets need FPDF_FFLDraw and a form-fill environment, which the facade never created. The previous baselines recorded this file -- whose whole purpose is AcroForm widgets with appearance streams -- as its labels and eleven blank spaces. Found by the user in the M-03 walk, beside Acrobat.

## 2026-09-14T09:57:58Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 24 (filtered on `signed/`, `ordinary/rotate-inherited`, `ordinary/hybrid-xrefstm`)
- **Reason** Stage 3 T1: six corpus files added (corpus/signed/ four, ordinary/rotate-inherited.pdf, ordinary/hybrid-xrefstm.pdf). Additions only -- no existing baseline is regenerated, and the filter names only the new files.

## 2026-09-18T18:39:48Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 9 (filtered on `cropbox-margins`, `dests-named`, `ordinary/transitions`)
- **Reason** Stage 4 T1: three corpus files added (ordinary/cropbox-margins.pdf, ordinary/dests-named.pdf, ordinary/transitions.pdf). Additions only -- no existing baseline is regenerated, and the filter names only the new files.

## 2026-09-29T12:29:04Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 84 (filtered on `compare/`, `columns-`, `table-ruled`, `rtl-text`, `cjk-vertical`, `hyphenated`, `text-tounicode`, `cjk-readable`, `search-classes`, `text-900`)
- **Reason** Stage 5 T1: 27 corpus files added (ordinary/columns-two, columns-three, table-ruled, rtl-text, cjk-vertical, hyphenated, text-tounicode, cjk-readable, search-classes, text-900, and the 17 files of compare/). Additions only -- no existing baseline is regenerated, and the filter names only the new files.

## 2026-10-04T17:20:24Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 54 (filtered on `annots-900`, `annots-direct`, `annots-every-type`, `annots-flags`, `annots-no-ap`, `annots-report-v1`, `annots-rotated`, `annots-threads`, `annots-unknown-keys`, `ordinary/attachments`, `measure-scale`)
- **Reason** Stage 6 T1: 11 corpus files added (ordinary/annots-every-type, annots-no-ap, annots-threads, annots-flags, annots-rotated, annots-direct, annots-unknown-keys, annots-900, attachments, measure-scale, annots-report-v1). Additions only -- no existing baseline is regenerated, and the filter names only the new files. Every image was looked at in a scratch capture first.

## 2026-10-08T07:12:19Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 31 (filtered on `appearance/`)
- **Reason** Stage 6 T8: the first capture of the appearance baselines (guide A-64, D6-6) -- 31 cases of tests/golden/AppearanceCases: every drawing kind, every line ending, dashes, blends, opacity, clouds, ink, text markup, the caret and notes, free text, a turned page and NoRotate. Additions only -- no corpus baseline is regenerated. Each image was looked at before it was kept -- and one, polyline-endings, was NOT kept (the next entry). (The count was first written here as 33 by mistake and corrected in the same change: 31 cases exist.)

## 2026-10-08T07:13:46Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 1 (filtered on `polyline-endings`)
- **Reason** Stage 6 T8: polyline-endings recaptured -- its first capture was looked at and found to have NO endings: the case spec never set /LE (a defect in the spec, caught by looking, never kept).

## 2026-10-09T08:11:38Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 8 (filtered on `stamp`)
- **Reason** Stage 6 T10: the first capture of the STAMP appearance baselines (guide A-75, D6-16) -- 8 new cases of tests/golden/AppearanceCases: every one of ISO 32000-1 Table 181's fourteen standard stamps, three to a page (stamps-standard-1 … 5), two dynamic stamps with their baked lines (stamps-dynamic), a stamp turned 30 degrees and one turned 90 (stamps-turned), and an image stamp with an alpha ramp over the band (stamp-image). Additions only -- no corpus baseline and none of T8's 31 is regenerated. Each image was looked at before it was kept.

## 2026-10-12T11:12:33Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 1 (filtered on `file-attachments`)
- **Reason** Stage 6 T11: the first capture of the file attachment appearance baseline (D6-17) -- 1 new case of tests/golden/AppearanceCases, file-attachments: a blue pushpin at 16 x 24, a red one at twice that, and a green paper clip, each carrying a file as annot.attachFile makes one. Additions only -- no corpus baseline and none of T8's or T10's appearance baselines is regenerated. The image was looked at before it was kept.

## 2026-10-13T22:35:58Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 2 (filtered on `measure-`)
- **Reason** Stage 6 T12 (D6-14): two new appearance cases -- a distance, a dimension callout on leader lines, a perimeter and an area, each drawing its reading -- each looked at in a scratch root before it was kept

## 2026-10-16T13:06:28Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 3 (filtered on `redaction-marks`, `redaction-overlay`, `sounds`)
- **Reason** Stage 6 T14 (D6-25, D6-18): new appearance cases -- redaction marks, their /RO overlay, and the sound icons; no existing baseline touched

## 2026-10-28T22:30:23Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 99 (filtered on `assembly/`)
- **Reason** Stage 7 T1: the assembly corpus (Stage7-Assembly-Plan.md 5.2), captured after Stage 7 guide I-01's fix; every page looked at in a scratch capture first

## 2026-11-22T16:36:44Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 9 (filtered on `decoration/`)
- **Reason** Stage 7 T14: first capture of the decoration baselines -- headers, footers and Bates numbers written through the sink (guide A-98); each looked at before it is kept
- **Looked at, all nine, before they were kept:** `align-six` -- the six areas at 18 pt from the sides and 14 pt from the top and
  bottom; `size-large` -- 24 pt centred 8 pt from the top; `colour-underline` -- red, underlined, `<<page>> / <<count>>` as
  `1 / 1`; `edges` -- each distance its own; `rotated-90` and `rotated-270` -- the header across the top and the footer at
  the bottom right of the page AS SHOWN, upright; `shrink` -- the content scaled between the bands, clear of both lines;
  `cjk` -- Han, kana, Hangul and Latin in one line; `bates` -- `GOLD-000042-A` at the bottom right. Additions only: no
  corpus or appearance baseline regenerated.

## 2026-11-23T02:14:24Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 8 (filtered on `watermark-`)
- **Reason** Stage 7 T15: the first watermark baselines (guide A-99), each looked at before it is kept
- **Looked at, all eight, before they were kept:** `diagonal-behind` -- grey DRAFT turned 30 degrees, hidden wherever the
  black bars and the grey band are drawn over it; `front-red` -- red COPY turned -20 degrees, half opaque, over the bars;
  `anchor-offset` and `anchor-bottom-right` -- 18 pt TL and BR 12 points in from the top-left and bottom-right corners;
  `image-tiled` -- the gradient tiled 10 points apart from the centre, red to blue across, its alpha fading downward, over
  the bars at 70 %; `image-turned` -- twice its size, turned 90 degrees counter-clockwise at the bottom-right corner, its
  left (red) edge at the bottom; `page` -- the frame, square and line turned 15 degrees at 60 %, the square darker over
  the black bar (one transparency group); `rotated-page` -- a page turned 90, TOP across the top as shown, upright.
  Additions only: no corpus, appearance or T14 decoration baseline regenerated.

## 2026-11-23T07:01:19Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 8 (filtered on `imposition-`)
- **Reason** Stage 7 T16 (D7-46, guide A-104): first capture of the eight imposition cases -- marks, colour bar, frames, labels, gutters, a turned back, creep, n-up down and reversed, pages turned by /Rotate

## 2026-11-23T07:04:10Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 8 (filtered on `imposition-`)
- **Reason** Stage 7 T16 (D7-46, guide A-104): first capture of the eight imposition cases -- marks, colour bar, frames, labels, gutters, a turned back, creep, n-up down and reversed, pages turned by /Rotate; the label at the sheet's bottom edge, the crop ticks stopping short of it
- **The capture above (07:01:19Z) was looked at and NOT kept**: in `booklet-marks` a crop tick below the left page ran
  through the first letter of the sheet label. The plan was changed (the label on a band at the sheet's bottom edge, the
  ticks below the pages stopping short of it) and every case captured again here.
- **Looked at, all eight, before they were kept:** `booklet-marks` -- a blank and C05-0001, the page against the fold,
  crop marks at the blank's corners too, registration marks at the four mid-margins, the colour bar top right, the label
  clear of every tick; `booklet-back-turned` -- C05-0002 upside down in the RIGHT cell and the label upside down at the
  top right, the whole side half-turned; `booklet-creep` -- C17-0012 and C17-0009 each pushed 24 points toward the fold and
  clipped at it; `4up-gutter` -- C07-0005 ... 0007 across with a 12-point gutter, the fourth cell empty, its marks those of
  its row and column; `9up-down-reversed` -- C09-0001 at the top right, columns read top to bottom from the right;
  `2up-turned-pages` -- H-0003 (`/Rotate` 90) reading downward and H-0004 (`/Rotate` 180) upside down, each as a reader
  shows it, framed at its CropBox; `16up-bar` -- C17-0001 ... 0016 across, the registration marks and the colour bar;
  `6up-landscape` -- C07-0001 ... 0006 in 3 x 2 and the label. Additions only: no corpus, appearance or earlier
  decoration baseline regenerated.

## 2026-12-03T08:29:17Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 135 (filtered on `export/`)
- **Reason** Stage 8 T1 (D8-34, guide A-14): first capture of the twenty-seven export fixtures, every page looked at in a scratch root before it was kept; additions only

## 2026-12-23T03:18:05Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 8 (filtered on `summary-`)
- **Reason** Stage 8 T17 (D8-29, guide A-94): the comments summary's eight cases, first capture -- each looked at before it was kept

## 2026-12-23T03:19:53Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 2 (filtered on `summary-comments-only`)
- **Reason** Stage 8 T17 (D8-29, guide A-94): a run of code points cut between whole tokens, never inside one -- recaptured, looked at

## 2026-12-23T23:03:53Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 9 (filtered on `export/paper`)
- **Reason** Stage 8 guide I-57, I-58, I-62, I-63 (M-06): first capture of export/paper.pdf's three pages, each looked at before it was kept; additions only

## 2026-12-27T05:52:11Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 78 (filtered on `forms/`)
- **Reason** Stage 9 T1 (D9-38, guide A-02): first capture of the twenty-five form fixtures, every page looked at before it was kept; additions only

## 2026-12-27T05:54:11Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 6 (filtered on `forms/hierarchy`)
- **Reason** Stage 9 T1 (D9-38, guide A-02): hierarchy.pdf's inherited-DA fields drawn in their /DA's blue; looked at before it was kept

## 2026-12-27T05:55:35Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 3 (filtered on `forms/fields-200`)
- **Reason** Stage 9 T1 (D9-38, guide A-02): fields-200.pdf's combo boxes and radio group captioned for the walk; looked at before it was kept

## 2026-12-27T05:57:02Z

- **PDFium** 153.0.8009.0
- **Images regenerated** 3 (filtered on `forms/barcode`)
- **Reason** Stage 9 T1 (D9-38, guide A-02): barcode.pdf's field captioned; looked at before it was kept
