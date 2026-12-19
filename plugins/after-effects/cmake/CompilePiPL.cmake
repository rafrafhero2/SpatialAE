# Turns a PiPL .r file into a Windows .rc file, the way the After Effects SDK
# samples do: preprocess with cl, convert with PiPLTool, preprocess again.
#
# Inputs: CL, PIPLTOOL, SDK_HEADERS, INPUT (.r), WORK_DIR, OUTPUT (.rc)

foreach(var CL PIPLTOOL SDK_HEADERS INPUT WORK_DIR OUTPUT)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "CompilePiPL: ${var} is not set")
    endif()
endforeach()

get_filename_component(name "${INPUT}" NAME_WE)
set(rr "${WORK_DIR}/${name}.rr")
set(rrc "${WORK_DIR}/${name}.rrc")

execute_process(COMMAND "${CL}" /nologo /I "${SDK_HEADERS}" /EP "${INPUT}"
                OUTPUT_FILE "${rr}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "PiPL preprocessing failed (${result})")
endif()
# PiPLTool cannot handle spaces in its arguments: pass names relative to WORK_DIR.
execute_process(COMMAND "${PIPLTOOL}" "${name}.rr" "${name}.rrc"
                WORKING_DIRECTORY "${WORK_DIR}" RESULT_VARIABLE result)
if(NOT result EQUAL 0 OR NOT EXISTS "${rrc}")
    message(FATAL_ERROR "PiPLTool failed (${result})")
endif()
execute_process(COMMAND "${CL}" /nologo /D MSWindows /EP "${rrc}"
                OUTPUT_FILE "${OUTPUT}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "PiPL .rc preprocessing failed (${result})")
endif()
