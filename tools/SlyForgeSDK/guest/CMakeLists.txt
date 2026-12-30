# Windows launcher companion for reviewing, approving and managing format-3 mods.
# No compiler, game files, users' projects or development SDK are shipped here.
set(SLY_BUNDLE_MOD_REVIEW AUTO CACHE STRING "Bundle the Windows mod reviewer (AUTO, ON or OFF)")
set_property(CACHE SLY_BUNDLE_MOD_REVIEW PROPERTY STRINGS AUTO ON OFF)
if(SLY_BUNDLE_MOD_REVIEW STREQUAL "OFF")
  return()
endif()
if(NOT SLY_BUNDLE_MOD_REVIEW MATCHES "^(AUTO|ON)$")
  message(FATAL_ERROR "SLY_BUNDLE_MOD_REVIEW must be AUTO, ON or OFF")
endif()

find_program(SLY_DOTNET_EXECUTABLE dotnet NO_CMAKE_FIND_ROOT_PATH)
if(SLY_DOTNET_EXECUTABLE)
  execute_process(COMMAND "${SLY_DOTNET_EXECUTABLE}" --version
                  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                  OUTPUT_VARIABLE sdk_version OUTPUT_STRIP_TRAILING_WHITESPACE
                  RESULT_VARIABLE sdk_result)
endif()
if(NOT SLY_DOTNET_EXECUTABLE OR NOT sdk_result EQUAL 0 OR sdk_version VERSION_LESS 9.0)
  if(SLY_BUNDLE_MOD_REVIEW STREQUAL "ON")
    message(FATAL_ERROR "Bundling SlyForge requires the .NET SDK 9 or later on the build host")
  endif()
  message(STATUS "Sly 3: .NET SDK 9+ unavailable. The launcher will look for an installed SlyForge reviewer.")
  return()
endif()

message(STATUS "Sly 3: bundling SlyForge package review (.NET SDK ${sdk_version})")
add_executable(sly-validate validate.cpp)
target_compile_features(sly-validate PRIVATE cxx_std_20)
target_link_options(sly-validate PRIVATE -static)
set_target_properties(sly-validate PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/native")

set(reviewer "${CMAKE_CURRENT_BINARY_DIR}/publish")
set(stamp "${CMAKE_CURRENT_BINARY_DIR}/review.stamp")
set(cli "${CMAKE_CURRENT_SOURCE_DIR}/cli/SlyForge.Cli.csproj")
set(gui "${CMAKE_CURRENT_SOURCE_DIR}/review/SlyForge.Review.csproj")
file(GLOB sources CONFIGURE_DEPENDS managed/*.cs managed/*.xaml cli/*.cs)
set(reviewer_rid win-x64)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
  set(reviewer_rid win-arm64)
endif()
set(publish_args --configuration Release --runtime ${reviewer_rid} --self-contained true
    --output "${reviewer}" --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/artifacts"
    -p:EnableWindowsTargeting=true -p:SlyReviewBundle=true -p:DebugType=None
    "-p:GuestValidatorPath=$<TARGET_FILE:sly-validate>")

# Build both assemblies against exactly the validator that accompanies them.
# Keep the intermediate files out of the checkout and install only this bundle.
add_custom_command(
  OUTPUT "${stamp}"
  BYPRODUCTS "${reviewer}/SlySdk.exe" "${reviewer}/SlyForge.Cli.exe"
             "${reviewer}/GuestSDK/sly-validate.exe"
             "${CMAKE_BINARY_DIR}/bin/SlyForge/SlySdk.exe"
             "${CMAKE_BINARY_DIR}/bin/SlyForge/SlyForge.Cli.exe"
             "${CMAKE_BINARY_DIR}/bin/SlyForge/GuestSDK/sly-validate.exe"
  COMMAND "${SLY_DOTNET_EXECUTABLE}" publish "${cli}" ${publish_args}
  COMMAND "${SLY_DOTNET_EXECUTABLE}" publish "${gui}" ${publish_args}
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${reviewer}" "${CMAKE_BINARY_DIR}/bin/SlyForge"
  COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
  DEPENDS sly-validate ${sources} "${cli}" "${gui}" Guest.targets ../src/media/slyforge-app.ico
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  COMMENT "Publishing the self-contained SlyForge mod reviewer for ${reviewer_rid}"
  VERBATIM)
add_custom_target(slyforge-review DEPENDS "${stamp}")
add_dependencies(cane-launcher slyforge-review)
install(DIRECTORY "${reviewer}/" DESTINATION bin/SlyForge COMPONENT SlyForgeReview)
