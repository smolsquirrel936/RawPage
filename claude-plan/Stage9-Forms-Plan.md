# Stage 9 — Forms · Execution Plan

> **What this document owns.** The **execution order** of Stage 9 and the **Stage-9-local design choices** that no
> other document decides. It owns no product facts. Every stack, layering, key-binding and verification fact is
> cross-referenced to its owner and never restated as a new decision:
>
> | For… | Read |
> |---|---|
> | The Stage 9 objectives, components, key bindings handled, settings keys, exit criteria and deferrals | [`Implementation-Plan.md` § Stage 9](./Implementation-Plan.md#stage-9--forms) |
> | The capabilities: form preferences and display (§6.1), creating fields (§6.2), field properties (§6.3), tab order (§6.4), data and lifecycle (§6.5) | [`Features.md` §6](./Features.md#6-forms) |
> | The authoritative key bindings — the *Forms — Design* and *Forms — Fill* tables, and the Global `Ctrl+Shift+I` | [`Features.md` §8](./Features.md#8-key-bindings-authoritative-reference) |
> | The layering rule, mutation-through-commands, the licence allowlist, the PDFium pin (V8 and XFA off), risks **A2** and **R4** | [`Tech-Stack-Plan.md` §3.3, §4.2, §5, §8.2, §10](./Tech-Stack-Plan.md); `cmake/PdfiumAssert.cmake` (PA-4) |
> | What each file is for, and flows **D** (a mutation) and **F** (save and recovery) | [`Architecture-FileMap.md` §3, §5](./Architecture-FileMap.md) |
> | Flattening a field from its own appearance, and printing | [`Stage8-SaveExport-Plan.md` D8-11, D8-24](./Stage8-SaveExport-Plan.md) |
> | Drawing text in any script, embedded as a subset | [`Stage8c-Scripts-Plan.md` D8c-1 … D8c-8](./Stage8c-Scripts-Plan.md) |
> | Form fields with inserted pages, deferred | [`Deferred-Work.md` → DW-5](./Deferred-Work.md) |
> | How Stage 9 is verified | [`Stage9-Forms-Testing-Guide.md`](./Stage9-Forms-Testing-Guide.md) — written from this plan, **before** the code |
>
> **Status:** ⚪ **DRAFT, written 2026-12-27 on `85f8015`, after Stage 8b's sign-off and before any Stage 9 code.
> §0's eight questions were put to the user as proposals.** **§0 ANSWERED 2026-12-27: Q1, Q2, Q3, Q5, Q6, Q7 and Q8 approved as proposed (Q1 after the user asked why a form needs JavaScript at all, and chose an engine now over none, or none until a later stage); Q4 answered otherwise -- no split, one sign-off after T19, Stage 11 after the whole stage; nothing open.** A row resting on an answer is
> marked ✅. T1 may start. This file is a plan, not a progress log: Stage
> 9's live status, task by task and deviation by deviation, will be the **Stage 9 status block in
> [`Implementation-Plan.md`](./Implementation-Plan.md#stage-9--forms)**, which is the authority.
>
> **Label scoping, because five namespaces collide across stages.** `T1`…`T19` here are **Stage 9** tasks and are
> unrelated to any earlier stage's; this document writes "Stage 9 T4" wherever the stage is not already obvious. `D9-n`
> are this stage's decisions, distinct from `Tech-Stack-Plan.md`'s `D1`…`D10` and from `D2-n` … `D8c-n`. `A1`…`A7` are
> **risks** (`Tech-Stack-Plan.md` §3.3) and `R4` is a project risk (its §10); `A-nn` are **test cases**
> (`Stage9-Forms-Testing-Guide.md` §5). `O3` is an open decision (`Implementation-Plan.md` §8). `Q1`…`Q8` are this plan's
> §0 questions. An `I-nn` or an earlier `Q` is always cited here with its stage.

---

## 0. Decisions this draft needs from you before T1 — eight, all answered 2026-12-27

Each is argued in §3. None can be settled from the documents alone: each adds a dependency, moves a capability or a
component between stages, changes a chord, or changes what a filled form looks like to another program.

| # | The question | This draft proposes | Why it is yours |
|---|---|---|---|
| **Q1** ✅ | **What runs a form's JavaScript?** `Features.md` §6.5 promises the common Acrobat surface (`this.getField`, `event.value`, `AFNumber_Format`, `AFDate_Format`, `app.alert`) as a sandboxed subset. **The pinned PDFium has no JavaScript engine** — PA-4 (`cmake/PdfiumAssert.cmake`) asserts the build without V8 — and `Tech-Stack-Plan.md` names none. Real forms run arbitrary script inside calculate, format, keystroke and validate actions — loops, functions, regular expressions — so the subset is in the *host objects*, not in the language | **QuickJS-ng 0.16.1** (vcpkg port `quickjs-ng` at the pinned baseline, `MIT AND Unicode-3.0`; **0.19.0 with one patch of ours since 2026-12-31**, the overlay port `tools/ports/quickjs-ng`, by the user's decision at Stage 9 guide I-08 -- `Tech-Stack-Plan.md` §6 owns the version), linked **PRIVATE into `rawpage_core`** behind `core/forms/FieldScript`, its `libc` feature (the `std` and `os` modules: files, processes, sockets) **off**. One runtime per document, with a memory limit and an interrupt budget (**D9-13**); the scripts see only the objects a table declares (**D9-14**), and any other member is **blocked and reported**. The AF library is first-party C++ the scripts call (**D9-15**). Consequences: `license-audit`'s allowlist gains the whole expression `MIT AND Unicode-3.0`; `core/`'s pure-computation allowlist (`Tech-Stack-Plan.md` §4.2, `tools/layer-lint/rules.json`'s `core` note, `CLAUDE.md`) gains QuickJS-ng; a tenth and eleventh fuzz target (**D9-37**). **Alternatives:** Duktape 2.7.0 (MIT, ES5.1, no release since 2022); a first-party interpreter (a second hostile-input parser of a whole language); **no engine** — only a script that is exactly one AF call is honoured and every other script reported, which fills most generated forms and fails most government ones | A new linked dependency, a layer rule widened, and the stage's largest security surface. The roadmap's *"sandboxed and enumerated"* is kept either way; what differs is whether the enumeration is of objects (QuickJS-ng) or of a language (first-party) |
| **Q2** ✅ | **Who edits a field while it is filled, and who draws it?** PDFium has an interactive form-fill API (`FORM_OnChar`, `FORM_OnLButtonDown`, …) that changes **the engine's own copy** of the document. That copy is not the one Save writes, and nothing it changes passes through `CommandJournal` | **RawPage's own editors over the page, and RawPage's own appearances.** `ui/viewer/FormOverlay` puts one Qt editor over the focused widget; every committed value is a **`SetFieldValuesCommand`** through the journal (undoable, recoverable, D9-4); `pdf/ops/FieldAppearanceBuilder` writes the field's `/AP` (D6-6 extended to widgets, **D9-7**); PDFium only draws, through the read-only form handle that exists since Stage 2 I-21. **`pdf/render/PdfiumFormFill` is not built** (⤵, folded into `PdfiumDocument`, which already holds the handle and draws with `FPDF_FFLDraw`). Consequences: what a filled field looks like in every reader is **RawPage's appearance**, not Acrobat's; a value appears in the page's pixels after the reload D6-2 already does (`DW-4`'s edit-to-pixels, 161–201 ms since the 512-pixel tiles), and the overlay keeps drawing the committed value until then (**D9-8**) | Removes a component the roadmap and the file map list, and decides how every filled form looks outside RawPage. The alternative keeps PDFium's look and gives up undo, recovery and the one write path for filling |
| **Q3** ✅ | **What a form may do beyond its own fields, before Stage 10's `TrustPolicy` exists.** `core/security/TrustPolicy` (*"whether this document may reach the network, run JavaScript, open a file, or submit a form"*) is Stage 10's file, and Stage 10 may run beside this one. A form's buttons can submit to a URL, launch a file, import data from a path the document names, open a URL, play media, run a menu item | **(a) Form scripts run by default** (`javascript/enableFormScripts` true), inside the sandbox, which by construction reaches nothing outside the document; a blocked call is reported (`javascript/warnBlockedScript`). **(b) Nothing that leaves the document is carried out in Stage 9**: *submit* validates the required fields, reports what is missing, and otherwise offers **Export Data…** with the format the submit names — the data the submission would have sent, saved by the person — but **sends nothing**; *launch*, *import data from a path the document names* and a script's `app.launchURL` are reported, not run; a *URI* action follows Stage 7's rule for links (D7-35(h)). **(c) *Distribute a form read-only except for its fields* moves to Stage 10** — it is a permission written by encryption. **(d) *Play media* stays with Stage 16** (`core/media`). **(e) *Run a menu item*** runs only the named actions an enumerated table maps to `ActionId`s (page navigation, print, find), others reported (**D9-20**). HTTP submission, with `TrustPolicy`'s network permission, becomes **Stage 10's** | Narrows `Features.md` §6.3's actions (*submit a form*, *open a file*, *play media*) and §6.5 (*distribute*) for this stage and moves three of them to Stage 10 and 16. The alternative is to build a trust decision here that Stage 10 then owns, or to submit over the network with a per-submit confirmation and QtNetwork linked now |
| **Q4** ✅ *(otherwise)* | **The stage is large, and Stage 11 waits on it** (`Implementation-Plan.md` §3: 11 needs 9 and 10). Filling, scripts and data are what a person meets first; design, recognition, barcodes and XFA are what an author meets | **One plan, one guide, nineteen tasks, and a SIGN-OFF CHECKPOINT after T12**: T1 … T12 (the corpus, the engine, the model, appearances, filling, scripts, calculation, actions, data, flatten, print, `DW-5`) signed off as **Stage 9a**; T13 … T19 (Design mode, the tools, properties, tab and calculation order, signature and barcode fields, recognition, XFA) as **Stage 9b**. **Stage 11 waits on 9b** (it signs the signature fields T16 creates). Stage 10 is unaffected<br>**ANSWERED 2026-12-27, NOT as proposed:** *"no need to split. I'll finish the whole stage 9 before stage 11"* -- **one sign-off, after T19**; Stage 11 starts after the whole of Stage 9, which is `Implementation-Plan.md` §3's graph as it stands (9 → 11), so it does not change. **T12 is kept** as a reading through the product halfway (A2 through the shipped overlay, CI over ten fuzz targets) and the point from which the filling walks are walkable, **with no sign-off** | Changes the dependency graph, as Stage 7's Q3 and Stage 8's Q6 did |
| **Q5** ✅ | **Barcode fields need an encoder for PDF417, QR and Data Matrix.** Each is a few hundred to a thousand lines of error correction and placement; a mistake is invisible to the eye and fatal to a scanner | **zxing-cpp 2.3.0** (vcpkg port `nu-book-zxing-cpp`, **Apache-2.0**, already on the allowlist), linked **PRIVATE into `rawpage_ops`**, its writer only, as HarfBuzz's subsetter is (Stage 8 Q3). The field is **Acrobat's shape** — a text field carrying `/PMD`, its value made by a calculate script over the fields it encodes — and its appearance the symbol drawn as filled rectangles (**D9-33**). Its reader is used **by the tests only**, over PDFium's raster of our appearance. **Alternatives:** first-party encoders; or **no barcode field this stage** (the roadmap's *"all eight field types"* narrowed to seven) | A new linked dependency, and an exit criterion's reach |
| **Q6** ✅ | **`DW-5`: form fields with pages inserted into an open document.** Deferred by you at Stage 7 T10 (*merge only*), unassigned. The union of a payload's fields into an open document's `/AcroForm` is form-model work, which this stage builds | **Take `DW-5` as part of T11**: *Insert Pages*, *Replace Pages*, a paste and a drag between windows bring their pages' fields, a name the document already uses **renamed** by D7-16's rule (never merged on purpose — in an open document a shared name would share a value the person never chose), and the command's undo takes them out (**D9-25**) | Takes a deferred item, which only you assign (`Deferred-Work.md` rule 2) |
| **Q7** ✅ | **The chords cannot all be reached as §8 writes them.** `Ctrl+Alt+F` (*enter / leave Form Design mode*) is a *Forms — Design* row only, and that context exists only once Design mode is on, so the chord cannot enter it — Stage 6's Q1 problem, for the arming chords. `Ctrl+Alt+G` (*toggle field highlighting*) is reachable only with a field focused or in Design mode. And neither forms context falls back to the Viewer, so in Design mode `Ctrl+=` does not zoom | **(a) Viewer gains `Ctrl+Alt+F` and `Ctrl+Alt+G`**, the same commands — `Ctrl+Alt+F` thereby becomes the **thirteenth Write-mode collision** (Write mode's *Prevent Further Edits* overrides a Viewer chord; `Features.md` §8's count). **(b) *Forms — Design* and *Forms — Fill* resolve through the Viewer**, as *Annotation tools* does (D6-9): `keyContextFallback` gains them. **(c)** §8's *arrows / `Ctrl+`arrows* and *`Ctrl+Shift+`arrows* rows in *Forms — Design* become the minted actions `form.nudge` and `form.resize` (no new chord) (**D9-39**) | Changes the authoritative key tables and the collision count that is quoted across the document set |
| **Q8** ✅ | **In which order do calculations run?** The roadmap says *"a topological sort of the field dependency graph"*. Every other reader runs them in the document's own **`/CO`** array (ISO 32000-1 §12.7.3, Table 218), so a form whose `/CO` disagrees with its dependencies computes differently in RawPage than everywhere else | **Run them in `/CO` order, as written** — a form computes the same in RawPage as in Acrobat and Firefox. The dependency graph is still built, and is what **warns** (`forms/warnCalcOrder`) when `/CO` runs a field before one it reads, what **reports a cycle by name** (never iterated to a fixed point) and a reference to a missing field, and what the calculation-order dialog **offers** as *Order by dependencies*, written into `/CO` as a command. A new calculated field is placed in `/CO` at its topological position (**D9-18**) | Changes an algorithm the roadmap states, and how an existing form computes |

**Not asked, because the documents already decide it:** export of form data is this stage's and not Stage 8's
(`Stage8-SaveExport-Plan.md` §0's note); flattening extends D8-11 rather than replacing it (`Implementation-Plan.md`
§ Stage 9's status); **dynamic XFA gets honest reporting only** (R4, `O3`, the roadmap's deferrals); barcode *decoding*
in the product is a roadmap deferral; reader-extension rights are a roadmap deferral; signing a signature field is
Stage 11's; an encrypted document is not edited until Stage 10 (D2-6, D3-7), so its form is filled nowhere this stage
and its fields are read from the engine only, as its annotations are (Stage 6).

---

## 1. What Stage 9 is actually for

Stages 6 to 8 let a person mark up, reorganize and export a document. **Stage 9 lets them fill one in and make one**,
and it is the first stage where **a document carries code** that RawPage runs.

Six things get permanently harder if this stage gets them wrong.

1. **A filled value must look the same in every reader.** A field's value is drawn from its appearance stream; a value
   written without one shows nothing, or shows the old value, in a reader that does not regenerate it. → **D9-7**'s
   appearances, judged by PDFium, `pypdf`, Acrobat and Firefox (guide §3.2).
2. **A form's scripts are hostile input.** A government form's calculate script and an attacker's are the same kind of
   object. → **Q1**, **D9-13**'s budgets, **D9-14**'s table: nothing outside it is reachable, and what is refused is said.
3. **Filling is editing.** Every value a person commits, and every field a script recalculates because of it, is one
   command — so `Ctrl+Z` undoes a keystroke's cascade, and a crash loses nothing that was committed. → **D9-4**: the
   journal replays *values*, never scripts, so recovery does not depend on a script's clock.
4. **Data leaves in formats other programs judge.** An FDF Acrobat cannot import, a CSV Excel splits wrongly, is a lost
   afternoon of typing. → **D9-21**, judged by Acrobat-shaped fixtures, Python's own `csv` and XML parsers, and Acrobat
   (guide M-05).
5. **A form RawPage makes is filled in other readers.** The author's test of a form is someone else filling it in
   Acrobat or a browser. → guide M-08, never our own reader agreeing with itself.
6. **Recognition must be measured on forms whose fields are known.** "Looks usable" on the page a person checked is how
   a recognizer that misses every check box ships. → guide §3.4's bars, **fixed in this plan before the code**.

**What Stages 8 and 8c should change about how this stage is built** (`Stage8-SaveExport-Testing-Guide.md` §8,
`Stage8c-Scripts-Testing-Guide.md` §8):

- **An oracle that is our own code agrees with itself.** Every family of output has an oracle that is not RawPage:
  PDFium's own reading of the form, `pypdf`, `qpdf`, Python's `csv` and `xml.etree`, zxing-cpp's reader, Acrobat,
  Firefox (**D9-38**).
- **Acrobat answers differently for a file whose `/ID` it has seen** (Stage 8c guide I-06): a walk in Acrobat is made on
  a file RawPage wrote for that walk, never on an edited copy of an earlier walk's file.
- **A fuzz target no workflow runs finds nothing** (Stage 7 guide I-09): both new targets go into `ci.yml` and
  `fuzz-soak.yml` in the task that adds them.
- **A dialog that opens on a default every time needs its key** (Stage 8's D8-33 amendments): each of this stage's
  dialogs that remembers a choice declares its key in the task that builds it.
- **Walk early**: each manual case is scheduled at the task that makes it walkable (guide §6).
- **A decision made during a walk gets a `D9-n` row the day it is made.**
- **Both presets, the UI binary whole**, and no planted control beside another preset's build.

---

## 2. Inherited ledger — what exists on 2026-12-27

Each figure was **re-measured on 2026-12-27** on `85f8015` unless it says otherwise.

| Fact | State at the end of Stage 8 | Consequence for Stage 9 |
|---|---|---|
| The suite | **2780/2780** on `x64-release` (868 s), six named skips (the named run of 2026-12-27, `CLAUDE.md`); CI run **52046741868** on `f713867`, green on every job (Windows 2780/2780, ASan + UBSan 1530/1530, libFuzzer nine targets, Gates 162/162). The tree since is documents only | Stage 9 adds to a green suite |
| `mutation-lint` | *"clean -- 45 command(s) … 45 table row(s); 377 test file(s) scanned"* | **D9-1**: 54 at T19 |
| `layer-lint` | *"clean -- 1084 files, 12633 includes"*; **15 escapes** (`--explain`) | **No new waiver planned**: every file Stage 9 writes is written by `pdf/`, or by `core/settings/` (the auto-complete history), or is an export through `pdf/` |
| `i18n-lint` | *"clean -- 679 files, 2 catalog(s), 0 waiver(s)"* | Two families (§3.9). **The catalog family is `forms.`, the action ids `form.`** — Stage 5 guide I-08's rule keeps them apart |
| `ActionRegistry` | **404 declared, 254 registered, 150 unregistered** (`rawpage.exe --list-actions`). **Declared and registered by nothing: all thirty `form.*` actions** (`form.designMode` … `form.showFieldTooltip`, `core/cmd/ActionId.def` §6) **and `pane.fields`** (`Ctrl+Shift+I`) | Stage 9 registers all thirty-one, mints what a surface needs (§4), and **`form.flatten` registers onto Stage 8's command** (D9-23) |
| Key bindings | `KeyBindingDefaults.def` holds both forms tables. **`Ctrl+Alt+F` is bound in *Forms — Design* and in Write mode only**; `Ctrl+Alt+G` in the two forms contexts only; neither forms context has a fallback (`keyContextFallback`: *Annotation tools* → Viewer alone, D6-9). The arrow rows of *Forms — Design* have no action | **Q7** |
| The ribbon | *"9 tabs, 49 groups, 231 controls"* (`ribbon-validate`); the **Forms** tab's five groups and twenty controls are all on unregistered actions | Each lights up with its task |
| `core/settings` | **106 rows** in `SettingsKeys.def` (83 `RAWPAGE_SETTING`, 23 `_RANGED`); **none of the roadmap's ten forms and JavaScript keys** | **D9-36** |
| What reads a form today | `pdf/ops/AnnotationReader` reads every widget as an annotation (`AnnotationSubtype::Widget`) and, since Stage 8 T6, its field's full name and type (`WidgetFacts`) for flattening; `pdf/ops/SignatureFields` counts and lists signed signature fields (Stage 7 T6, Stage 8 T4); PDFium's `FPDFAnnot_GetFormFieldName`/`Value` feed search (Stage 5 D5-12); **`PdfiumDocument` holds a read-only form handle and `PdfiumRasterizer` draws widgets with `FPDF_FFLDraw`** (Stage 2 I-21), fields alone when comments are off (Stage 8 T13). **No first-party model of fields, values, options, scripts, `/CO` or `/Tabs` exists** | **T3** |
| Writing a widget | Nothing writes a field. `pdf/ops/AppearanceStreamBuilder` writes every annotation appearance RawPage makes (D6-6) through `pdf/ops/TypedTextWriter`, in any script a face covers (Stage 8c) | **T4**: widgets through the same emitter |
| Flattening | `FlattenContentCommand` bakes a field from **its own** appearance; **refuses a form whose `/NeedAppearances` is true**, leaves a field with no appearance and names it, never flattens a signature field (D8-11) | **D9-23**: the refusal lifted by building appearances |
| Printing | `file.print` draws bands of pixels; `RenderFlags::FormFields` decides whether widgets are drawn (D8-24) | **D9-24**: with, without, or fields alone |
| Exchange | `core/doc/Fdf` (the model), `pdf/ops/FdfCodec` (FDF over `pdf/cos/`), `core/doc/XfdfCodec` (XML over `QXmlStreamReader`, no document type declaration) — **annotations only** (D6-20, D6-40) | **D9-21**: fields join the same model |
| Copying pages | `ObjectGraphCopier::Options::fields` copies widgets and their field nodes for a NEW document (merge, extract, split); inserts and pastes leave widgets behind and say so (D7-38, `DW-5`) | **Q6** |
| Structure | `core/doc/TagTree` read first-party (Stage 7 T18) | Tab order *by structure* (D9-31) |
| Grid and snap | `core/Snap.h`, `ui/viewer/GridGuideLayer` (Stage 4 T8, D4-6) | Field placement snaps through them (D9-28) |
| Conformance | 54 rules since Stage 9 guide I-02 (51 when this plan was written) and 11 named as unchecked (`pdf/ops/ConformanceRules.def`), among them `fieldAppearance`, `needAppearances` and `forbiddenAction` (a JavaScript action is forbidden in PDF/A) | A form RawPage writes is checked by them; no rule changes |
| `corpus/` | **210 files**; `golden-update --check-manifest`: *"152 with baselines and 58 excluded with a reason"*. Forms: **`ordinary/forms-acroform.pdf`** (one page — single-line, multiline and password text, two check boxes, a three-button radio group, a combo box, a list box and a push button, each with an appearance) and **`export/flatten-fields.pdf`**; two conformance fixtures. **No form with a calculation, a format, a script, a hierarchy of names, `/CO`, `/Tabs`, more than one page, `/NeedAppearances`, a barcode, an unsigned signature field, XFA, or more than ten fields; no form data file** | **T1** (§5.2) |
| Fuzz targets | **Nine** | **D9-37**: eleven |
| The engine | PDFium **153.0.8009.0**, the plain build — **V8 and XFA off**, asserted by PA-4 | PDFium runs no form script and reads no XFA: both are first-party (Q1, D9-35) |
| Dependencies | At the pinned baseline `94a5411`: **`quickjs-ng` 0.16.1** (`MIT AND Unicode-3.0`; feature `libc`) and **`nu-book-zxing-cpp` 2.3.0** (`Apache-2.0`) exist; neither is declared. `MIT AND Unicode-3.0` is **not** on the allowlist as a whole expression (`Unicode-3.0` and `MIT` are, separately) | Q1, Q5; P-1 |
| Qt modules | Six linked (`Core`, `Gui`, `Multimedia`, `Svg`, `Widgets`, `PrintSupport`); `Network` allowed and not linked | No module added (Q3(b)) |
| The rig | Acrobat **26.3.22110** (without the Pro tools); Firefox **161.0** (pdf.js, which fills AcroForms and runs their scripts); SumatraPDF (draws forms, fills none); Word, Excel and PowerPoint 16.0; Python 3.13.9 with `pypdf` in the user site; `qpdf` 11.9.1 and veraPDF in the scratchpad (user-approved); **no physical printer** (Stage 8's P-3) | §7 |
| Open issues carried | Stage 8 guide **I-14**, **I-31** (S3); Stage 7 guide **I-19**, **I-39** (S3); Stage 4 guide **I-07** (`DW-1`); `DW-2`, `DW-4`, `DW-5`; Stage 8's **M-07** and Stage 7's **M-04**, both waiting on a printer | **`DW-5` is this stage's if Q6 is approved**. None other is. Stage 9 starts with no open S1 or S2 |

---

## 3. Stage-9-local decisions

Choices this plan makes because nothing upstream decides them. **Rows that rest on a §0 answer say so** (✅ *(Q*n*)*); §0 was answered whole on
2026-12-27.

### 3.1 The model and the write path

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-1** | **Every form change is a command over a SET of fields, and the set of commands is closed — nine classes.** The roadmap's thirteen names map onto them: `CreateFieldsCommand` (create, copy, duplicate across pages as widgets of the same field, grid copies, recognized fields — the roadmap's `CreateField` and `DuplicateFieldAcrossPages`); `DeleteFieldsCommand`; `EditFieldPropertiesCommand` (every property of §6.3 over one field or the common ones of many); `SetFieldGeometryCommand` (move, resize, nudge, align, distribute, match size — `MoveField` and `ResizeField`); **`SetFieldValuesCommand`** (a person's commit and its cascade, a reset of all or some fields, an import, a script's effect — `SetFieldValue`, `ResetForm`, `ImportFormData`); `SetTabOrderCommand`; `SetCalculationOrderCommand`; `NormalizeStaticXfaCommand`; `SetFormOpenActionCommand` (*clear the form when the document opens*). **`FlattenForm` is not a class**: `form.flatten` runs Stage 8's `FlattenContentCommand` over fields (D9-23). `mutation-lint` names 54 at T19. Each ships with its inverse, its `[serialize:]` and `[revert:]` cases (the gate's rule) | A value set by a person, by a reset and by an import is the same change to the same objects; three classes for it would be three reverts to keep identical | — |
| **D9-2** | **One form model, `core/doc/FormModel`, hydrated FIRST-PARTY by `pdf/ops/FormReader`; PDFium stays the renderer and is the check.** The field tree from `/AcroForm /Fields` with `/Kids` followed (bounded, each node once, as `SignatureFields` walks it), inheritable attributes resolved (`/FT`, `/Ff`, `/V`, `/DV`, `/DA`, `/Q`, `/MaxLen`, `/Opt`), widgets joined to their pages, `/AA` and `/A` held as actions, `/CO`, each page's `/Tabs`, `/DR`, `/NeedAppearances`, `/XFA`'s presence. **Held to agree with PDFium's reading** field by field — the full name, the type, the value, the flags, the widget count (`FPDFAnnot_GetFormField*`) — and **a form that disagrees is opened READ-ONLY for filling and design, with the reason on the message bar** (D6-3's shape). A field's identity is its object number when read, and a generated identifier when created, written as its first widget's `/NM` (D6-4's shape); never its name, which a rename changes | Editing needs object identity and the whole dictionary, which PDFium's API does not give; a disagreement means one of the two readers is wrong about what the person will fill | — |
| **D9-3** | **An edit changes what it models and preserves everything else** (D6-5's rule, for fields): a property edit starts from the field's and the widget's dictionaries on disk and overwrites only the keys it owns; an unknown key, a producer's private dictionary, and every action and script it did not edit survive byte for byte | A form from another producer carries keys RawPage does not model; losing one silently breaks that producer's form | — |
| **D9-4** | **Values are recorded, never recomputed.** `SetFieldValuesCommand` carries, for EVERY field it changes, the value and the display text before and after, and any property a script changed (D9-14's settable members). Its revert restores them; its replay — redo, the recovery journal — writes them; **neither runs a script**. A person's commit and every field the calculation recalculated because of it are **one command, one undo step**. A value a validation refuses makes no command | A script may read the clock or depend on order; replaying the script after a crash could compute a different form than the one the person saw | — |
| **D9-5** | **A password field's value is never written to the file or the journal** (ISO 32000-1 §12.7.4.3, Table 228, bit 14: *"the text shall not be stored in the PDF file"*). It lives in the overlay for the session, is shown as bullets, is not exported, and is gone when the document closes; no command is made for it | The standard says so, and a recovery journal is a file | — |
| **D9-6** | **`/NeedAppearances` is left as RawPage finds it** — no byte changes at open. A field RawPage changes gets RawPage's appearance (D9-7). **What PDFium draws for a field of a `/NeedAppearances` form that RawPage did not change is measured at T4** and recorded (guide A-24), not assumed. A flatten, a print and a conforming copy build RawPage's appearance for every field that lacks one first (D9-23) | Clearing the flag would make Acrobat stop regenerating fields RawPage never touched | **Measured at T4 (guide A-24): while the flag is true PDFium draws its own appearance for EVERY field, RawPage's included. Kept by the user's choice, 2026-12-28**: such a form shows PDFium's drawing on screen, a flatten, a print and a copy RawPage's |

### 3.2 Appearances

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-7** | **Every appearance RawPage writes for a widget is its own** (D6-6, extended), built by `pdf/ops/FieldAppearanceBuilder` over `pdf/cos/ContentStreamBuilder`. Text — single-line, multiline (Stage 8c's breaker), comb (a cluster a cell), auto-size (the largest size that fits, found by binary search and cached per field geometry, the roadmap's note), quadding, `/MK /R` rotation, scrolling off where `DoNotScroll` — goes through **`TypedTextWriter`**, so a value in any script a face covers is drawn, shaped and embedded as a subset (Stage 8c). **`/DA` names `/Helv` when the value is Windows-1252, else the face's resource** (`RP` and its family, `core::embeddedFontResource`), **and unlike a free text (D8c-7) that resource IS added to `/AcroForm /DR`** as a font with no font program, so a reader that regenerates the field finds a family to substitute; the appearance itself carries the embedded subset. Check boxes and radio buttons draw `/ZaDb`'s glyph for the style (check, circle, cross, diamond, square, star — §6.3) in their `/On` and `/Off` states; a combo box its value; a list box its visible items with the chosen ones marked; a push button its caption and icon (an image, or a PDF page as one form XObject, Stage 7 T13's shape) in `/N`, `/R` and `/D` by its layout and behaviour. Generated appearances are **held to PDFium's own reading** (flattened page text equals the display text) and judged by eye in Acrobat and Firefox (guide §3.2, M-04) | A value without an appearance of the producer's own is drawn by each reader's generator, differently | M-04 |
| **D9-8** | ✅ *(Q2)* **PDFium is never asked to change a field.** No `FORM_On*` call is made; the read-only handle stays; `pdf/render/PdfiumFormFill` is ⤵ (folded into `PdfiumDocument`). **A committed value stays drawn by the overlay until the page's tile for the new revision is on screen** — the overlay knows the revision it is waiting for — so the old value never flashes back between the commit and the reload | Q2. A flash of the previous value after `Tab` would read as the value being lost | — |

### 3.3 Filling

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-9** | **`ui/viewer/FormOverlay`: one editor at a time, over the focused widget.** A text field gets a line or multi-line editor, a combo box a combo (editable where `/Ff Edit`), a list box a list, a check box and a radio button no editor (`Space` and a click toggle); the editor follows zoom, rotation and `/MK /R`, uses the field's font size scaled to the zoom, and masks a password. **`KeyContext::FormsFill` is active exactly while a field has the keyboard focus**; otherwise the page is the Viewer's. **Tab order** follows each page's `/Tabs` — `/R` by rows, `/C` by columns, `/S` by the structure tree (Stage 7's `TagTree`), absent by `/Annots` order — skips read-only and hidden fields, and continues onto the next page when `forms/tabAcrossPages` is on (the default), wrapping at the end of the document | Features §6.4, §6.5; one editor keeps two hundred fields from being two hundred widgets | — |
| **D9-10** | **Display**: fields highlighted in `forms/highlightColour` when `forms/highlightFields` is on, required ones bordered in `forms/requiredFieldColour`, a focus rectangle when `forms/showFocusRect`, the field's `/TU` as a tooltip when `forms/showFieldTooltips` (and on `Ctrl+Shift+K` with the last validation message). **A document with fields shows a message bar** (`forms/showFormBar`), with *Highlight Fields*, saying when the form is read-only (D9-2), when it is a dynamic XFA form (D9-35), and when a script was blocked (D9-14) | §6.1 | — |
| **D9-11** | **Auto-complete is OFF by default** (`forms/autoComplete`). When on, it suggests from a history of committed text-field values (`forms/autoCompleteHistory`, at most 500, newest first, matched by prefix), **never** from a password or file-select field; Preferences clears it. The history is written by `core/settings/` through our own codecs (convention 4), on this machine only | It records what people type into forms — names, addresses, numbers — so a person turns it on | — |
| **D9-12** | **Two field options round-trip and are not acted on this stage**: *spell check* (no checking until Hunspell is linked, the stage that brings it — `Tech-Stack-Plan.md` §6.2) and *rich text* — a rich-text field is filled as plain text: `/V` is written and `/RV` removed, and the status bar says the field's formatting was dropped | Writing a plain `/V` beside a stale `/RV` makes readers disagree about the value | — |

### 3.4 Scripts

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-13** | ✅ *(Q1)* **One QuickJS-ng runtime per document, all of them owned by one script thread** (a `core::WorkerThread`, convention 26). The UI posts an event — a keystroke, a commit, a calculation, a button — and applies the answer when it comes; the UI thread never runs a script. **Budgets**: 64 MiB per runtime; **200 ms per event**, **2 s per calculation cascade**; past either the event is aborted, the field keeps its last good value, the message bar says which script, and **that document's scripts stop for the session** (*Run scripts again* on the bar). No `std`, `os` or module loader; `eval` and `Function` exist inside the sandbox only. `app.alert` pauses the budget while the person reads it; headless (flow K) it is logged and answered *OK* (convention 16) | A hostile script must not freeze the window or exhaust memory; QuickJS runtimes are single-threaded by design | A2 at Stage 9 (D9-40) |
| **D9-14** | ✅ *(Q1)* **The host surface is a TABLE, `core/forms/HostSurface.def`**: every object and member a script can reach — `event`, the document (`this`), a field, `app`, `util`, `color`, `display`, `console`, the AF library — with what it does, and whether it only reads or also changes a field (those, D9-4's script-settable properties: `value`, `display`, `hidden`, `readonly`, `required`, `textColor`, `fillColor`, `strokeColor`, `textSize`, `charLimit`, `setItems`, `currentValueIndices`, `checkThisBox`). **Any other member of a host object is a BLOCKED CALL**: the script receives an exception, and the document, the field, the trigger and the member are reported on the message bar and in the log (`javascript/warnBlockedScript`). The guide's §3.3 lists the members and the AF functions with the behaviour each case holds them to. A script's field changes are collected and applied as **one** `SetFieldValuesCommand` (D9-4) | *"Enumerated and sandboxed"* (roadmap); a table is what a gate and a reviewer can read | — |
| **D9-15** | **The AF library is first-party C++, `core/forms/AcroForm`**, exposed to scripts as host functions: `AFNumber_Format`/`_Keystroke`, `AFPercent_*`, `AFDate_FormatEx`/`_KeystrokeEx` and the legacy indexed `AFDate_Format`, `AFTime_*`, `AFSpecial_Format`/`_Keystroke`/`_KeystrokeEx` (zip, zip+4, phone, SSN, an arbitrary mask), `AFRange_Validate`, `AFSimple_Calculate`, `AFMakeNumber`, `AFExtractNums`, `AFParseDateEx`, and `util.printf`/`printd`/`printx`/`scand`. Dates and numbers are formatted as Acrobat does — English month names, the separator style the call names — not in the machine's locale. **Simplified field notation** is parsed by our own parser and evaluated natively. **With `javascript/enableFormScripts` OFF, a format, keystroke, validate or calculate action that is EXACTLY one AF call with literal arguments is still honoured natively** — it is a declaration, not a program — and every other script is not run and is reported | The functions are a specification (Adobe's *JavaScript for Acrobat API Reference*), testable against a table; running them natively keeps the common case independent of the engine | — |
| **D9-16** | **Document-level scripts** (`/Names /JavaScript`) and a JavaScript open action run at open, in name order, after the model is read and before any field event; their failures are reported like any other | Field scripts call functions they define | — |

### 3.5 Calculation and validation

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-17** | **A commit runs keystroke (`willCommit`), validate, then the calculation cascade, then format**, Acrobat's order. A keystroke script filters typed characters live (`event.rc = false` refuses the keystroke); a validation refusal leaves the field's previous value, shows the script's message (or the range's), and makes no command | Features §6.3, §6.5 | — |
| **D9-18** | ✅ *(Q8)* **Calculations run in `/CO` order, each field once per cascade.** The dependency graph — from `AFSimple_Calculate`'s field lists, simplified field notation's names, and literal `getField("…")` calls in a script — **warns** (`forms/warnCalcOrder`) when `/CO` runs a field before one it reads, **reports a cycle with its field names** and **a reference to a missing field** (Features §6.3), and is what *Order by dependencies* writes into `/CO` (`SetCalculationOrderCommand`, a stable topological sort). A calculated field RawPage creates is placed at its topological position | Q8 | — |
| **D9-19** | **Required fields are checked on submit and on `form.exportData`'s request** (Features §6.5): the missing ones are listed by name, focused one by one on request, and nothing is refused that the person asked for explicitly (an export with missing fields is warned, not blocked) | §6.5's *validate required fields on submit*; export is the person's own act | — |

### 3.6 Actions

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-20** | ✅ *(Q3)* **What an action does in Stage 9** — every trigger of §6.3 (mouse up, down, enter, exit, focus, blur) runs its actions in order: **GoTo** and named destinations (Stage 7's resolver); **URI** by Stage 7's link rule (D7-35(h)); **JavaScript** in the sandbox; **ResetForm** (all, or the fields it names, `/Flags` include/exclude) as one `SetFieldValuesCommand`; **Hide** (show or hide the named fields, a script-settable property); **SubmitForm**: required fields validated, then *Export Data…* offered in the format its flags name (FDF or XFDF; the whole document as *Save a Copy*; HTML form encoding, which has no file of its own, as XFDF, said), **nothing sent**; **Named**: only the names `core/forms/NamedActions.def` maps to `ActionId`s (`NextPage`, `PrevPage`, `FirstPage`, `LastPage`, `Print`, `Find` and the like), others reported; **ImportData**, **Launch**, **Sound**, **Movie**, **Rendition**: reported, not run. Every action is **kept and edited** whether or not this stage runs it (D9-3). *Clear the form when the document opens* is an open action of type ResetForm, written by `SetFormOpenActionCommand` and run at open as a `SetFieldValuesCommand` the person can undo | Q3 | Stage 10 (`TrustPolicy`), Stage 16 (media) |

### 3.7 Data, flattening, printing, inserted pages, search

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-21** | **Four data formats, one model** (`core/doc/Fdf` gains fields beside annotations): **FDF** (`/Fields` of `/T`, `/V`, `/Kids`, as Acrobat writes it), **XFDF** (`<fields><field name><value>`), **XML** (Acrobat's *Export Data → XML*: one element per field, the name made a legal element name and the original kept in `xfdf:original`), **CSV and TSV** (a header row of full names, a row per record; *import* asks which row). FDF over `pdf/ops/FdfCodec`; XFDF and XML over `QXmlStreamReader`, **no document type declaration, no external entity** (D6-20's rule); CSV and TSV through the one CSV writer Stage 8 guide I-51 made, which refuses formula-leading cells. **Append** adds rows to an existing CSV or TSV whose header holds the same names, and refuses otherwise by name. **Merge** writes one CSV (or an `.xlsx` through Stage 8 T16's workbook writer), a row per file, the file's name first. Every file is written through `pdf/` (no new waiver) | Features §6.5 | M-05 |
| **D9-22** | **An import is one `SetFieldValuesCommand`**: a name the document lacks is listed and skipped; a value a choice field does not offer is refused by name unless the field is editable; a read-only field IS set (Acrobat's behaviour: read-only binds the person, not the data); formats and calculations run after it as after a commit | One undo step; nothing silent | — |
| **D9-23** | **`form.flatten` is Stage 8's `FlattenContentCommand` over fields** (`documents/flattenTargets` = fields, the dialog Stage 8 built), and **D8-11's refusal is lifted**: a field with no appearance, or every field of a `/NeedAppearances` form, gets RawPage's appearance (D9-7) in the same command before it is baked. **A signature field is still never flattened**. A field's calculation, format and actions leave with it, and the report says how many scripts left | The roadmap: *"`FlattenForm` extends Stage 8's `FlattenContent`"* | — |
| **D9-24** | **Print** (D8-24) gains one choice, *Form fields*: **with the document** (the default, as now), **without them** (`RenderFlags::FormFields` off), or **alone** — the widgets drawn on a blank band, nothing of the page (`FPDF_FFLDraw` with no page render), for a pre-printed form. Remembered in `forms/printFields`. A password field prints as bullets | Features §6.5 | M-06 |
| **D9-25** | ✅ *(Q6)* **`DW-5`**: a page brought by *Insert Pages*, *Replace Pages*, a paste or a drag between windows brings its widgets and their fields; the sink unions them into the open document's `/AcroForm` at compose (`composeLayers`' shape), **renaming** a top-level name the document already uses by D7-16's rule — never merging on purpose; the command's revert takes them out; the recovery journal replays them; the status bar's *widget not copied* report (D7-31(f)) goes | Q6 | — |
| **D9-26** | **An open document's field values are searched from the model** (D6-11's shape), so an unsaved value is found; D5-12's engine reading stays for files Advanced Search opens that are not open in a tab | A search that misses what the person just typed reads as a broken search | — |

### 3.8 Designing (T13 … T19)

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-27** | **Form Design mode is per document window** (`form.designMode`): fields are selected rather than filled, `KeyContext::FormsDesign` is active while the page has focus, the overlay draws each field's outline, handles, name (`form.toggleFieldNames`, minted) and tab badges (`Ctrl+Shift+T`). **A tool** (`T`, `K`, `B`, `D`, `L`, `U`, `G`, `X`) places a field by a drag, or by a click at the tool's default size; exact coordinates are typed in the properties' *Position* tab. A new field's name is the type's default and a number (`Text1`, `Check Box2`), the default from the catalog in the UI language as Acrobat does; a radio button placed onto an existing group joins it | Features §6.2 | — |
| **D9-28** | **Geometry is one command over a set** (`SetFieldGeometryCommand`): nudge 1 point and fine-nudge 0.1 along the screen's directions (D6-31(a)'s rule), resize by the same steps, align (left, right, top, bottom, centres), distribute (horizontally, vertically), match width, height or both, and place by coordinates. A drag **snaps** to Stage 4's grid and guides when `view.toggleSnapToGrid` is on, and to other fields' edges and centres within D4-6's device-pixel threshold | Features §6.2 | — |
| **D9-29** | **Three kinds of copy, in Acrobat's shapes**: *copy* (and paste) makes a NEW field, named with the next free number; *duplicate across pages* (`Ctrl+D`) adds **widgets of the same field** to the chosen pages — one name, one value; *multiple copies in a grid* makes new fields under one parent, named `Name.0`, `Name.1` … by row and column, each with its own value | What another reader does with each is fixed by those shapes | — |
| **D9-30** | **One properties dialog, `FieldPropertiesDialog`**, tabs by type: *General* (name, tooltip, visibility of four kinds as `/F` flags, orientation, read-only, required, locked as `/F Locked`), *Appearance* (border colour, style, width; fill; font, size or auto, colour), *Position*, *Options* (per type, §6.3), *Actions* (per trigger, ordered, added, edited, deleted; a script in a plain editor), *Format*, *Validate*, *Calculate* (each writing **Acrobat's own script strings**, so Acrobat's dialogs recognize them), *Signed* (D9-32). One `EditFieldPropertiesCommand` per OK; with several fields chosen, only their common properties are shown. A locked field refuses every edit but its *Locked* box | Features §6.3; Acrobat-recognizable scripts are what keeps a form editable in Acrobat after RawPage | M-09 |
| **D9-31** | **Tab and calculation order** are edited in the Fields pane (drag; per page), the tab-order dialog (*by row*, *by column*, *by structure*, *manual* — written as `/Tabs`, and as the page's `/Annots` order for manual) and the calculation-order dialog (up, down, *Order by dependencies*). *By structure* is offered only on a page the structure tree reaches, and orders by `TagTree`'s reading order | Features §6.4 | M-10 |
| **D9-32** | **A signature field is created and edited, never signed**: `/FT /Sig` with no `/V`, its `/Lock` (all fields, these fields, all but these) and *mark the locked fields read-only when signed* in the shape Acrobat writes it (read from an Acrobat-shaped fixture at T1). Signing is Stage 11's | Features §6.3's *Signature field* options | Stage 11 |
| **D9-33** | ✅ *(Q5)* **A barcode field is Acrobat's shape**: a text field with `/PMD` (symbology, X-dimension, error-correction level, the data's encoding — tab-delimited or XML — and the fields it encodes), its value computed by the calculate script Acrobat writes for it, through the sandbox; its appearance the zxing-cpp symbol drawn as filled rectangles at the field's X-dimension. **The decode-condition check** is whether the data fits the symbol at the field's size; data that does not is said and drawn as nothing. **The tests decode our appearance** from PDFium's raster with zxing-cpp's reader | Q5; Acrobat's shape is what Acrobat's barcode tools read | M-12 |
| **D9-34** | **Field recognition** (`core/forms/FieldRecognizer`) reads Stage 8 T3's content walker (strokes and rectangles) and Stage 5's layout (labels): underscore runs and underlines → text fields; boxes → text fields, a row of equal cells → a comb; small squares → check boxes; a ruled table's empty cells → text fields; each named from its nearest label. **Proposals are reviewed before anything is made** — accepted, rejected, retyped, renamed, resized — and the accepted ones are ONE `CreateFieldsCommand`. Judged on a labelled corpus by guide §3.4's bars, fixed here: **precision ≥ 0.90, recall ≥ 0.85** of field rectangles (intersection over union ≥ 0.5), **type right ≥ 0.90** of those matched | Features §6.2; *"usable fields on a static PDF"* (exit criterion) needs a number | M-11 |
| **D9-35** | **XFA is read first-party, `core/forms/XfaPacket`** (the template, datasets and config packets of `/AcroForm /XFA`, an array or a stream, over `QXmlStreamReader` with D6-20's rule). A form is **static** when every template subform is positioned (`layout="position"`), the config does not require dynamic rendering, and every bound field has its AcroForm counterpart. **`NormalizeStaticXfaCommand`** writes the datasets' values into the AcroForm fields, removes `/XFA` and `/NeedsRendering`, and builds appearances; afterwards the form is an AcroForm. **A dynamic form is REPORTED** — each subform, field and script that could not be normalized, by its path — and nothing is changed; the message bar says the form cannot be filled here (R4, `O3`) | R4; PDFium's XFA is off (PA-4) | M-13 |

### 3.9 Cross-cutting

| # | Decision | Why | Revisit |
|---|---|---|---|
| **D9-36** | **Thirteen settings keys and two Preferences pages.** The roadmap's ten — `forms/highlightFields`, `/highlightColour`, `/requiredFieldColour`, `/autoComplete`, `/autoCompleteHistory`, `/showFieldTooltips`, `/warnCalcOrder`, `/showFocusRect`, `javascript/enableFormScripts`, `/warnBlockedScript` — and three this plan adds: **`forms/tabAcrossPages`** (§6.4's *whether tabbing wraps to the next page*), **`forms/showFormBar`** (§6.1's *message bar when a form is detected*) and **`forms/printFields`** (D9-24's choice, remembered). Each declared by the task that reads it (D8-33's rule). The **Forms** and **JavaScript** pages of `Features.md` §9.1 | §6.1, §6.4 | — |
| **D9-37** | **Two fuzz targets, eleven in all**: **`fuzz_form_pipeline`** — bytes → `pdf/cos/` → `FormReader` → `FormModel` (names, tab order, the dependency graph) → `FieldAppearanceBuilder` → the stream re-read, with a branch through `XfaPacket` and one through the four data codecs; and **`fuzz_field_script`** — bytes as a script, run in a sandboxed runtime with the host surface over a fixed form, bounded by D9-13's budgets. Each body replayed by a portable case; both in `ci.yml` and `fuzz-soak.yml` in the task that adds them; `RAWPAGE_EXPECTED_FUZZ_TARGETS` 11 | A document's fields and scripts are hostile input; both are portable (`core/`, `pdf/cos/`, `pdf/ops/`) | — |
| **D9-38** | **The corpus is generated, and the oracles are not RawPage** (D6-26's rule). `corpus/make-forms.py` writes every fixture with its ground truth (`corpus/labels/forms-*.json`): fields, values, display texts, tab orders, `/CO`, the dependency edges, cycles, expected script results, recognition boxes. Exchange files are generated **in the shapes Acrobat writes them** (as Stage 6's `threads-acrobat26.*`). The oracles: PDFium's reading (the model's agreement, flattened text), **`pypdf`** (names, values, `/AP` presence, `/CO`, `/Tabs`), `qpdf --check`, Python's `csv` and `xml.etree`, zxing-cpp's reader, **hand tables** for the AF functions citing Adobe's reference row by row, and Acrobat and Firefox by hand | An oracle that is our own code agrees with itself | — |
| **D9-39** | ✅ *(Q7)* **The chords**: Viewer `Ctrl+Alt+F` → `form.designMode`, Viewer `Ctrl+Alt+G` → `form.highlightFields`; `keyContextFallback` gains *Forms — Design* → Viewer and *Forms — Fill* → Viewer; `form.nudge` and `form.resize` minted for the arrow rows; `Features.md` §8's tables and its collision count amended in the same change, re-parsed as it says | Q7 | — |
| **D9-40** | **A2 at Stage 9** is read on the bench at T5 and through the shipped overlay at T12, on the scale of guide §3.1, fixed before either: the other pane's viewport while a 200-field form is filled at four commits a second, each with a cascade; a keystroke script's round trip; a cascade's time; commit-to-pixels read, not graded (`DW-4`'s) | Each stage that adds engine or UI-thread work carries its own row (`Tech-Stack-Plan.md` §3.3) | T5, T12 |

---

## 4. File manifest

| File | Status | What |
|---|---|---|
| `core/doc/FormField.{h,cpp}` | **new** (T3) | One field: type, full name, flags, value, default, options, `/DA`, `/MK`, widgets, actions by trigger, tab index. Pure → `tst_formfield` |
| `core/doc/FormModel.{h,cpp}` | **new** (T3, T8) | The tree, name resolution, the dependency graph and `/CO`, tab order per page, required, the data mapping. Pure → `tst_formmodel`, `tst_calc` |
| `core/forms/FieldScript.{h,cpp}` | **new** (T2, T7) | The runtime per document on the script thread; events in, field changes out; budgets — QuickJS-ng PRIVATE. → `tst_fieldscript` |
| `core/forms/HostSurface.def` | **new** (T7) | D9-14's table |
| `core/forms/AcroForm.{h,cpp}` | **new** (T7) | The AF library and `util`, native; simplified field notation. Pure → `tst_acroform` |
| `core/forms/NamedActions.def` | **new** (T9) | Named actions → `ActionId` (D9-20) |
| `core/forms/XfaPacket.{h,cpp}` | **new** (T18) | Read the XFA packets; static or dynamic; the report. Pure → `tst_xfa_normalize` |
| `core/forms/FieldRecognizer.{h,cpp}` | **new** (T17) | D9-34. Pure → `tst_fieldrecognizer` |
| `core/doc/Fdf.{h,cpp}`, `core/doc/XfdfCodec.{h,cpp}` | changed (T10) | Fields in the exchange model and in XFDF |
| `core/doc/FormData.{h,cpp}` | **new** (T10) | XML, CSV and TSV of fields; append; merge. Pure → `tst_formdata` |
| `core/cmd/commands/FormCommands.{h,cpp}` | **new** (T5 …) | D9-1's nine classes |
| `core/cmd/Commands.def`, `ActionId.def`, `KeyBindingDefaults.def`, `KeyContext.h` | changed | Nine rows; minted actions; Q7's rows; the fallback |
| `core/settings/SettingsKeys.def` | changed | D9-36's keys, each with its task |
| `core/doc/Document.{h,cpp}`, `core/backend.h`, `core/doc/MutationSink.h` | changed | The form model on the document; the sink's form intents |
| `pdf/ops/FormReader.{h,cpp}` | **new** (T3) | `/AcroForm` read first-party into `FormModel` (D9-2) |
| `pdf/ops/FormFieldOps.{h,cpp}` | **new** (T5, T13 …) | Fields and widgets created, edited, deleted, valued, ordered; `/DR`, `/CO`, `/Tabs`; static XFA normalized |
| `pdf/ops/FieldAppearanceBuilder.{h,cpp}` | **new** (T4, T16) | D9-7; the barcode symbol (zxing-cpp PRIVATE) |
| `pdf/ops/MutationSinkImpl`, `ObjectGraphCopier`, `FlattenOps`, `FdfCodec` | changed | Form intents; `DW-5`'s union; D9-23; fields in FDF |
| `pdf/render/PdfiumDocument.{h,cpp}`, `PdfiumRasterizer.{h,cpp}` | changed | PDFium's reading of fields for the agreement check; fields drawn alone (D9-24) |
| `pdf/render/PdfiumFormFill.{h,cpp}` | ⤵ *Q2* | Folded into `PdfiumDocument` — the row kept as a breadcrumb |
| `ui/viewer/FormOverlay.{h,cpp}` | **new** (T6, T13) | Filling, highlight, focus, tooltips; in Design mode, selection, handles, names, badges |
| `ui/viewer/tools/FieldTool.{h,cpp}` | **new** (T13) | The eight placing tools |
| `ui/panes/FieldsPane.{h,cpp}` | **new** (T6, T15) | The field tree; navigation; tab and calculation order |
| `ui/dialogs/FieldPropertiesDialog`, `TabOrderDialog`, `CalcOrderDialog`, `FormDataDialog`, `DuplicateFieldDialog`, `FieldRecognitionDialog` | **new** | As the roadmap's list, and the recognition review (D9-34) |
| `ui/shell/MainWindowForms.cpp` | **new** | The `form.*` handlers, registered as `MainWindowConformance.cpp` registers Stage 8's |
| `ui/dialogs/PrintDialog`, `FlattenDialog`, `PreferencesDialog` | changed | D9-24; D9-23; the two pages |
| `res/ribbon.json`, `i18n/*` | changed | Controls already there; `forms.` and `fields.` families |
| `corpus/make-forms.py`, `corpus/forms/`, `corpus/labels/forms-*.json`, `corpus/exchange/forms-*` | **new** (T1) | §5.2 |
| `tests/fuzz/fuzz_form_pipeline.cpp`, `fuzz_field_script.cpp` and their bodies | **new** (T3, T7) | D9-37 |
| `vcpkg.json`, `CMakePresets.json`, `tools/license-audit/*`, `ci.yml`, `fuzz-soak.yml` | changed | Q1 and Q5's ports in a `forms` feature; the allowlist; the targets |

---

## 5. Component design

### 5.1 One commit, as it will run

A person types `1250` into *Quantity* on `forms/invoice.pdf` and presses `Tab`.

1. `FormOverlay`'s editor held `1250` while typing; each keystroke was posted to the script thread as a `Keystroke`
   event (`AFNumber_Keystroke(2, 0, 0, 0, "", true)`) and accepted.
2. `Tab` commits: the overlay posts `Keystroke` with `willCommit`, then `Validate` (`AFRange_Validate(true, 0, true,
   10000)`) — accepted.
3. The calculation cascade runs in `/CO` order: *Line total* (`AFSimple_Calculate("PRD", ["Quantity", "Price"])`),
   *Subtotal* (`"SUM"`), *Tax* (a custom script), *Total* (simplified field notation). Each field's `Format` action
   gives its display text (`1,250.00`, `$12,500.00`).
4. The script thread answers with **five fields' values and display texts**; the overlay builds ONE
   `SetFieldValuesCommand` and hands it to `CommandJournal` (D9-4); the overlay draws `1250` over *Quantity* and the
   new texts over the four others, waiting for the revision (D9-8).
5. `MutationSinkImpl` → `FormFieldOps` writes each field's `/V`; `FieldAppearanceBuilder` builds each `/AP /N`
   through `TypedTextWriter`; the update is composed; the engine reloads it (D6-2).
6. The tiles of the new revision arrive; the overlay stops drawing the five values; the page shows them.
7. `Ctrl+Z` reverts the five fields to their recorded values and texts — no script runs — and the overlay waits again.

### 5.2 The corpus this stage is judged on (T1)

Generated by `corpus/make-forms.py`, each with its labels; the generator's outputs are byte-identical across runs
(`make-corpus.py --verify`, which covers every generator).

| Fixture | What it carries |
|---|---|
| `forms/every-type.pdf` | Every field type and every option flag of §6.3, one field each, each with an appearance |
| `forms/hierarchy.pdf` | Dotted names, a parent with kids sharing a value, a field with several widgets on two pages, inherited `/FT`, `/DA`, `/Ff` |
| `forms/invoice.pdf` | Quantities, prices, line totals (`AFSimple_Calculate`), a subtotal, a tax by custom script, a total by simplified field notation; number, percent and date formats; a range validation; a `/CO` that matches the dependencies |
| `forms/invoice-cycle.pdf`, `invoice-badorder.pdf`, `invoice-missing.pdf` | A cycle; a `/CO` that runs a total before its lines; a calculation naming a field that does not exist |
| `forms/invoice-unlisted.pdf` | *(added at T1, 2026-12-27)* A calculated field `/CO` does not list — the question Q8's answer left for M-02 to read in Acrobat |
| `forms/formats.pdf` | Every AF format, keystroke and special format, each with the values the guide's §3.3 table holds it to |
| `forms/scripts-hostile.pdf` | Scripts that call outside the surface (`app.launchURL`, `this.submitForm`, `util.readFileIntoStream`, `Net.HTTP`), loop forever, allocate without bound, recurse without bound, and throw |
| `forms/actions.pdf` | A button per action type of §6.3, several actions on one trigger, the six triggers |
| `forms/taborder-{rows,columns,structure,manual}.pdf` | The four `/Tabs` cases on three pages; the structure one tagged |
| `forms/fields-200.pdf` | 200 fields on ten pages, mixed types — the walk's and A2's form |
| `forms/calc-200.pdf` | *(added at T1, 2026-12-27)* One input and 200 calculated fields, each reading the one before — the 200-field cascade that D9-40 times (guide §3.1 (c)), which `fields-200.pdf`, a form to fill, is not |
| `forms/needappearances.pdf` | `/NeedAppearances` true, half its fields with no appearance |
| `forms/scripts-any.pdf` | Field values in the scripts of Stage 8c's table |
| `forms/signature-empty.pdf`, `forms/barcode.pdf` | Acrobat's shapes for an unsigned signature field with `/Lock`, and for a barcode field with `/PMD` |
| `forms/xfa-static.pdf`, `forms/xfa-dynamic.pdf` | A static XFA form with its AcroForm counterpart and datasets; a dynamic one with the *Please wait* shell |
| `forms/recognize-*.pdf` | Static (non-fillable) forms — underlines, boxes, combs, check squares, a ruled table — labelled with every field's rectangle and type |
| `exchange/forms-*.{fdf,xfdf,xml,csv,tsv}` | Data for `every-type` and `invoice`, in Acrobat's shapes; a malformed one of each; an XFDF with a document type declaration |

### 5.3 Test targets after Stage 9

No new target. `core/forms/`, `core/doc/Form*` and the data codecs join `rawpage_tests` (portable, built on Linux with
QuickJS-ng from vcpkg); `FormReader`, the appearances and the agreement with PDFium join `rawpage_render_tests`; the
overlay, the dialogs and the pane join `rawpage_ui_tests`; whole flows through the product join
`rawpage_composition_tests`.

---

## 6. Task breakdown

Ordering is risk-first: **the engine must build under the pinned toolchain (T2) before anything rests on it**; the
model is **read and held to PDFium (T3) before anything writes a field**; the write path and **A2's bench (T5) before
the overlay**.

**Filling (T1 … T12)**

| # | Task | Depends on | Content | Done when |
|---|---|---|---|---|
| **T1** | **The forms corpus** | §0 | §5.2; labels; `PROVENANCE.md` rows; golden baselines or exclusions with a reason | `make-forms.py --verify` byte-identical twice; `golden-update --check-manifest` clean; every fixture read by `pypdf` and `qpdf --check` clean (the bad ones failing as labelled) |
| **T2** | **The script engine in the tree** (Q1) | §0 | `quickjs-ng` in a `forms` vcpkg feature, on in every preset; the allowlist; a runtime with D9-13's budgets and no host surface yet | P-1 met on both presets and on Linux; `license-audit` green over the closure with it; a runaway loop and an allocation bomb stopped inside their budgets (planted: budget off → red) |
| **T3** | **The form model, read first-party** | T1 | `FormField`, `FormModel`, `FormReader`; held to PDFium per field; the read-only fallback; search from the model (D9-26); `fuzz_form_pipeline` (reading half) | Every fixture's model equals its labels and PDFium's reading; a planted disagreement opens read-only |
| **T4** | **Appearances for every field** | T3 | `FieldAppearanceBuilder`; `/DA` and `/DR`; auto-size; comb; any script; D9-6's measurement | Each fixture field's appearance, flattened, extracts its display text through PDFium; `pypdf` and `qpdf` clean; NeedAppearances measured |
| **T5** | **The write path, and A2's bench** | T4 | `SetFieldValuesCommand`, `FormFieldOps`' value half, the sink; journal, recovery, undo; password values never written; `bench_pipeline --stage9` | A value set, saved incrementally, read back by `pypdf` and PDFium; undo, redo and a killed session's recovery exact; §3.1's bench read |
| **T6** | **Filling** | T5 | `FormOverlay`, `FormsFill`, tab order, the *Forms — Fill* chords, display settings, the message bar, auto-complete, the Fields pane (navigation) | Every chord of the Fill table drives the overlay; `Tab` through `fields-200.pdf` visits the labelled order on every `/Tabs` kind |
| **T7** | **The script host** (Q1) | T2, T3 | `HostSurface.def`, `AcroForm`, document-level scripts, blocked calls reported; `fuzz_field_script` | §3.3's table green; every hostile script blocked or stopped and reported by name; nothing reachable outside the table (planted: a member added outside it → red) |
| **T8** | **Format, validate, calculate** (Q8) | T6, T7 | D9-17, D9-18, D9-19 in the product | `invoice.pdf` computes its labelled totals; the cycle, the bad order and the missing field are each reported by name; a commit and its cascade are one undo step |
| **T9** | **Actions and buttons** (Q3) | T8 | D9-20; reset all or some; the open action; **and, by the user's decisions of 2026-12-31, D9-4's properties (closing T7's open deviation: a script's and a Hide's written through `SetFieldValuesCommand`) and D9-21's FDF and XFDF writers for a form's fields (Submit saves the data)** | Each action of `actions.pdf` does what D9-20 says, the reported ones reported, nothing sent |
| **T10** | **Form data** | T8 | D9-21, D9-22; `FormDataDialog`; import, export, append, merge -- **on the FDF and XFDF field writers T9 built** (the user's decision of 2026-12-31) | Every fixture round-trips through all four formats to the same values; Acrobat-shaped files import; the malformed ones refused by name |
| **T11** | **Flatten, print and inserted pages** (Q6) | T5 | D9-23, D9-24, D9-25 | `needappearances.pdf` flattens whole; *fields alone* prints only widgets; an inserted page's fields fill, undo and recover |
| **T12** | **The filling half read through the product, the census, CI** — no sign-off (Q4 ✅) | T1 … T11 | §8's readings through the shipped overlay; ten fuzz targets in CI; §10's documents for what T1 … T11 built | Every case of T1 … T12 carries its result; CI green on every job; M-01 … M-07 handed over |

**Designing (T13 … T19)**

| # | Task | Depends on | Content | Done when |
|---|---|---|---|---|
| **T13** | **Design mode and the field tools** (Q7) | T12 | `form.designMode`, `FormsDesign`, `FieldTool`, `CreateFieldsCommand`, `DeleteFieldsCommand`, `SetFieldGeometryCommand`; selection, nudge, resize, align, distribute, snap, copy, duplicate, grid copies | Each of the eight tools makes its type (barcode and signature as placeholders until T16); every *Forms — Design* chord acts; each command reverts exactly |
| **T14** | **Field properties** | T13 | `FieldPropertiesDialog`, `EditFieldPropertiesCommand`; every §6.3 property; Acrobat's script strings | Each property written, read back by `pypdf`, and preserved through an edit of another; a locked field refuses edits |
| **T15** | **Tab order, calculation order, the Fields pane** | T14 | D9-31; `SetTabOrderCommand`, `SetCalculationOrderCommand`; badges | Each of the four orders written and read back; *Order by dependencies* yields the labelled `/CO` |
| **T16** | **Signature and barcode fields** (Q5) | T14 | D9-32, D9-33; zxing-cpp | An empty signature field with `/Lock` as Acrobat's fixture; each symbology decoded from our appearance to the encoded data |
| **T17** | **Field recognition** | T13 | D9-34; `FieldRecognitionDialog` | Guide §3.4's bars met on `recognize-*.pdf` |
| **T18** | **Static XFA, and dynamic reported** | T5 | D9-35; `NormalizeStaticXfaCommand` | `xfa-static.pdf` becomes an AcroForm with its datasets' values; `xfa-dynamic.pdf` reported part by part and unchanged |
| **T19** | **The re-measurement, the census, CI, lockstep** — closes the stage | T12 … T18 | §8; eleven fuzz targets; §10 | Every guide case carries its result; CI and the soak green on every job |

---

## 7. Blocking preconditions — setup checklist

| # | Precondition | Why | State |
|---|---|---|---|
| **P-1** | **QuickJS-ng and zxing-cpp build under the pinned toolchain** (Qt's MinGW GCC 13.1.0, `x64-mingw-dynamic`) and on `x64-linux` — owner: **me** | Q1 and Q5 rest on it | 🟡 **QuickJS-ng met on Windows at T2, 2026-12-28** (the port's own log: *"The C compiler identification is GNU 13.1.0"*, `C:/Qt/Tools/mingw1310_64`, `QJS_BUILD_LIBC=OFF`; a static library, as the port builds on Windows); its Linux half is CI's; zxing-cpp at T16 |
| **P-2** | **Acrobat and Firefox** — owner: **you** | Filling RawPage's forms elsewhere, and theirs in RawPage | ✅ Acrobat 26.3.22110, Firefox 161.0 (Stage 8's P-2) |
| **P-3** | **A real government form**, fillable (AcroForm), downloaded by you and filled with made-up data — owner: **you** | The roadmap's walk: *fill a real government form* (M-01) | ⚪ |
| **P-4** | **Static (non-fillable) forms from the wild**, two or three — owner: **you** | M-11: recognition on forms nobody generated | ⚪ |
| **P-5** | **A static and a dynamic XFA form from the wild** — owner: **you**, optional | M-13; the generated ones are ours | ⚪ |
| **P-6** | **A phone with a barcode scanner app** — owner: **you**, optional | M-12: a scanner that is not zxing | ⚪ |
| **P-7** | **A printer** — Stage 8's P-3 | M-06's paper half (*fields alone* onto a pre-printed sheet) | ⚪ Open since Stage 8 |

---

## 8. Verdict ledger — what Stage 9 owes

| Owed | Bound | Read at |
|---|---|---|
| **A2 at Stage 9** (D9-40) | Guide §3.1: the other pane's viewport p95 inside 16.667 ms and maximum ≤ 100 ms while `fields-200.pdf` is filled at four commits a second; a keystroke's script round trip p95 ≤ 16.667 ms; a 200-field cascade p95 ≤ 100 ms; commit-to-pixels read, not graded | T5 (bench), T12 (product) |
| **Appearances** (D9-7) | Guide §3.2 | T4, M-04 |
| **The script surface** (D9-14, D9-15) | Guide §3.3's table, every row | T7 |
| **Recognition** (D9-34) | Guide §3.4: precision ≥ 0.90, recall ≥ 0.85, type ≥ 0.90 | T17 |
| **R4** (`Tech-Stack-Plan.md` §10) | Not closed: static normalized, dynamic reported, as committed; the row records what was measured | T18 |
| **`DW-5`** | Marked **done** in `Deferred-Work.md` with the commit, if Q6 is approved | T11 |

---

## 9. CI changes

- **Every job that builds `core/`** builds QuickJS-ng from vcpkg (T2); the caches' keys change. `rawpage_ops` builds
  zxing-cpp (T16).
- **`portable-fuzz` and the soak gain `fuzz_form_pipeline` (T3) and `fuzz_field_script` (T7)**: eleven targets; the
  count assertion moves with each.
- The Linux suites run `core/forms/`'s cases, the script engine among them, under ASan and UBSan.

---

## 10. Lockstep debt this stage creates

| Document | What changes |
|---|---|
| `Implementation-Plan.md` | § Stage 9's block: status, the components Q2 and D9-1 changed, the task table; §5's guide row; §8's `O3` note unchanged |
| `Architecture-FileMap.md` | §4's files as rows, flipped as built; `PdfiumFormFill` ⤵; flows D and K for a fill |
| `Tech-Stack-Plan.md` | §4.2 `core/`'s allowlist (Q1); §6.2 QuickJS-ng and zxing-cpp; §8.2 the allowlist's new expression; §3.3 *A2 at Stage 9*; §10 R4's note |
| `Features.md` | §8's tables and collision count (Q7); §6.3 and §6.5's notes for what moves to Stages 10 and 16 (Q3) |
| `Deferred-Work.md` | `DW-5` taken by Stage 9 (Q6) and closed at T11 |
| `Stage10-…-Plan.md` (when written) | Inherits HTTP submission, `TrustPolicy` over form actions, and *distribute read-only except fields* (Q3) |
| `Shipped-Surface.md` | §1 for each task a person meets; §2 for the absences Q3 and D9-12 decide |
| `tools/layer-lint/rules.json`, `CLAUDE.md` | `core/`'s note gains QuickJS-ng (Q1); the status table; the architecture line's allowlist |
| `README.md` | The index line |

---

## 11. Explicitly out of scope

- **Sending a form anywhere** — HTTP submission, e-mail, a server's response (Q3) — and *distribute read-only except
  fields* (Stage 10).
- **Dynamic XFA beyond reporting** (R4, `O3`); XFA forms are never drawn by their template.
- **Signing** (Stage 11); **barcode decoding in the product** (a roadmap deferral); **reader-extension rights**.
- **Spell checking while filling** and **rich text formatting in a field** (D9-12).
- **Media actions** (Stage 16); **3D and rich-media fields**.
- **A JavaScript debugger or console window**; `console.println` goes to the log.
- **Scripts in annotations other than widgets, page open and close actions, and bookmarks' JavaScript** — kept, not
  run, as Stage 7 kept links' (D7-35).

---

## 12. Risks inside Stage 9

| Risk | What would show it | If it happens |
|---|---|---|
| QuickJS-ng does not build under GCC 13.1 / msvcrt, or on the Linux presets | P-1 at T2 | Q1 back to you: Duktape, or the no-engine option |
| A real form's script uses a member outside the table | M-01, M-02; the blocked-call report | Add the member with a case if it reaches nothing outside the document; otherwise it stays blocked and the walk records it |
| Acrobat or Firefox draws or regenerates RawPage's appearance differently | M-04, M-08 | Record per reader; decide with you whether `/DR` or `/DA` changes (D9-7) |
| PDFium draws a `/NeedAppearances` form with its own generator differently from RawPage's | T4's measurement (D9-6) | **Measured (guide A-24): wider than untouched fields** -- while the flag is true PDFium draws its own appearance for every field, one RawPage wrote included. D9-6 kept (the user, 2026-12-28): the screen and a flatten may differ for ANY field of such a form, named in `Shipped-Surface.md` when T5 ships a write |
| Commit-to-pixels is felt as slow on a 200-field form | M-03 | D9-8's overlay covers the wait; the figure is `DW-4`'s |
| The recognizer misses the bars on generated forms, or meets them and misses real ones | T17; M-11 | The bars are the plan's; a miss is reported, and the user decides whether to ship, narrow or defer |
| Acrobat does not recognize the barcode or signature field shapes RawPage writes | M-12, M-09 | Compare against an Acrobat-made field; fix the shape |
| A script's thread round trip makes typing feel late | §3.1's keystroke row | Run keystroke scripts that are exactly one AF call natively on the UI thread (D9-15's path) |

---

## 13. Definition of Done for Stage 9

1. §0 answered and T1 … T19 complete; **one sign-off, after T19** (Q4 ✅).
2. `checks` clean — four gates; `license-audit` green over the closure with QuickJS-ng and zxing-cpp in it.
3. `ctest` green on Windows across all six targets and the `gates` preset, **on both presets**, every prior case present
   **by name**, each amended one listed.
4. `portable-asan` green including `core/forms/`; `portable-fuzz` and the soak clean on **eleven** targets.
5. Golden suite green; every baseline that changed changed for a reason recorded in `golden/UPDATES.md`.
6. §8's readings recorded; `DW-5` closed if taken.
7. [`Stage9-Forms-Testing-Guide.md`](./Stage9-Forms-Testing-Guide.md) — written from this plan before the code, its
   automated half run green by me with **actual** output, its manual half walked and signed off **by you**.
8. No open S1 or S2 in its issue log.
9. `Architecture-FileMap.md` and `Implementation-Plan.md` updated in the same changes as the code.
