# Editor-only gem: nothing to build for game/server targets.
if(NOT PAL_TRAIT_BUILD_HOST_TOOLS)
    return()
endif()

ly_add_target(
    NAME EditorTweaks.Editor GEM_MODULE
    NAMESPACE Gem
    AUTOMOC
    FILES_CMAKE
        editortweaks_editor_files.cmake
    INCLUDE_DIRECTORIES
        PRIVATE
            Source
    BUILD_DEPENDENCIES
        PRIVATE
            AZ::AzCore
            AZ::AzToolsFramework
            AZ::AzQtComponents
            3rdParty::Qt::Widgets
)

# Sources are UTF-8; without this MSVC decodes string literals with the local
# ANSI codepage and garbles the unicode glyphs (pin/collapse icons).
if(MSVC)
    target_compile_options(EditorTweaks.Editor PRIVATE /utf-8)
endif()

# Variant aliases so the build system can resolve this gem for tools/builders.
ly_create_alias(NAME EditorTweaks.Tools    NAMESPACE Gem TARGETS Gem::EditorTweaks.Editor)
ly_create_alias(NAME EditorTweaks.Builders NAMESPACE Gem TARGETS Gem::EditorTweaks.Editor)
