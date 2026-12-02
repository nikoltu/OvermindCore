set(omc_commit "unknown")
set(omc_dirty "false")
set(omc_diff_hash "")
if(GIT_EXECUTABLE)
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SRC}" rev-parse HEAD
                  OUTPUT_VARIABLE omc_head RESULT_VARIABLE omc_head_result
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(omc_head_result EQUAL 0 AND NOT "${omc_head}" STREQUAL "")
    set(omc_commit "${omc_head}")
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SRC}" status --porcelain --untracked-files=no
                    OUTPUT_VARIABLE omc_status RESULT_VARIABLE omc_status_result ERROR_QUIET)
    if(omc_status_result EQUAL 0 AND NOT "${omc_status}" STREQUAL "")
      execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SRC}" diff HEAD --no-ext-diff --no-color
                      OUTPUT_VARIABLE omc_diff ERROR_QUIET)
      set(omc_dirty "true")
      string(SHA256 omc_sha "${omc_status}${omc_diff}")
      string(SUBSTRING "${omc_sha}" 0 16 omc_diff_hash)
    endif()
  endif()
endif()
set(omc_text "#include \"omc/core/build_id.hpp\"\n\nnamespace omc {\n\nconst char* git_commit() { return \"${omc_commit}\"; }\nbool git_dirty() { return ${omc_dirty}; }\nconst char* git_diff_hash() { return \"${omc_diff_hash}\"; }\n\n}\n")
file(WRITE "${OUT}.tmp" "${omc_text}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${OUT}.tmp" "${OUT}")
file(REMOVE "${OUT}.tmp")
