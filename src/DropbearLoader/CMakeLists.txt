# ---------------------------------------------------------------------------
# Neural Amp Modeler core
# ---------------------------------------------------------------------------
set(NAM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../external/NeuralAmpModelerCore")
set(NAM_DEPS_DIR "${NAM_ROOT}/Dependencies")

file(GLOB NAM_SOURCES CONFIGURE_DEPENDS
  "${NAM_ROOT}/NAM/*.cpp"
  "${NAM_ROOT}/NAM/*/*.cpp"
)

# Use an OBJECT library, not STATIC: the architecture parsers register
# themselves from static initializers. A static library would let the linker
# drop those object files (nothing references their symbols directly), which
# makes every model fail to load at runtime. Upstream NAM compiles these
# sources directly into each tool for the same reason.
add_library(nam_core OBJECT ${NAM_SOURCES})

target_include_directories(nam_core PUBLIC
  "${NAM_ROOT}"
  "${NAM_ROOT}/NAM"
  "${NAM_DEPS_DIR}/eigen"
  "${NAM_DEPS_DIR}/nlohmann"
  "${NAM_DEPS_DIR}/AudioDSPTools"
  "${NAM_DEPS_DIR}/AudioDSPTools/dsp"
)

target_compile_features(nam_core PUBLIC cxx_std_20)
# Keep these private: WIN32_LEAN_AND_MEAN removes headers that iPlug2 needs.
target_compile_definitions(nam_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
# Match upstream's default fast path for A2 WaveNet models. PUBLIC so the
# plugin translation units see the same declarations as the NAM sources.
target_compile_definitions(nam_core PUBLIC NAM_ENABLE_A2_FAST)

if(MSVC)
  target_compile_options(nam_core PRIVATE /bigobj /wd4244 /wd4267 /wd4996)
endif()

# ---------------------------------------------------------------------------
# Plugin
# ---------------------------------------------------------------------------
if(MSVC)
  add_compile_options(/bigobj)
endif()

set(MAIN_RC "${CMAKE_CURRENT_SOURCE_DIR}/resources/main.rc")

if(WIN32)
  set_source_files_properties("${MAIN_RC}" PROPERTIES
    COMPILE_FLAGS
      "/I\"${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts\" /I\"${CMAKE_CURRENT_SOURCE_DIR}/resources\""
  )
endif()

iplug_add_plugin(DropbearLoader
  SOURCES
    DropbearLoader.cpp
    DropbearLoaderApp.cpp
    DropbearLoaderFx.cpp
    DropbearLoaderLibrary.cpp
    DropbearLoaderMatch.cpp
    DropbearLoaderAutoLevel.cpp
    DropbearLoaderPresets.cpp
    DropbearLoaderState.cpp
    DropbearLoaderUi.cpp
    DropbearLoader.h
    AutoLevel.h
    BandCompressor.h
    BandSplitter.h
    config.h
    ControlTags.h
    ParamIds.h
    ConvolutionIRLoader.h
    IrLimits.h
    DspUtils.h
    DspDelay.h
    DspFilters.h
    DspLfo.h
    DspRouting.h
    DspSmoothing.h
    EffectChain.h
    EffectChain.cpp
    BpmControl.h
    FxChainController.h
    FxChainGainControl.h
    FxBoardCallbacks.h
    FxHandoff.h
    FxPedalBoardControl.h
    FxPedalInteraction.h
    FxPedalLayout.h
    FxPedalModel.h
    FxPedalTheme.h
    FxEffectCatalog.h
    FxNodeParams.h
    FxNodeParams.cpp
    DataRoot.h
    LibraryIndex.h
    LibraryController.h
    LibraryController.cpp
    LibraryLocation.h
    LibraryManager.h
    LibrarySession.h
    LibraryWorker.h
    MatchConstants.h
    MatchController.h
    MatchController.cpp
    NameUtils.h
    IconsFontaudio.h
    IconsFontRemix.h
    ModelSweep.h
    SweepGain.h
    NamProcessor.h
    NoiseGate.h
    PresetManager.h
    PresetController.h
    PresetController.cpp
    PresetList.h
    ReverbMix.h
    ReverbNormalizer.h
    ReverbStage.h
    Sha256.h
    Sha256.cpp
    StateFormat.h
    ToneEq.h
    UiButtons.h
    UiControls.h
    UiEffectPickerPopup.h
    UiFont.h
    UiLibraryBrowserPopup.h
    UiLibraryBrowserModel.h
    UiLibraryBrowserRows.h
    UiLibraryDetailsPopup.h
    UiListingCache.h
    UiMeterControl.h
    UiModal.h
    UiPresetControls.h
    UiPresetPopups.h
    UiPresetBrowserPopup.h
    UiPresetSavePopup.h
    UiPresetRenamePopups.h
    UiSettingsPopup.h
    UiStatusControl.h
    UiStyle.h
    effects/IEffect.h
    effects/CompressorEffect.h
    effects/ConvolutionReverbEffect.h
    effects/DigitalDelayEffect.h
    effects/BasicReverbEffect.h
    effects/DriveDsp.h
    effects/OverdriveEffect.h
    effects/DistortionEffect.h
    effects/FuzzEffect.h
    effects/BassOverdriveEffect.h
    effects/SaturationEffect.h
    effects/BassSaturationEffect.h
    effects/ChorusEffect.h
    effects/PhaserEffect.h
    effects/TremoloEffect.h
    effects/EnvelopeFilterEffect.h
    effects/AnalogDelayEffect.h
    effects/TapeDelayEffect.h
    effects/SlapbackEffect.h
    effects/OctaverEffect.h
    effects/BassChorusEffect.h
    effects/BassPreampEffect.h
    effects/OptoCompressorEffect.h
    effects/FetCompressorEffect.h
    effects/ShimmerReverbEffect.h
    effects/GraphicEqEffect.h
    resources/resource.h
  RESOURCES
    resources/fonts/ibm-plex-sans-medium.ttf
    resources/fonts/space-grotesk-medium.ttf
    resources/fonts/space-mono-regular.ttf
    resources/fonts/fontaudio.ttf
    resources/fonts/remixicon.ttf
  FORMATS APP VST3
)

# Link the NAM object library directly to the concrete targets. Going through
# iplug_add_plugin's LINK argument only reaches them via an INTERFACE library,
# and the object files do not get propagated that way.
target_link_libraries(DropbearLoader-app PRIVATE nam_core)
target_link_libraries(DropbearLoader-vst3 PRIVATE nam_core)

# The standalone app gets main.rc automatically; embed the same resource
# script in the VST3 so that the bundled fonts can be found on Windows.
if(WIN32)
  target_sources(DropbearLoader-vst3 PRIVATE "${MAIN_RC}")
  # Only the standalone root window is themed; dwmapi is not needed by the VST3.
  target_link_libraries(DropbearLoader-app PRIVATE dwmapi)
endif()
