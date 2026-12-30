# The .NET major version the managed assemblies target, and the SDK check built on it. A file of its own so that
# FindDotnet.cmake, which runs before ECS3DManaged.cmake is included, reads the same value.

# The launcher's csproj and every one under libs/ must agree, which DotnetRuntimeHelpTest enforces. Cached so that
# sibling directories see it.
set(ECS3D_DOTNET_MAJOR 10 CACHE INTERNAL ".NET major version of the managed assemblies")

function(ecs3d_dotnet_install_hint outText)
  set(${outText}
    "Install the .NET SDK (>= ${ECS3D_DOTNET_MAJOR}) from: https://dotnet.microsoft.com/download" PARENT_SCOPE)
endfunction()

# Sets <outError> to why an SDK of this `dotnet --version` cannot build the managed assemblies, or to "" if it can.
function(ecs3d_check_dotnet_sdk_version version outError)
  ecs3d_dotnet_install_hint(hint)
  set(error "")
  if(NOT version MATCHES "^([0-9]+)\\.")
    set(error "Could not read a .NET SDK version from '${version}'.\n${hint}")
  elseif(CMAKE_MATCH_1 LESS ECS3D_DOTNET_MAJOR)
    set(error ".NET SDK ${version} found, but >= ${ECS3D_DOTNET_MAJOR}.0 is required.\n${hint}")
  endif()
  set(${outError} "${error}" PARENT_SCOPE)
endfunction()
