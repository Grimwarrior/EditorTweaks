# A contract, not an implementation.
#
# This gem contains three headers and no code at all. It exists so that the gem implementing
# editor snapping (EditorTweaks) and the gems providing geometry for it to snap to (WhiteBox)
# can share the same EBus and AZ::Interface declarations without either one depending on the
# other -- and so that a provider still builds and runs when the implementation is not installed.
#
# There is deliberately no GEM_MODULE here. Nothing needs to load at runtime: the types are
# matched across module boundaries by their AZ_RTTI type ids, not by linkage.

ly_add_target(
    NAME SnapApi.API HEADERONLY
    NAMESPACE Gem
    FILES_CMAKE
        snapapi_api_files.cmake
    INCLUDE_DIRECTORIES
        INTERFACE
            Include
    BUILD_DEPENDENCIES
        INTERFACE
            AZ::AzCore
            AZ::AzFramework
)

# Variant aliases. The gem system expects a target per variant for any enabled gem; every one of
# them resolves to the same header-only target, since there is nothing else to resolve to.
ly_create_alias(NAME SnapApi.Clients  NAMESPACE Gem TARGETS Gem::SnapApi.API)
ly_create_alias(NAME SnapApi.Servers  NAMESPACE Gem TARGETS Gem::SnapApi.API)
ly_create_alias(NAME SnapApi.Tools    NAMESPACE Gem TARGETS Gem::SnapApi.API)
ly_create_alias(NAME SnapApi.Builders NAMESPACE Gem TARGETS Gem::SnapApi.API)
