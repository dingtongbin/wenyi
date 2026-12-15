# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
#
# Static client boundary check.
#
# The composable C++ client framework and its official demo must not use the
# legacy core C++ facade, private headers, raw box/text creation, the removed
# ABI bridge, raw node APIs or any theme/theme-switch abstraction. Typed
# component subscriptions are the only input route.
#
# The semantic scanner in check_boundary.py strips comments and string literals
# before matching code, so generated catalog documentation is reference data.
# Its negative fixture proves that genuine raw calls are still rejected.

if(NOT DEFINED ROOT)
  message(FATAL_ERROR "ROOT is required")
endif()

find_program(WY_BOUNDARY_PYTHON NAMES
  python3.14 python3.13 python3.12 python3.11 python3.10 python3.9 python3.8
  python3 python)
if(WY_BOUNDARY_PYTHON)
  set(_boundary_command "${WY_BOUNDARY_PYTHON}")
else()
  find_program(WY_BOUNDARY_PY_LAUNCHER NAMES py)
  if(WY_BOUNDARY_PY_LAUNCHER)
    set(_boundary_command "${WY_BOUNDARY_PY_LAUNCHER}" "-3")
  else()
    message(FATAL_ERROR "Python 3 is required for the semantic client boundary check")
  endif()
endif()

execute_process(
  COMMAND ${_boundary_command}
    "${CMAKE_CURRENT_LIST_DIR}/check_boundary.py" --root "${ROOT}"
  RESULT_VARIABLE _boundary_result
  OUTPUT_VARIABLE _boundary_output
  ERROR_VARIABLE _boundary_error)
if(NOT _boundary_result EQUAL 0)
  message(FATAL_ERROR
    "client boundary check failed (exit ${_boundary_result}):\n"
    "${_boundary_output}${_boundary_error}")
endif()

string(STRIP "${_boundary_output}" _boundary_output)
message(STATUS "${_boundary_output}")
