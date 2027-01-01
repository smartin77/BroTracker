string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef suffix)
# Keep Linux publication fixtures on the host's temporary filesystem. Under
# WSL the build can live on a Windows mount without renameat2 NOREPLACE.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(WORK_ROOT "/tmp")
    if(NOT "$ENV{TMPDIR}" STREQUAL "")
        set(WORK_ROOT "$ENV{TMPDIR}")
    endif()
endif()
set(root "${WORK_ROOT}/mod-workflow-${suffix}")
file(MAKE_DIRECTORY "${root}")

execute_process(COMMAND "${CHECKS}" --workflow "${root}"
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Shared workflow failed (${result})\n${out}${err}")
endif()
message(STATUS "${out}")

set(source "${root}/Fixture.mod")
set(output "${root}/cli/Fixture")
set(sd_directory "BroTracker/Mod/Fixture")
execute_process(COMMAND "${CONVERTER}"
    RESULT_VARIABLE result ERROR_VARIABLE err)
if(NOT result STREQUAL "2" OR NOT err MATCHES "^Usage: BroTrackerModConvert INPUT.mod NEW_OUTPUT_DIRECTORY SD_RELATIVE_DIRECTORY")
    message(FATAL_ERROR "Unexpected converter usage (${result})\n${err}")
endif()

file(SHA256 "${source}" original_hash)
execute_process(COMMAND "${CONVERTER}" "${source}" "${output}" "${sd_directory}"
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT result STREQUAL "0" OR NOT out MATCHES "^Fixture.mod: converted partial; 1 patterns, 1 orders, 1 nonempty samples; native Validate passed; ")
    message(FATAL_ERROR "CLI publication failed (${result})\n${out}${err}")
endif()
foreach(name IN ITEMS Fixture.btt sample1.wav)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
        "${root}/published/Fixture/${name}" "${output}/${name}"
        RESULT_VARIABLE result)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "CLI and API outputs differ for ${name}")
    endif()
endforeach()
# The report keeps the supplied source path spelling, including Windows
# separators. Compare the report body after the source path line.
file(READ "${root}/published/Fixture/IMPORT.md" api_report)
file(READ "${output}/IMPORT.md" cli_report)
string(REGEX REPLACE "^Source: [^\n]*\n" "" api_report "${api_report}")
string(REGEX REPLACE "^Source: [^\n]*\n" "" cli_report "${cli_report}")
if(NOT cli_report STREQUAL api_report)
    message(FATAL_ERROR "CLI and API outputs differ for IMPORT.md")
endif()

execute_process(COMMAND "${CONVERTER}" "${source}" "${output}" "${sd_directory}"
    RESULT_VARIABLE result ERROR_VARIABLE err)
if(NOT result STREQUAL "1" OR NOT err MATCHES "^MOD conversion failed: output collision")
    message(FATAL_ERROR "Unexpected converter collision result (${result})\n${err}")
endif()

execute_process(COMMAND "${CONVERTER}" "${root}/rejected.mod" "${root}/bad/Fixture" "${sd_directory}"
    RESULT_VARIABLE result ERROR_VARIABLE err)
if(NOT result STREQUAL "1" OR NOT err MATCHES "^MOD conversion failed: truncated PCM"
   OR EXISTS "${root}/bad")
    message(FATAL_ERROR "Unexpected converter rejection result (${result})\n${err}")
endif()
file(SHA256 "${source}" final_hash)
if(NOT final_hash STREQUAL original_hash)
    message(FATAL_ERROR "CLI changed the source file")
endif()
message(STATUS "CLI usage, compatibility, output bytes, collision and rejection passed")
