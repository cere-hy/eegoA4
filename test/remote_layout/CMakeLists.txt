add_executable(RemoteLayoutTest RemoteLayoutTest.cpp)

target_include_directories(RemoteLayoutTest PRIVATE ../../src ../../lib/RemoteEvt)

target_link_libraries(RemoteLayoutTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(RemoteLayoutTest)
