set(
  star_core_SOURCES
  StarDataStreamDevices.cpp
  StarJsonExtra.cpp
  StarLuaConverters.cpp
  scripting/StarUtilityLuaBindings.cpp
)

function(escape_version_literal output value)
  string(REPLACE "\\" "\\\\" value "${value}")
  string(REPLACE "\"" "\\\"" value "${value}")
  string(REPLACE "\n" "\\n" value "${value}")
  string(REPLACE "\r" "\\r" value "${value}")
  set(${output} "${value}" PARENT_SCOPE)
endfunction()
escape_version_literal(escaped_source_identifier "${STAR_SOURCE_IDENTIFIER}")
escape_version_literal(escaped_asset_version "${ASTERBOUND_ASSET_VERSION}")
escape_version_literal(escaped_game_version "${STARBOUND_VERSION}")
configure_file(
  StarVersion.cpp.in
  "${CMAKE_CURRENT_BINARY_DIR}/StarVersion.cpp"
  @ONLY
)
add_library(star_core OBJECT ${star_core_SOURCES})
target_include_directories(
  star_core
  PRIVATE ${STAR_EXTERN_INCLUDES} ${STAR_CORE_INCLUDES}
)

# All importers share the bundled standard-library module from the parent.
# Thin global-type interfaces retain ordinary companions below;
# naturally self-contained core interfaces remain single-file.
add_library(star_modules STATIC)
target_sources(
  star_modules
  PUBLIC
    FILE_SET CXX_MODULES
      FILES
        StarVlqEncoding.cppm
        StarCurve25519.cppm
        StarBTree.cppm
        StarCasting.cppm
        StarStrongTypedef.cppm
        StarTypeIdentity.cppm
        StarDataStreamDevices.cppm
        StarDataStreamExtra.cppm
        StarJsonDiagnostic.cppm
        StarJsonValueCodec.cppm
        StarJsonCodec.cppm
        StarJsonExtra.cppm
        StarJsonFields.cppm
        StarJsonSchema.cppm
        StarLuaConverters.cppm
        StarNetImpl.cppm
        scripting/StarUtilityLuaBindings.cppm
        StarFormat.cppm
        StarTextFormatter.cppm
        StarHash.cppm
        StarFlatHashTable.cppm
        StarFlatHashMap.cppm
        StarFlatHashSet.cppm
        StarOptional.cppm
        StarList.cppm
        StarAssociativeStorage.cppm
        StarMap.cppm
        StarSet.cppm
        StarOrderedMap.cppm
        StarOrderedSet.cppm
        StarString.cppm
        StarStringView.cppm
        StarThread.cppm
        StarPerfectHash.cppm
        StarBiMap.cppm
        StarUniqueFunction.cppm
        StarIODevice.cppm
        StarFile.cppm
        StarDataStream.cppm
        StarXXHash.cppm
        StarDirectoryWatch.cppm
        StarResourceBudget.cppm
        StarSimd.cppm
        StarJson.cppm
        StarLogging.cppm
        StarFaultDisplay.cppm
        StarLua.cppm
        StarSha256.cppm
        StarImageScaling.cppm
        StarSecureRandom.cppm
        StarSignalHandler.cppm
        StarDynamicLib.cppm
        StarUdp.cppm
        StarNativeRuntime.cppm
        StarIODeviceCallbacks.cppm
        StarCompression.cppm
        StarJsonPatch.cppm
        StarTickRateMonitor.cppm
        StarUuid.cppm
        StarHostAddress.cppm
        StarSocket.cppm
        StarTcp.cppm
        StarWorkerPool.cppm
        StarOptionParser.cppm
        StarNumericOption.cppm
        StarShellParser.cppm
        StarWorldPressure.cppm
        StarExecution.cppm
        StarTask.cppm
        StarOwnerScheduler.cppm
        StarEngineKernel.cppm
        StarSimulationBatches.cppm
        StarPerformance.cppm
        StarJsonPath.cppm
        StarJsonParser.cppm
        StarJsonBuilder.cppm
        StarFormattedJson.cppm
        StarRpcPromise.cppm
        StarJsonRpc.cppm
        StarNetElement.cppm
        StarNetElementBasicFields.cppm
        StarNetChangeHistory.cppm
        StarNetElementContainers.cppm
        StarNetElementDynamicGroup.cppm
        StarNetElementFloatFields.cppm
        StarNetElementGroup.cppm
        StarNetElementSignal.cppm
        StarNetElementSyncGroup.cppm
        StarNetElementSystem.cppm
        StarNetElementTop.cppm
        StarAssetPath.cppm
        StarPathEmbed.cppm
        StarBTreeDatabase.cppm
        StarBuffer.cppm
        StarDirectives.cppm
        StarEncode.cppm
        StarImageOperationBudget.cppm
        StarImageProcessing.cppm
        StarLockFile.cppm
        StarPerlin.cppm
        StarText.cppm
        StarTime.cppm
        StarUnicode.cppm
        StarVersion.cppm
        StarZSTDCompression.cppm
        StarObserverStream.cppm
        StarPeriodic.cppm
        StarPeriodicFunction.cppm
        StarListener.cppm
        StarTtlCache.cppm
        StarLruCache.cppm
        StarWeightedPool.cppm
        StarParametricFunction.cppm
        StarMultiTable.cppm
        StarMultiArrayInterpolator.cppm
        StarSpatialHash2D.cppm
        StarSpline.cppm
        StarRandomPoint.cppm
        StarAStar.cppm
        StarEither.cppm
        StarRefPtr.cppm
        StarIdMap.cppm
        StarOutputProxy.cppm
        StarMemory.cppm
        StarNetCompatibility.cppm
        StarLexicalCast.cppm
        StarRandom.cppm
        StarByteArray.cppm
        StarBytes.cppm
        StarStaticRandom.cppm
        StarArray.cppm
        StarStaticVector.cppm
        StarSmallVector.cppm
        StarMultiArray.cppm
        StarMathCommon.cppm
        StarBlockAllocator.cppm
        StarAlgorithm.cppm
        StarPythonic.cppm
        StarVector.cppm
        StarMatrix3.cppm
        StarLine.cppm
        StarRect.cppm
        StarPoly.cppm
        StarInterpolation.cppm
        StarAudio.cppm
        StarColor.cppm
        StarFont.cppm
        StarFontBitmap.cppm
        StarImage.cppm
        StarInputEvent.cppm
        StarSectorArray2D.cppm
)
# Keep platform frames private; importing star.format needs no native unwinder.
target_sources(
  star_modules
  PRIVATE FILE_SET native_stack TYPE CXX_MODULES FILES StarNativeStack.cppm
)
target_sources(
  star_modules
  PRIVATE FILE_SET native_thread TYPE CXX_MODULES FILES StarThreadNative.cppm
)
target_sources(
  star_modules
  PRIVATE
    StarUuid.cpp
    StarHostAddress.cpp
    StarSocket.cpp
    StarTcp.cpp
    StarString.cpp
    StarStringView.cpp
    StarThread.cpp
    StarIODevice.cpp
    StarFile.cpp
    StarLockFile.cpp
    StarDataStream.cpp
    StarCompression.cpp
    StarCurve25519.cpp
    StarDynamicLib.cpp
    StarJson.cpp
    StarLogging.cpp
    StarLua.cpp
    StarNativeRuntime.cpp
    StarException.cpp
    StarWorkerPool.cpp
    StarExecution.cpp
    StarOptionParser.cpp
    StarShellParser.cpp
    StarJsonPath.cpp
    StarPerformance.cpp
    StarJsonBuilder.cpp
    StarFormattedJson.cpp
    StarJsonRpc.cpp
    StarNetElement.cpp
    StarNetElementBasicFields.cpp
    StarNetElementGroup.cpp
    StarNetElementSyncGroup.cpp
    StarByteArray.cpp
    StarLexicalCast.cpp
    StarMemory.cpp
    StarRandom.cpp
    StarPerlin.cpp
    StarAssetPath.cpp
    StarPathEmbed.cpp
    StarBTreeDatabase.cpp
    StarBuffer.cpp
    StarDirectives.cpp
    StarEncode.cpp
    StarImageProcessing.cpp
    StarText.cpp
    StarTime.cpp
    StarUnicode.cpp
    StarZSTDCompression.cpp
    StarListener.cpp
    StarAudio.cpp
    StarColor.cpp
    StarFont.cpp
    StarImage.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/StarVersion.cpp
)
if(STAR_SYSTEM_FAMILY_UNIX)
  target_sources(
    star_modules
    PRIVATE
      StarLockFile_unix.cpp
      StarTime_unix.cpp
      StarException_unix.cpp
      StarFile_unix.cpp
      StarThread_unix.cpp
      StarDirectoryWatch_unix.cpp
  )
elseif(STAR_SYSTEM_FAMILY_WINDOWS)
  target_sources(
    star_modules
    PUBLIC FILE_SET CXX_MODULES FILES StarWindowsDump.cppm
  )
  target_sources(
    star_modules
    PRIVATE FILE_SET windows_crt TYPE CXX_MODULES FILES StarWindowsCrt.cppm
  )
  target_sources(
    star_modules
    PRIVATE
      StarLockFile_windows.cpp
      StarTime_windows.cpp
      StarException_windows.cpp
      StarFile_windows.cpp
      StarThread_windows.cpp
      StarDirectoryWatch_windows.cpp
  )
endif()
set_target_properties(star_modules PROPERTIES CXX_SCAN_FOR_MODULES ON)
target_include_directories(
  star_modules
  PRIVATE ${STAR_EXTERN_INCLUDES} ${STAR_CORE_INCLUDES}
)
target_include_directories(
  star_modules
  SYSTEM
  PRIVATE ${STAR_XXHASH_INCLUDE_DIRS}
)
target_link_libraries(
  star_modules
  PRIVATE star_build_config star_module_dependencies star_core_dependencies
)
target_link_libraries(star_modules PRIVATE Freetype::Freetype)
target_link_libraries(star_modules PUBLIC star_std)
target_link_libraries(
  star_core
  PRIVATE star_modules star_build_config star_core_dependencies
)
# Sources that import a module need the module flags and the module dependency
# scan too; CMake only turns those on for targets that declare module sources.
set_target_properties(star_core PROPERTIES CXX_SCAN_FOR_MODULES ON)

# Keep terrain kernels out of fast-math callers, even on FMA targets.
star_image_math(StarPerlin.cpp)
star_image_math(
  StarColor.cpp
  StarColor.cppm
  StarImage.cpp
  StarImage.cppm
  StarImageProcessing.cpp
  StarImageProcessing.cppm
  StarImageScaling.cppm
  StarFont.cpp
  StarFontBitmap.cppm
)
