# The editor layer: what an editing session is, with no window attached.
#
# It owns the document, undo, the live program, the simulation and the
# playback clock, and turns a simulated frame into triangles. Like the core,
# it knows nothing about any UI toolkit or graphics API, so every rule of an
# editing session can be tested without opening a window. The desktop app is
# a thin skin over this.
include(${CMAKE_CURRENT_SOURCE_DIR}/EmbedUnityFiles.cmake)
vfx_embed_unity_files(${PROJECT_SOURCE_DIR}/unity ${CMAKE_CURRENT_BINARY_DIR}/UnityFiles.cpp)
vfx_embed_text(${CMAKE_CURRENT_SOURCE_DIR}/shaders/ShaderCore.hlsli ${CMAKE_CURRENT_BINARY_DIR}/ShaderCoreText.cpp shaderCoreSource)
include(${CMAKE_CURRENT_SOURCE_DIR}/EmbedUnrealFiles.cmake)
vfx_embed_unreal_files(${PROJECT_SOURCE_DIR}/unreal ${CMAKE_CURRENT_BINARY_DIR}/UnrealFiles.cpp)

add_library(vfx_editor STATIC
    src/Archive.cpp
    src/Audio.cpp
    src/Blend.cpp
    src/Budget.cpp
    src/Psd.cpp
    src/Impact.cpp
    src/Lights.cpp
    src/Fluid.cpp
    src/Distortion.cpp
    src/Frames.cpp
    src/Image.cpp
    src/MeshAnalysis.cpp
    src/MeshVfx.cpp
    src/Model.cpp
    src/Picture.cpp
    src/Compare.cpp
    src/CurveTools.cpp
    src/EffectTools.cpp
    src/Presets.cpp
    src/Reconstruct.cpp
    src/Refine.cpp
    src/Reference.cpp
    src/ReferenceGround.cpp
    src/ReferenceStill.cpp
    src/ReferenceLines.cpp
    src/ReferenceSheet.cpp
    src/ReferenceTime.cpp
    src/Session.cpp
    src/Transform.cpp
    src/Selection.cpp
    src/Silhouette.cpp
    src/ShapeLibrary.cpp
    src/Shapes.cpp
    src/SoundLibrary.cpp
    src/SpriteMesh.cpp
    src/UnityExport.cpp
    src/ShaderLib.cpp
    src/ShaderPreview.cpp
    src/ShaderExport.cpp
    src/ShaderAi.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/ShaderCoreText.cpp
    src/UserLibrary.cpp
    src/UnrealExport.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/UnityFiles.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/UnrealFiles.cpp
)
add_library(vfx::editor ALIAS vfx_editor)

target_include_directories(vfx_editor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(vfx_editor PUBLIC vfx::core)
target_include_directories(vfx_editor SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party)
