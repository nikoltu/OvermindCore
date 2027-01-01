cmake_minimum_required(VERSION 3.16)
project(overmindcore VERSION 0.2.487 LANGUAGES C CXX)

set(OVERMINDCORE_STAGE "alpha")
set(OMC_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
find_package(Git QUIET)
set(OMC_BUILD_ID_CPP ${OMC_GENERATED_DIR}/build_id.cpp)
set(OMC_BUILD_ID_ARGS -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${OMC_BUILD_ID_CPP} -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/git_identity.cmake)
file(MAKE_DIRECTORY ${OMC_GENERATED_DIR})
execute_process(COMMAND ${CMAKE_COMMAND} ${OMC_BUILD_ID_ARGS})
add_custom_target(omc_build_id
                  COMMAND ${CMAKE_COMMAND} ${OMC_BUILD_ID_ARGS}
                  BYPRODUCTS ${OMC_BUILD_ID_CPP}
                  VERBATIM)
configure_file(include/omc/core/version.hpp.in
               ${OMC_GENERATED_DIR}/omc/core/version.hpp @ONLY)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

option(OMC_WARNINGS_AS_ERRORS
       "Treat every -Wall -Wextra warning as an error" ON)
if(OMC_WARNINGS_AS_ERRORS)
  add_compile_options(-Werror)
endif()

if(MINGW)
  add_link_options(-static -static-libgcc -static-libstdc++)
endif()

option(OMC_SANITIZE "Build with the address and undefined behaviour sanitizers" OFF)
if(OMC_SANITIZE)
  if(MINGW)
    message(FATAL_ERROR "OMC_SANITIZE=ON needs a compiler with sanitizer runtimes; MinGW has none.")
  endif()
  set(OMC_SANITIZE_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=undefined)
  add_compile_options(${OMC_SANITIZE_FLAGS} -fno-omit-frame-pointer -g1)
  add_link_options(${OMC_SANITIZE_FLAGS})
endif()

set(OMC_FP_CONTRACT "off" CACHE STRING "floating-point contraction for every compiler; off keeps the simulation identical across compilers and CPUs")
add_compile_options(-ffp-contract=${OMC_FP_CONTRACT})
add_compile_options(-fsigned-char)

find_program(OMC_PROTOC NAMES protoc)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(OMC_PROTOBUF QUIET protobuf)
endif()
if(OMC_PROTOC AND OMC_PROTOBUF_FOUND)
  set(OMC_API_DEFAULT ON)
else()
  set(OMC_API_DEFAULT OFF)
endif()
option(OMC_API "Build the API protocol server into the client (needs protoc and libprotobuf)" ${OMC_API_DEFAULT})
if(OMC_API AND NOT (OMC_PROTOC AND OMC_PROTOBUF_FOUND))
  message(FATAL_ERROR
    "OMC_API=ON needs protoc on PATH and libprotobuf visible to pkg-config.\n"
    "  MSYS2 UCRT64: pacman -S mingw-w64-ucrt-x86_64-protobuf\n"
    "  Or configure with -DOMC_API=OFF to build the client without the API server.")
endif()
message(STATUS "OvermindCore API protocol server: ${OMC_API}")

set(EMBED_OUT ${OMC_GENERATED_DIR})
file(MAKE_DIRECTORY ${EMBED_OUT})
foreach(pair "emblem.dds:kEmblemDds" "emblem_sm.dds:kEmblemSmDds")
  string(REPLACE ":" ";" pair_list "${pair}")
  list(GET pair_list 0 embed_file)
  list(GET pair_list 1 embed_name)
  add_custom_command(
    OUTPUT ${EMBED_OUT}/${embed_file}.h
    COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_CURRENT_SOURCE_DIR}/assets/${embed_file} -DOUT=${EMBED_OUT}/${embed_file}.h -DNAME=${embed_name}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/bin2h.cmake
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/${embed_file} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/bin2h.cmake
    COMMENT "bin2h ${embed_file}"
    VERBATIM)
endforeach()

add_library(omc_core STATIC
  ${EMBED_OUT}/emblem.dds.h
  ${EMBED_OUT}/emblem_sm.dds.h
  src/app/ability_card.cpp
  src/app/alerts.cpp
  src/app/camera_bookmarks.cpp
  src/app/camera_follow_data.cpp
  src/app/ability_upgrades.cpp
  src/app/cast_policy.cpp
  src/app/cast_choice.cpp
  src/app/creep_engulf.cpp
  src/app/kill_rank.cpp
  src/app/map_doodads.cpp
  src/app/map_melee_setup.cpp
  src/app/morph_plan.cpp
  src/app/shell_emblem.cpp
  src/app/shield_flare.cpp
  src/app/splash_painter.cpp
  src/app/console_paint.cpp
  src/app/label_room.cpp
  src/app/panel_label.cpp
  src/app/panel_tip.cpp
  src/app/kept_paint.cpp
  src/app/planet_tips.cpp
  src/app/planet_window.cpp
  src/app/report_window.cpp
  src/app/store_window.cpp
  src/app/research_window.cpp
  src/app/mercenary_window.cpp
  src/app/window_film.cpp
  src/app/story_panels_view.cpp
  src/app/hub_rooms_view.cpp
  src/app/shell_ui.cpp
  src/app/shell_widgets.cpp
  src/app/shell_chrome.cpp
  src/app/shell_retail.cpp
  src/app/shell_screens_home.cpp
  src/app/shell_screens_setup.cpp
  src/app/shell_screens_loading.cpp
  src/app/shell_screens_result.cpp
  src/app/shell_screens_result_glue.cpp
  src/app/shell_screens_loading_glue.cpp
  src/app/shell_screens_score_glue.cpp
  src/app/shell_glue_skin.cpp
  src/app/glue_backdrop.cpp
  src/app/ground_cut.cpp
  src/app/water_states.cpp
  src/app/menu_ahead.cpp
  src/app/menu_backdrop_worker.cpp
  src/app/front_end/layers.cpp
  src/app/front_end/menu_backdrop.cpp
  src/app/shell_screens_lobby_glue.cpp
  src/app/shell_countdown.cpp
  src/app/shell_screens_settings.cpp
  src/app/shell_screens_settings_glue.cpp
  src/app/shell_screens_settings_touch.cpp
  src/app/graphics_locks.cpp
  src/app/settings_snapshot.cpp
  src/app/player_options.cpp
  src/app/player_variables.cpp
  src/app/config_store.cpp
  src/app/setting_trouble.cpp
  src/app/perf_overlay.cpp
  src/app/player_files.cpp
  src/app/shell_screens_profile.cpp
  src/app/profile_data.cpp
  src/app/player_profile.cpp
  src/app/shell_screens_profile_pages.cpp
  src/app/shell_screens_social.cpp
  src/app/collection_data.cpp
  src/app/shell_screens_collection.cpp
  src/app/shell_screens_collection_tabs.cpp
  src/app/shell_screens_coop_pages.cpp
  src/app/shell_screens_help.cpp
  src/app/frame_monitor.cpp
  src/app/frame_report.cpp
  src/app/map_list.cpp
  src/app/shell_screens_replays.cpp
  src/app/shell_screens_loadgame.cpp
  src/app/shell_screens_about.cpp
  src/app/shell_screens_data.cpp
  src/app/shell_screens_custom.cpp
  src/app/shell_screens_campaign.cpp
  src/app/shell_mission_archive.cpp
  src/app/shell_mission_panel.cpp
  src/app/shell_screens_lan.cpp
  src/app/shell_screens_stubs.cpp
  src/app/shell_screens_versus.cpp
  src/app/shell_scale.cpp
  src/app/shell_screens_custompages.cpp
  src/app/shell_screens_lobbywin.cpp
  src/app/shell_screens_widgets.cpp
  src/app/portrait_catalog.cpp
  src/core/inflate.cpp
  src/core/upload_page.cpp
  src/core/xml.cpp
  src/formats/m3.cpp
  src/formats/m3_layer_colour.cpp
  src/formats/m3_terrain_regions.cpp
  src/formats/dds.cpp
  src/formats/face.cpp
  src/formats/face_file.cpp
  src/formats/map_archive.cpp
  src/formats/mpq.cpp
  src/formats/placed_objects.cpp
  src/formats/regions.cpp
  src/formats/replay_events.cpp
  src/formats/map_file.cpp
  src/formats/tga.cpp
  src/formats/terrain.cpp
  src/formats/terrain_grid.cpp
  src/render/fog.cpp
  src/render/fit_picture.cpp
  src/render/pipeline_file.cpp
  src/render/unit_overlay.cpp
  src/formats/minimap.cpp
  src/casc/idx.cpp
  src/casc/blte.cpp
  src/casc/encoding.cpp
  src/casc/mndx.cpp
  src/casc/storage.cpp
  src/data/abil_charge.cpp
  src/data/attach_query.cpp
  src/data/catalog.cpp
  src/data/catalog_layer.cpp
  src/data/site_ops.cpp
  src/data/catalog_abilities.cpp
  src/data/catalog_ability_specs.cpp
  src/data/catalog_actors.cpp
  src/data/catalog_behaviors.cpp
  src/data/catalog_effects.cpp
  src/data/catalog_footprints.cpp
  src/data/catalog_load.cpp
  src/data/catalog_morphs.cpp
  src/data/catalog_production.cpp
  src/data/catalog_units.cpp
  src/data/catalog_weapons.cpp
  src/data/catalog_ingest.cpp
  src/data/behavior_layers.cpp
  src/data/requirements.cpp
  src/data/production.cpp
  src/data/environment.cpp
  src/data/economy.cpp
  src/rules/veterancy.cpp
  src/rules/worker_research.cpp
  src/data/upgrades.cpp
  src/data/actor_model.cpp
  src/data/actor_catalog.cpp
  src/data/strings.cpp
  src/data/audio.cpp
  src/data/sound_events.cpp
  src/sim/ability_system.cpp
  src/sim/mule.cpp
  src/sim/sensor_tower.cpp
  src/sim/world.cpp
  src/sim/world_settings.cpp
  src/sim/behavior_switches.cpp
  src/sim/weapon_fit.cpp
  src/sim/queries.cpp
  src/sim/movement.cpp
  src/sim/path_ahead.cpp
  src/sim/separation.cpp
  src/sim/combat.cpp
  src/sim/damage.cpp
  src/sim/damage_tap.cpp
  src/sim/behaviors.cpp
  src/sim/casting.cpp
  src/sim/effects.cpp
  src/sim/production.cpp
  src/sim/restock.cpp
  src/sim/script_access.cpp
  src/sim/unit_owner.cpp
    src/sim/upgrade_places.cpp
  src/sim/held_ground.cpp
  src/sim/construction.cpp
  src/sim/nav_claims.cpp
  src/sim/dead_footprints.cpp
  src/sim/economy.cpp
  src/sim/custom_resource.cpp
  src/sim/morph.cpp
  src/sim/state_bytes.cpp
  src/sim/state_hash.cpp
  src/sim/linked_behavior.cpp
  src/sim/innate_behaviors.cpp
  src/sim/answer_shot.cpp
  src/sim/chase.cpp
  src/sim/behavior_end.cpp
  src/sim/unit_timers.cpp
  src/sim/state_hash_wide.cpp
  src/sim/order_hold.cpp
  src/sim/validator_ext.cpp
  src/sim/spatial_grid.cpp
  src/sim/hangar.cpp
  src/sim/set_down.cpp
  src/sim/lifted_marks.cpp
  src/sim/transport.cpp
  src/sim/cargo_death.cpp
  src/sim/creep_morph.cpp
  src/sim/relay_fire.cpp
  src/sim/second_weapon.cpp
  src/sim/weapon_channel.cpp
  src/sim/vision.cpp
  src/sim/detection.cpp
  src/sim/trigger.cpp
  src/campaign/flow.cpp
  src/campaign/screen_marks.cpp
  src/campaign/menu_items.cpp
  src/campaign/portrait_waits.cpp
  src/campaign/scene_state.cpp
  src/campaign/scene_trace.cpp
  src/campaign/dialog_system.cpp
  src/campaign/conversation_player.cpp
  src/campaign/text_tags.cpp
  src/campaign/portraits.cpp
  src/campaign/portrait_clips.cpp
  src/campaign/scene_animation.cpp
  src/campaign/script_sounds.cpp
  src/campaign/sound_curve.cpp
  src/campaign/mission_sounds.cpp
  src/campaign/actor_births.cpp
  src/campaign/room_noises.cpp
    src/campaign/mission_dev_call.cpp
    src/campaign/mission_dialogs.cpp
    src/campaign/mission_buttons.cpp
    src/campaign/mission_hub_natives.cpp
  src/campaign/computer_forms.cpp
  src/campaign/unit_thinking.cpp
  src/campaign/conversation_data.cpp
  src/campaign/mission_talk.cpp
  src/campaign/hub_state.cpp
  src/campaign/hub_data.cpp
  src/campaign/hub_model.cpp
  src/campaign/hub_missions.cpp
  src/campaign/hub_progress.cpp
  src/campaign/hub_flow.cpp
  src/campaign/bank.cpp
  src/campaign/bank_files.cpp
  src/campaign/mission_load.cpp
  src/campaign/mission_panels.cpp
  src/campaign/mission_pause.cpp
  src/campaign/mission_story_panels.cpp
  src/campaign/mission_story_overlay.cpp
  src/campaign/texture_defs.cpp
  src/campaign/texture_words.cpp
  src/campaign/triggers.cpp
  src/campaign/trigger_vm.cpp
  src/campaign/mission_runtime.cpp
  src/campaign/mission_script.cpp
  src/campaign/mission_story.cpp
  src/campaign/reward_note.cpp
  src/campaign/good_banks.cpp
  src/campaign/mission_natives.cpp
  src/campaign/mission_natives_state.cpp
  src/campaign/mission_natives_ping.cpp
  src/campaign/mission_natives_units.cpp
  src/campaign/mission_natives_units_more.cpp
  src/campaign/mission_natives_players.cpp
  src/campaign/mission_natives_play.cpp
  src/campaign/mission_natives_damage.cpp
  src/campaign/mission_natives_effects.cpp
  src/campaign/mission_natives_spawn_point.cpp
  src/campaign/mission_natives_sight.cpp
  src/campaign/mission_natives_time.cpp
  src/campaign/mission_natives_view.cpp
  src/campaign/mission_natives_text.cpp
  src/campaign/mission_natives_ai.cpp
  src/campaign/mission_ai_filter.cpp
  src/campaign/unit_filter.cpp
  src/campaign/film_over.cpp
  src/campaign/mission_natives_events.cpp
  src/campaign/mission_ability_stages.cpp
  src/campaign/mission_order_refusals.cpp
  src/campaign/mission_autocast.cpp
  src/campaign/hub_view_state.cpp
  src/campaign/screen_state.cpp
  src/campaign/mission_natives_screens.cpp
  src/campaign/room_state.cpp
  src/campaign/mission_data_state.cpp
  src/campaign/mission_natives_data.cpp
  src/campaign/mission_natives_hub_view.cpp
  src/campaign/mission_natives_looks.cpp
  src/campaign/mission_natives_ground.cpp
  src/campaign/mission_natives_room.cpp
  src/campaign/mission_cinematic.cpp
  src/campaign/mission_waves.cpp
  src/campaign/run_report.cpp
  src/campaign/mission_wave_hunt.cpp
  src/campaign/mission_wave_timing.cpp
  src/campaign/mission_wave_members.cpp
  src/campaign/mission_ai_settings.cpp
  src/campaign/mission_harvest.cpp
  src/campaign/guard_posts.cpp
  src/campaign/mission_rebuild.cpp
  src/campaign/mission_town.cpp
  src/campaign/mission_wires.cpp
  src/campaign/room_leave.cpp
  src/campaign/mission_world.cpp
  src/campaign/mission_objects.cpp
  src/campaign/mission_state.cpp
  src/campaign/mission_pings.cpp
  src/campaign/mission_waits.cpp
  src/campaign/mission_pickups.cpp
  src/campaign/mission_hash.cpp
  src/campaign/conversation_state.cpp
  src/campaign/state_members.cpp
  src/campaign/story_panels.cpp
  src/campaign/hub_rooms.cpp
  src/campaign/sound_lengths.cpp
  src/script/lexer.cpp
  src/script/parser.cpp
  src/script/compiler.cpp
  src/script/vm.cpp
  src/script/runtime.cpp
  src/script/trigger_events.cpp
  src/script/state.cpp
  src/script/object_state.cpp
  src/script/runtime_state.cpp
  src/ai/combat.cpp
  src/ai/melee_ai.cpp
  src/ai/melee_sites.cpp
  src/ai/melee_workers.cpp
  src/ai/melee_bases.cpp
  src/ai/melee_production.cpp
  src/ai/melee_army.cpp
  src/ai/melee_scout.cpp
  src/ai/melee_hunt.cpp
  src/ai/hunt_sweep.cpp
  src/ai/hunt_gather.cpp
  src/ai/strength.cpp
  src/ai/hd_builds.cpp
  src/rules/command_links.cpp
  src/rules/behavior_switch.cpp
  src/rules/death_unload.cpp
  src/rules/restock.cpp
  src/rules/spawn.cpp
  src/rules/dead_footprints.cpp
  src/rules/custom_resource.cpp
  src/rules/repair_ability.cpp
  src/rules/addon_kind.cpp
  src/rules/train_row.cpp
  src/rules/weapon_switch.cpp
  src/app/mission_overlay.cpp
  src/app/story_map.cpp
  src/app/effect_models_ahead.cpp
  src/app/plan_duties.cpp
  src/app/plan_hand.cpp
  src/app/plan_read.cpp
  src/app/plan_check.cpp
  src/app/plan_steps.cpp
  src/rules/ability/ability_record.cpp
  src/rules/ability/ability_unit.cpp
  src/rules/player_catalog.cpp
  src/rules/script_writes.cpp
  src/rules/upgrade_levels.cpp
  src/rules/ability/ability_validator.cpp
  src/rules/ability/ability_cast.cpp
  src/rules/ability/ability_effect.cpp
  src/rules/ability/ability_campaign.cpp
  src/rules/ability/ability_effect_node.cpp
  src/rules/ability/ability_behavior.cpp
  src/app/stowed_weapon_upgrades.cpp
  src/app/install.cpp
  src/app/boot.cpp
  src/app/start_maps.cpp
  src/app/start_maps_cache.cpp
  src/app/start_menu.cpp
  src/app/melee_commands.cpp
  src/app/net_commands.cpp
  src/app/melee_net.cpp
  src/app/melee_hangar.cpp
  src/app/match_result.cpp
  src/app/recording_list.cpp
  src/session/replay.cpp
  src/app/replay_control.cpp
  src/app/replay_fog.cpp
  src/app/replay_states.cpp
  src/app/replay_bar.cpp
  src/app/front_end/recordings.cpp
  src/app/front_end/save_writer.cpp
  src/app/front_end/replay.cpp
  src/app/front_end/display.cpp
  src/session/session_identity.cpp
  src/core/ruleset.cpp
  src/core/sha256.cpp
  src/data/catalog_hash.cpp
  ${OMC_BUILD_ID_CPP}
  src/app/replay_orders.cpp
  src/app/mission_record.cpp
  src/app/mission_camera.cpp
  src/app/mission_pointer.cpp
  src/app/drawn_body.cpp
  src/app/room_pointer.cpp
  src/app/room_view.cpp
  src/app/window_fit.cpp
  src/app/room_walk.cpp
  src/app/ship_report.cpp
  src/app/ship_wires.cpp
  src/app/campaign_shelf.cpp
  src/app/match_bytes.cpp
  src/app/campaign_shelf.cpp
  src/app/mission_rerun.cpp
  src/app/control.cpp
  src/app/melee.cpp
  src/app/match.cpp
  src/app/hud_blit.cpp
  src/app/hud_card_group.cpp
  src/app/auto_rally.cpp
  src/app/build_effects.cpp
  src/app/match_leave.cpp
  src/app/menu_frame.cpp
  src/app/score_pages.cpp
  src/app/shell_screens_result_windows.cpp
  src/app/match_rules.cpp
  src/app/match/armed_command.cpp
  src/app/match/camera_rig.cpp
  src/app/match/command_card.cpp
  src/app/match/fog_view.cpp
  src/app/match/hud_view.cpp
  src/app/match/hud_view_card.cpp
  src/app/match/hud_view_compose.cpp
  src/app/match/hud_view_console.cpp
  src/app/match/hud_view_content.cpp
  src/app/match/hud_view_ground.cpp
  src/app/match/hud_view_groups.cpp
  src/app/match/hud_view_info.cpp
  src/app/match/hud_view_pen.cpp
  src/app/match/hud_view_portrait.cpp
  src/app/match/hud_view_queue.cpp
  src/app/match/hud_view_status.cpp
  src/app/match/hud_view_tooltip.cpp
  src/app/match/hud_view_unit.cpp
  src/app/match/match_setup.cpp
  src/app/match/match_shared.cpp
  src/app/match/match_event_sound.cpp
  src/app/match/match_sound.cpp
  src/app/match/match_step.cpp
  src/app/match/step_input.cpp
  src/app/match/step_keys.cpp
  src/app/match/scene_bind.cpp
  src/app/match/scene_hits.cpp
  src/app/match/scene_advance.cpp
  src/app/match/melee_audio.cpp
  src/app/match/morph_rules.cpp
  src/app/match/order_build.cpp
  src/app/match/cast_refusal.cpp
  src/app/match/order_rules.cpp
  src/app/match/restock_card.cpp
  src/app/match/orders_script.cpp
  src/app/match/overlay.cpp
  src/app/match/pointer_input.cpp
  src/app/match/selection_click.cpp
  src/app/match/card_faces.cpp
  src/app/match/card_press.cpp
  src/app/match/armed_click.cpp
  src/app/match/smart_click.cpp
  src/app/match/replay_session.cpp
  src/app/match/scene_emit.cpp
  src/app/match/scene_ground.cpp
  src/app/match/scene_creep.cpp
  src/app/match/scene_unit.cpp
  src/app/match/scene_unit_rig.cpp
  src/app/match/scene_unit_look.cpp
  src/app/match/scene_unit_zone.cpp
  src/app/match/plain_child.cpp
  src/app/match/scene_unit_child.cpp
  src/app/match/scene_unit_marks.cpp
  src/app/match/scene_flyer_helper.cpp
  src/app/match/scene_effects.cpp
  src/app/match/scene_effect_actor.cpp
  src/app/match/scene_addon.cpp
  src/app/match/scene_shots.cpp
  src/app/match/scene_doodads.cpp
  src/app/match/scene_state.cpp
  src/app/match/script_actors.cpp
  src/app/match/script_commands.cpp
  src/app/match/room_floor.cpp
  src/app/match/selection.cpp
  src/app/match/tech_rules.cpp
  src/app/card_queue.cpp
  src/app/script_orders.cpp
  src/app/script_refusal.cpp
  src/app/match_stats.cpp
  src/app/match_stats_view.cpp
  src/app/tech_gate.cpp
  src/app/touch_controls.cpp
  src/app/touch_keys.cpp
  src/app/touch_match.cpp
  src/app/touch_reach.cpp
  src/app/touch_hud.cpp
  src/app/order_cues.cpp
  src/app/flyer_helper.cpp
  src/app/effect_actor_host.cpp
  src/app/death_filters.cpp
  src/app/dialog_view.cpp
  src/app/ui_page.cpp
  src/app/conversation_view.cpp
  src/app/text_tag_view.cpp
  src/app/placed_portrait.cpp
  src/app/portraits_view.cpp
  src/app/script_sound_player.cpp
  src/app/scene_bones.cpp
  src/app/front_end/front_end.cpp
  src/app/front_end/boards.cpp
  src/app/front_end/campaign_flow.cpp
  src/app/front_end/controls.cpp
  src/app/front_end/map_choice.cpp
  src/app/front_end/map_setup.cpp
  src/app/front_end/load_steps.cpp
  src/app/front_end/load_worker.cpp
  src/app/front_end/match_load.cpp
  src/app/front_end/match_scenery.cpp
  src/app/front_end/match_start.cpp
  src/app/front_end/match_record.cpp
  src/app/front_end/overlay.cpp
  src/app/front_end/page_kit.cpp
  src/app/front_end/pages.cpp
  src/app/front_end/shell_host.cpp
  src/app/front_end/menu_sound.cpp
  src/app/front_end/shell_pages.cpp
  src/app/front_end/shell_ctx.cpp
  src/app/front_end/saves.cpp
  src/app/front_end/screen_steps.cpp
  src/app/front_end/room_loading.cpp
  src/app/front_end/room_trace.cpp
  src/app/front_end/story.cpp
  src/app/front_end/ending.cpp
  src/app/credits_roll.cpp
  src/app/scene_film.cpp
  src/app/front_end/story_ahead.cpp
  src/app/front_end/story_sky.cpp
  src/app/story_scene.cpp
    src/app/dialog_templates.cpp
    src/app/story_dialogs.cpp
    src/app/story_overlay.cpp
  src/app/front_end/net.cpp
  src/app/front_end/net_lobby.cpp
  src/app/shipping_wiring.cpp
  src/app/hud.cpp
  src/app/hud_render.cpp
  src/app/hud_frame.cpp
  src/app/hud_catalog_cache.cpp
  src/app/hud_layout.cpp
  src/app/hud_buttons.cpp
  src/app/hud_menu_ui.cpp
  src/app/hud_tips.cpp
  src/app/tech_pages.cpp
  src/app/hud_message_log.cpp
  src/app/hud_pause_ui.cpp
  src/app/pause_levels.cpp
  src/app/hud_minimap_ui.cpp
  src/app/hud_selection_ui.cpp
  src/app/hud_topbar_ui.cpp
  src/app/hud_chat_ui.cpp
  src/app/hud_mission_ui.cpp
  src/app/hud_mission_boards.cpp
  src/app/hud_ping_text.cpp
  src/app/film_caption.cpp
  src/app/live_portraits.cpp
  src/app/mission_portrait.cpp
  src/app/mission_sound_hold.cpp
  src/app/hud_hero_ui.cpp
  src/app/ui_layout_source.cpp
  src/render/console_panel.cpp
  src/app/menu.cpp
  src/app/glue_screen.cpp
  src/app/shell_campaign_text.cpp
  src/app/screen_layers.cpp
  src/app/screen_router.cpp
  src/app/control_groups.cpp
  src/render/anim.cpp
  src/render/attach_pose.cpp
  src/render/host_look.cpp
  src/render/site_rig.cpp
  src/render/bone_mix.cpp
  src/render/clip_memory.cpp
  src/render/clip_tracks.cpp
  src/render/face_pose.cpp
  src/render/frame_poses.cpp
  src/render/cloak_look.cpp
  src/render/texture_decode.cpp
  src/render/actor/actor_anim.cpp
  src/render/actor/actor_events.cpp
  src/render/actor/actor_driver.cpp
  src/render/creep_layer.cpp
  src/render/actor_rules.cpp
  src/render/font_ttf.cpp
  src/render/font_cff.cpp
  src/formats/png.cpp
  src/asset/manager.cpp
  src/app/melee_models/model_dress.cpp
  src/app/melee_models/model_load.cpp
  src/app/melee_models/model_parts.cpp
  src/app/melee_models/model_ready.cpp
  src/app/melee_models/face_find.cpp
  src/app/melee_models/model_portrait.cpp
  src/app/melee_models/model_sky.cpp
  src/app/melee_models/model_effect.cpp
  src/app/melee_models/model_world.cpp
  src/ui/blur_sheet.cpp
  src/ui/curve.cpp
  src/ui/layout.cpp
  src/ui/layout_anim.cpp
  src/ui/layout_controllers.cpp
  src/ui/layout_paint.cpp
  src/ui/paint_probe.cpp
  src/ui/interact.cpp
  src/audio/device_loop.cpp
  src/audio/mixer.cpp
  src/audio/echo.cpp
  src/audio/ogg.cpp
  src/audio/pcm_cache.cpp
  src/audio/pcm_loader.cpp
  src/audio/output_gate.cpp
  src/audio/speaker_clock.cpp
  src/audio/variant.cpp
  src/audio/voice_limit.cpp
  src/audio/vorbis.cpp
  src/audio/wasapi.cpp
  src/platform/file_desktop.cpp
  src/platform/disk_room.cpp
  src/platform/memory_size.cpp
  src/platform/touch_gestures.cpp
  src/platform/key_move.cpp
  src/platform/touch_input.cpp
  src/platform/display_control.cpp
)
add_library(omc::core ALIAS omc_core)
add_dependencies(omc_core omc_build_id)
target_include_directories(omc_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${OMC_GENERATED_DIR})
target_compile_features(omc_core PUBLIC cxx_std_17)
if(WIN32)
  target_sources(omc_core PRIVATE src/platform/window_display_win32.cpp src/platform/host_win32.cpp)
  target_link_libraries(omc_core PUBLIC ole32 shell32 user32)
endif()
if(NOT WIN32)
  target_sources(omc_core PRIVATE src/platform/host_posix.cpp)
endif()
if(ANDROID)
  target_link_libraries(omc_core PUBLIC aaudio log)
else()
  target_sources(omc_core PRIVATE src/platform/host_desktop.cpp src/platform/text_input_desktop.cpp)
endif()

if(WIN32)
  set(OMC_SOCKET_SOURCE src/platform/socket_win32.cpp src/platform/udp_socket_win32.cpp)
else()
  set(OMC_SOCKET_SOURCE src/platform/socket_posix.cpp src/platform/udp_socket_posix.cpp)
endif()
add_library(omc_net STATIC
  src/net/turn_scheduler.cpp
  src/net/hold_up.cpp
  src/net/loopback.cpp
  src/net/wire.cpp
  src/net/wire_order.cpp
  src/net/desync.cpp
  src/net/tcp_link.cpp
  src/net/discovery.cpp
  src/net/lobby.cpp
  src/app/net_session.cpp
  src/net/seats.cpp
  src/net/drop_vote.cpp
  src/net/turn_archive.cpp
  src/net/rejoin.cpp
  ${OMC_SOCKET_SOURCE})
add_library(omc::net ALIAS omc_net)

add_subdirectory(third_party/xiph)
add_library(omc_video STATIC
  src/video/film.cpp
  src/video/film_feed.cpp
  src/video/film_marks.cpp
  src/campaign/dialog_films.cpp
  src/campaign/unit_films.cpp
  src/video/film_sound.cpp
)
add_library(omc::video ALIAS omc_video)
target_link_libraries(omc_video PUBLIC omc::core PRIVATE omc_theora)
target_link_libraries(omc_core PUBLIC omc_video)
target_link_libraries(omc_net PUBLIC omc_core)
if(WIN32)
  target_link_libraries(omc_net PUBLIC ws2_32)
endif()

find_package(Vulkan COMPONENTS glslc QUIET)
if(Vulkan_FOUND AND Vulkan_GLSLC_EXECUTABLE)
  set(SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/shaders)
  file(MAKE_DIRECTORY ${SHADER_OUT})
  set(OMC_SHADER_HEADERS "")
  foreach(shader mesh.vert mesh.frag scene.vert scene.frag terrain_splat.frag shadow.vert shadow.frag shadow_still.frag particle.vert particle.frag volume_depth.frag volume.frag overlay.vert overlay.frag tonemap.frag ssao.vert ssao.frag bloom.frag gamma.frag)
    add_custom_command(
      OUTPUT ${SHADER_OUT}/${shader}.spv.h
      COMMAND ${Vulkan_GLSLC_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}
              -mfmt=c -o ${SHADER_OUT}/${shader}.spv.h
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/layer_uv.glsl
      COMMENT "glslc ${shader}"
      VERBATIM)
    list(APPEND OMC_SHADER_HEADERS ${SHADER_OUT}/${shader}.spv.h)
  endforeach()
  add_custom_command(
    OUTPUT ${SHADER_OUT}/scene_no_ao.frag.spv.h
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -DNO_AO_LAYER=1 ${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene.frag
            -mfmt=c -o ${SHADER_OUT}/scene_no_ao.frag.spv.h
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene.frag ${CMAKE_CURRENT_SOURCE_DIR}/shaders/layer_uv.glsl
    COMMENT "glslc scene.frag NO_AO_LAYER=1"
    VERBATIM)
  list(APPEND OMC_SHADER_HEADERS ${SHADER_OUT}/scene_no_ao.frag.spv.h)
  foreach(shader scene.vert particle.vert scene.frag particle.frag terrain_splat.frag volume.frag)
    if(shader MATCHES "vert$")
      set(PIXEL_STAGE 1)
    else()
      set(PIXEL_STAGE 2)
    endif()
    add_custom_command(
      OUTPUT ${SHADER_OUT}/pixel_ids_${shader}.spv.h
      COMMAND ${Vulkan_GLSLC_EXECUTABLE} -DPIXEL_IDS=${PIXEL_STAGE} -Dmain=picture_main -DNO_AO_LAYER=1 ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}
              -mfmt=c -o ${SHADER_OUT}/pixel_ids_${shader}.spv.h
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/layer_uv.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/pixel_ids.glsl
      COMMENT "glslc ${shader} PIXEL_IDS=${PIXEL_STAGE}"
      VERBATIM)
    list(APPEND OMC_SHADER_HEADERS ${SHADER_OUT}/pixel_ids_${shader}.spv.h)
  endforeach()
  foreach(tq 1 2)
    add_custom_command(
      OUTPUT ${SHADER_OUT}/terrain_splat_q${tq}.frag.spv.h
      COMMAND ${Vulkan_GLSLC_EXECUTABLE} -DTQ=${tq} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/terrain_splat.frag
              -mfmt=c -o ${SHADER_OUT}/terrain_splat_q${tq}.frag.spv.h
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/terrain_splat.frag
      COMMENT "glslc terrain_splat.frag TQ=${tq}"
      VERBATIM)
    list(APPEND OMC_SHADER_HEADERS ${SHADER_OUT}/terrain_splat_q${tq}.frag.spv.h)
  endforeach()
  set(OMC_WINDOW_SOURCES src/render/window.cpp)
  set(OMC_WINDOW_LIBRARIES "")
  if(WIN32)
    list(APPEND OMC_WINDOW_SOURCES src/platform/window_win32.cpp)
  elseif(ANDROID)
    set(OMC_WINDOW_SOURCES src/platform/window_android.cpp)
  else()
    if(PkgConfig_FOUND)
      pkg_check_modules(OMC_XCB QUIET IMPORTED_TARGET xcb)
    endif()
    if(OMC_XCB_FOUND)
      list(APPEND OMC_WINDOW_SOURCES src/platform/window_xcb.cpp)
      set(OMC_WINDOW_LIBRARIES PkgConfig::OMC_XCB)
    else()
      list(APPEND OMC_WINDOW_SOURCES src/platform/window_none.cpp)
    endif()
  endif()
  add_library(omc_render STATIC
    src/render/vulkan_scene.cpp
    src/render/shadow_mesh.cpp
    src/render/scene/clip_blend.cpp
    src/render/scene/draw_boxes.cpp
    src/render/shared_pipelines.cpp
    src/render/scene/frame_scratch.cpp
    src/render/scene/gpu_context.cpp
    src/render/scene/material_trace.cpp
    src/render/scene/mesh_materials.cpp
    src/render/scene/particle_emitter.cpp
    src/render/scene/pipeline_batch.cpp
    src/render/scene/particle_look.cpp
    src/render/scene/particle_reach.cpp
    src/render/scene/particle_points.cpp
    src/render/scene/particle_ribbons.cpp
    src/render/scene/picture_limit.cpp
    src/render/scene/record_blended.cpp
    src/render/scene/record_bones.cpp
    src/render/scene/record_copies.cpp
    src/render/scene/record_globals.cpp
    src/render/scene/record_instances.cpp
    src/render/scene/record_kept.cpp
    src/render/scene/record_opaque.cpp
    src/render/scene/record_particles.cpp
    src/render/scene/record_pixel_ids.cpp
    src/render/scene/record_post.cpp
    src/render/scene/record_shadow.cpp
    src/render/scene/record_volumes.cpp
    src/render/scene/scene_bones.cpp
    src/render/scene/scene_context.cpp
    src/render/scene/scene_environment.cpp
    src/render/scene/scene_fog.cpp
    src/render/scene/scene_ground.cpp
    src/render/scene/scene_materials.cpp
    src/render/scene/scene_meshes.cpp
    src/render/scene/scene_particles.cpp
    src/render/scene/scene_passes.cpp
    src/render/scene/scene_pipelines.cpp
    src/render/scene/scene_prepare.cpp
    src/render/scene/scene_record.cpp
    src/render/scene/scene_shadow.cpp
    src/render/scene/shadow_still.cpp
    src/render/scene/scene_targets.cpp
    src/render/scene/scene_textures.cpp
    src/render/scene/upload_slices.cpp
    src/render/scene/surface_pictures.cpp
    src/render/block_texture.cpp
    src/render/pixel_ids.cpp
    src/render/look_trials.cpp
    src/render/look_numbers.cpp
    src/render/gpu_ledger.cpp
    src/render/vulkan_offscreen.cpp
    src/render/cutscene_render.cpp
    ${OMC_WINDOW_SOURCES}
    src/render/game_window.cpp
    src/render/game_offscreen.cpp
    src/render/overlay_pass.cpp
    src/render/menu_layer_pass.cpp
    src/render/blur_pass.cpp
    src/render/gamma_pass.cpp
    src/render/terrain_tex.cpp
    ${OMC_SHADER_HEADERS})
  add_library(omc::render ALIAS omc_render)
  target_include_directories(omc_render PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include PRIVATE ${SHADER_OUT} ${CMAKE_CURRENT_SOURCE_DIR}/src/render)
  target_link_libraries(omc_render PUBLIC omc_core Vulkan::Vulkan ${OMC_WINDOW_LIBRARIES})
  set(OMC_HAVE_VULKAN ON)
endif()

get_target_property(OMC_LOCKSTEP_SOURCES omc_core SOURCES)
list(FILTER OMC_LOCKSTEP_SOURCES INCLUDE REGEX "^src/(sim|rules|ai|script|campaign|data|formats|app)/")
set_property(SOURCE ${OMC_LOCKSTEP_SOURCES} APPEND PROPERTY COMPILE_OPTIONS -ffp-contract=off)

if(OMC_API)
  add_subdirectory(third_party)
  add_library(omc_api STATIC
    src/api/transport/ws.cpp
    src/api/server.cpp
    src/api/dispatch.cpp
    src/api/pack_readers.cpp
    src/api/bridge/game_info.cpp
    src/api/bridge/observation.cpp
    src/api/bridge/orders.cpp
    src/api/bridge/data.cpp
  )
  add_library(omc::api ALIAS omc_api)
  target_include_directories(omc_api PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${OMC_GENERATED_DIR})
  target_link_libraries(omc_api PUBLIC omc_core omc_proto)
  if(WIN32)
    target_link_libraries(omc_api PUBLIC ws2_32)
  endif()
endif()

if(NOT ANDROID)
  add_executable(ship_report EXCLUDE_FROM_ALL tools/ship_report.cpp)
  target_link_libraries(ship_report PRIVATE omc_video omc_core)
  if(WIN32)
    target_link_libraries(ship_report PRIVATE ole32 shell32 ws2_32)
  endif()
endif()

if(OMC_HAVE_VULKAN AND ANDROID)
  enable_language(C)
  add_library(overmindcore SHARED
    tools/overmindcore.cpp
    src/app/platform_android.cpp
    src/platform/android_host.cpp
    src/platform/android_main.cpp
    ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
  set_source_files_properties(${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
                              PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter")
  target_include_directories(omc_render PUBLIC ${ANDROID_NDK}/sources/android/native_app_glue)
  target_compile_definitions(omc_render PUBLIC VK_USE_PLATFORM_ANDROID_KHR)
  target_include_directories(omc_core PUBLIC ${ANDROID_NDK}/sources/android/native_app_glue)
  set_source_files_properties(tools/overmindcore.cpp PROPERTIES COMPILE_DEFINITIONS main=omc_client_main)
  target_compile_definitions(overmindcore PRIVATE OMC_HAVE_API=0)
  target_link_libraries(overmindcore PRIVATE omc_render omc_net omc_video omc_core android log aaudio)
  target_link_options(overmindcore PRIVATE -u ANativeActivity_onCreate "LINKER:-z,max-page-size=16384,-z,common-page-size=16384")
elseif(OMC_HAVE_VULKAN)
  set(OVERMINDCORE_SOURCES tools/overmindcore.cpp)
  if(WIN32)
    list(APPEND OVERMINDCORE_SOURCES src/app/platform_win32.cpp)
  else()
    list(APPEND OVERMINDCORE_SOURCES src/app/platform_linux.cpp)
  endif()
  if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/overmindcore.ico")
    enable_language(RC)
    list(APPEND OVERMINDCORE_SOURCES assets/overmindcore.rc)
  endif()
  add_executable(overmindcore ${OVERMINDCORE_SOURCES})
  target_link_libraries(overmindcore PRIVATE omc_render omc_net omc_video omc_core)
  if(WIN32)
    target_link_libraries(overmindcore PRIVATE ole32 shell32 ws2_32)
    target_link_options(overmindcore PRIVATE -mwindows)
  endif()
  set_target_properties(overmindcore PROPERTIES
    OUTPUT_NAME "overmindcore_v${PROJECT_VERSION}-${OVERMINDCORE_STAGE}")
  add_custom_command(TARGET overmindcore POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
            -DKEEP=$<TARGET_FILE_NAME:overmindcore>
            -DDIR=$<TARGET_FILE_DIR:overmindcore>
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/prune_versioned_clients.cmake")
  if(OMC_API)
    target_compile_definitions(overmindcore PRIVATE OMC_HAVE_API=1)
    target_link_libraries(overmindcore PRIVATE omc_api)
  else()
    target_compile_definitions(overmindcore PRIVATE OMC_HAVE_API=0)
  endif()
endif()

if(TARGET overmindcore)
  file(GLOB_RECURSE OMC_MEASURED_FILES CONFIGURE_DEPENDS src/*.cpp src/*.hpp src/*.inc include/omc/*.hpp tools/*.cpp)
  add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/code_size.stamp
    COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_code_size.cmake
    COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_CURRENT_BINARY_DIR}/code_size.stamp
    DEPENDS ${OMC_MEASURED_FILES} cmake/check_code_size.cmake cmake/code_size_ceilings.txt
    COMMENT "Checking the size of the code and the order of the folders"
    VERBATIM)
  add_custom_target(omc_code_size DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/code_size.stamp)
  add_dependencies(overmindcore omc_code_size)
endif()
