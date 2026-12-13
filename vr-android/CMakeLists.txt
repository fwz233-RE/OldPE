cmake_minimum_required(VERSION 3.16)
project(oldpe_vr LANGUAGES C CXX)

# OldPE VR / Android native build (arm64-v8a). Reuses MCPE-0.8.1 + the OldPE web engine patches
# unchanged; only the platform layer (EGL/OpenXR/input/network) is Android-specific.

set(MCPE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../MCPE-0.8.1")
set(PATCH_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../engine-patches")
set(VR_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")

# ---- 1. gl4es (OpenGL 1.x -> GLES2 on top of the device's GLES3 context) ----
set(STATICLIB ON CACHE BOOL "" FORCE)
set(NOX11 ON CACHE BOOL "" FORCE)
set(NOEGL ON CACHE BOOL "" FORCE)
set(GBM OFF CACHE BOOL "" FORCE)
set(NO_LOADER ON CACHE BOOL "" FORCE)
set(NO_INIT_CONSTRUCTOR ON CACHE BOOL "" FORCE)
set(DEFAULT_ES 2 CACHE STRING "" FORCE)
set(USE_ANDROID_LOG ON CACHE BOOL "" FORCE)
add_subdirectory("${PATCH_ROOT}/gl4es" "${CMAKE_CURRENT_BINARY_DIR}/gl4es")
set_target_properties(GL PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/gl4es/lib")
target_compile_options(GL PRIVATE -O3 -fno-math-errno -Wno-everything)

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

# ---- 4. OpenAL Soft (static, OpenSL ES backend) ----
set(LIBTYPE STATIC CACHE STRING "" FORCE)
set(ALSOFT_UTILS OFF CACHE BOOL "" FORCE)
set(ALSOFT_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ALSOFT_TESTS OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_CONFIG OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_HRTF_DATA OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_AMBDEC_PRESETS OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_UTILS OFF CACHE BOOL "" FORCE)
set(ALSOFT_NO_CONFIG_UTIL ON CACHE BOOL "" FORCE)
set(ALSOFT_EMBED_HRTF_DATA OFF CACHE BOOL "" FORCE)
set(ALSOFT_BACKEND_OPENSL ON CACHE BOOL "" FORCE)
set(ALSOFT_REQUIRE_OPENSL ON CACHE BOOL "" FORCE)
set(ALSOFT_BACKEND_OBOE OFF CACHE BOOL "" FORCE)
set(ALSOFT_BACKEND_WAVE OFF CACHE BOOL "" FORCE)
add_subdirectory("${VR_ROOT}/third_party/openal-soft-1.23.1" "${CMAKE_CURRENT_BINARY_DIR}/openal" EXCLUDE_FROM_ALL)

# ---- 5. Minimal RakNet serialization ----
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

# ---- 6. MCPE 0.8.1 sources (same exclusions as the web build) ----
file(GLOB_RECURSE MCPE_CPP "${MCPE_ROOT}/minecraftpe/impl/*.cpp")
file(GLOB_RECURSE MCPE_C "${MCPE_ROOT}/minecraftpe/impl/*.c")
set(MCPE_SRCS ${MCPE_CPP} ${MCPE_C})
foreach(pat
	"/impl/android/" "/AppPlatform_sdl\\.cpp$" "/main\\.cpp$" "/unigl\\.cpp$"
	"/SoundSystemDirectSound\\.cpp$" "/SoundSystemSL\\.cpp$" "/SoundSystemAL\\.cpp$"
	"/Textures\\.cpp$" "/Tesselator\\.cpp$" "/MeshBuffer\\.cpp$" "/CurlRestRequestJob\\.cpp$"
	"/CommandServer\\.cpp$" "/CThread\\.cpp$" "/ThreadCollection\\.cpp$" "/RakNetInstance\\.cpp$"
	"/Touch_StartMenuScreen\\.cpp$" "/XperiaPlayInput\\.cpp$" "/ChatScreen\\.cpp$"
	"/ProgressScreen\\.cpp$" "/ScrollingPane\\.cpp$" "/Recipes\\.cpp$" "/PauseScreen\\.cpp$"
	"/TextEditScreen\\.cpp$")
	list(FILTER MCPE_SRCS EXCLUDE REGEX "${pat}")
endforeach()

set(SHARED_PATCH_SRCS
	"${PATCH_ROOT}/src/unigl_web.cpp"
	"${PATCH_ROOT}/src/stubs_web.cpp"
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
)

set(OLDPE_VR_VERSION "1.0.0" CACHE STRING "OldPE VR app version")
set(OLDPE_VR_GITHUB_REPO "fwz233-RE/OldPE" CACHE STRING "GitHub repo for release updates")
set(OLDPE_DEFAULT_SERVER_HOST "127.0.0.1" CACHE STRING "Default OldPE server host")
set(OLDPE_DEFAULT_SERVER_PORT "80" CACHE STRING "Default OldPE server port")
set(OLDPE_DEFAULT_SERVER_TLS "0" CACHE STRING "Use HTTPS/WSS for default OldPE server (0 or 1)")

set(ANDROID_PLATFORM_SRCS
	"${VR_ROOT}/src/AppPlatform_oldpe_android.cpp"
	"${VR_ROOT}/src/NativeNetworkInstance.cpp"
	"${VR_ROOT}/src/OldPENet.cpp"
	"${VR_ROOT}/src/OldPEAccount.cpp"
	"${VR_ROOT}/src/LoginScreen.cpp"
	"${VR_ROOT}/src/VirtualKeyboard.cpp"
	"${VR_ROOT}/src/VrRuntime.cpp"
	"${VR_ROOT}/src/VrGame.cpp"
	"${VR_ROOT}/src/VrHooks.cpp"
	"${VR_ROOT}/src/VrUpdater.cpp"
	"${VR_ROOT}/src/VrVoice.cpp"
	"${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c"
)

# ---- libopus (16kHz VOIP voice codec shared with Web Wasm client) ----
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
add_subdirectory("${VR_ROOT}/../third_party/opus" "${CMAKE_CURRENT_BINARY_DIR}/opus")
target_compile_options(opus PRIVATE -O3 -Wno-everything)

add_library(oldpe_vr SHARED ${MCPE_SRCS} ${SHARED_PATCH_SRCS} ${ANDROID_PLATFORM_SRCS})
set_target_properties(oldpe_vr PROPERTIES CXX_STANDARD 14 CXX_STANDARD_REQUIRED ON LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/out")

target_include_directories(oldpe_vr PRIVATE
	"${VR_ROOT}/compat"
	"${VR_ROOT}/src"
	"${PATCH_ROOT}/include-override"
	"${PATCH_ROOT}/src"
	"${PATCH_ROOT}/gl4es/include"
	"${MCPE_ROOT}/minecraftpe/headers"
	"${MCPE_ROOT}/glm"
	"${MCPE_ROOT}/OpenAES/inc"
	"${MCPE_ROOT}/RakNet/Source"
	"${MCPE_ROOT}/jsoncpp/jsoncpp/include"
	"${MCPE_ROOT}/jsoncpp/jsoncpp/src/lib_json"
	"${VR_ROOT}/third_party/openal-soft-1.23.1/include"
	"${VR_ROOT}/third_party/openxr-include"
	"${ANDROID_NDK}/sources/android/native_app_glue"
)

target_compile_definitions(oldpe_vr PRIVATE
	DIFFERENTTWEAKS
	IMTOOLAZYTOFIX16ERRS
	PCTWEAKS
	USEOPENAL
	DYNAMICSOUNDS
	AL_LIBTYPE_STATIC
	OLDPE_ANDROID
	GL_GLEXT_PROTOTYPES
	OLDPE_VR
	OLDPE_VR_VERSION="${OLDPE_VR_VERSION}"
	OLDPE_VR_GITHUB_REPO="${OLDPE_VR_GITHUB_REPO}"
	OLDPE_DEFAULT_SERVER_HOST="${OLDPE_DEFAULT_SERVER_HOST}"
	OLDPE_DEFAULT_SERVER_PORT=${OLDPE_DEFAULT_SERVER_PORT}
	OLDPE_DEFAULT_SERVER_TLS=${OLDPE_DEFAULT_SERVER_TLS}
	XR_USE_PLATFORM_ANDROID
	XR_USE_GRAPHICS_API_OPENGL_ES
)

target_compile_options(oldpe_vr PRIVATE
	# The NDK toolchain defines ANDROID; MCPE uses it to select the GLES1/JNI code path, which we
	# replace with the gl4es + OldPE patch path shared with the web build.
	-UANDROID
	-O3
	-fno-strict-aliasing
	-fno-math-errno
	-fno-trapping-math
	$<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
	-include time.h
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
	-Wno-invalid-source-encoding
	-Wno-multichar
	-Wno-unknown-escape-sequence
	-Wno-everything
)

add_library(openxr_loader SHARED IMPORTED)
set_target_properties(openxr_loader PROPERTIES IMPORTED_LOCATION "${VR_ROOT}/third_party/openxr-lib/${ANDROID_ABI}/libopenxr_loader.so")

target_link_libraries(oldpe_vr PRIVATE
	GL
	jsoncpp_lib
	oaes_lib
	raknet_minimal
	OpenAL
	opus
	openxr_loader
	aaudio
	z
	EGL
	GLESv3
	OpenSLES
	android
	log
	dl
)

target_link_options(oldpe_vr PRIVATE
	"-Wl,--wrap=fopen"
	"-u" "ANativeActivity_onCreate"
	"-Wl,--build-id=sha1"
	"-Wl,-z,max-page-size=16384"
)
