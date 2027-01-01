# Hackpack audio inspection and synthetic mixer tests.
add_executable(bentley-audio tool_main.cpp)
set_target_properties(bentley-audio PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_link_libraries(bentley-audio PRIVATE ape-audio)

if(BUILD_TESTING)
  add_executable(bentley-audio-tests test_audio.cpp)
  set_target_properties(bentley-audio-tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
  target_link_libraries(bentley-audio-tests PRIVATE ape-audio ape-common)
  add_test(NAME bentley_audio COMMAND bentley-audio-tests)
  set_tests_properties(bentley_audio PROPERTIES ENVIRONMENT "SDL_AUDIODRIVER=dummy")
endif()
