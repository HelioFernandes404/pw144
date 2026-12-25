find_package(PkgConfig REQUIRED)
pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)
find_package(ZLIB REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)

set(GEN ${CMAKE_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${GEN}/game ${GEN}/observability)

# ------------------------------------------------------------------ codegen (host tool)
add_executable(tcg-codegen apps/codegen/main.cpp)
target_link_libraries(tcg-codegen PRIVATE tomlplusplus tcg_warnings)

set(SYMBOLS ${PROJECT_SOURCE_DIR}/re/symbols.toml)
set(MINES ${CMAKE_CURRENT_SOURCE_DIR}/game/data/mines.tsv)
set(EVENTS ${CMAKE_CURRENT_SOURCE_DIR}/observability/events.toml)
set(NAV_SRC ${CMAKE_CURRENT_SOURCE_DIR}/inject/patches/navigator.s)

add_custom_command(OUTPUT ${GEN}/game/offsets.h
  COMMAND tcg-codegen offsets ${SYMBOLS} ${GEN}/game/offsets.h
  DEPENDS tcg-codegen ${SYMBOLS} COMMENT "offsets.h from re/symbols.toml")
add_custom_command(OUTPUT ${GEN}/game/mines_catalog.h
  COMMAND tcg-codegen mines ${MINES} ${GEN}/game/mines_catalog.h
  DEPENDS tcg-codegen ${MINES} COMMENT "mines_catalog.h")
add_custom_command(OUTPUT ${GEN}/observability/events.h
  COMMAND tcg-codegen events-cpp ${EVENTS} ${GEN}/observability/events.h
  DEPENDS tcg-codegen ${EVENTS} COMMENT "events.h")
add_custom_command(OUTPUT ${PROJECT_SOURCE_DIR}/ai/packages/shared/src/events.generated.ts
  COMMAND ${CMAKE_COMMAND} -E make_directory ${PROJECT_SOURCE_DIR}/ai/packages/shared/src
  COMMAND tcg-codegen events-ts ${EVENTS} ${PROJECT_SOURCE_DIR}/ai/packages/shared/src/events.generated.ts
  DEPENDS tcg-codegen ${EVENTS} COMMENT "events.generated.ts")
add_custom_command(OUTPUT ${PROJECT_SOURCE_DIR}/docs/observability/events.md
  COMMAND ${CMAKE_COMMAND} -E make_directory ${PROJECT_SOURCE_DIR}/docs/observability
  COMMAND tcg-codegen events-doc ${EVENTS} ${PROJECT_SOURCE_DIR}/docs/observability/events.md
  DEPENDS tcg-codegen ${EVENTS} COMMENT "docs/observability/events.md")

# navigator patch: GNU as (32-bit) -> raw bytes at its VA -> embedded array
add_custom_command(OUTPUT ${GEN}/game/navigator_blob.h
  COMMAND as --32 -o ${GEN}/navigator.o ${NAV_SRC}
  COMMAND ld -m elf_i386 -Ttext=0x84e3ba -o ${GEN}/navigator.elf ${GEN}/navigator.o
  COMMAND objcopy -O binary -j .text ${GEN}/navigator.elf ${GEN}/navigator.bin
  COMMAND tcg-codegen embed ${GEN}/navigator.bin kNavigatorPatch ${GEN}/game/navigator_blob.h
  DEPENDS tcg-codegen ${NAV_SRC} COMMENT "navigator patch")

add_custom_target(tcg_generated ALL DEPENDS
  ${GEN}/game/offsets.h ${GEN}/game/mines_catalog.h ${GEN}/observability/events.h ${GEN}/game/navigator_blob.h
  ${PROJECT_SOURCE_DIR}/ai/packages/shared/src/events.generated.ts ${PROJECT_SOURCE_DIR}/docs/observability/events.md)

# ------------------------------------------------------------------ libraries
add_library(tcg_platform STATIC
  platform/memory.cpp platform/process.cpp platform/files.cpp platform/clock.cpp
  platform/desktop.cpp platform/unix_socket.cpp platform/dump.cpp platform/tcp.cpp)
target_include_directories(tcg_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tcg_platform PUBLIC tcg_warnings PkgConfig::ZSTD Threads::Threads)

add_library(tcg_game STATIC game/catalog.cpp game/reader.cpp game/safe_zones.cpp game/map_mines.cpp game/mobs.cpp game/levels.cpp game/items.cpp game/shops.cpp game/skill_learning.cpp game/weapons.cpp game/skills.cpp game/market.cpp game/quests.cpp game/movemap.cpp game/terrain.cpp game/obstacles.cpp game/pck.cpp game/client_prep.cpp game/teleports.cpp)
add_dependencies(tcg_game tcg_generated)
target_compile_options(tcg_game PRIVATE -O2)  # route searches over millions of cells
target_include_directories(tcg_game PUBLIC ${GEN} ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tcg_game PUBLIC tcg_platform nlohmann_json ZLIB::ZLIB OpenSSL::Crypto)

add_library(tcg_observability STATIC observability/event_log.cpp)
add_dependencies(tcg_observability tcg_generated)
target_include_directories(tcg_observability PUBLIC ${GEN} ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tcg_observability PUBLIC tcg_platform nlohmann_json)

add_library(tcg_features STATIC
  features/booth.cpp features/party.cpp
  features/bridge.cpp features/payload_executor.cpp features/gathering.cpp features/route_planner.cpp features/hostiles.cpp features/rush_flight.cpp features/mob_book.cpp features/guards.cpp features/rivals.cpp features/route_telemetry.cpp features/route_memory.cpp features/air_path.cpp features/air_height.cpp features/itinerary.cpp features/flight_shape.cpp features/host_monitor.cpp features/hunting_grounds.cpp features/farm.cpp features/farm/escape.cpp features/farm/hunting_area.cpp features/farm/looter.cpp features/farm/patrol.cpp features/farm/rotation.cpp features/farm/stat_points.cpp features/farm/survival.cpp features/npc_service.cpp features/questing.cpp features/quest/rules.cpp features/quest/refusals.cpp features/quest/hunt_tracker.cpp features/quest/active_tasks.cpp features/quest/user_watch.cpp features/quest/errand.cpp features/quest/public_quest.cpp features/quest/watch.cpp features/guided_trip.cpp features/wear.cpp features/npc_visit.cpp features/lessons.cpp features/quest/planner.cpp features/quest/explain.cpp features/tk.cpp features/navigator.cpp features/walk_memory.cpp features/rider.cpp features/flight.cpp features/teleport_trip.cpp features/session.cpp features/client_exit.cpp features/login.cpp features/challenge.cpp config/config.cpp config/knowledge.cpp)
target_link_libraries(tcg_features PUBLIC tcg_game tcg_observability tomlplusplus)

# ------------------------------------------------------------------ apps
add_library(tcg_daemon STATIC
  apps/daemon/daemon.cpp apps/daemon/tick_watch.cpp apps/daemon/world_surface.cpp apps/daemon/trip_planner.cpp apps/daemon/client_control.cpp apps/daemon/daemon_bus.cpp
  apps/daemon/hazard_store.cpp apps/daemon/ai_hub.cpp apps/daemon/world.cpp apps/daemon/control_server.cpp
  apps/daemon/commands/map.cpp apps/daemon/commands/market.cpp apps/daemon/commands/booth.cpp apps/daemon/commands/party.cpp apps/daemon/commands/debug.cpp
  apps/daemon/gather_activity.cpp apps/daemon/level_kit.cpp apps/daemon/level_activity.cpp apps/daemon/job_desk.cpp apps/daemon/job_actions.cpp apps/daemon/job_lessons.cpp apps/daemon/job_pets.cpp apps/daemon/job_event.cpp apps/daemon/world_facts.cpp apps/daemon/character_queries.cpp apps/daemon/tk_activity.cpp)
target_link_libraries(tcg_daemon PUBLIC tcg_features)
add_executable(tcgd apps/daemon/main.cpp)
target_link_libraries(tcgd PRIVATE tcg_daemon)

add_executable(tcg apps/cli/main.cpp apps/cli/shop_commands.cpp apps/cli/stats_command.cpp apps/cli/route_commands.cpp apps/cli/client_commands.cpp apps/cli/quest_commands.cpp apps/cli/know_command.cpp apps/cli/run_command.cpp apps/cli/travel_commands.cpp)
target_link_libraries(tcg PRIVATE tcg_daemon)

# ------------------------------------------------------------------ tests
add_subdirectory(tests)
target_compile_definitions(tcgd PRIVATE TCG_VERSION="${PROJECT_VERSION}")
target_compile_definitions(tcg PRIVATE TCG_VERSION="${PROJECT_VERSION}")
