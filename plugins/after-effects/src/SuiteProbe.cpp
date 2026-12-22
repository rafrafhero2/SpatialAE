// SpatialAe suite probe: an After Effects general plug-in (AEGP) that checks
// which SDK suite versions the running After Effects provides.
//
// At launch AE calls EntryPointFunc on its main thread. The probe tries to
// acquire every suite version declared in the SDK headers (AE_GeneralPlug.h,
// AE_GeneralPlugOld.h, AE_GeneralPlugPanels.h), releases each one at once and
// writes the results to %TEMP%\SpatialAe\aegp-suite-probe.txt. It registers no
// hooks or menus and changes nothing in the project.

#include "AEConfig.h"
#include "entry.h"

#include "AE_GeneralPlug.h"
#include "SPBasic.h"

#include <windows.h>

#include <cstdio>
#include <string>

extern "C" DllExport AEGP_PluginInitFuncPrototype EntryPointFunc;

namespace {

struct SuiteVersion
{
    const char *name;
    int version;
    const char *macro;
    const char *headerNote;
};

// Generated from the SDK 27.0.0 headers: suite name, version number, the
// header's version macro and its "frozen in" comment.
constexpr SuiteVersion kSuites[] = {
    {"AEGP Artisan Util Suite", 1, "kAEGPArtisanUtilSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Camera Suite", 1, "kAEGPCameraSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Camera Suite", 2, "kAEGPCameraSuiteVersion2", "frozen in AE 5.5"},
    {"AEGP Canvas Suite", 4, "kAEGPCanvasSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Canvas Suite", 6, "kAEGPCanvasSuiteVersion2", "frozen in AE 5.5"},
    {"AEGP Canvas Suite", 9, "kAEGPCanvasSuiteVersion4", "frozen AE 6.0"},
    {"AEGP Canvas Suite", 10, "kAEGPCanvasSuiteVersion5", "frozen in AE 6.5"},
    {"AEGP Canvas Suite", 11, "kAEGPCanvasSuiteVersion6", "frozen in AE 7.0"},
    {"AEGP Canvas Suite", 13, "kAEGPCanvasSuiteVersion7", "frozen in AE 8.0, source code-compatible additions in 64-bit"},
    {"AEGP Canvas Suite", 14, "kAEGPCanvasSuiteVersion8", "frozen in AE 12.0"},
    {"AEGP Collection Suite", 1, "kAEGPCollectionSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Collection Suite", 2, "kAEGPCollectionSuiteVersion2", "frozen in AE 6.5"},
    {"PF Color Settings Suite", 1, "kAEGPColorSettingsSuiteVersion1", "frozen in AE 7.0"},
    {"PF Color Settings Suite", 3, "kAEGPColorSettingsSuiteVersion2", "frozen in AE 8.0"},
    {"PF Color Settings Suite", 4, "kAEGPColorSettingsSuiteVersion3", "frozen in AE 16.1; adding an API to set working color space"},
    {"PF Color Settings Suite", 5, "kAEGPColorSettingsSuiteVersion4", "frozen in AE 22.6; get OCIO Color information"},
    {"PF Color Settings Suite", 6, "kAEGPColorSettingsSuiteVersion5", "frozen in AE 23.2; Add APIs to get OCIO Config file, Display"},
    {"PF Color Settings Suite", 7, "kAEGPColorSettingsSuiteVersion6", "frozen in AE 25.1; Add APIs to get color management settings"},
    {"AEGP Command Suite", 1, "kAEGPCommandSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Comp Suite", 4, "kAEGPCompSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Comp Suite", 6, "kAEGPCompSuiteVersion2", "frozen in AE 5.5"},
    {"AEGP Comp Suite", 7, "kAEGPCompSuiteVersion3", "frozen AE 6.0"},
    {"AEGP Comp Suite", 9, "kAEGPCompSuiteVersion4", "frozen AE 6.5"},
    {"AEGP Comp Suite", 11, "kAEGPCompSuiteVersion5", "frozen AE 7.0"},
    {"AEGP Comp Suite", 14, "kAEGPCompSuiteVersion6", "frozen in AE 8.0"},
    {"AEGP Comp Suite", 15, "kAEGPCompSuiteVersion7", "frozen in AE 9.0"},
    {"AEGP Comp Suite", 18, "kAEGPCompSuiteVersion8", "frozen in AE 10.5"},
    {"AEGP Comp Suite", 19, "kAEGPCompSuiteVersion9", "frozen in AE 11"},
    {"AEGP Comp Suite", 21, "kAEGPCompSuiteVersion10", "frozen in AE 12"},
    {"AEGP Comp Suite", 25, "kAEGPCompSuiteVersion11", "frozen in AE 23.5"},
    {"AEGP Comp Suite", 26, "kAEGPCompSuiteVersion12", "frozen in AE 24.0"},
    {"AEGP Comp Suite", 27, "kAEGPCompSuiteVersion13", "frozen in AE 26.3"},
    {"AEGP Composite Suite", 4, "kAEGPCompositeSuiteVersion2", "frozen in AE 10.0"},
    {"AEGP Dynamic Stream Suite", 1, "kAEGPDynamicStreamSuiteVersion1", "frozen in AE 6.0"},
    {"AEGP Dynamic Stream Suite", 2, "kAEGPDynamicStreamSuiteVersion2", "frozen in AE 6.5"},
    {"AEGP Dynamic Stream Suite", 3, "kAEGPDynamicStreamSuiteVersion3", "frozen in AE 7.0"},
    {"AEGP Dynamic Stream Suite", 5, "kAEGPDynamicStreamSuiteVersion4", "frozen in AE 9.0"},
    {"AEGP Effect Suite", 1, "kAEGPEffectSuiteVersion1", "frozen in AE 5.5"},
    {"AEGP Effect Suite", 2, "kAEGPEffectSuiteVersion2", "frozen in AE 6.5"},
    {"AEGP Effect Suite", 3, "kAEGPEffectSuiteVersion3", "frozen in AE 7.0"},
    {"AEGP Effect Suite", 4, "kAEGPEffectSuiteVersion4", "frozen in AE 13.0"},
    {"AEGP Effect Suite", 5, "kAEGPEffectSuiteVersion5", "frozen in AE 24.1"},
    {"AEGP File Import Manager Suite", 3, "kAEGPFIMSuiteVersion3", "frozen in AE 10.0"},
    {"AEGP File Import Manager Suite", 4, "kAEGPFIMSuiteVersion4", "frozen in AE 17.0"},
    {"AEGP Footage Suite", 11, "kAEGPFootageSuiteVersion5", "frozen in AE 10.0"},
    {"AEGP Guide Suite", 1, "kAEGPGuideSuiteVersion1", "frozen in AE 26.0"},
    {"AEGP Guide Suite", 2, "kAEGPGuideSuiteVersion2", "frozen in AE 26.2"},
    {"AEGP IO In Suite", 5, "kAEGPIOInSuiteVersion4", "frozen in AE 10"},
    {"AEGP IO In Suite", 6, "kAEGPIOInSuiteVersion5", "frozen in AE 12"},
    {"AEGP IO In Suite", 7, "kAEGPIOInSuiteVersion6", "frozen in AE 25"},
    {"AEGP IO In Suite", 8, "kAEGPIOInSuiteVersion7", "frozen in AE 25.3"},
    {"AEGP IO Out Suite", 7, "kAEGPIOOutSuiteVersion4", "frozen in AE 10.0"},
    {"AEGP IO Out Suite", 8, "kAEGPIOOutSuiteVersion5", "frozen in AE 17.0"},
    {"AEGP IO Out Suite", 9, "kAEGPIOOutSuiteVersion6", "frozen in AE 25.2"},
    {"AEGP Item Suite", 3, "kAEGPItemSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Item Suite", 4, "kAEGPItemSuiteVersion2", ""},
    {"AEGP Item Suite", 5, "kAEGPItemSuiteVersion3", "frozen in 5.5.1"},
    {"AEGP Item Suite", 6, "kAEGPItemSuiteVersion4", "frozen in AE 6.0"},
    {"AEGP Item Suite", 7, "kAEGPItemSuiteVersion5", "frozen in AE 6.5"},
    {"AEGP Item Suite", 10, "kAEGPItemSuiteVersion6", "frozen in AE 7.0"},
    {"AEGP Item Suite", 11, "kAEGPItemSuiteVersion7", "frozen in AE 8.0"},
    {"AEGP Item Suite", 13, "kAEGPItemSuiteVersion8", "frozen in AE 9.0"},
    {"AEGP Item Suite", 14, "kAEGPItemSuiteVersion9", "frozen in AE 14.1"},
    {"AEGP Item View Suite", 1, "kAEGPItemViewSuiteVersion1", "frozen in AE 13.6"},
    {"AEGP Item View Suite", 2, "kAEGPItemViewSuiteVersion2", "frozen in AE 26.0"},
    {"AEGP Iterate Suite", 1, "kAEGPIterateSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Iterate Suite", 2, "kAEGPIterateSuiteVersion2", "frozen in AE 22.0"},
    {"AEGP Keyframe Suite", 1, "kAEGPKeyframeSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Keyframe Suite", 2, "kAEGPKeyframeSuiteVersion2", "frozen in 5.5"},
    {"AEGP Keyframe Suite", 3, "kAEGPKeyframeSuiteVersion3", "frozen in 6.5"},
    {"AEGP Keyframe Suite", 4, "kAEGPKeyframeSuiteVersion4", "frozen in 8"},
    {"AEGP Keyframe Suite", 5, "kAEGPKeyframeSuiteVersion5", "frozen in 22.5"},
    {"AEGP Layer Render Options Suite", 1, "kAEGPLayerRenderOptionsSuiteVersion1", "frozen in 13.0"},
    {"AEGP Layer Render Options Suite", 2, "kAEGPLayerRenderOptionsSuiteVersion2", "frozen in 13.5"},
    {"AEGP Layer Suite", 5, "kAEGPLayerSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Layer Suite", 7, "kAEGPLayerSuiteVersion2", "frozen in AE 5.5"},
    {"AEGP Layer Suite", 8, "kAEGPLayerSuiteVersion3", "frozen AE 6.0"},
    {"AEGP Layer Suite", 10, "kAEGPLayerSuiteVersion4", "frozen AE 6.5"},
    {"AEGP Layer Suite", 11, "kAEGPLayerSuiteVersion5", "frozen AE 7.0"},
    {"AEGP Layer Suite", 12, "kAEGPLayerSuiteVersion6", "frozen AE 9.0"},
    {"AEGP Layer Suite", 13, "kAEGPLayerSuiteVersion7", "frozen AE 10.0 build 396"},
    {"AEGP Layer Suite", 14, "kAEGPLayerSuiteVersion8", "frozen AE 12.0 x300"},
    {"AEGP Layer Suite", 15, "kAEGPLayerSuiteVersion9", "frozen AE 23.0"},
    {"AEGP Light Suite", 1, "kAEGPLightSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Light Suite", 2, "kAEGPLightSuiteVersion2", "frozen in AE 5.5"},
    {"AEGP Light Suite", 3, "kAEGPLightSuiteVersion3", "frozen in AE 24.4"},
    {"AEGP Marker Suite", 1, "kAEGPMarkerSuiteVersion1", "frozen in AE 8.0"},
    {"AEGP Marker Suite", 2, "kAEGPMarkerSuiteVersion2", "frozen in AE 9.0"},
    {"AEGP Marker Suite", 3, "kAEGPMarkerSuiteVersion3", "frozen in AE 16.0"},
    {"AEGP Mask Outline Suite", 2, "kAEGPMaskOutlineSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Mask Outline Suite", 3, "kAEGPMaskOutlineSuiteVersion2", "frozen in AE 5.5"},
    {"AEGP Mask Outline Suite", 5, "kAEGPMaskOutlineSuiteVersion3", "frozen in AE 11"},
    {"AEGP Layer Mask Suite", 2, "kAEGPMaskSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Layer Mask Suite", 3, "kAEGPMaskSuiteVersion2", "frozen in AE 5.5"},
    {"AEGP Layer Mask Suite", 4, "kAEGPMaskSuiteVersion3", "frozen AE 6.0"},
    {"AEGP Layer Mask Suite", 5, "kAEGPMaskSuiteVersion4", "frozen AE 6.5"},
    {"AEGP Layer Mask Suite", 6, "kAEGPMaskSuiteVersion5", "frozen AE 10"},
    {"AEGP Layer Mask Suite", 7, "kAEGPMaskSuiteVersion6", "frozen AE 11"},
    {"AEGP Math Suite", 1, "kAEGPMathSuiteVersion1", "frozen AE 15.0"},
    {"AEGP Memory Suite", 1, "kAEGPMemorySuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Output Module Suite", 4, "kAEGPOutputModuleSuiteVersion4", "frozen in AE 10.0"},
    {"AEGP PF Interface Suite", 1, "kAEGPPFInterfaceSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Workspace Panel Suite", 1, "kAEGPPanelSuiteVersion1", "frozen in AE 8.0"},
    {"AEGP Persistent Data Suite", 3, "kAEGPPersistentDataSuiteVersion3", "frozen in AE 10.0"},
    {"AEGP Persistent Data Suite", 4, "kAEGPPersistentDataSuiteVersion4", "frozen in AE 12.0"},
    {"AEGP Proj Suite", 8, "kAEGPProjSuiteVersion5", "frozen in AE 10.0"},
    {"AEGP Proj Suite", 9, "kAEGPProjSuiteVersion6", "frozen in AE 10.5"},
    {"AEGP QueryXform Suite", 1, "kAEGPQueryXformSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP QueryXform Suite", 4, "kAEGPQueryXformSuiteVersion2", "frozen in AE 6.0"},
    {"AEGP Render Queue Item Suite", 1, "kAEGPRQItemSuiteVersion1", "frozen in AE 6.0"},
    {"AEGP Render Queue Item Suite", 3, "kAEGPRQItemSuiteVersion2", "frozen in AE 6.5"},
    {"AEGP Render Queue Item Suite", 4, "kAEGPRQItemSuiteVersion3", "frozen in AE 7.0"},
    {"AEGP Render Queue Item Suite", 5, "kAEGPRQItemSuiteVersion4", "frozen in AE 14.1"},
    {"AEGP Register Suite", 6, "kAEGPRegisterSuiteVersion5", "frozen AE 10.0"},
    {"AEGP Render Asyc Manager Suite", 1, "kAEGPRenderAsyncManagerSuiteVersion1", "frozen in 13.5"},
    {"AEGP Render Options Suite", 1, "kAEGPRenderOptionsSuiteVersion1", "frozen in AE 5.5.1"},
    {"AEGP Render Options Suite", 2, "kAEGPRenderOptionsSuiteVersion2", "frozen in AE 7.0"},
    {"AEGP Render Options Suite", 3, "kAEGPRenderOptionsSuiteVersion3", "frozen in AE 7.01"},
    {"AEGP Render Options Suite", 4, "kAEGPRenderOptionsSuiteVersion4", "frozen in AE 10.5"},
    {"AEGP RenderQueue Monitor Suite", 1, "kAEGPRenderQueueMonitorSuiteVersion1", "frozen AE 11.0"},
    {"AEGP Render Queue Suite", 1, "kAEGPRenderQueueSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Render Suite", 1, "kAEGPRenderSuiteVersion1", "frozen in AE 5.5.1"},
    {"AEGP Render Suite", 2, "kAEGPRenderSuiteVersion2", "frozen in 6.5"},
    {"AEGP Render Suite", 3, "kAEGPRenderSuiteVersion3", "frozen in 11.0"},
    {"AEGP Render Suite", 5, "kAEGPRenderSuiteVersion4", "frozen in 13.0"},
    {"AEGP Render Suite", 8, "kAEGPRenderSuiteVersion5", "frozen in 13.5"},
    {"AEGP Stream Suite", 4, "kAEGPStreamSuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Stream Suite", 7, "kAEGPStreamSuiteVersion2", "frozen in AE 6.5"},
    {"AEGP Stream Suite", 8, "kAEGPStreamSuiteVersion3", "frozen in AE 8"},
    {"AEGP Stream Suite", 9, "kAEGPStreamSuiteVersion4", "frozen in AE 9"},
    {"AEGP Stream Suite", 10, "kAEGPStreamSuiteVersion5", "frozen in AE 15"},
    {"AEGP Stream Suite", 11, "kAEGPStreamSuiteVersion6", "frozen in AE 22.5"},
    {"AEGP Stream Suite", 12, "kAEGPStreamSuiteVersion7", "Render-stage value of a PF_Param_LAYER stream. A layer param"},
    {"AEGP Text Document Suite", 1, "kAEGPTextDocumentSuiteVersion1", "frozen in AE 6.0"},
    {"AEGP Text Layer Suite", 1, "kAEGPTextLayerSuiteVersion1", "frozen in AE 6.0"},
    {"AEGP Tracker Suite", 1, "kAEGPTrackerSuiteVersion1", "frozen in AE 6.0"},
    {"AEGP Tracker Utility Suite", 1, "kAEGPTrackerUtilitySuiteVersion1", "frozen in AE 6.0"},
    {"AEGP Utility Suite", 3, "kAEGPUtilitySuiteVersion1", "frozen in AE 5.0"},
    {"AEGP Utility Suite", 5, "kAEGPUtilitySuiteVersion2", "frozen in AE 6.0"},
    {"AEGP Utility Suite", 7, "kAEGPUtilitySuiteVersion3", "frozen in AE 6.5"},
    {"AEGP Utility Suite", 10, "kAEGPUtilitySuiteVersion4", "frozen in AE 7.0"},
    {"AEGP Utility Suite", 11, "kAEGPUtilitySuiteVersion5", "frozen in AE 8.0"},
    {"AEGP Utility Suite", 13, "kAEGPUtilitySuiteVersion6", "frozen in AE 12.0"},
    {"AEGP World Suite", 1, "kAEGPWorldSuiteVersion1", "frozen AE 6.0"},
    {"AEGP World Suite", 2, "kAEGPWorldSuiteVersion2", "frozen in AE 6.5"},
    {"AEGP World Suite", 3, "kAEGPWorldSuiteVersion3", "frozen in AE 7.0"},
};

std::wstring logPath()
{
    wchar_t temp[MAX_PATH + 1] = {};
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    std::wstring dir = (n > 0 && n <= MAX_PATH) ? std::wstring(temp, n) : std::wstring(L".\\");
    dir += L"SpatialAe";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\aegp-suite-probe.txt";
}

} // namespace

A_Err EntryPointFunc(struct SPBasicSuite *pica_basicP, A_long major_versionL, A_long minor_versionL,
                     AEGP_PluginID aegp_plugin_id, AEGP_GlobalRefcon * /*global_refconP*/)
{
    if (!pica_basicP)
        return A_Err_NONE;

    FILE *file = nullptr;
    if (_wfopen_s(&file, logPath().c_str(), L"w") != 0 || !file)
        return A_Err_NONE; // never fail AE's launch because of the log

    std::fprintf(file, "SpatialAe AEGP suite probe\n");
    std::fprintf(file, "built with After Effects SDK 27.0.0 headers\n");
    std::fprintf(file, "entry point: major_version %ld, minor_version %ld, plugin id %ld\n",
                 static_cast<long>(major_versionL), static_cast<long>(minor_versionL),
                 static_cast<long>(aegp_plugin_id));
    std::fprintf(file, "thread id %lu\n\n", GetCurrentThreadId());
    std::fprintf(file, "result\tsuite\tversion\tmacro\theader note\terror\n");

    int found = 0;
    int missing = 0;
    for (const SuiteVersion &s : kSuites) {
        const void *suite = nullptr;
        const SPErr err = pica_basicP->AcquireSuite(s.name, s.version, &suite);
        const bool ok = err == kSPNoError && suite != nullptr;
        if (err == kSPNoError)
            pica_basicP->ReleaseSuite(s.name, s.version);
        ok ? ++found : ++missing;
        std::fprintf(file, "%s\t%s\t%d\t%s\t%s\t%ld\n", ok ? "OK" : "MISSING", s.name, s.version, s.macro,
                     s.headerNote, static_cast<long>(err));
    }
    std::fprintf(file, "\n%d available, %d missing\n", found, missing);
    std::fclose(file);
    return A_Err_NONE;
}
