# SpatialAe — licensing report (Qt 6.10.3 and dependencies)

Status: **for review, nothing decided.** This is an engineering investigation, not legal advice.
No commercial distribution decision has been made. Section 7 lists the decisions that need an owner.

Date: December 2026. Scope: the Qt version and modules SpatialAe builds with today: Qt 6.10.3,
`msvc2022_64`, installed via aqtinstall from the open-source Qt repositories. Also covered: the
binaries `windeployqt` puts next to `SpatialAe.exe`, and the Microsoft components the build relies on.

## 1. Summary

| Question | Answer |
|---|---|
| Do all Qt modules share one open-source license? | **No.** Core, Gui, Qml, Quick, Quick Controls 2, Shader Tools and Svg are LGPL-3.0 (or GPL-2.0/3.0, or commercial). **Qt Quick 3D and Qt Quick Timeline are GPL-3.0-only (or commercial); there is no LGPL option.** |
| Can SpatialAe ship closed source on open-source Qt? | **No, not while it uses Qt Quick 3D.** Distributing a program that uses a GPL-3.0-only library means distributing the program under GPL-3.0 terms, including source. This contradicts a closed-source product. |
| Is a commercial Qt license necessary? | **Yes, for closed-source distribution with Qt Quick 3D** (the locked renderer in CLAUDE.md §2). The alternatives are to release SpatialAe under GPL-3.0, or to replace Qt Quick 3D. The latter is an architecture change that needs approval. See section 6. |
| Urgent? | **Yes.** Qt's FAQ says code developed under the open-source license may not move to a commercial license without The Qt Company's written consent. SpatialAe is being developed on open-source Qt now. Resolve this with Qt Sales early (section 7, D1). |
| Static linking? | Commercial: allowed. LGPL: possible only with relinking material, and Qt recommends dynamic linking. GPL: the whole program is GPL either way. SpatialAe links Qt dynamically today. |
| Third-party code | Qt's SBOM lists permissive licenses (MIT, BSD, Zlib, Apache-2.0, FTL, Unicode, IJG, libpng and others). They require notices, not source disclosure. Microsoft DXC and the MSVC runtime are under Microsoft redistribution terms. |

## 2. Sources and method

The facts below come from these sources, in order of authority:

1. **Qt's SPDX SBOMs shipped with the installation**: `C:\Qt\6.10.3\msvc2022_64\sbom\*.spdx.json`,
   one per repository: qtbase, qtdeclarative, qtquick3d, qtshadertools, qtquicktimeline, qtsvg,
   qttools, qttranslations. These give the declared license of every module, plugin and bundled
   third-party component.
2. Official Qt pages (read December 2026):
   - [Qt 6.10 licensing](https://doc.qt.io/qt-6.10/licensing.html): lists the modules not available
     under LGPL-3.0, including Qt Quick 3D and Qt Quick Timeline.
   - [Qt Quick 3D overview](https://doc.qt.io/qt-6.10/qtquick3d-index.html), "Licenses and
     Attributions": commercial or GPL-3.0, plus third-party list.
   - [Qt commercial licensing FAQ](https://www.qt.io/faq/qt-commercial-licensing): no mixing of
     open-source and commercial in one product; a license per developer; static linking allowed;
     written consent needed to move code from open source to commercial.
   - [Qt LGPL obligations](https://www.qt.io/licensing/open-source-lgpl-obligations).
3. The deployed build (`build/windows-msvc/bin/Release`): DLL imports via `dumpbin /dependents`,
   file version resources, and Qt's `config_*.summary` build configuration.
4. Microsoft:
   - Windows SDK license (`Windows Kits\10\Licenses\10.0.26100.0\sdk_license.rtf`, "Distributable
     Code" / REDIST.TXT);
   - [DXC NuGet package](https://www.nuget.org/packages/Microsoft.Direct3D.DXC) per-file license
     note;
   - [Build Tools license update (2022)](https://devblogs.microsoft.com/cppblog/updates-to-visual-studio-build-tools-license-for-c-and-cpp-open-source-projects/).

Not verified:
- The text of Qt's commercial license agreement. Only FAQ statements were read.
- The text of Microsoft's `LICENSE-MS.txt` for `dxil.dll`.
- The full current Visual Studio Build Tools license terms.

These are marked where they matter.

## 3. Qt modules used and their licenses

SPDX expressions are copied from Qt's SBOM. "LGPL" below means
`LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only`.
"GPL-only" means `LicenseRef-Qt-Commercial OR GPL-3.0-only`.

### 3.1 Linked directly by SpatialAe code

| Module | Used by | License |
|---|---|---|
| Qt Core | app, core, prototype | LGPL |
| Qt Gui | app, prototype | LGPL |
| Qt Qml | app, ui, prototype | LGPL |
| Qt Quick | app, ui, prototype | LGPL |
| Qt Quick Controls 2 | app, ui, prototype | LGPL |
| **Qt Quick 3D** | prototype (and the planned viewport) | **GPL-only** |
| Qt Test | unit tests only (not distributed) | LGPL |

### 3.2 Pulled in at runtime (deployed by windeployqt)

| Component (deployed file) | Why it ships | License |
|---|---|---|
| Qt6Quick3D, Quick3DRuntimeRender, Quick3DUtils, Quick3DHelpers, Quick3DHelpersImpl (+ QML plugins `qml/QtQuick3D/*`) | Qt Quick 3D and its Helpers | **GPL-only** |
| `qml/QtQuick3D/{AssetUtils, Effects, ParticleEffects, Particles3D, Xr, MaterialEditor, lightmapviewer}` | windeployqt copies the whole import tree | **GPL-only** (not used by SpatialAe) |
| `qml/QtQuick/Timeline` | copied by windeployqt; **not used**, removed | **GPL-only** |
| Qt6QuickTimeline (package `QuickTimeline`) | `Qt6Quick3DAssetUtils.dll` (model import, D7) links to it; without it SpatialAe.exe does not start | **GPL-only**; allowed for development builds (D7) |
| Qt6ShaderTools | runtime shader generation for Qt Quick 3D materials | LGPL |
| Qt6QmlMeta, QmlModels, QmlWorkerScript, QuickLayouts, QuickShapes, QuickEffects, QuickTemplates2, QuickControls2 styles and impl libraries | Qt Quick / Controls dependencies | LGPL |
| Qt6Network, Qt6OpenGL, Qt6Svg | transitive dependencies, image and icon plugins | LGPL |
| `platforms/qwindows.dll`, `imageformats/*`, `iconengines/qsvgicon.dll`, `generic/qtuiotouchplugin.dll`, `networkinformation/*`, `tls/qschannelbackend.dll` (HTTPS for Help > Send Feedback, through Windows' own TLS) | platform and format plugins | LGPL |
| `qmltooling/qmldbg_*` | QML debugger/profiler plugins | LGPL. **Should not ship** in a release (attack surface, no user value) |
| Qt translations (if shipped) | `qttranslations` | Commercial or BSD-3-Clause |

Notes:
- GPL-only parts of Qt 6.10.3 elsewhere: `QuickTestUtilsPrivate` and `QuickControlsTestUtilsPrivate`,
  test-only and not deployed. The official list also names Qt Graphs, Qt Quick 3D Physics, Qt
  Virtual Keyboard, Qt Lottie, Qt HTTP Server, Qt GRPC, Qt MQTT, Qt CoAP, Qt Network Authorization,
  Qt Qml Compiler and Qt Wayland Compositor. **Adding any of these later has the same consequence
  as Qt Quick 3D.**
- Qt build tools (moc, rcc, qmlcachegen, qsb, balsam and so on) are
  `GPL-3.0-only WITH Qt-GPL-exception-1.0`. The exception covers their generated output. Using them
  to build closed-source code is fine; they are not distributed.
- Qt Shader Tools is LGPL, but it is a load-time dependency of `Qt6Quick3DRuntimeRender.dll`. Its
  license does not change the Qt Quick 3D conclusion.

## 4. Third-party components inside the shipped Qt binaries

Taken from the SBOM attribution entries of the shipped modules. All are permissive. Their
obligation is to **reproduce copyright and license notices** in the distribution, plus Apache-2.0
NOTICE handling.

| Component | In | License (SPDX) |
|---|---|---|
| PCRE2 (+ sljit) | Qt Core | BSD-3-Clause with PCRE2 binary exception; BSD-2-Clause |
| zlib | Core, Gui, Network | Zlib |
| Unicode Character Database, CLDR | Core | Unicode-3.0 |
| double-conversion, easing, rfc6234 | Core | BSD-3-Clause |
| tinycbor | Core | MIT |
| tl-expected, SipHash, MD4, MD5, SHA-3 Keccak; BLAKE2 | Core | CC0-1.0; CC0-1.0 OR Apache-2.0 |
| SHA-1 | Core | public domain (LicenseRef) |
| SHA-3 endian helpers | Core | BSD-2-Clause |
| Apache Tika MIME types | Core | Apache-2.0 |
| libpng | Gui | Libpng AND libpng-2.0 |
| libjpeg (IJG) | Gui / jpeg plugin | IJG AND BSD-3-Clause |
| FreeType (+ zlib, BDF, PCF parts) | Gui | **FTL OR GPL-2.0-only**: choose FTL (requires a credit in documentation) |
| Gray raster | Gui | FTL OR GPL-2.0-only (same choice) |
| HarfBuzz | Gui | MIT |
| Vulkan Memory Allocator, D3D12 Memory Allocator, MiniEngine mipmap, md4c, WebGradients, OpenGL headers | Gui | MIT |
| Vulkan XML spec | Gui | Apache-2.0 OR MIT |
| Emoji segmenter | Gui | Apache-2.0 |
| Smooth scaling (Imlib2) | Gui | BSD-2-Clause AND Imlib2 |
| X server helper | Gui | X11 AND HPND |
| AGL font names | Gui | BSD-3-Clause |
| ICC sRGB profile | Gui | ICC license (LicenseRef) |
| Wintab headers | qwindows plugin | LicenseRef-Lcs-Telegraphics |
| libpsl + PSL data | Network | BSD-3-Clause; **MPL-2.0** (data file; MPL is file-level copyleft, so ship unmodified with notice) |
| masm (JIT macro assembler) | Qml | BSD-2-Clause |
| Yoga | QuickLayouts | MIT |
| Material shadow (Angular Material) | Controls Material style | MIT |
| xsvg | Svg | HPND-sell-variant |
| glslang | ShaderTools | BSD-3-Clause AND MIT-Khronos-old AND Apache-2.0 AND GPL-3.0-or-later **WITH Bison-exception-2.2** AND AML-glslang. The GPL part is Bison-generated parser code; the Bison exception allows distribution under other terms |
| SPIRV-Cross | ShaderTools | Apache-2.0 AND MIT-Khronos-old |
| xatlas, meshoptimizer | Quick3DUtils | MIT |
| Godot Fog, ProceduralSky | Quick3DRuntimeRender, Quick3DHelpers | MIT |
| tinyexr | Quick3DRuntimeRender | BSD-3-Clause |
| Intel Embree | listed for Qt Quick 3D (lightmap baking) | Apache-2.0. A string probe of the shipped DLLs found no Embree symbols; include the notice conservatively until confirmed |
| Assimp | `assetimporters/assimp.dll` plugin | BSD-3-Clause; the Qt plugin around it is **GPL-only**. Copied to development builds since model import (D7) |
| OpenXR SDK, jsoncpp, jnipp | Quick3DXr | Apache-2.0 / MIT. Quick3DXr is not deployed; remove `qml/QtQuick3D/Xr` |

Notes on the evidence:
- String probing of the release DLLs found glslang and SPIRV-Cross in `Qt6ShaderTools.dll`, xatlas
  in `Qt6Quick3DUtils.dll`, and HarfBuzz in `Qt6Gui.dll`.
- A missing string is not proof of absence, so the notice file should follow the SBOM.
- Several obligations depend on attribution text, which the SBOM and the Qt module docs
  ("Licenses and Attributions") carry. Generate the notice file from the SBOM, filtered to deployed
  components, rather than writing it by hand.

### 4.1 Non-Qt binaries in the deployment

| File | Origin | Terms | Recommendation |
|---|---|---|---|
| `dxcompiler.dll`, `dxil.dll` 1.9.2602.17 | Windows SDK `Redist\D3D\x64`, copied by windeployqt | Windows SDK license, "Distributable Code": files on Microsoft's REDIST.TXT list may be redistributed if the program adds significant primary functionality, and the license imposes conditions. DXC's NuGet package licenses `dxil.dll` under `LICENSE-MS.txt` and the rest under the LLVM license. **The exact `LICENSE-MS.txt` text was not verified.** | Confirm both files are on REDIST.TXT. Confirm the app needs them: they serve D3D12 runtime shader compilation, and the default backend is D3D11. Ship them only if needed, with their license files |
| `icuuc.dll` (ICU 72, WinBuild) | **Copied from `C:\Windows\System32`** because `Qt6Core.dll` imports the Windows ICU | Windows operating system component; not redistributable as part of an app | **Do not ship.** It is part of Windows 10 1703 and later, the supported range. Exclude it in packaging |
| MSVC runtime (`MSVCP140*`, `VCRUNTIME140*`, UCRT) | Required by every binary; **not deployed today** | Visual Studio distributable code (VC++ Redistributable) | Install `vc_redist.x64.exe` from the installer, or app-local deploy per Microsoft's terms |

### 4.2 Build toolchain (not distributed, but licensed)

- **Visual Studio Build Tools 2022.** Microsoft's 2022 update allows Build Tools without a Visual
  Studio license only for compiling open-source dependencies. Developing proprietary C++ code needs
  a Visual Studio license. SpatialAe's own code is proprietary, so each developer needs a Visual Studio
  license that covers this use, or must qualify for Community edition. **Verify against the current
  license terms** (decision D5).
- **CMake, Ninja, aqtinstall**: tools only, not distributed.
- **After Effects SDK** (future AEGP plugin): Adobe's SDK license governs the plugin. Not reviewed
  here. Keep the plugin free of Qt (CLAUDE.md §2 already makes it a separate process), so Qt terms
  never reach it.

## 5. Distribution obligations by licensing path

### 5.1 Commercial Qt license (all Qt modules under one commercial license)

- Covers Qt Quick 3D and Timeline; no source disclosure for SpatialAe.
- **Static or dynamic linking: both allowed.** Device locking is allowed.
- Per Qt's FAQ, each developer needs their own license, and all developers on a project need the
  same license type.
- The product must be built with the commercially licensed Qt. The FAQ prohibits mixing open-source
  and commercial Qt in one product.
- Third-party notices (section 4) are still required, since those licenses are independent of
  Qt's.
- Microsoft redistribution terms still apply (section 4.1).
- Exact agreement terms were not reviewed: distribution rights, deployment platforms, any
  runtime/distribution fees, and audit clauses. **Read the actual agreement before signing.**

### 5.2 LGPL-3.0 (possible only for the LGPL modules, so only without Qt Quick 3D)

From Qt's obligations page and LGPL-3.0:
- Provide the complete corresponding Qt source code, even if unmodified, or a written offer.
- Include the LGPL-3.0 (and GPL-3.0) license text, with a prominent notice that Qt is used under
  LGPL.
- The user must be able to replace or relink Qt and run the result. Dynamic linking (SpatialAe's
  current setup) meets this naturally. Static linking needs relinkable object files, and Qt
  recommends against it.
- No technical or contractual measure may prevent replacing the Qt libraries ("installation
  information"). This rules out locked-down distribution, which is irrelevant for a Windows desktop
  app if the DLLs stay replaceable.
- Any modifications to Qt itself must be published under LGPL.

### 5.3 GPL-3.0 (open-source path)

- SpatialAe as a whole would be distributed under GPL-3.0: full corresponding source of SpatialAe and Qt,
  license text, installation information.
- Static or dynamic linking makes no difference.
- **This contradicts the intended closed-source distribution.** Listed only for completeness.

### 5.4 Obligations common to every path

- A third-party notices file in the installer and an About → Licenses screen, generated from the
  SBOM for the deployed components.
- Do not ship files SpatialAe doesn't use: `qmltooling`, unused QML import trees (Timeline,
  QtQuick3D/Xr, Particles3D, MaterialEditor, lightmapviewer…), unused Controls styles, `tls`
  backends unless networking needs them, and `icuuc.dll`. This reduces license surface, size and
  attack surface.
- The C++ code must not use private Qt APIs. The viewport prototype already avoids them.

## 6. Options for SpatialAe's closed-source distribution

| Option | License cost | Engineering impact | Fit with CLAUDE.md |
|---|---|---|---|
| **A. Commercial Qt** (recommended for evaluation) | Per-developer subscription; contact Qt about the open-source development to date | None: keep Qt Quick 3D | Fully compatible with the locked architecture |
| B. LGPL Qt + replace Qt Quick 3D with a custom renderer on Qt RHI (LGPL Qt Gui) | No Qt license fee | Very large: renderer, materials, picking and so on. `QRhi` has only limited compatibility guarantees across Qt versions | **Architecture change.** CLAUDE.md §2 and §12 require approval and evidence that Qt Quick 3D cannot meet requirements. It can; the issue is licensing, so this needs an explicit decision |
| C. LGPL Qt + another LGPL 3D module (for example Qt 3D) | No fee | Large; Qt 3D's license and maintenance status in 6.10 **not verified** | Architecture change, as for B |
| D. Release SpatialAe under GPL-3.0 | None | None | Contradicts the closed-source distribution model |

The prototype findings (viewport report) show Qt Quick 3D meets the technical requirements. On
licensing alone, **option A is the only path that keeps the approved architecture and closed-source
distribution.** This is a recommendation for review, not a decision.

## 7. Decisions needed (owner: product/legal)

| # | Decision | Notes |
|---|---|---|
| D1 | **Contact The Qt Company before further development**: disclose that development started on open-source Qt 6.10.3 (repository history from the first commit), and get written terms for moving to commercial | Qt's FAQ says moving open-source-developed code to commercial needs written consent. Waiting makes this harder |
| D2 | **Decided 2026-12-23 by the project owner: option D.** SpatialAe is released under GPL-3.0 ([ADR 0003](../decisions/0003-gpl-license.md)) | Distribution is no longer blocked. The recommendation in section 6 was for closed-source distribution, which was given up |
| D3 | License type and seat count | One per developer; same type for all |
| D4 | Whether a future feature needs DXC (`dxcompiler.dll`/`dxil.dll`) | Default now: not shipped. D3D12 verified working without them (prototype smoke test) |
| D5 | Visual Studio licensing for each developer | Build Tools alone is not enough for proprietary code (per Microsoft 2022 statement) |
| D6 | Legal review of the commercial agreement text and of this report | This report is not legal advice |
| D7 | **Decided 2026-12-22 by the project owner: allowed for development builds only.** Qt's model importer: `Qt6Quick3DAssetImport.dll`, `Qt6Quick3DAssetUtils.dll` and `assetimporters/assimp.dll` (packages `Quick3DAssetImport`, `Quick3DAssetUtils`, `AssimpImporterPlugin`), and `Qt6QuickTimeline.dll` (`QuickTimeline`), which they link to | GPL-only like Qt Quick 3D; distribution allowed since D2. Used by the textured view's File > Import 3D Model. Listed in `gpl-only-allowlist.txt` |

## 8. Engineering actions that need no decision

Implemented (December 2026):

1. **Deployment pruning.** `cmake/QtDeployment.cmake` (`spatialae_deploy_qt_runtime`) runs windeployqt
   with `--no-system-dxc-compiler --skip-plugin-types qmltooling,generic,networkinformation`.
   It then runs `cmake/PruneQtDeployment.cmake`, which removes:
   - `icuuc.dll` and the DXC DLLs;
   - the OpenSSL and certificate-only TLS plugins (only `qschannelbackend` ships);
   - unused Controls styles;
   - unused QML imports, including the GPL-only `QtQuick/Timeline` and unused `QtQuick3D/*`
     imports;
   - their backing DLLs.

   The same pruning runs at `cmake --install` (`spatialae_install_qt_runtime`). Both smoke tests pass
   on the pruned folder (Debug and Release). The prototype also passes its 14 checks on Direct3D 12
   without DXC, so D4 defaults to "do not ship DXC" until a feature needs it. Deployment size,
   excluding test executables and `.pdb`, is 58 MB.
2. **Generated notices.** `scripts/generate-third-party-notices.ps1` maps every deployed Qt binary
   to its package in Qt's SBOM (`CONTAINS`), follows `DEPENDS_ON` into bundled third-party code,
   and writes:
   - `THIRD_PARTY_NOTICES.txt`: Qt modules with their files, third-party components with copyright
     and source, and the license texts;
   - `license-inventory.json`.

   Current Release deployment: 50 Qt components, 58 third-party components, 0 unmapped binaries.
   The **standard SPDX license texts** (MIT, BSD, Apache-2.0, LGPL/GPL and others: 23 texts) are
   read from `third_party/license-texts/<SPDX-ID>.txt` (SPDX License List v3.29.0).
3. **Help → About → Third-party licenses…** shows `THIRD_PARTY_NOTICES.txt`
   (`AppViewModel::thirdPartyNotices()`).
4. **`deployment_license_check` (CTest, label `licensing`)**, via
   `scripts/check-deployment-licenses.ps1`, fails on any of:
   - a GPL-only Qt component not listed in
     [`gpl-only-allowlist.txt`](gpl-only-allowlist.txt) (currently Qt Quick 3D and its model importer, D7, allowed by D2);
   - `icuuc.dll`, DXC or `qmltooling` present;
   - a binary missing from Qt's SBOM;
   - a missing license text.

   It checks the shared build folder, which holds both `SpatialAe.exe` and the prototype. `scripts/package.ps1` runs the
   same check on exactly the files that go into the installer.

Open items:

- ~~Populate `third_party/license-texts/`~~ **Done**: 23 texts from the SPDX License List
  v3.29.0, unmodified (provenance in `third_party/license-texts/README.md`).
  `deployment_license_check` now passes in Debug and Release. It was verified to fail when
  `icuuc.dll` is present.
- **Apache-2.0 NOTICE files** (Apache Tika MIME types, emoji segmenter, SPIRV-Cross; Embree and
  OpenXR if ever shipped). The SBOM does not carry NOTICE file contents. Check upstream for NOTICE
  files and append them.
- ~~Record the license decision as an ADR.~~ **Done**: [ADR 0003](../decisions/0003-gpl-license.md).
  D1, D3 and D5 apply only if SpatialAe should become closed source later.

## 9. How this report was produced (reproducible)

- SBOM table: parse `C:\Qt\6.10.3\msvc2022_64\sbom\*.spdx.json`, `packages[].licenseDeclared`
  (falling back to `licenseConcluded`).
- Deployed set: `build/windows-msvc/bin/Release` after `windeployqt`; imports via
  `dumpbin /dependents`; file origin via version resources and hash comparison with the Windows SDK
  `Redist\D3D\x64` files.
- Bundled-library checks: Qt `config_*.summary` (for example "Using system FreeType: no") and
  string probes of release DLLs.
