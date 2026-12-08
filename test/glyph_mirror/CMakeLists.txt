# 41e — host regression for the cross-page glyph mirror. Compiles the real
# GlyphMirror.cpp against a tiny esp_heap_caps/Logging stub so the slot policy,
# epoch invalidation and bounds are exercised without a board.
add_executable(GlyphMirrorTest
  GlyphMirrorTest.cpp
  ${REPO_ROOT}/lib/PushEmbeddedFont/src/GlyphMirror.cpp
)

target_include_directories(GlyphMirrorTest PRIVATE
  ${REPO_ROOT}/lib/PushEmbeddedFont/include
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
)

target_link_libraries(GlyphMirrorTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(GlyphMirrorTest)
