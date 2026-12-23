cmake_minimum_required(VERSION 3.24)
project(ArousalDrips VERSION 0.9.1 LANGUAGES CXX)

set(F4SE_SDK "" CACHE PATH "F4SE 0.6.23 src directory")
set(F4SE "${F4SE_SDK}/f4se/f4se")
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND EXISTS "${F4SE}/PluginAPI.h")
    file(READ "${F4SE}/NiObjects.cpp" NI_OBJECTS_SOURCE)
    string(REGEX REPLACE "if\\(!m_extraData\\)[ \t\r\n]+return false;" "if(!m_extraData)\n\t\treturn nullptr;"
        NI_OBJECTS_SOURCE "${NI_OBJECTS_SOURCE}")
    set(NI_OBJECTS "${CMAKE_CURRENT_BINARY_DIR}/F4SENiObjects.cpp")
    file(CONFIGURE OUTPUT "${NI_OBJECTS}" CONTENT "@NI_OBJECTS_SOURCE@" @ONLY)
    add_library(ArousalDrips SHARED Plugin.cpp
        "${F4SE}/GameAPI.cpp" "${F4SE}/GameForms.cpp"
        "${F4SE}/GameTypes.cpp" "${F4SE}/NiTypes.cpp" "${F4SE}/NiRTTI.cpp" "${NI_OBJECTS}"
        "${F4SE}/PapyrusVM.cpp" "${F4SE}/PapyrusValue.cpp" "${F4SE}/PapyrusArgs.cpp" "${F4SE}/PapyrusInterfaces.cpp" "${F4SE}/GameUtilities.cpp" "${F4SE}/GameExtraData.cpp"
        "${F4SE_SDK}/f4se/f4se_common/Relocation.cpp")
    target_include_directories(ArousalDrips PRIVATE "${F4SE_SDK}/f4se" "${F4SE_SDK}/common")
    target_compile_definitions(ArousalDrips PRIVATE NOMINMAX RUNTIME RUNTIME_VERSION=0x010A0A30)
    target_compile_options(ArousalDrips PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/SdkPrefix.h" /Gy)
    target_compile_features(ArousalDrips PRIVATE cxx_std_20)
    target_link_options(ArousalDrips PRIVATE /OPT:REF)
    target_link_libraries(ArousalDrips PRIVATE Shell32)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(DripTest DripTest.cpp)
    target_compile_features(DripTest PRIVATE cxx_std_20)
    add_test(NAME arousal-drips COMMAND DripTest)
endif()
