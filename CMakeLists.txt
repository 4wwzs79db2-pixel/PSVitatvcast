cmake_minimum_required(VERSION 3.10)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Set VITASDK environment variable!")
  endif()
endif()

project(PSVitatvcast)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "PS Vita TV Cast")
set(VITA_TITLEID  "VTVCAST01")

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -O2")

add_executable(PSVitatvcast
  src/main.c
)

target_link_libraries(PSVitatvcast
  vita2d
  SceDisplay_stub
  SceGxm_stub
  SceSharedFb_stub
  SceSysmodule_stub
  SceNet_stub
  SceNetCtl_stub
  SceCtrl_stub
  SceKernelThreadMgr_stub
  m
)

vita_create_self(eboot.bin PSVitatvcast)
vita_create_vpk(PSVitatvcast.vpk ${VITA_TITLEID} eboot.bin
  VERSION 01.00
  NAME "${VITA_APP_NAME}"
)
