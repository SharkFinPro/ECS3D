# Gives a Windows executable a VERSIONINFO resource (company, product, description, file and product version), so
# Explorer's Details tab and reputation-based scanners see a described binary instead of an anonymous one. The
# version is the engine's single VERSION file, read by the root CMakeLists. Inert on other platforms.
function(ecs3d_add_version_info TARGET DESCRIPTION)
  if(NOT WIN32)
    return()
  endif()

  if(NOT CMAKE_RC_COMPILER)
    message(WARNING "[VersionInfo] No resource compiler; ${TARGET} will carry no version information.")
    return()
  endif()

  set(_ecs3d_ver_parts)
  foreach(_part MAJOR MINOR PATCH TWEAK)
    if(ECS3D_VERSION_${_part})
      list(APPEND _ecs3d_ver_parts ${ECS3D_VERSION_${_part}})
    else()
      list(APPEND _ecs3d_ver_parts 0)
    endif()
  endforeach()

  list(JOIN _ecs3d_ver_parts "," ECS3D_RC_FILE_VERSION_COMMA)
  list(JOIN _ecs3d_ver_parts "." ECS3D_RC_FILE_VERSION_DOTS)
  string(REPLACE "\"" "\"\"" ECS3D_RC_DESCRIPTION "${DESCRIPTION}")
  set(ECS3D_RC_FILENAME "${TARGET}.exe")
  string(TIMESTAMP ECS3D_RC_YEAR "%Y" UTC)

  set(_ecs3d_rc "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}Version.rc")
  configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/VersionInfo.rc.in" "${_ecs3d_rc}" @ONLY)
  target_sources(${TARGET} PRIVATE "${_ecs3d_rc}")
endfunction()
