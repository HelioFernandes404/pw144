add_executable(tcg_tests
  test_memory.cpp test_dump.cpp test_reader.cpp test_booth.cpp test_party.cpp test_pck.cpp test_bridge.cpp
  test_gathering.cpp test_session.cpp test_client_exit.cpp test_login.cpp test_challenge.cpp test_config.cpp test_knowledge.cpp test_event_log.cpp test_patch.cpp test_payload_executor.cpp test_route_planner.cpp test_safe_zones.cpp test_hostiles.cpp test_rush_flight.cpp test_at_mine.cpp test_route_combinations.cpp test_mob_book.cpp test_guards.cpp test_rivals.cpp test_route_telemetry.cpp test_route_memory.cpp test_air_path.cpp test_air_height.cpp test_host_monitor.cpp test_mobs.cpp test_packets.cpp test_farm.cpp test_patrol.cpp test_quest_jobs.cpp test_public_quest.cpp test_items.cpp test_planner.cpp test_jobs.cpp test_lessons.cpp test_trip_planner.cpp test_weapons.cpp test_skills.cpp test_market.cpp test_quests.cpp test_npc_service.cpp test_questing.cpp test_quest_active.cpp test_tk.cpp test_terrain.cpp test_obstacles.cpp test_itinerary.cpp test_navigator.cpp test_walk_memory.cpp test_rider.cpp test_teleports.cpp)
target_link_libraries(tcg_tests PRIVATE tcg_daemon catch2)
target_compile_definitions(tcg_tests PRIVATE TCG_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_include_directories(tcg_tests PRIVATE ${PROJECT_SOURCE_DIR}/payload/src)
add_test(NAME tcg_tests COMMAND tcg_tests)
