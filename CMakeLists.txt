cmake_minimum_required(VERSION 3.25)
project(HksrApi VERSION 4.8.1 LANGUAGES C CXX RC)
set(HKSR_API_INTERFACE_GENERATION 6)
set(HKSR_VERSION_PRERELEASE "" CACHE STRING "Optional prerelease label for development builds (e.g. dev)")
set(HKSR_BUILD_ID "" CACHE STRING "Optional build identifier (defaults to git short SHA or interface hash)")

if(HKSR_BUILD_ID STREQUAL "")
    execute_process(
        COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --short HEAD
        OUTPUT_VARIABLE _hksr_git_sha
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE _hksr_git_res)
    if(_hksr_git_res EQUAL 0 AND NOT _hksr_git_sha STREQUAL "")
        execute_process(
            COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" status --porcelain
            OUTPUT_VARIABLE _hksr_git_dirty
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE _hksr_git_dirty_res)
        if(_hksr_git_dirty_res EQUAL 0 AND NOT _hksr_git_dirty STREQUAL "")
            set(HKSR_API_BUILD_ID "g${_hksr_git_sha}-dirty")
        else()
            set(HKSR_API_BUILD_ID "g${_hksr_git_sha}")
        endif()
    else()
        file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/include/hksr/Interface.hpp" _hksr_h1)
        file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/include/hksr/presentation/PresentationContext.hpp" _hksr_h2)
        file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/native/include/hksr/bindings/PresentationBindings.hpp" _hksr_h3)
        file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/include/hksr/entity/EntityCreationTypes.hpp" _hksr_h4)
        file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/include/hksr/control/ActorControlSession.hpp" _hksr_h5)
        string(SHA256 _hksr_combined "${PROJECT_VERSION}:${HKSR_API_INTERFACE_GENERATION}:${_hksr_h1}:${_hksr_h2}:${_hksr_h3}:${_hksr_h4}:${_hksr_h5}")
        string(SUBSTRING "${_hksr_combined}" 0 8 _hksr_short)
        set(HKSR_API_BUILD_ID "h${_hksr_short}")
    endif()
else()
    set(HKSR_API_BUILD_ID "${HKSR_BUILD_ID}")
endif()
if(NOT HKSR_VERSION_PRERELEASE STREQUAL "")
    set(HKSR_API_DISPLAY_VERSION "${PROJECT_VERSION}-${HKSR_VERSION_PRERELEASE}+${HKSR_API_BUILD_ID}")
    set(HKSR_API_FILE_FLAGS "VS_FF_PRERELEASE")
else()
    set(HKSR_API_DISPLAY_VERSION "${PROJECT_VERSION}")
    set(HKSR_API_FILE_FLAGS "0")
endif()

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "HksrApi requires an x64 MSVC-compatible Windows toolchain")
endif()

# The native package shares C++ values with its consumers. Keep the binary's
# CRT explicit; the exported check rejects incompatible consumer settings.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
configure_file(cmake/CppAbi.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/CppAbi.hpp.in" @ONLY)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/abi/$<CONFIG>/hksr/CppAbi.hpp"
    INPUT "${CMAKE_CURRENT_BINARY_DIR}/CppAbi.hpp.in")

include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(cmake/Sources.cmake)
include(cmake/Dependencies.cmake)

# Shared native primitives and low-level binding tables, not a second game
# runtime or remote invocation API. Their separate include root prevents
# ordinary Api consumers from acquiring binding tables and native invocation
# access through transitive includes.
add_library(HksrApiNative STATIC native/src/MetadataReader.cpp
    native/src/ObjectAccess.cpp native/src/LoadedModule.cpp adapters/runtime/UnityMetadataLocator.cpp)
add_library(Hksr::NativeSupport ALIAS HksrApiNative)
set_target_properties(HksrApiNative PROPERTIES EXPORT_NAME NativeSupport)
target_compile_features(HksrApiNative PUBLIC cxx_std_17)
file(TO_NATIVE_PATH "${CMAKE_CURRENT_BINARY_DIR}" _hksr_native_bin_dir)
file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}" _hksr_native_src_dir)
target_compile_options(HksrApiNative PRIVATE /W4 /WX /utf-8 /experimental:deterministic
    "/pathmap:${_hksr_native_bin_dir}=build" "/pathmap:${_hksr_native_src_dir}=src")
target_compile_definitions(HksrApiNative PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(HksrApiNative PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(HksrApiNative PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/abi/$<CONFIG>>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/native/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/HksrApiNative>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_options(HksrApiNative PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/FIhksr/CppAbi.hpp>")

add_library(hksr_minhook STATIC
    "${hksr_minhook_SOURCE_DIR}/src/buffer.c"
    "${hksr_minhook_SOURCE_DIR}/src/hook.c"
    "${hksr_minhook_SOURCE_DIR}/src/trampoline.c"
    "${hksr_minhook_SOURCE_DIR}/src/hde/hde64.c")
target_include_directories(hksr_minhook PUBLIC "${hksr_minhook_SOURCE_DIR}/include")

add_library(HksrApiObjects OBJECT ${HKSR_API_SOURCES})
target_compile_features(HksrApiObjects PUBLIC cxx_std_17)
target_compile_definitions(HksrApiObjects PRIVATE HKSR_API_BUILD WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(HksrApiObjects PRIVATE /W4 /WX /utf-8)
target_include_directories(HksrApiObjects PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/abi/$<CONFIG>"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/native/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(HksrApiObjects PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/FIhksr/CppAbi.hpp>")
target_link_libraries(HksrApiObjects PRIVATE hksr_minhook HksrApiNative hksr_json)

configure_file(cmake/Version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/Version.rc" @ONLY)
add_library(HksrApi SHARED $<TARGET_OBJECTS:HksrApiObjects> "${CMAKE_CURRENT_BINARY_DIR}/Version.rc")
add_library(Hksr::Api ALIAS HksrApi)
set_target_properties(HksrApi PROPERTIES OUTPUT_NAME Hksr.Api EXPORT_NAME Api)
target_compile_features(HksrApi PUBLIC cxx_std_17)
target_compile_definitions(HksrApi PRIVATE HKSR_API_BUILD WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(HksrApi PRIVATE /W4 /WX /utf-8)
target_include_directories(HksrApi PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/abi/$<CONFIG>>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_options(HksrApi PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/FIhksr/CppAbi.hpp>")
target_link_libraries(HksrApi PRIVATE hksr_minhook HksrApiNative hksr_json)

if(BUILD_TESTING)
    function(hksr_add_whitebox_test TARGET TEST_NAME)
        add_executable(${TARGET} ${ARGN} $<TARGET_OBJECTS:HksrApiObjects>)
        target_compile_features(${TARGET} PRIVATE cxx_std_17)
        target_compile_definitions(${TARGET} PRIVATE HKSR_API_BUILD WIN32_LEAN_AND_MEAN NOMINMAX)
        target_compile_options(${TARGET} PRIVATE /W4 /WX /utf-8)
        target_include_directories(${TARGET} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(${TARGET} PRIVATE hksr_minhook HksrApiNative hksr_json)
        if(TEST_NAME)
            add_test(NAME ${TEST_NAME} COMMAND ${TARGET})
        endif()
    endfunction()

    # Black-box & ABI consumer tests against Hksr.Api.dll
    add_executable(LocalAssetBundleTests tests/unity/LocalAssetBundleTests.cpp)
    target_compile_options(LocalAssetBundleTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(LocalAssetBundleTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.local-asset-bundle COMMAND LocalAssetBundleTests)

    add_executable(GraphicsOverridesTests tests/rendering/GraphicsOverridesTests.cpp)
    target_compile_options(GraphicsOverridesTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(GraphicsOverridesTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.graphics-overrides COMMAND GraphicsOverridesTests)

    add_executable(NativeHooksTests tests/runtime/NativeHooksTests.cpp src/platform/NativeHooks.cpp)
    target_compile_features(NativeHooksTests PRIVATE cxx_std_17)
    target_compile_definitions(NativeHooksTests PRIVATE HKSR_API_BUILD)
    target_compile_options(NativeHooksTests PRIVATE /W4 /WX /utf-8)
    target_include_directories(NativeHooksTests PRIVATE include native/include src "${hksr_minhook_SOURCE_DIR}/include")
    add_test(NAME sdk.native-hooks COMMAND NativeHooksTests)

    add_executable(NativeNamedLookupTests tests/metadata/NativeNamedLookupTests.cpp)
    target_compile_options(NativeNamedLookupTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(NativeNamedLookupTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.native-named-lookup COMMAND NativeNamedLookupTests)

    add_executable(DiagnosticTraceTests tests/runtime/DiagnosticTraceTests.cpp src/runtime/RuntimeDiagnostics.cpp)
    target_compile_definitions(DiagnosticTraceTests PRIVATE HKSR_API_BUILD)
    target_compile_options(DiagnosticTraceTests PRIVATE /W4 /WX /utf-8)
    target_include_directories(DiagnosticTraceTests PRIVATE src)
    target_link_libraries(DiagnosticTraceTests PRIVATE HksrApiNative)
    add_test(NAME sdk.diagnostic-trace COMMAND DiagnosticTraceTests)

    add_library(AbiConsumer SHARED tests/package/AbiConsumer.cpp)
    target_compile_options(AbiConsumer PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AbiConsumer PRIVATE HksrApi)

    add_executable(AbiCapabilitiesTests tests/package/AbiCapabilitiesTests.cpp)
    target_compile_options(AbiCapabilitiesTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AbiCapabilitiesTests PRIVATE HksrApi HksrApiNative)
    add_dependencies(AbiCapabilitiesTests AbiConsumer)
    add_test(NAME sdk.interface-capabilities COMMAND AbiCapabilitiesTests "$<TARGET_FILE:AbiConsumer>")

    add_library(IncompatibleSdk SHARED tests/package/IncompatibleSdk.cpp)
    target_include_directories(IncompatibleSdk PRIVATE include)
    target_compile_features(IncompatibleSdk PRIVATE cxx_std_17)
    set_target_properties(IncompatibleSdk PROPERTIES OUTPUT_NAME Hksr.Api
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/incompatible-interface"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/incompatible-interface")

    add_executable(AbiLoadTests tests/package/AbiLoadTests.cpp)
    add_dependencies(AbiLoadTests AbiConsumer IncompatibleSdk)
    add_test(NAME sdk.interface-loading COMMAND AbiLoadTests "$<TARGET_FILE:AbiConsumer>"
        "$<TARGET_FILE:HksrApi>" "$<TARGET_FILE:IncompatibleSdk>")
    install(TARGETS AbiConsumer AbiLoadTests AbiCapabilitiesTests
        RUNTIME DESTINATION checks/abi${HKSR_API_INTERFACE_GENERATION}
        COMPONENT sdk_checks
        EXCLUDE_FROM_ALL)

    add_library(ContextConsumerCompile OBJECT tests/presentation/ContextConsumerCompile.cpp)
    target_compile_options(ContextConsumerCompile PRIVATE /W4 /WX /utf-8)
    target_link_libraries(ContextConsumerCompile PRIVATE HksrApi)

    add_executable(PresentationClientsTests tests/presentation/PresentationClientsTests.cpp)
    target_compile_options(PresentationClientsTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(PresentationClientsTests PRIVATE HksrApi)
    add_test(NAME sdk.presentation-clients COMMAND PresentationClientsTests)

    add_executable(PresentationReadsTests tests/presentation/PresentationReadsTests.cpp)
    target_compile_options(PresentationReadsTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(PresentationReadsTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.presentation-reads COMMAND PresentationReadsTests)

    add_executable(FaceMaterialComponentsTests tests/presentation/FaceMaterialComponentsTests.cpp)
    target_compile_options(FaceMaterialComponentsTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(FaceMaterialComponentsTests PRIVATE HksrApi)
    add_test(NAME sdk.face-material-components COMMAND FaceMaterialComponentsTests)

    add_executable(AnimationParameterTests tests/animation/AnimationParameterTests.cpp)
    target_compile_options(AnimationParameterTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AnimationParameterTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.animation-parameters COMMAND AnimationParameterTests)

    add_executable(ActorModelPresentationTests tests/model/ActorModelPresentationTests.cpp)
    target_compile_options(ActorModelPresentationTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(ActorModelPresentationTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.model-presentation COMMAND ActorModelPresentationTests)

    add_executable(ActorModelChangeTests tests/model/ActorModelChangeTests.cpp)
    target_compile_options(ActorModelChangeTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(ActorModelChangeTests PRIVATE HksrApi)
    add_test(NAME sdk.actor-model-change COMMAND ActorModelChangeTests)

    add_executable(ActorTimingTests tests/animation/ActorTimingTests.cpp tests/animation/ActorTimingNativeTests.cpp)
    target_compile_options(ActorTimingTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(ActorTimingTests PRIVATE HksrApi)
    add_test(NAME sdk.actor-timing COMMAND ActorTimingTests)

    add_executable(ActorBgmSyncTests tests/animation/ActorBgmSyncTests.cpp)
    target_compile_options(ActorBgmSyncTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(ActorBgmSyncTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.actor-bgm-sync COMMAND ActorBgmSyncTests)

    add_executable(EffectLayoutTests tests/presentation/effects/EffectLayoutTests.cpp)
    target_compile_options(EffectLayoutTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(EffectLayoutTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.effect-layout COMMAND EffectLayoutTests)

    add_executable(PartnerControlTests tests/control/PartnerControlSessionTests.cpp)
    target_compile_options(PartnerControlTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(PartnerControlTests PRIVATE HksrApi)
    add_test(NAME sdk.partner-controls COMMAND PartnerControlTests)

    add_executable(ExplorationNavigationTests tests/control/ExplorationNavigationTests.cpp)
    target_compile_options(ExplorationNavigationTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(ExplorationNavigationTests PRIVATE HksrApi)
    add_test(NAME sdk.exploration-navigation COMMAND ExplorationNavigationTests)

    add_executable(PartnerEventCleanupTests tests/entity/PartnerEventCleanupTests.cpp)
    target_compile_options(PartnerEventCleanupTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(PartnerEventCleanupTests PRIVATE HksrApi)
    add_test(NAME sdk.partner-event-cleanup COMMAND PartnerEventCleanupTests)

    add_executable(EffectSubmissionsTests tests/presentation/effects/EffectSubmissionsTests.cpp)
    target_compile_options(EffectSubmissionsTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(EffectSubmissionsTests PRIVATE HksrApi)
    add_test(NAME sdk.effect-submissions COMMAND EffectSubmissionsTests)

    add_executable(SoundRequestTests tests/presentation/audio/SoundRequestTests.cpp)
    target_compile_options(SoundRequestTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(SoundRequestTests PRIVATE HksrApi)
    add_test(NAME sdk.sound-requests COMMAND SoundRequestTests)

    add_executable(AudioPostRouteTests tests/presentation/audio/AudioPostRouteTests.cpp)
    target_compile_options(AudioPostRouteTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AudioPostRouteTests PRIVATE HksrApi)
    add_test(NAME sdk.audio-post-route COMMAND AudioPostRouteTests)

    add_executable(AttachmentVisibilityTests tests/presentation/AttachmentVisibilityTests.cpp)
    target_compile_options(AttachmentVisibilityTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AttachmentVisibilityTests PRIVATE HksrApi)
    add_test(NAME sdk.attachment-visibility COMMAND AttachmentVisibilityTests)

    add_executable(AttachmentScaleTests tests/presentation/AttachmentScaleTests.cpp)
    target_compile_options(AttachmentScaleTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AttachmentScaleTests PRIVATE HksrApi)
    add_test(NAME sdk.attachment-scale COMMAND AttachmentScaleTests)

    add_executable(AnimationMovementDataTests tests/presentation/movement/AnimationMovementDataTests.cpp)
    target_compile_options(AnimationMovementDataTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AnimationMovementDataTests PRIVATE HksrApi)
    add_test(NAME sdk.movement-data COMMAND AnimationMovementDataTests)

    add_executable(MovementHostTests tests/presentation/movement/MovementHostTests.cpp)
    target_compile_options(MovementHostTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(MovementHostTests PRIVATE HksrApi)
    add_test(NAME sdk.movement-host COMMAND MovementHostTests)

    add_executable(ProjectileTests tests/presentation/projectiles/ProjectileTests.cpp)
    target_compile_options(ProjectileTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(ProjectileTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.projectiles COMMAND ProjectileTests)

    add_executable(AnimationSequenceExecutionsTests tests/presentation/events/AnimationSequenceExecutionsTests.cpp)
    target_compile_options(AnimationSequenceExecutionsTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AnimationSequenceExecutionsTests PRIVATE HksrApi)
    add_test(NAME sdk.sequence-executions COMMAND AnimationSequenceExecutionsTests)

    add_executable(AnimationEventDefinitionsTests tests/presentation/events/AnimationEventDefinitionsTests.cpp)
    target_compile_options(AnimationEventDefinitionsTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(AnimationEventDefinitionsTests PRIVATE HksrApi)
    add_test(NAME sdk.event-definitions COMMAND AnimationEventDefinitionsTests)

    add_executable(MetadataCacheTests tests/metadata/MetadataCacheTests.cpp)
    target_include_directories(MetadataCacheTests PRIVATE include)
    target_compile_features(MetadataCacheTests PRIVATE cxx_std_17)
    target_compile_options(MetadataCacheTests PRIVATE /W4 /WX /utf-8)
    add_test(NAME sdk.metadata-cache COMMAND MetadataCacheTests)
    set_tests_properties(sdk.metadata-cache PROPERTIES TIMEOUT 10)

    add_executable(RuntimeClientsTests tests/runtime/RuntimeClientsTests.cpp)
    target_compile_options(RuntimeClientsTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(RuntimeClientsTests PRIVATE HksrApi)
    add_test(NAME sdk.runtime-clients COMMAND RuntimeClientsTests)

    add_executable(NativeSupportTests native/tests/NativeSupportTests.cpp)
    target_compile_options(NativeSupportTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(NativeSupportTests PRIVATE HksrApiNative)
    add_test(NAME sdk.native-support COMMAND NativeSupportTests)

    add_executable(ActorInputPolicyTests tests/model/ActorInputPolicyTests.cpp)
    target_compile_options(ActorInputPolicyTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(ActorInputPolicyTests PRIVATE HksrApi HksrApiNative)
    add_test(NAME sdk.actor-input-policy COMMAND ActorInputPolicyTests)

    add_executable(OperationTraceTests tests/runtime/OperationTraceTests.cpp)
    target_compile_options(OperationTraceTests PRIVATE /W4 /WX /utf-8)
    target_link_libraries(OperationTraceTests PRIVATE HksrApi)
    add_test(NAME sdk.operation-trace COMMAND OperationTraceTests)

    # White-box unit tests linked against HksrApiObjects (single compilation, no DLL/OBJ split)
    hksr_add_whitebox_test(ArtSecondaryMotionTests sdk.art-secondary-motion tests/model/ArtSecondaryMotionTests.cpp)
    hksr_add_whitebox_test(MaterialConsumerDrainTests sdk.material-consumer-drain tests/model/MaterialConsumerDrainTests.cpp)
    hksr_add_whitebox_test(ActorExpressionProfileTests sdk.actor-expression-profile tests/animation/ActorExpressionProfileTests.cpp)
    hksr_add_whitebox_test(IndependentClipsTests sdk.independent-clips tests/animation/IndependentClipsTests.cpp)
    hksr_add_whitebox_test(ExplorationControllerTests sdk.exploration-controller tests/entity/ExplorationControllerTests.cpp)
    hksr_add_whitebox_test(ActorVisualConfigurationTests sdk.actor-visual-configuration tests/model/ActorVisualConfigurationTests.cpp)
    hksr_add_whitebox_test(ActorRenderingTests sdk.actor-rendering tests/model/ActorRenderingTests.cpp)
    hksr_add_whitebox_test(TimelineTaskBindingsTests sdk.timeline-task-bindings tests/presentation/timeline/TimelineTaskBindingsTests.cpp)
    hksr_add_whitebox_test(ActorAudioSourceTests sdk.actor-audio-source tests/presentation/audio/ActorAudioSourceTests.cpp)
    hksr_add_whitebox_test(VoiceResourcesTests sdk.voice-resources tests/presentation/audio/VoiceResourcesTests.cpp)
    hksr_add_whitebox_test(AttachmentVisibilityNativeTests sdk.attachment-visibility-native tests/presentation/AttachmentVisibilityNativeTests.cpp)
    hksr_add_whitebox_test(AttachmentScaleNativeTests sdk.attachment-scale-native tests/presentation/AttachmentScaleNativeTests.cpp)
    hksr_add_whitebox_test(CharacterSkinTests sdk.character-skin tests/model/CharacterSkinTests.cpp)
    hksr_add_whitebox_test(CharacterSkinBindingsTests sdk.character-skin-bindings tests/model/CharacterSkinBindingsTests.cpp)
    hksr_add_whitebox_test(HksrApiTests "" ${HKSR_API_TEST_SOURCES})
    add_test(NAME sdk.boundaries COMMAND HksrApiTests
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/unity-asset-methods.tsv")

    add_test(NAME sdk.module-boundaries COMMAND ${CMAKE_COMMAND} -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckBoundaries.cmake")
    add_test(NAME sdk.installed-consumer COMMAND "${CMAKE_COMMAND}"
        "-DSDK_BUILD=${CMAKE_CURRENT_BINARY_DIR}" "-DSDK_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/package-test" "-DCONFIG=$<CONFIG>"
        "-DGENERATOR=${CMAKE_GENERATOR}" "-DINTERFACE_GENERATION=${HKSR_API_INTERFACE_GENERATION}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/TestInstalledConsumer.cmake")
    set_tests_properties(sdk.installed-consumer PROPERTIES TIMEOUT 120)
endif()

install(TARGETS HksrApi EXPORT HksrApiTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/abi/$<CONFIG>/hksr/CppAbi.hpp"
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/hksr)
install(TARGETS HksrApiNative EXPORT HksrApiNativeTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY native/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/HksrApiNative)
install(EXPORT HksrApiNativeTargets NAMESPACE Hksr:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HksrApiNative)
configure_package_config_file(cmake/HksrApiNativeConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/HksrApiNativeConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HksrApiNative)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/HksrApiNativeConfigVersion.cmake"
    COMPATIBILITY ExactVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/HksrApiNativeConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/HksrApiNativeConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HksrApiNative)
install(FILES "${hksr_minhook_SOURCE_DIR}/LICENSE.txt" DESTINATION ${CMAKE_INSTALL_DATADIR}/HksrApi/licenses/minhook)
install(FILES "${hksr_json_SOURCE_DIR}/LICENSE.MIT" DESTINATION ${CMAKE_INSTALL_DATADIR}/HksrApi/licenses/nlohmann)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/HksrApi/licenses)
install(FILES README.md BUILDING.md CONTRIBUTING.md LICENSE dependencies.json DESTINATION ${CMAKE_INSTALL_DATADIR}/HksrApi)
install(DIRECTORY docs/ DESTINATION ${CMAKE_INSTALL_DATADIR}/HksrApi/docs
    FILES_MATCHING PATTERN "*.md")
install(EXPORT HksrApiTargets NAMESPACE Hksr:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HksrApi)
configure_package_config_file(cmake/HksrApiConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/HksrApiConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HksrApi)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/HksrApiConfigVersion.cmake"
    COMPATIBILITY ExactVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/HksrApiConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/HksrApiConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HksrApi)
set(HKSR_API_TARGET_GAME_VERSION_OVERRIDE ""
    CACHE STRING "Optional target HSR client version override (defaults to PROJECT_VERSION major.minor.0)")
if(HKSR_API_TARGET_GAME_VERSION_OVERRIDE STREQUAL "")
    set(HKSR_API_TARGET_GAME_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.0")
else()
    set(HKSR_API_TARGET_GAME_VERSION "${HKSR_API_TARGET_GAME_VERSION_OVERRIDE}")
endif()
configure_file(cmake/api-manifest.json.in "${CMAKE_CURRENT_BINARY_DIR}/api-manifest.json" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/api-manifest.json" DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/api-manifest.json" DESTINATION .)
include(cmake/Distribution.cmake)
