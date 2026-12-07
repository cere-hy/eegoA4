add_executable(AdaptiveRefreshPolicyTest AdaptiveRefreshPolicyTest.cpp)

target_include_directories(AdaptiveRefreshPolicyTest PRIVATE ../../src)

target_link_libraries(AdaptiveRefreshPolicyTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(AdaptiveRefreshPolicyTest)
