# The Quick Look preview of the models: an application extension (r4preview.appex) in R4fly.app.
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

# R4fly.app: r4fly of the command line, its Info.plist and the extension.
# Signed for this machine only ("-"); the extension first, the application seals it
set(R4_MAC_APP_IDENTITY "-" CACHE STRING "The code signing identity of R4fly.app")
set(app "${CMAKE_CURRENT_BINARY_DIR}/R4fly.app")
configure_file(Host-Info.plist.in "${CMAKE_CURRENT_BINARY_DIR}/Host-Info.plist")
add_custom_target(r4fly_app ALL
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${app}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${app}/Contents/MacOS" "${app}/Contents/Resources" "${app}/Contents/PlugIns"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:r4fly>" "${app}/Contents/MacOS/r4fly"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_BINARY_DIR}/Host-Info.plist" "${app}/Contents/Info.plist"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/r4fly.icns" "${app}/Contents/Resources/r4fly.icns"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_BUNDLE_DIR:r4preview>" "${app}/Contents/PlugIns/r4preview.appex"
    COMMAND codesign --force --sign "${R4_MAC_APP_IDENTITY}" --entitlements "${CMAKE_CURRENT_SOURCE_DIR}/preview.entitlements" "${app}/Contents/PlugIns/r4preview.appex"
    COMMAND codesign --force --sign "${R4_MAC_APP_IDENTITY}" "${app}"
    VERBATIM)
add_dependencies(r4fly_app r4fly r4preview)
