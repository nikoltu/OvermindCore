cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED ROOT)
  get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

set(ALLOWED
  "src/sim/effects.cpp|#include <cmath>"
  "src/sim/effects.cpp|std::sqrt(double(area) / 4096.0)"
  "src/sim/effects.cpp|std::cos(ang)"
  "src/sim/effects.cpp|std::sin(ang)"
  "src/sim/effects.cpp|std::sqrt(v0 * v0 + 2.0 * a * d)"
  "include/omc/core/fixed.hpp|int32_t floor() const"
  "include/omc/core/fixed.hpp|int32_t trunc() const"
  "include/omc/core/fixed.hpp|int32_t round() const")

set(ROOTS sqrt cbrt hypot pow exp exp2 expm1 log log2 log10 log1p logb sin cos tan asin acos atan atan2 sinh cosh tanh
  asinh acosh atanh floor ceil round trunc rint nearbyint lround llround lrint llrint fmod remainder remquo fma fabs
  fmin fmax fdim modf frexp ldexp scalbn scalbln ilogb nextafter nexttoward copysign erf erfc tgamma lgamma sincos)
list(JOIN ROOTS "|" ROOTS)
set(CALL "(^|[^A-Za-z0-9_.>])((__builtin_)?(${ROOTS})[fl]?)[ \t]*\\(")
set(QUALIFIED "std[ \t]*::[ \t]*(${ROOTS})[fl]?($|[^A-Za-z0-9_])")
set(HEADER "#[ \t]*include[ \t]*<(cmath|math\\.h|tgmath\\.h|ctgmath|complex|valarray|random|numbers)>")

file(GLOB_RECURSE FILES RELATIVE "${ROOT}" "${ROOT}/src/sim/*" "${ROOT}/include/omc/sim/*"
  "${ROOT}/include/omc/core/fixed.hpp" "${ROOT}/include/omc/core/nav_grid.hpp" "${ROOT}/include/omc/core/terrain_map.hpp")
list(SORT FILES)
if(NOT FILES)
  message(FATAL_ERROR "No simulation sources under ${ROOT}")
endif()

set(PROBLEMS "")
set(COUNT 0)
foreach(FILE IN LISTS FILES)
  math(EXPR COUNT "${COUNT} + 1")
  file(READ "${ROOT}/${FILE}" TEXT)
  foreach(ENTRY IN LISTS ALLOWED)
    string(FIND "${ENTRY}" "|" BAR)
    string(SUBSTRING "${ENTRY}" 0 ${BAR} WHERE)
    if(WHERE STREQUAL FILE)
      math(EXPR BAR "${BAR} + 1")
      string(SUBSTRING "${ENTRY}" ${BAR} -1 WHAT)
      string(FIND "${TEXT}" "${WHAT}" AT)
      if(AT EQUAL -1)
        string(APPEND PROBLEMS "  ${FILE}: allowed place no longer exists: ${WHAT}\n")
      else()
        string(LENGTH "${WHAT}" SIZE)
        math(EXPR REST "${AT} + ${SIZE}")
        string(SUBSTRING "${TEXT}" 0 ${AT} HEAD)
        string(SUBSTRING "${TEXT}" ${REST} -1 TAIL)
        set(TEXT "${HEAD}ALLOWED${TAIL}")
      endif()
    endif()
  endforeach()
  if(NOT TEXT MATCHES "${CALL}" AND NOT TEXT MATCHES "${QUALIFIED}" AND NOT TEXT MATCHES "${HEADER}")
    continue()
  endif()
  string(REGEX REPLACE "[][;\\]" " " TEXT "${TEXT}")
  string(REPLACE "\n" ";" LINES "${TEXT}")
  set(NUMBER 0)
  foreach(LINE IN LISTS LINES)
    math(EXPR NUMBER "${NUMBER} + 1")
    if(LINE MATCHES "${CALL}" OR LINE MATCHES "${QUALIFIED}" OR LINE MATCHES "${HEADER}")
      string(STRIP "${LINE}" LINE)
      string(APPEND PROBLEMS "  ${FILE}:${NUMBER}: ${LINE}\n")
    endif()
  endforeach()
endforeach()

if(PROBLEMS)
  message(FATAL_ERROR "Math library in the simulation:\n${PROBLEMS}")
endif()
message(STATUS "check_sim_float: ${COUNT} files, nothing new")
