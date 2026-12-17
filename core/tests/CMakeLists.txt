add_executable(tcg_tests
  test_memory.cpp test_dump.cpp test_reader.cpp test_pck.cpp test_bridge.cpp
  test_gathering.cpp test_session.cpp test_challenge.cpp test_config.cpp test_event_log.cpp test_patch.cpp test_payload_executor.cpp test_route_planner.cpp test_host_monitor.cpp test_mobs.cpp)
target_link_libraries(tcg_tests PRIVATE tcg_features catch2)
target_compile_definitions(tcg_tests PRIVATE TCG_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME tcg_tests COMMAND tcg_tests)
