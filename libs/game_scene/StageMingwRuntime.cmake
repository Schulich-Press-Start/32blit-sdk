cmake_minimum_required(VERSION 3.21)

# In cmake -P there is no configured compiler, so pass in its matching tool.
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM "windows+pe")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL objdump)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${objdump}")
# Windows system DLLs are never shipped. Exclude them before resolution: a Linux host cannot
# resolve kernel32.dll and similar, and GET_RUNTIME_DEPENDENCIES aborts on the unresolved import.
# CMake regexes are case sensitive and Windows names are not, so expand each name to a character class.
set(system_dll_regexes)
foreach(name IN ITEMS advapi32 bcrypt cfgmgr32 comctl32 comdlg32 crypt32 d3d9 d3d11 dbghelp dwmapi dxgi
        gdi32 hid imm32 iphlpapi kernel32 msvcrt mswsock ntdll ole32 oleaut32 opengl32 rpcrt4 secur32
        setupapi shell32 shlwapi user32 userenv version winmm winspool ws2_32 wldap32 wsock32 normaliz)
    set(pattern "^")
    string(LENGTH "${name}" length)
    math(EXPR last "${length} - 1")
    foreach(i RANGE ${last})
        string(SUBSTRING "${name}" ${i} 1 ch)
        string(TOUPPER "${ch}" upper)
        if(ch STREQUAL upper)
            string(APPEND pattern "${ch}")
        else()
            string(APPEND pattern "[${ch}${upper}]")
        endif()
    endforeach()
    string(APPEND pattern "\\.[dD][lL][lL]$")
    list(APPEND system_dll_regexes "${pattern}")
endforeach()
file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${executable}"
    DIRECTORIES "${compiler_bin}"
    RESOLVED_DEPENDENCIES_VAR dlls
    PRE_EXCLUDE_REGEXES ${system_dll_regexes} "^api-ms-" "^ext-ms-"
    POST_EXCLUDE_REGEXES "[/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\]" "[/\\\\][Ss][Yy][Ss][Ww][Oo][Ww]64[/\\\\]")
file(MAKE_DIRECTORY "${destination}")
foreach(dll IN LISTS dlls)
    get_filename_component(name "${dll}" NAME)
    if(NOT dll STREQUAL "${destination}/${name}")
        file(COPY_FILE "${dll}" "${destination}/${name}" ONLY_IF_DIFFERENT)
    endif()
endforeach()
