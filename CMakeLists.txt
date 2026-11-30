cmake_minimum_required(VERSION 3.21)

project(Rabit LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Sources are UTF-8 (Korean UI text).
if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(VTK REQUIRED COMPONENTS
    CommonCore
    CommonDataModel
    CommonExecutionModel
    FiltersCore
    FiltersGeneral
    FiltersSources
    IOGeometry
    IOImage
    IOImport
    InteractionStyle
    RenderingCore
    RenderingOpenGL2
    RenderingUI
    GUISupportQt
    OPTIONAL_COMPONENTS
    RenderingRayTracing
)

# Optional: FBX support through Assimp (add its install folder to CMAKE_PREFIX_PATH).
find_package(assimp CONFIG QUIET)

qt_standard_project_setup()

set(APP_SOURCES
    src/app/main.cpp
)

set(UI_SOURCES
    src/ui/MainWindow.cpp
    src/ui/MainWindow.h
)

set(VIEWER_SOURCES
    src/viewer/VtkViewerWidget.cpp
    src/viewer/VtkViewerWidget.h
)

set(IO_SOURCES
    src/io/MeshLoader.cpp
    src/io/MeshLoader.h
    src/io/FbxLoader.cpp
    src/io/FbxLoader.h
)

set(BRUSH_SOURCES
    src/brush/BrushSelector.cpp
    src/brush/BrushSelector.h
)

set(RENDER_SOURCES
    src/render/MaterialInfo.h
    src/render/RenderSettings.h
    src/render/PostFxPass.cpp
    src/render/PostFxPass.h
    src/render/ProceduralTextures.cpp
    src/render/ProceduralTextures.h
    src/render/RenderEffects.cpp
    src/render/TextureLoader.cpp
    src/render/TextureLoader.h
    src/render/RenderEffects.h
)

set(UTIL_SOURCES
    src/utils/VtkUtils.cpp
    src/utils/VtkUtils.h
)

set(MESH_SOURCES
    src/mesh/MeshEditUtils.cpp
    src/mesh/MeshEditUtils.h
)

add_executable(${PROJECT_NAME}
    ${APP_SOURCES}
    ${UI_SOURCES}
    ${VIEWER_SOURCES}
    ${IO_SOURCES}
    ${BRUSH_SOURCES}
    ${UTIL_SOURCES}
    ${MESH_SOURCES}
    ${RENDER_SOURCES}
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    Qt6::Widgets
    ${VTK_LIBRARIES}
)

# Optional: OSPRay path tracing (VTK must be built with the RenderingRayTracing module).
if(TARGET VTK::RenderingRayTracing)
    message(STATUS "VTK RenderingRayTracing found: OSPRay ray tracing enabled")
    target_compile_definitions(${PROJECT_NAME} PRIVATE RABIT_HAS_OSPRAY)
else()
    message(WARNING "VTK was built without RenderingRayTracing: ray tracing disabled")
endif()

if(assimp_FOUND)
    message(STATUS "Assimp found: FBX support enabled")
    target_link_libraries(${PROJECT_NAME} PRIVATE assimp::assimp)
    target_compile_definitions(${PROJECT_NAME} PRIVATE RABIT_HAS_FBX)
else()
    message(WARNING "Assimp not found: building without FBX support")
endif()

vtk_module_autoinit(
    TARGETS ${PROJECT_NAME}
    MODULES ${VTK_LIBRARIES}
)
