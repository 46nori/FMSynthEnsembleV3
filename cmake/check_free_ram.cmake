# 静的な変数を置いた後に残る RAM をビルドのたびに表示し、下限を下回ったらビルドを失敗させる。
#
# fmse_check_free_ram(<exe> <min_kb>) は <exe> のリンク後に検査を加える。残りの RAM は C++ のヒープ
# （new / malloc）になる。足りないと、ビルドは通っても起動後に確保できなくなる。
# UF2 を作る前に検査するため、pico_add_extra_outputs() より前に呼ぶこと。
#
# このファイルは、検査のときに cmake -P でスクリプトとしても実行される。

if(NOT CMAKE_SCRIPT_MODE_FILE)
    set(_FMSE_CHECK_FREE_RAM_SCRIPT ${CMAKE_CURRENT_LIST_FILE})

    function(fmse_check_free_ram exe min_kb)
        add_custom_command(TARGET ${exe} POST_BUILD
            COMMAND ${CMAKE_COMMAND}
                -DNM=${CMAKE_NM} -DELF=$<TARGET_FILE:${exe}> -DMIN_KB=${min_kb}
                -P ${_FMSE_CHECK_FREE_RAM_SCRIPT}
            VERBATIM)
    endfunction()
    return()
endif()

execute_process(COMMAND ${NM} ${ELF} OUTPUT_VARIABLE _symbols COMMAND_ERROR_IS_FATAL ANY)

# pico-sdk の _sbrk() と同じく、end から __StackLimit までをヒープとみなす
foreach(_name end __StackLimit)
    if(NOT _symbols MATCHES "(^|\n)([0-9a-fA-F]+) [A-Za-z] ${_name}\n")
        message(FATAL_ERROR "Symbol ${_name} not found in ${ELF}")
    endif()
    set(_addr_${_name} 0x${CMAKE_MATCH_2})
endforeach()

math(EXPR _free "${_addr___StackLimit} - ${_addr_end}")
math(EXPR _free_kb "${_free} / 1024")
math(EXPR _min "${MIN_KB} * 1024")
if(_free LESS _min)
    message(FATAL_ERROR "Free RAM after static data: ${_free} bytes (${_free_kb} KB), below the limit of ${MIN_KB} KB")
endif()
message(STATUS "Free RAM after static data: ${_free} bytes (${_free_kb} KB), limit ${MIN_KB} KB")
