cmake_minimum_required(VERSION 3.10)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Set VITASDK environment variable!")
  endif()
endif()

project(PSVitatvcast C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -O2")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -nostartfiles -Wl,-q -Wl,-e,module_start -Wl,--unresolved-symbols=ignore-in-shared-libs")

add_executable(tvcast
  src/main.c
)

target_link_libraries(tvcast
  taihen_stub
  SceIofilemgr_stub
  SceSysmodule_stub
  SceNet_stub
  SceNetCtl_stub
  SceDisplay_stub
  SceKernelThreadMgr_stub
  SceKernelModulemgr_stub
)

vita_create_self(tvcast.suprx tvcast UNSAFE CONFIG exports.yml)
