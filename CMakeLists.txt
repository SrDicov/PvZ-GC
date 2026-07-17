cmake_minimum_required(VERSION 3.5)

project(pvz-gc LANGUAGES C CXX ASM)

file(GLOB SOURCES
	*.cpp
	SexyAppFramework/*.cpp
	SexyAppFramework/graphics/*.cpp
	SexyAppFramework/imagelib/*.cpp
	SexyAppFramework/misc/*.cpp
	SexyAppFramework/paklib/*.cpp
	SexyAppFramework/sound/*.cpp
	SexyAppFramework/widget/*.cpp
	SexyAppFramework/fcaseopen/*.c
	Sexy.TodLib/*.cpp
	Lawn/*.cpp
	Lawn/Widget/*.cpp
	Lawn/System/*.cpp
)

# included files — must not be compiled directly
list(REMOVE_ITEM SOURCES
	${CMAKE_CURRENT_SOURCE_DIR}/Sexy.TodLib/TodDrawTriangle.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Sexy.TodLib/TodDrawTriangleInc.cpp
)

set(NO_GLEW ON)
set(LOW_MEMORY ON)
set(DOWNSCALE_COUNT 1)

list(REMOVE_ITEM SOURCES
	${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/SexyAppFramework/sound/SDLSoundManager.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/SexyAppFramework/sound/SDLSoundInstance.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/SexyAppFramework/sound/SDLMusicInterface.cpp
)

list(APPEND SOURCES
	SexyAppFramework/platform/gc/main_pvz_gc.cpp
	SexyAppFramework/platform/gc/GcPvzServices.cpp
	SexyAppFramework/platform/gc/GcTrace.c
	SexyAppFramework/platform/gc/graphics/GLInterface.cpp
	SexyAppFramework/platform/gc/graphics/Window.cpp
	SexyAppFramework/platform/gc/graphics/GcTextureConversion.cpp
	SexyAppFramework/platform/gc/input/Input.cpp
	SexyAppFramework/platform/gc/sound/GcSoundManager.cpp
	SexyAppFramework/paklib/GcPakInterface.cpp
)

find_package(ZLIB REQUIRED)
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)

set(PLAT_INCLUDES
	${CMAKE_CURRENT_SOURCE_DIR}/SexyAppFramework/platform/gc
	/opt/devkitpro/libogc/include
	/opt/devkitpro/portlibs/ppc/include
)

add_executable(pvz-gc ${SOURCES})
target_include_directories(pvz-gc PRIVATE
	${PROJECT_SOURCE_DIR}
	${PROJECT_SOURCE_DIR}/SexyAppFramework
	${PLAT_INCLUDES}
)

target_compile_definitions(pvz-gc PRIVATE
	_DEBUG
	GC_PLATFORM
	LOW_MEMORY
	IMG_DOWNSCALE=${DOWNSCALE_COUNT}
)
target_compile_options(pvz-gc PRIVATE -include SDL.h)

target_link_directories(pvz-gc PRIVATE
	/opt/devkitpro/libogc/lib/cube
	/opt/devkitpro/portlibs/ppc/lib
)
target_link_libraries(pvz-gc
	jpeg png z
	fat m vorbisidec ogg asnd ogc iso9660
)

set_target_properties(pvz-gc PROPERTIES OUTPUT_NAME "pvz_gc" SUFFIX ".dol")
# ponytail: linker emits ELF named .dol; rename to .elf then elf2dol -> bootable .dol
add_custom_command(TARGET pvz-gc POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E rename $<TARGET_FILE:pvz-gc> $<TARGET_FILE:pvz-gc>.elf
	COMMAND elf2dol $<TARGET_FILE:pvz-gc>.elf $<TARGET_FILE:pvz-gc>)
