project(ECS3DSim)

add_library(${PROJECT_NAME}
  PhysicsSystem.cpp
  PhysicsSystem.h
  ParticleLifetimeSystem.cpp
  ParticleLifetimeSystem.h
  FixedTimestep.cpp
  FixedTimestep.h
  ComponentAccess.h
  InertiaTensor.cpp
  InertiaTensor.h
  KinematicMotion.cpp
  KinematicMotion.h
  CenterOfMass.h
  CollisionContacts.cpp
  CollisionSystem.cpp
  CollisionSystem.h
  ContactSolver.cpp
  ContactSolver.h
  CollisionFilters.h
  ContactMaterials.cpp
  ContactMaterials.h
  UnsweptMotion.cpp
  UnsweptMotion.h
  collisions/NarrowPhase.cpp
  collisions/NarrowPhase.h
  collisions/Simplex.cpp
  collisions/Simplex.h
  collisions/Polytope.cpp
  collisions/Polytope.h
  collisions/ContactManifold.cpp
  collisions/ContactManifold.h
  collisions/FaceManifold.cpp
  collisions/FaceManifold.h
  collisions/ManifoldInternal.h
  collisions/MeshBody.cpp
  collisions/MeshBody.h
  collisions/MeshContact.cpp
  collisions/MeshContact.h
  collisions/MeshFace.cpp
  collisions/MeshFace.h
  collisions/MeshManifold.cpp
  collisions/MeshManifold.h
  collisions/MeshTouch.cpp
  collisions/MeshTouch.h
  collisions/MeshTouchPoints.cpp
  collisions/MeshTouchPoints.h
  collisions/PlanarHull.cpp
  collisions/PlanarHull.h
  collisions/Support.cpp
  collisions/Support.h
  collisions/SupportFaces.cpp
  collisions/SupportFaces.h
  collisions/TerrainContact.cpp
  collisions/TerrainContact.h
  collisions/TerrainContactInternal.h
  collisions/TerrainCylinderContact.cpp
  collisions/TerrainPolytopeContact.cpp
  queries/BoundsTree.cpp
  queries/BoundsTree.h
  queries/ColliderBounds.cpp
  queries/ColliderBounds.h
  queries/QueryCache.cpp
  queries/QueryCache.h
  queries/QueryInternal.h
  queries/HullQueries.cpp
  queries/HullQueries.h
  queries/MeshQueries.cpp
  queries/MeshQueries.h
  queries/MeshShapeQueries.cpp
  queries/MeshShapeQueries.h
  queries/PlacedMesh.h
  queries/SceneQueries.cpp
  queries/SceneQueries.h
  queries/ShapeCast.cpp
  queries/ShapeCast.h
  queries/ShapeQueries.cpp
  queries/TerrainCast.cpp
  queries/TerrainCast.h
)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(${PROJECT_NAME} PUBLIC
  ECS3DData
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  ECS3DProfile
)

find_package(OpenMP)
if(OpenMP_CXX_FOUND)
  target_link_libraries(${PROJECT_NAME} PUBLIC OpenMP::OpenMP_CXX)
endif()
