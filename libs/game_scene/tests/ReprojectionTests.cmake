# Reprojection3D: the warp, fill, adaptive and seam-hold logic, and the render thread against a
# real Scene3D. Included from CMakeLists.txt after GoogleTest is available.
add_executable(reprojection_3d_test reprojection_3d_test.cpp reprojection_quality_test.cpp ${components} "${surface_api}")
target_link_libraries(reprojection_3d_test PRIVATE BlitScene3D GTest::gtest_main)
set_target_properties(reprojection_3d_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(reprojection_3d_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)
# ParticleEmitter3D in a running scene and through every frame mode. Counts every allocation, so it stays a
# program of its own.
add_executable(scene_particles_3d_test scene_particles_3d_test.cpp ${components} "${surface_api}")
target_link_libraries(scene_particles_3d_test PRIVATE BlitScene3D GTest::gtest_main)
set_target_properties(scene_particles_3d_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(scene_particles_3d_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)
# What the player holds, in a running scene and through every frame mode. Counts every allocation, so it stays a
# program of its own.
add_executable(held_in_front_test held_in_front_test.cpp ${components} "${surface_api}")
target_link_libraries(held_in_front_test PRIVATE BlitScene3D GTest::gtest_main)
set_target_properties(held_in_front_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(held_in_front_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)
