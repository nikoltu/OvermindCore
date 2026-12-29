cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED ROOT)
  get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
if(NOT DEFINED NAMES)
  set(NAMES "${ROOT}/src/core/ruleset_names.inc")
endif()

set(PLACES
  src/sim/* include/omc/sim/* src/ai/* include/omc/ai/* src/script/* include/omc/script/*
  src/campaign/* include/omc/campaign/* src/data/* include/omc/data/* src/net/* include/omc/net/*
  src/formats/map_* include/omc/formats/map_*
  src/app/ability* include/omc/app/ability* src/app/cast_* include/omc/app/cast_*
  src/app/control.cpp include/omc/app/control.hpp
  src/app/effect_tree* include/omc/app/effect_tree* src/app/expansion_* include/omc/app/expansion_*
  src/app/front_end/front_end.cpp src/app/front_end/controls.cpp src/app/front_end/map_setup.cpp src/app/front_end/match_load.cpp
  src/app/front_end/match_start.cpp src/app/front_end/match_record.cpp src/app/front_end/overlay.cpp src/app/front_end/page_kit.cpp
  src/app/front_end/pages.cpp src/app/front_end/shell_host.cpp src/app/front_end/shell_ctx.cpp src/app/front_end/*.hpp
  src/app/front_end/boards.cpp src/app/front_end/load_steps.cpp src/app/front_end/map_choice.cpp src/app/front_end/screen_steps.cpp
  src/app/front_end/shell_pages.cpp src/app/front_end/campaign_flow.cpp src/app/front_end/menu_backdrop.cpp
  include/omc/app/front_end.hpp
  src/app/innate* include/omc/app/innate* src/app/map_* include/omc/app/map_*
  src/app/match* src/app/match/* include/omc/app/match* src/app/melee.cpp include/omc/app/melee.hpp
  src/app/melee_game* include/omc/app/melee_game* src/app/mission_* include/omc/app/mission_*
  src/app/morph_* include/omc/app/morph_* src/app/race_* include/omc/app/race_*
  src/app/replay* include/omc/app/replay* src/app/script_orders* src/app/session_* include/omc/app/session_*
  src/app/shipping_wiring.cpp include/omc/app/shipping_wiring.hpp src/app/spawn* include/omc/app/spawn*
  src/app/stowed_weapon* include/omc/app/stowed_weapon* src/app/card_queue* include/omc/app/card_queue*
  src/casc/* include/omc/casc/*
  src/rules/* include/omc/rules/* src/session/* include/omc/session/*
  include/omc/core/fixed.hpp include/omc/core/nav_grid.hpp include/omc/core/terrain_map.hpp
  tools/overmindcore.cpp)

file(STRINGS "${NAMES}" LINES)
set(KNOWN "")
set(PROBLEMS "")
set(LAST "")
foreach(LINE IN LISTS LINES)
  if(LINE STREQUAL "")
    continue()
  endif()
  if(NOT LINE MATCHES "^OMC_RULESET_(RULE|UNSURE|DIAGNOSTIC)\\(\"(OMC_[A-Z0-9_]+)\"\\)$")
    string(APPEND PROBLEMS "  not understood in the list: ${LINE}\n")
    continue()
  endif()
  set(NAME "${CMAKE_MATCH_2}")
  if(LAST STREQUAL NAME)
    string(APPEND PROBLEMS "  listed twice: ${NAME}\n")
  elseif(NOT LAST STREQUAL "" AND LAST STRGREATER NAME)
    string(APPEND PROBLEMS "  out of order in the list: ${NAME}\n")
  endif()
  set(LAST "${NAME}")
  list(APPEND KNOWN "${NAME}")
  set(LISTED_${NAME} TRUE)
endforeach()
list(LENGTH KNOWN KNOWN_COUNT)
if(KNOWN_COUNT EQUAL 0)
  message(FATAL_ERROR "No names in ${NAMES}")
endif()

list(TRANSFORM PLACES PREPEND "${ROOT}/")
file(GLOB_RECURSE FILES RELATIVE "${ROOT}" ${PLACES})
list(REMOVE_DUPLICATES FILES)
list(SORT FILES)
if(NOT FILES)
  message(FATAL_ERROR "No sources under ${ROOT}")
endif()
foreach(FILE IN LISTS FILES)
  file(READ "${ROOT}/${FILE}" TEXT)
  string(REGEX MATCHALL "\"OMC_[A-Za-z0-9_]*|(getenv|OMC_ENV_ONCE)[ \t\r\n]*\\([ \t\r\n]*\"[A-Za-z0-9_]*" FOUND "${TEXT}")
  list(REMOVE_DUPLICATES FOUND)
  foreach(HIT IN LISTS FOUND)
    string(REGEX REPLACE "^.*\"" "" NAME "${HIT}")
    if(NAME MATCHES "^(APPDATA|USERPROFILE|HOME|TRUTH_DATA_DIR)$" OR DEFINED USED_${NAME})
      continue()
    endif()
    set(USED_${NAME} TRUE)
    if(NOT LISTED_${NAME})
      string(APPEND PROBLEMS "  ${FILE}: ${NAME} is not classed\n")
    endif()
  endforeach()
endforeach()

set(STALE "")
set(UNSEEN "")
foreach(NAME IN LISTS KNOWN)
  if(NOT USED_${NAME})
    list(APPEND UNSEEN "${NAME}")
  endif()
endforeach()
if(UNSEEN)
  file(GLOB_RECURSE REST "${ROOT}/src/*.cpp" "${ROOT}/src/*.hpp" "${ROOT}/include/*.hpp" "${ROOT}/tools/*.cpp" "${ROOT}/android/*.java")
  foreach(FILE IN LISTS REST)
    file(READ "${FILE}" TEXT)
    foreach(NAME IN LISTS UNSEEN)
      if(TEXT MATCHES "\"${NAME}\"")
        list(REMOVE_ITEM UNSEEN "${NAME}")
      endif()
    endforeach()
  endforeach()
endif()
foreach(NAME IN LISTS UNSEEN)
  string(APPEND STALE " ${NAME}")
endforeach()
if(STALE)
  message(STATUS "check_ruleset_names: listed but no longer read:${STALE}")
endif()
if(PROBLEMS)
  message(FATAL_ERROR "Environment switches in game rule code must be classed in src/core/ruleset_names.inc "
                      "as OMC_RULESET_RULE, OMC_RULESET_UNSURE or OMC_RULESET_DIAGNOSTIC:\n${PROBLEMS}")
endif()
list(LENGTH FILES COUNT)
message(STATUS "check_ruleset_names: ${COUNT} files, ${KNOWN_COUNT} names, nothing new")
