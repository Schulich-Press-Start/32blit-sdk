# GoogleTest suites for the small game-facing modules: save records, dialogue
# pages and the load(project_relative, GameScene) convention. One engine API
# stub (module_test_api.cpp) serves them all.
add_executable(game_scene_module_tests
    module_test_api.cpp
    save_record_test.cpp
    dialogue_box_test.cpp
    widget_text_test.cpp
    asset_load_test.cpp)
target_link_libraries(game_scene_module_tests PRIVATE BlitGameScene GTest::gtest_main)
set_target_properties(game_scene_module_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(game_scene_module_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

# A game's own Door clashes with the built-in one; that fails every open() in its program.
add_executable(game_scene_duplicate_component_test module_test_api.cpp duplicate_component_test.cpp)
target_link_libraries(game_scene_duplicate_component_test PRIVATE BlitGameScene GTest::gtest_main)
set_target_properties(game_scene_duplicate_component_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(game_scene_duplicate_component_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)
