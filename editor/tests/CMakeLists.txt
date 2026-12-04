add_executable(vfx_editor_tests
    test_archive.cpp
    test_audio.cpp
    test_blend.cpp
    test_curve_tools.cpp
    test_frames.cpp
    test_image.cpp
    test_mesh_vfx.cpp
    test_model.cpp
    test_presets.cpp
    test_principles.cpp
    test_budget.cpp
    test_psd.cpp
    test_impact.cpp
    test_distortion.cpp
    test_lighting.cpp
    test_lights.cpp
    test_fluid.cpp
    test_reference.cpp
    test_reference_lines.cpp
    test_session.cpp
    test_shader.cpp
    test_shader_ai.cpp
    test_shape_edits.cpp
    test_transform.cpp
    test_selection.cpp
    test_target.cpp
    test_shape_library.cpp
    test_shapes.cpp
    test_sprite_mesh.cpp
    test_unity.cpp
    test_unreal.cpp
    test_user_library.cpp
)
target_link_libraries(vfx_editor_tests PRIVATE vfx::editor catch2_amalgamated)
target_include_directories(vfx_editor_tests PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
target_compile_definitions(vfx_editor_tests PRIVATE
    VFX_SAMPLES_DIR="${PROJECT_SOURCE_DIR}/samples"
    VFX_UNITY_DIR="${PROJECT_SOURCE_DIR}/unity"
    VFX_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)
add_test(NAME editor_tests COMMAND vfx_editor_tests)
