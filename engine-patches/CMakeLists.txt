cmake_minimum_required(VERSION 3.16)
project(oldpe_wasm LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(MCPE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../MCPE-0.8.1")
set(PATCH_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")

# ---- 1. gl4es (OpenGL 1.x -> WebGL2/GLES2 static library) ----
set(STATICLIB ON CACHE BOOL "" FORCE)
set(NOX11 ON CACHE BOOL "" FORCE)
set(NOEGL ON CACHE BOOL "" FORCE)
set(GBM OFF CACHE BOOL "" FORCE)
set(NO_LOADER ON CACHE BOOL "" FORCE)
set(NO_INIT_CONSTRUCTOR ON CACHE BOOL "" FORCE)
set(DEFAULT_ES 2 CACHE STRING "" FORCE)
add_subdirectory("${PATCH_ROOT}/gl4es" "${CMAKE_CURRENT_BINARY_DIR}/gl4es")
target_compile_options(GL PRIVATE -O3 -msimd128 -flto -fno-math-errno -fno-trapping-math)

# ---- 2. jsoncpp ----
set(JSONCPP_WITH_TESTS OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_POST_BUILD_UNITTEST OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_PKGCONFIG_SUPPORT OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_CMAKE_PACKAGE OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
include_directories("${MCPE_ROOT}/jsoncpp/jsoncpp/include")
add_subdirectory("${MCPE_ROOT}/jsoncpp/jsoncpp" "${CMAKE_CURRENT_BINARY_DIR}/jsoncpp")

# ---- 3. OpenAES ----
add_subdirectory("${MCPE_ROOT}/OpenAES" "${CMAKE_CURRENT_BINARY_DIR}/OpenAES")

# ---- 3b. libopus (16kHz VOIP voice codec shared with VR client) ----
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_DISABLE_INTRINSICS ON CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
add_subdirectory("${PATCH_ROOT}/../third_party/opus" "${CMAKE_CURRENT_BINARY_DIR}/opus")
target_compile_options(opus PRIVATE -O3 -Wno-everything)

# ---- 4. Minimal RakNet serialization (no BSD sockets, no pthreads) ----
set(RAKNET_MINIMAL_SRCS
	"${MCPE_ROOT}/RakNet/Source/BitStream.cpp"
	"${MCPE_ROOT}/RakNet/Source/DS_HuffmanEncodingTree.cpp"
	"${MCPE_ROOT}/RakNet/Source/FormatString.cpp"
	"${MCPE_ROOT}/RakNet/Source/GetTime.cpp"
	"${MCPE_ROOT}/RakNet/Source/gettimeofday.cpp"
	"${MCPE_ROOT}/RakNet/Source/Itoa.cpp"
	"${MCPE_ROOT}/RakNet/Source/LinuxStrings.cpp"
	"${MCPE_ROOT}/RakNet/Source/RakMemoryOverride.cpp"
	"${MCPE_ROOT}/RakNet/Source/RakNetTypes.cpp"
	"${MCPE_ROOT}/RakNet/Source/RakString.cpp"
	"${MCPE_ROOT}/RakNet/Source/SimpleMutex.cpp"
	"${MCPE_ROOT}/RakNet/Source/StringCompressor.cpp"
	"${MCPE_ROOT}/RakNet/Source/StringTable.cpp"
	"${MCPE_ROOT}/RakNet/Source/SuperFastHash.cpp"
	"${MCPE_ROOT}/RakNet/Source/WSAStartupSingleton.cpp"
)
add_library(raknet_minimal STATIC ${RAKNET_MINIMAL_SRCS})
target_include_directories(raknet_minimal PUBLIC "${MCPE_ROOT}/RakNet/Source")
target_compile_options(raknet_minimal PRIVATE -Wno-everything)

# ---- 5. MCPE 0.8.1 sources (excluding replaced/platform-specific files) ----
file(GLOB_RECURSE MCPE_CPP "${MCPE_ROOT}/minecraftpe/impl/*.cpp")
file(GLOB_RECURSE MCPE_C "${MCPE_ROOT}/minecraftpe/impl/*.c")
set(MCPE_SRCS ${MCPE_CPP} ${MCPE_C})

# Exclude Android, SDL, DirectSound, OpenSL, curl, threads, RakNetInstance, unigl, main
list(FILTER MCPE_SRCS EXCLUDE REGEX "/impl/android/")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/AppPlatform_sdl\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/main\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/unigl\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/SoundSystemDirectSound\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/SoundSystemSL\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/SoundSystemAL\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/Textures\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/Tesselator\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/MeshBuffer\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/CurlRestRequestJob\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/CommandServer\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/CThread\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/ThreadCollection\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/RakNetInstance\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/Touch_StartMenuScreen\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/XperiaPlayInput\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/ChatScreen\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/ProgressScreen\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/ScrollingPane\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/Recipes\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/PauseScreen\\.cpp$")
list(FILTER MCPE_SRCS EXCLUDE REGEX "/TextEditScreen\\.cpp$")

set(WEB_PATCH_SRCS
	"${PATCH_ROOT}/src/AppPlatform_web.cpp"
	"${PATCH_ROOT}/src/unigl_web.cpp"
	"${PATCH_ROOT}/src/stubs_web.cpp"
	"${PATCH_ROOT}/src/WebNetworkInstance.cpp"
	"${PATCH_ROOT}/src/SoundSystemAL_web.cpp"
	"${PATCH_ROOT}/src/Textures_web.cpp"
	"${PATCH_ROOT}/src/Tesselator_web.cpp"
	"${PATCH_ROOT}/src/MeshBuffer_web.cpp"
	"${PATCH_ROOT}/src/WebOverlayUI.cpp"
	"${PATCH_ROOT}/src/Touch_StartMenuScreen_web.cpp"
	"${PATCH_ROOT}/src/XperiaPlayInput_web.cpp"
	"${PATCH_ROOT}/src/ChatScreen_web.cpp"
	"${PATCH_ROOT}/src/ProgressScreen_web.cpp"
	"${PATCH_ROOT}/src/ScrollingPane_web.cpp"
	"${PATCH_ROOT}/src/Recipes_web.cpp"
	"${PATCH_ROOT}/src/PauseScreen_web.cpp"
	"${PATCH_ROOT}/src/TextEditScreen_web.cpp"
	"${PATCH_ROOT}/src/PortalTile_web.cpp"
	"${PATCH_ROOT}/src/WeatherSystem_web.cpp"
	"${PATCH_ROOT}/src/Jukebox_web.cpp"
	"${PATCH_ROOT}/src/VoiceCodec_web.cpp"
)

add_executable(oldpe ${MCPE_SRCS} ${WEB_PATCH_SRCS})

# Include override headers FIRST so MCPE-0.8.1 stays unmodified!
target_include_directories(oldpe PRIVATE
	"${PATCH_ROOT}/include-override"
	"${PATCH_ROOT}/gl4es/include"
	"${MCPE_ROOT}/minecraftpe/headers"
	"${MCPE_ROOT}/glm"
	"${MCPE_ROOT}/OpenAES/inc"
	"${MCPE_ROOT}/RakNet/Source"
	"${MCPE_ROOT}/jsoncpp/jsoncpp/include"
	"${MCPE_ROOT}/jsoncpp/jsoncpp/src/lib_json"
)

target_compile_definitions(oldpe PRIVATE
	DIFFERENTTWEAKS
	IMTOOLAZYTOFIX16ERRS
	PCTWEAKS
	USEOPENAL
	DYNAMICSOUNDS
)

target_compile_options(oldpe PRIVATE
	-O3
	-msimd128
	-flto
	-fno-math-errno
	-fno-trapping-math
	$<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
	-include time.h
	-sUSE_ZLIB=1
	-Wno-out-of-line-declaration
	-Wno-write-strings
	-Wno-deprecated-declarations
	-Wno-dangling-else
	-Wno-unused-value
	-Wno-format
	-Wno-c++11-narrowing
	-Wno-return-type
	-Wno-switch
	-Wno-parentheses
	-Wno-char-subscripts
	-Wno-tautological-compare
)

target_link_libraries(oldpe PRIVATE
	GL
	jsoncpp_lib
	oaes_lib
	raknet_minimal
	opus
)

set_target_properties(oldpe PROPERTIES
	SUFFIX ".js"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)

set(OLDPE_ASSETS_DIR "${PATCH_ROOT}/../web/public/assets")
set(OLDPE_SOUNDS_DIR "${PATCH_ROOT}/../web/public/sounds")

target_link_options(oldpe PRIVATE
	-O3
	-msimd128
	-flto
	-sUSE_ZLIB=1
	-lopenal
	-lGL
	-lidbfs.js
	-sUSE_WEBGL2=1
	-sENVIRONMENT=web
	-sALLOW_MEMORY_GROWTH=1
	-sINITIAL_MEMORY=134217728
	-sSTACK_SIZE=2097152
	-sMODULARIZE=1
	-sEXPORT_NAME=createOldPEModule
	-sEXPORTED_FUNCTIONS=_main,_oldpe_start,_oldpe_resize,_oldpe_back,_oldpe_release_keys,_oldpe_flush_world,_oldpe_get_listener_pose,_oldpe_get_voice_hud_state,_oldpe_set_voice_ui_state,_oldpe_local_chat,_oldpe_is_typing_or_menu,_oldpe_opus_enc_create,_oldpe_opus_enc_destroy,_oldpe_opus_encode_f32,_oldpe_opus_dec_create,_oldpe_opus_dec_destroy,_oldpe_opus_decode_f32,_oldpe_set_fullscreen_state,_oldpe_set_show_fps,_oldpe_set_show_net,_oldpe_set_net_stats,_oldpe_set_textbox_text,_oldpe_ime_submit,_oldpe_ime_close,_oldpe_ime_key,_oldpe_set_keyboard_inset,_oldpe_set_username,_oldpe_join_default_server,_oldpe_leave_to_title,_oldpe_net_push_connect,_oldpe_net_push_unable_to_connect,_oldpe_net_push_new_client,_oldpe_net_push_disconnect,_oldpe_net_push_packet,_malloc,_free
	-sEXPORTED_RUNTIME_METHODS=FS,IDBFS,HEAPU8,HEAPF32,UTF8ToString,ccall,cwrap
	-sNO_EXIT_RUNTIME=1
	-sASSERTIONS=0
	-sGL_ASSERTIONS=0
	"SHELL:--preload-file ${OLDPE_ASSETS_DIR}@/assets"
	"SHELL:--preload-file ${OLDPE_SOUNDS_DIR}@/sounds"
)
