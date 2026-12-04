# Find a locally installed Foundry NDK. Never download proprietary SDK files.
set(NUKE_ROOT "" CACHE PATH "Nuke installation containing include/DDImage and DDImage import library")
find_path(Nuke_INCLUDE_DIR DDImage/PlanarIop.h PATHS "${NUKE_ROOT}/include" NO_DEFAULT_PATH)
find_path(Nuke_BUILD_INCLUDE_DIR Build/fnBuild.h PATHS "${NUKE_ROOT}/include" "${Nuke_INCLUDE_DIR}" NO_DEFAULT_PATH)
find_library(Nuke_DDImage_LIBRARY NAMES DDImage libDDImage PATHS "${NUKE_ROOT}" "${NUKE_ROOT}/lib" NO_DEFAULT_PATH)
include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Nuke REQUIRED_VARS Nuke_INCLUDE_DIR Nuke_DDImage_LIBRARY)
if(NOT Nuke_BUILD_INCLUDE_DIR)
 set(Nuke_BUILD_INCLUDE_DIR "${Nuke_INCLUDE_DIR}")
endif()
if(Nuke_FOUND AND NOT TARGET Nuke::DDImage)
 add_library(Nuke::DDImage UNKNOWN IMPORTED)
 set_target_properties(Nuke::DDImage PROPERTIES
  IMPORTED_LOCATION "${Nuke_DDImage_LIBRARY}"
  INTERFACE_INCLUDE_DIRECTORIES "${Nuke_INCLUDE_DIR};${Nuke_BUILD_INCLUDE_DIR}")
endif()
