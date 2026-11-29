# Makes a Windows executable use UTF-8 as its process ANSI code page (Windows 10 1903 and newer), so the
# narrow argv, std::filesystem::path(std::string) and the CRT's narrow file APIs carry UTF-8 as they do on
# Linux and macOS. Inert on other platforms. MSVC's linker merges the added .manifest into the one it
# generates; other Windows toolchains embed it as a resource.
function(ecs3d_add_utf8_manifest TARGET)
  if(NOT WIN32)
    return()
  endif()

  set(_ecs3d_manifest "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Utf8.manifest")

  if(MSVC)
    target_sources(${TARGET} PRIVATE "${_ecs3d_manifest}")
    return()
  endif()

  if(NOT CMAKE_RC_COMPILER)
    message(WARNING "[Utf8Manifest] No resource compiler; ${TARGET} will use the system ANSI code page.")
    return()
  endif()

  set(_ecs3d_rc "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}Utf8Manifest.rc")
  file(GENERATE OUTPUT "${_ecs3d_rc}" CONTENT "#pragma code_page(65001)\n1 24 \"${_ecs3d_manifest}\"\n")
  set_source_files_properties("${_ecs3d_rc}" PROPERTIES GENERATED TRUE OBJECT_DEPENDS "${_ecs3d_manifest}")
  target_sources(${TARGET} PRIVATE "${_ecs3d_rc}")
endfunction()
