## Key routing rules (keys always sent to a given PC), read at configure time
## from key_routing.conf. See KEY_ROUTING.md. Another file:
##   cmake -DDH_KEY_ROUTING=/path/to/rules.conf -S . -B build

set(DH_KEY_ROUTING "${CMAKE_CURRENT_LIST_DIR}/../../key_routing.conf"
    CACHE FILEPATH "Key routing rules file (see KEY_ROUTING.md)")

set(_kr_gen "${CMAKE_CURRENT_LIST_DIR}/gen_key_routing.py")
set(_kr_out "${CMAKE_BINARY_DIR}/generated/key_routing_config.h")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")

find_package(Python3 REQUIRED COMPONENTS Interpreter)

execute_process(
    COMMAND "${Python3_EXECUTABLE}" -B "${_kr_gen}" "${DH_KEY_ROUTING}" "${_kr_out}"
    RESULT_VARIABLE _kr_result
    ERROR_VARIABLE  _kr_error)
if(NOT _kr_result EQUAL 0)
    message(FATAL_ERROR "Key routing rules (${_kr_result}): ${_kr_error}")
endif()
string(STRIP "${_kr_error}" _kr_error)
if(_kr_error)
    message(STATUS "${_kr_error}")
endif()

# Editing the rules (or the generator) re-runs this step on the next build.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${DH_KEY_ROUTING}" "${_kr_gen}")

# Where key_routing_config.h is found (added to COMMON_INCLUDES).
set(DH_KEY_ROUTING_DIR "${CMAKE_BINARY_DIR}/generated")
