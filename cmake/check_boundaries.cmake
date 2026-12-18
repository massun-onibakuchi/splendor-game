# Module boundaries (docs/specs/game-engine.md#dependency-boundary), run by ctest:
#   cmake -DROOT=<source dir> -P cmake/check_boundaries.cmake
# - the engine includes only itself and never its play host;
# - the play host includes only the engine and takes clocks from a Referee, never its own;
# - the Python SDK never imports the play host.

set(violations "")

function(flag file message hit)
  file(RELATIVE_PATH relative "${ROOT}" "${file}")
  string(STRIP "${hit}" hit)
  list(APPEND violations "${relative}: ${message}: ${hit}")
  set(violations "${violations}" PARENT_SCOPE)
endfunction()

function(forbid pattern message)
  foreach(file IN LISTS ARGN)
    file(STRINGS "${file}" hits REGEX "${pattern}")
    foreach(hit IN LISTS hits)
      flag("${file}" "${message}" "${hit}")
    endforeach()
  endforeach()
  set(violations "${violations}" PARENT_SCOPE)
endfunction()

# Quoted includes name the engine (splendor/...) or a private header beside the source.
function(require_own_includes)
  foreach(file IN LISTS ARGN)
    file(STRINGS "${file}" includes REGEX "^[ \t]*#[ \t]*include[ \t]*\"")
    foreach(line IN LISTS includes)
      if(NOT line MATCHES "#[ \t]*include[ \t]*\"(splendor/[^\"]+|[^\"/]+)\"")
        flag("${file}" "includes code outside the engine" "${line}")
      endif()
    endforeach()
  endforeach()
  set(violations "${violations}" PARENT_SCOPE)
endfunction()

file(GLOB_RECURSE engine "${ROOT}/include/splendor/*.hpp" "${ROOT}/src/*.cpp" "${ROOT}/src/*.hpp")
list(FILTER engine EXCLUDE REGEX "/(include/splendor|src)/play/")
file(GLOB_RECURSE host "${ROOT}/include/splendor/play/*.hpp" "${ROOT}/src/play/*.cpp" "${ROOT}/src/play/*.hpp")
file(GLOB sdk "${ROOT}/python/splendor_game/*.py" "${ROOT}/python/splendor_game/*.pyx"
     "${ROOT}/python/splendor_game/*.pxd")
if(NOT engine OR NOT host OR NOT sdk)
  message(FATAL_ERROR "boundary check found no sources under ${ROOT}")
endif()

forbid("#[ \t]*include[ \t]*[\"<]splendor/play/" "the engine depends on its play host" ${engine})
require_own_includes(${engine} ${host})
forbid("GameClock[ \t]+[A-Za-z_]+[ \t]*[({=;]|<GameClock>" "the host keeps a clock outside its Referee" ${host})
forbid("^[ \t]*(import|from)[ \t]+splendor_play" "the SDK imports the play host" ${sdk})

if(violations)
  list(JOIN violations "\n  " report)
  message(FATAL_ERROR "module boundary violations:\n  ${report}")
endif()
