# The Quick Look preview of the .flt files: an application extension (r4preview.appex) in the application that carries it.
enable_language(OBJCXX)
set(CMAKE_OBJCXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

add_executable(r4preview MACOSX_BUNDLE preview.mm offscreen_view.cpp)
set_target_properties(r4preview PROPERTIES
    BUNDLE_EXTENSION appex
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Preview-Info.plist.in)
target_compile_definitions(r4preview PRIVATE GL_SILENCE_DEPRECATION)
target_compile_options(r4preview PRIVATE -Wall -Wextra -Wno-unused-parameter -fapplication-extension $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
# an extension has no main: the one of Foundation starts it
target_link_options(r4preview PRIVATE -fapplication-extension "LINKER:-e,_NSExtensionMain")
target_link_libraries(r4preview PRIVATE r4nkine "-framework Cocoa" "-framework Quartz" "-framework OpenGL")

add_executable(r4quicklook MACOSX_BUNDLE host.mm)
set_target_properties(r4quicklook PROPERTIES
    OUTPUT_NAME R4QuickLook
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Host-Info.plist.in)
target_compile_options(r4quicklook PRIVATE -Wall -Wextra -fobjc-arc)
target_link_libraries(r4quicklook PRIVATE "-framework Cocoa")
add_dependencies(r4quicklook r4preview)

# signed for this machine only ("-"); the extension first, the application seals it
set(R4_QUICKLOOK_IDENTITY "-" CACHE STRING "The code signing identity of the Quick Look extension")
add_custom_target(r4quicklook_bundle ALL
    COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_BUNDLE_CONTENT_DIR:r4quicklook>/PlugIns"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_BUNDLE_DIR:r4preview>" "$<TARGET_BUNDLE_CONTENT_DIR:r4quicklook>/PlugIns/r4preview.appex"
    COMMAND codesign --force --sign "${R4_QUICKLOOK_IDENTITY}" --entitlements "${CMAKE_CURRENT_SOURCE_DIR}/preview.entitlements" "$<TARGET_BUNDLE_CONTENT_DIR:r4quicklook>/PlugIns/r4preview.appex"
    COMMAND codesign --force --sign "${R4_QUICKLOOK_IDENTITY}" "$<TARGET_BUNDLE_DIR:r4quicklook>"
    VERBATIM)
add_dependencies(r4quicklook_bundle r4quicklook r4preview)
