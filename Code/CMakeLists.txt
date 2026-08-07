# Editor-only gem: nothing to build for game/server targets.
if(NOT PAL_TRAIT_BUILD_HOST_TOOLS)
    return()
endif()

# The snapping API this gem implements lives in the SnapApi gem, not here.
#
# It used to be an EditorTweaks.API target, which meant every provider of snappable geometry had
# to depend on EditorTweaks -- so disabling this gem broke their builds outright, even though at
# runtime they already degrade gracefully to "no snapper". Owning the contract from a separate,
# code-free gem keeps the dependency arrows pointing at the contract instead of at an
# implementation, and lets either side be switched off independently.
ly_add_target(
    NAME EditorTweaks.Editor GEM_MODULE
    NAMESPACE Gem
    AUTOMOC
    FILES_CMAKE
        editortweaks_editor_files.cmake
    INCLUDE_DIRECTORIES
        PRIVATE
            Source
            Include
    BUILD_DEPENDENCIES
        PRIVATE
            AZ::AzCore
            AZ::AzToolsFramework
            AZ::AzQtComponents
            3rdParty::Qt::Widgets
            Gem::SnapApi.API
)

# Sources are UTF-8; without this MSVC decodes string literals with the local
# ANSI codepage and garbles the unicode glyphs (pin/collapse icons).
if(MSVC)
    target_compile_options(EditorTweaks.Editor PRIVATE /utf-8)
endif()

# Variant aliases so the build system can resolve this gem for tools/builders.
ly_create_alias(NAME EditorTweaks.Tools    NAMESPACE Gem TARGETS Gem::EditorTweaks.Editor)
ly_create_alias(NAME EditorTweaks.Builders NAMESPACE Gem TARGETS Gem::EditorTweaks.Editor)
