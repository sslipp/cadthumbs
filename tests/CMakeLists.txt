add_executable(render_cli render_cli.cpp)
target_link_libraries(render_cli PRIVATE cadthumbs_core)
target_compile_definitions(render_cli PRIVATE CADTHUMBS_STATIC)

add_executable(core_tests core_tests.cpp)
target_link_libraries(core_tests PRIVATE cadthumbs_core)
target_compile_definitions(core_tests PRIVATE CADTHUMBS_STATIC)
add_test(NAME core COMMAND core_tests)

# Goes through the real thing: registers nothing, but loads the built DLL the
# way Explorer does (class factory, IInitializeWithStream, IThumbnailProvider).
add_executable(com_test com_test.cpp)
target_link_libraries(com_test PRIVATE ole32 shlwapi uuid)
add_test(NAME com COMMAND com_test $<TARGET_FILE:cadthumbs>)

add_executable(shell_thumb shell_thumb.cpp)
target_link_libraries(shell_thumb PRIVATE miniz ole32 shell32 gdi32 uuid)

if(MINGW)
    target_link_options(com_test PRIVATE -municode)
    target_link_options(shell_thumb PRIVATE -municode)
endif()
