# The desktop app: a window over the editor layer.
#
# This is the only part of VFX Forge that needs Qt. It is built when
# VFX_BUILD_APP is ON; the core, the editor layer and all their tests build
# without it.
find_package(Qt6 6.5 REQUIRED COMPONENTS Gui Qml Quick QuickControls2 ShaderTools Multimedia Network Test)

set(CMAKE_AUTOMOC ON)

qt_add_executable(vfxforge WIN32 MACOSX_BUNDLE
    src/main.cpp
    src/AppController.cpp
    src/AppController.h
    src/AudioPlayer.cpp
    src/AudioPlayer.h
    src/PreviewItems.cpp
    src/PreviewItems.h
    src/ReferenceController.cpp
    src/ReferenceController.h
    src/ShaderAssistant.cpp
    src/ShaderAssistant.h
    src/ShaderStudio.cpp
    src/ShaderStudio.h
    src/SpriteNode.cpp
    src/SpriteNode.h
    src/ViewportItem.cpp
    src/ViewportItem.h
)

target_link_libraries(vfxforge PRIVATE
    vfx::editor
    Qt6::Test  # the self-test sends touches with it
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Multimedia
    Qt6::Network
)
target_compile_definitions(vfxforge PRIVATE VFX_APP_VERSION="${PROJECT_VERSION}")

# The window, described in QML, travels inside the program.
qt_add_resources(vfxforge "vfxforge_qml"
    PREFIX "/"
    FILES
        qml/Main.qml
        qml/PanelTitle.qml
        qml/VButton.qml
        qml/VCheck.qml
        qml/VNumberField.qml
        qml/VSlider.qml
        qml/VTextField.qml
        qml/ControlHeader.qml
        qml/ControlNumber.qml
        qml/ControlRange.qml
        qml/ControlColor.qml
        qml/ControlDirection.qml
        qml/ControlNote.qml
        qml/ControlBlend.qml
        qml/ControlChoice.qml
        qml/ControlCurve.qml
        qml/ControlGradient.qml
        qml/ControlBursts.qml
        qml/ControlVector.qml
        qml/ControlFlag.qml
        qml/ControlSection.qml
        qml/ControlShape.qml
        qml/Library.qml
        qml/ExportPanel.qml
        qml/ControlSound.qml
        qml/ControlImpact.qml
        qml/ControlLight.qml
        qml/LitEffect.qml
        qml/KeyframePanel.qml
        qml/ReferenceWorkspace.qml
        qml/ShaderWorkspace.qml
        qml/Gizmo.qml
        qml/BloomLayer.qml
        qml/Tour.qml
        qml/BudgetBadge.qml
        samples/toon-flame-4x2.png
        samples/reference-flash.png
        samples/reference-burst.gif
        samples/reference-burst.mp4
        samples/reference-burst.webm
        samples/reference-portal.gif
        samples/reference-sheet.gif
)

# One shader source, translated at build time for Metal, Direct3D and OpenGL.
# BATCHABLE is required for shaders used by a Qt Quick material.
qt_add_shaders(vfxforge "vfxforge_shaders"
    BATCHABLE
    PREFIX "/"
    FILES
        shaders/sprite.vert
        shaders/sprite.frag
        shaders/image.frag
        shaders/distort.frag
        shaders/tonemap.frag
        shaders/hotlight.frag
        shaders/lit.frag
        shaders/pool.frag
        shaders/fluid.frag
)

if(IOS)
    # iPad only, iPadOS 17 or newer (the oldest Qt 6.10 supports). Qt's own
    # iOS Info.plist template supplies the launch screen and orientations.
    set_target_properties(vfxforge PROPERTIES
        OUTPUT_NAME "VFX Forge"
        MACOSX_BUNDLE_BUNDLE_NAME "VFX Forge"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.vfxforge.app"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.vfxforge.app"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "2"
        XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "17.0"
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
    )
    # The home-screen icon: one 1024-pixel picture, which Xcode scales.
    target_sources(vfxforge PRIVATE ios/Assets.xcassets)
    set_source_files_properties(ios/Assets.xcassets PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    # Qt for iOS is linked statically, so the QML modules the window imports
    # have to be linked in by name.
    qt_import_qml_plugins(vfxforge)
    # Sound and video play through Apple's own media engine on iPad. Qt's
    # FFmpeg backend would need FFmpeg linked in as well, so leave it out.
    qt_import_plugins(vfxforge EXCLUDE Qt6::QFFmpegMediaPlugin)
    return()
endif()

set_target_properties(vfxforge PROPERTIES
    OUTPUT_NAME "VFX Forge"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/Info.plist.in"
    MACOSX_BUNDLE_BUNDLE_NAME "VFX Forge"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.vfxforge.app"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_ICON_FILE "VFXForge.icns"
)

if(APPLE)
    target_sources(vfxforge PRIVATE packaging/VFXForge.icns)
    set_source_files_properties(packaging/VFXForge.icns PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources")
elseif(WIN32)
    target_sources(vfxforge PRIVATE packaging/VFXForge.rc)
endif()
