# Overlay ports

**One port lives here: `quickjs-ng`** (since 2026-12-31, Stage 9 guide I-08,
`claude-plan/Stage9-Forms-Testing-Guide.md` §8) — upstream's 0.19.0 where vcpkg's registry stops at
0.16.2, with one patch to the engine that RawPage's script budget depends on. Its `portfile.cmake`
says what changed, why, and when it goes.

A dependency lands here for one of two reasons:

1. **vcpkg lacks a serviceable port on the `x64-mingw-dynamic` triplet** — which is a *community*
   triplet, not a first-class one, and is precisely what risk **A5** asks about. A port that builds
   only under MSVC is a finding to be vendored here, **never** a reason to change the triplet:
   changing it would silently reintroduce the MSVC ABI question that consuming PDFium through a C API
   was designed to avoid.
2. **The product needs a version or a change the registry does not have** — added by the user's
   decision of 2026-12-31 for `quickjs-ng`. The change is a patch file beside the portfile, as small
   as the need, and the case that fails without it is named in the portfile, so the next version bump
   can be checked against it.

Each overlay port must carry, in its `portfile.cmake` header: what upstream port it derives from, what
was changed, why, and which stage owns removing it again.

**The CI caches its vcpkg binaries under a key that hashes this folder** (`.github/workflows/ci.yml`
and `fuzz-soak.yml`, every job): a change here must reach the key, or a job restores the archives
built before it and rebuilds the port on every run without saving it.

Referenced by `vcpkg-configuration.json` → `overlay-ports`.
