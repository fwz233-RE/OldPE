#include "VrRuntime.hpp"

#include <android_native_app_glue.h>
#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#define XLOG(...) __android_log_print(ANDROID_LOG_INFO, "OldPE-XR", __VA_ARGS__)
#define XERR(...) __android_log_print(ANDROID_LOG_ERROR, "OldPE-XR", __VA_ARGS__)

#ifndef GL_FRAMEBUFFER_SRGB_EXT
#define GL_FRAMEBUFFER_SRGB_EXT 0x8DB9
#endif

namespace VrRt {
namespace {

// Load native libGLESv3.so entry points via dlsym so static gl4es AliasExport symbols
// (glBindFramebuffer, glGetString, etc.) NEVER intercept OpenXR swapchain FBO management.
struct RawGles3 {
	void* handle = nullptr;
	const GLubyte* (GL_APIENTRY *GetString)(GLenum) = nullptr;
	void (GL_APIENTRY *GetIntegerv)(GLenum, GLint*) = nullptr;
	GLenum (GL_APIENTRY *GetError)(void) = nullptr;
	void (GL_APIENTRY *Enable)(GLenum) = nullptr;
	void (GL_APIENTRY *Disable)(GLenum) = nullptr;
	void (GL_APIENTRY *Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
	void (GL_APIENTRY *GenFramebuffers)(GLsizei, GLuint*) = nullptr;
	void (GL_APIENTRY *DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
	void (GL_APIENTRY *BindFramebuffer)(GLenum, GLuint) = nullptr;
	void (GL_APIENTRY *FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
	void (GL_APIENTRY *FramebufferTexture2DMultisampleEXT)(GLenum, GLenum, GLenum, GLuint, GLint, GLsizei) = nullptr;
	void (GL_APIENTRY *FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint) = nullptr;
	GLenum (GL_APIENTRY *CheckFramebufferStatus)(GLenum) = nullptr;
	void (GL_APIENTRY *GenRenderbuffers)(GLsizei, GLuint*) = nullptr;
	void (GL_APIENTRY *DeleteRenderbuffers)(GLsizei, const GLuint*) = nullptr;
	void (GL_APIENTRY *BindRenderbuffer)(GLenum, GLuint) = nullptr;
	void (GL_APIENTRY *RenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei) = nullptr;
	void (GL_APIENTRY *RenderbufferStorageMultisample)(GLenum, GLsizei, GLenum, GLsizei, GLsizei) = nullptr;
	void (GL_APIENTRY *RenderbufferStorageMultisampleEXT)(GLenum, GLsizei, GLenum, GLsizei, GLsizei) = nullptr;
	void (GL_APIENTRY *BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) = nullptr;
	void (GL_APIENTRY *InvalidateFramebuffer)(GLenum, GLsizei, const GLenum*) = nullptr;
} rgl;

bool loadRawGles3() {
	if(!rgl.handle) rgl.handle = dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL);
	if(!rgl.handle) rgl.handle = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);
	if(!rgl.handle) {
		XERR("dlopen libGLESv3.so failed");
		return false;
	}
#define LOAD_RGL(fn) rgl.fn = (decltype(rgl.fn))dlsym(rgl.handle, "gl" #fn)
#define LOAD_RGL_EXT(fn) do { \
	rgl.fn = (decltype(rgl.fn))eglGetProcAddress("gl" #fn); \
	if(!rgl.fn) rgl.fn = (decltype(rgl.fn))dlsym(rgl.handle, "gl" #fn); \
} while(0)
	LOAD_RGL(GetString);
	LOAD_RGL(GetIntegerv);
	LOAD_RGL(GetError);
	LOAD_RGL(Enable);
	LOAD_RGL(Disable);
	LOAD_RGL(Viewport);
	LOAD_RGL(GenFramebuffers);
	LOAD_RGL(DeleteFramebuffers);
	LOAD_RGL(BindFramebuffer);
	LOAD_RGL(FramebufferTexture2D);
	LOAD_RGL_EXT(FramebufferTexture2DMultisampleEXT);
	LOAD_RGL(FramebufferRenderbuffer);
	LOAD_RGL(CheckFramebufferStatus);
	LOAD_RGL(GenRenderbuffers);
	LOAD_RGL(DeleteRenderbuffers);
	LOAD_RGL(BindRenderbuffer);
	LOAD_RGL(RenderbufferStorage);
	LOAD_RGL(RenderbufferStorageMultisample);
	LOAD_RGL_EXT(RenderbufferStorageMultisampleEXT);
	LOAD_RGL(BlitFramebuffer);
	LOAD_RGL(InvalidateFramebuffer);
#undef LOAD_RGL_EXT
#undef LOAD_RGL
	return rgl.GetString && rgl.GetIntegerv && rgl.Enable && rgl.Disable && rgl.Viewport &&
		   rgl.GenFramebuffers && rgl.DeleteFramebuffers && rgl.BindFramebuffer &&
		   rgl.FramebufferTexture2D && rgl.FramebufferRenderbuffer && rgl.CheckFramebufferStatus &&
		   rgl.GenRenderbuffers && rgl.DeleteRenderbuffers && rgl.BindRenderbuffer && rgl.RenderbufferStorage;
}

struct SwapchainFbo {
	XrSwapchain handle = XR_NULL_HANDLE;
	int width = 0, height = 0;
	int samples = 1;
	bool implicitMsaa = false;
	std::vector<XrSwapchainImageOpenGLESKHR> images;
	std::vector<GLuint> fbos;
	GLuint depth = 0;
	GLuint msaaFbo = 0;
	GLuint msaaColor = 0;
	uint32_t acquired = 0;
	bool isAcquired = false;
};

XrInstance g_instance = XR_NULL_HANDLE;
XrSystemId g_system = XR_NULL_SYSTEM_ID;
XrSession g_session = XR_NULL_HANDLE;
XrSpace g_appSpace = XR_NULL_HANDLE;
XrSpace g_viewSpace = XR_NULL_HANDLE;
XrSessionState g_state = XR_SESSION_STATE_UNKNOWN;
bool g_running = false;
bool g_exitRequested = false;
bool g_localSpaceFallback = false;
SwapchainFbo g_eye[2];
SwapchainFbo g_ui;
int64_t g_colorFormat = GL_RGBA8;
bool g_srgbControl = false;
XrViewConfigurationView g_viewCfg[2];
XrView g_views[2];
int64_t g_lastDisplayTime = 0;
std::string g_runtimeName = "unknown";

XrActionSet g_actionSet = XR_NULL_HANDLE;
XrAction g_aGrip = XR_NULL_HANDLE, g_aAim = XR_NULL_HANDLE, g_aTrigger = XR_NULL_HANDLE, g_aSqueeze = XR_NULL_HANDLE,
		 g_aStick = XR_NULL_HANDLE, g_aStickClick = XR_NULL_HANDLE, g_aPrimary = XR_NULL_HANDLE, g_aSecondary = XR_NULL_HANDLE,
		 g_aMenu = XR_NULL_HANDLE, g_aHaptic = XR_NULL_HANDLE;
XrPath g_handPath[2] = {XR_NULL_PATH, XR_NULL_PATH};
XrSpace g_gripSpace[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
XrSpace g_aimSpace[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};

PFN_xrGetOpenGLESGraphicsRequirementsKHR pfnGetGLESReqs = nullptr;
PFN_xrEnumerateDisplayRefreshRatesFB pfnEnumRefreshRatesFB = nullptr;
PFN_xrRequestDisplayRefreshRateFB pfnRequestRefreshRateFB = nullptr;
PFN_xrPerfSettingsSetPerformanceLevelEXT pfnPerfSetLevelEXT = nullptr;
PFN_xrEnumerateColorSpacesFB pfnEnumColorSpacesFB = nullptr;
PFN_xrSetColorSpaceFB pfnSetColorSpaceFB = nullptr;
int g_msaaSamples = 1;
bool g_msaaToTexExt = false;
bool g_highTierDevice = true;
float g_targetRefreshRate = 90.0f;
bool g_extLayerSettings = false;
bool g_extTouchPlus = false;
bool g_extTouchPro = false;
bool g_extPico4 = false;
bool g_extPicoUltra = false;
bool g_extHandInteraction = false;
bool g_extMsftHand = false;

bool detectHighTierDevice(const char* glRenderer, const char* systemName) {
	if(systemName) {
		if(strstr(systemName, "Quest 3") || strstr(systemName, "Ultra") || strstr(systemName, "PICO 4 Ultra")) {
			return true;
		}
	}
	if(glRenderer) {
		const char* adreno = strstr(glRenderer, "Adreno");
		if(adreno) {
			const char* p = adreno + 6;
			while(*p && (*p < '0' || *p > '9')) ++p;
			int gen = 0;
			while(*p >= '0' && *p <= '9') {
				gen = gen * 10 + (*p - '0');
				++p;
			}
			if(gen > 0) {
				// Adreno 7xx/8xx (XR2 Gen 2: Quest 3, Quest 3S, Pico 4 Ultra) -> High tier;
				// Adreno 6xx (XR2 Gen 1: Pico 4, Pico Neo 3, Quest 2, Quest Pro) -> Mid tier.
				return gen >= 700;
			}
		}
	}
	return true;
}

bool ok(XrResult r, const char* what) {
	if(XR_FAILED(r)) {
		XERR("%s failed: %d", what, (int)r);
		return false;
	}
	return true;
}

XrPath path(const char* s) {
	XrPath p = XR_NULL_PATH;
	xrStringToPath(g_instance, s, &p);
	return p;
}

bool hasExtension(const std::vector<XrExtensionProperties>& exts, const char* name) {
	for(auto& e : exts)
		if(strcmp(e.extensionName, name) == 0) return true;
	return false;
}

Pose toPose(const XrPosef& p) {
	Pose o;
	o.q = {p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w};
	o.p = {p.position.x, p.position.y, p.position.z};
	if(g_localSpaceFallback) o.p.y += 1.6f;
	return o;
}

XrPosef fromPose(const Pose& p, bool applyFloorFix) {
	XrPosef o;
	float len2 = p.q.x * p.q.x + p.q.y * p.q.y + p.q.z * p.q.z + p.q.w * p.q.w;
	if(len2 > 0.25f) {
		float inv = 1.0f / std::sqrt(len2);
		o.orientation = {p.q.x * inv, p.q.y * inv, p.q.z * inv, p.q.w * inv};
	} else {
		o.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
	}
	o.position = {p.p.x, p.p.y - ((applyFloorFix && g_localSpaceFallback) ? 1.6f : 0.0f), p.p.z};
	return o;
}

bool createSwapchain(SwapchainFbo& sc, int w, int h, bool withDepth, int samples = 1) {
	XrSwapchainCreateInfo ci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
	ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
	ci.format = g_colorFormat;
	ci.sampleCount = 1;
	ci.width = (uint32_t)w;
	ci.height = (uint32_t)h;
	ci.faceCount = 1;
	ci.arraySize = 1;
	ci.mipCount = 1;
	if(!ok(xrCreateSwapchain(g_session, &ci, &sc.handle), "xrCreateSwapchain")) return false;
	sc.width = w;
	sc.height = h;
	sc.samples = 1;
	sc.implicitMsaa = false;
	uint32_t n = 0;
	xrEnumerateSwapchainImages(sc.handle, 0, &n, nullptr);
	XrSwapchainImageOpenGLESKHR proto = {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR};
	sc.images.assign(n, proto);
	xrEnumerateSwapchainImages(sc.handle, n, &n, (XrSwapchainImageBaseHeader*)sc.images.data());

	// 1. Prefer Adreno on-tile GL_EXT_multisampled_render_to_texture (zero DRAM resolve bandwidth,
	//    eliminates offscreen BlitFramebuffer stall & sRGB resolve mismatch).
	if(samples > 1 && g_msaaToTexExt && rgl.FramebufferTexture2DMultisampleEXT && rgl.RenderbufferStorageMultisampleEXT) {
		if(rgl.GetError) while(rgl.GetError() != GL_NO_ERROR) {}
		if(withDepth) {
			rgl.GenRenderbuffers(1, &sc.depth);
			rgl.BindRenderbuffer(GL_RENDERBUFFER, sc.depth);
			rgl.RenderbufferStorageMultisampleEXT(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, w, h);
			rgl.BindRenderbuffer(GL_RENDERBUFFER, 0);
		}
		sc.fbos.resize(n, 0);
		rgl.GenFramebuffers((GLsizei)n, sc.fbos.data());
		bool allOk = true;
		for(uint32_t i = 0; i < n; ++i) {
			rgl.BindFramebuffer(GL_FRAMEBUFFER, sc.fbos[i]);
			rgl.FramebufferTexture2DMultisampleEXT(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sc.images[i].image, 0, samples);
			if(sc.depth) rgl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, sc.depth);
			GLenum st = rgl.CheckFramebufferStatus(GL_FRAMEBUFFER);
			if(st != GL_FRAMEBUFFER_COMPLETE) {
				XERR("msaa-to-tex %dx fbo %u incomplete 0x%x", samples, i, st);
				allOk = false;
				break;
			}
		}
		GLenum err = rgl.GetError ? rgl.GetError() : GL_NO_ERROR;
		rgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		if(allOk && err == GL_NO_ERROR) {
			sc.samples = samples;
			sc.implicitMsaa = true;
			return true;
		}
		rgl.DeleteFramebuffers((GLsizei)sc.fbos.size(), sc.fbos.data());
		sc.fbos.clear();
		if(sc.depth) { rgl.DeleteRenderbuffers(1, &sc.depth); sc.depth = 0; }
	}

	// 2. Always build standard 1x FBOs wrapping the OpenXR swapchain textures (resolve targets).
	sc.fbos.resize(n, 0);
	rgl.GenFramebuffers((GLsizei)n, sc.fbos.data());
	for(uint32_t i = 0; i < n; ++i) {
		rgl.BindFramebuffer(GL_FRAMEBUFFER, sc.fbos[i]);
		rgl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sc.images[i].image, 0);
		GLenum st = rgl.CheckFramebufferStatus(GL_FRAMEBUFFER);
		if(st != GL_FRAMEBUFFER_COMPLETE) {
			XERR("swapchain 1x fbo %u incomplete 0x%x", i, st);
			rgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
			return false;
		}
	}

	// 2. Try building an offscreen Core GLES 3.0 MSAA renderbuffer FBO (resolved via glBlitFramebuffer).
	if(samples > 1 && rgl.RenderbufferStorageMultisample && rgl.BlitFramebuffer) {
		if(rgl.GetError) while(rgl.GetError() != GL_NO_ERROR) {}
		rgl.GenRenderbuffers(1, &sc.msaaColor);
		rgl.BindRenderbuffer(GL_RENDERBUFFER, sc.msaaColor);
		rgl.RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, (GLenum)g_colorFormat, w, h);
		if(withDepth) {
			rgl.GenRenderbuffers(1, &sc.depth);
			rgl.BindRenderbuffer(GL_RENDERBUFFER, sc.depth);
			rgl.RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, w, h);
		}
		rgl.BindRenderbuffer(GL_RENDERBUFFER, 0);
		rgl.GenFramebuffers(1, &sc.msaaFbo);
		rgl.BindFramebuffer(GL_FRAMEBUFFER, sc.msaaFbo);
		rgl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, sc.msaaColor);
		if(sc.depth) rgl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, sc.depth);
		GLenum st = rgl.CheckFramebufferStatus(GL_FRAMEBUFFER);
		GLenum err = rgl.GetError ? rgl.GetError() : GL_NO_ERROR;
		if(st == GL_FRAMEBUFFER_COMPLETE && err == GL_NO_ERROR) {
			sc.samples = samples;
			rgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
			return true;
		}
		XERR("MSAA %dx FBO incomplete (st=0x%x err=0x%x), falling back to 1x", samples, st, err);
		rgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		if(sc.msaaFbo) { rgl.DeleteFramebuffers(1, &sc.msaaFbo); sc.msaaFbo = 0; }
		if(sc.msaaColor) { rgl.DeleteRenderbuffers(1, &sc.msaaColor); sc.msaaColor = 0; }
		if(sc.depth) { rgl.DeleteRenderbuffers(1, &sc.depth); sc.depth = 0; }
	}

	// 3. 1x direct depth renderbuffer path (UI swapchain or MSAA fallback).
	if(withDepth) {
		rgl.GenRenderbuffers(1, &sc.depth);
		rgl.BindRenderbuffer(GL_RENDERBUFFER, sc.depth);
		rgl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
		rgl.BindRenderbuffer(GL_RENDERBUFFER, 0);
		for(uint32_t i = 0; i < n; ++i) {
			rgl.BindFramebuffer(GL_FRAMEBUFFER, sc.fbos[i]);
			rgl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, sc.depth);
			GLenum st = rgl.CheckFramebufferStatus(GL_FRAMEBUFFER);
			if(st != GL_FRAMEBUFFER_COMPLETE) XERR("swapchain depth fbo %u incomplete 0x%x", i, st);
		}
	}
	rgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
	return true;
}

void destroySwapchain(SwapchainFbo& sc) {
	if(sc.msaaFbo && rgl.DeleteFramebuffers) rgl.DeleteFramebuffers(1, &sc.msaaFbo);
	sc.msaaFbo = 0;
	if(sc.msaaColor && rgl.DeleteRenderbuffers) rgl.DeleteRenderbuffers(1, &sc.msaaColor);
	sc.msaaColor = 0;
	if(!sc.fbos.empty() && rgl.DeleteFramebuffers) rgl.DeleteFramebuffers((GLsizei)sc.fbos.size(), sc.fbos.data());
	sc.fbos.clear();
	if(sc.depth && rgl.DeleteRenderbuffers) rgl.DeleteRenderbuffers(1, &sc.depth);
	sc.depth = 0;
	if(sc.handle) xrDestroySwapchain(sc.handle);
	sc.handle = XR_NULL_HANDLE;
}

typedef std::vector<std::pair<XrAction, const char*>> BindingList;

void suggest(const char* profile, const BindingList& b) {
	XrPath profPath = path(profile);
	if(profPath == XR_NULL_PATH) return;
	std::vector<XrActionSuggestedBinding> sb;
	for(auto& p : b) {
		XrPath bp = path(p.second);
		if(bp != XR_NULL_PATH) sb.push_back({p.first, bp});
	}
	if(sb.empty()) return;
	XrInteractionProfileSuggestedBinding s = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
	s.interactionProfile = profPath;
	s.countSuggestedBindings = (uint32_t)sb.size();
	s.suggestedBindings = sb.data();
	XrResult r = xrSuggestInteractionProfileBindings(g_instance, &s);
	if(XR_SUCCEEDED(r)) {
		XLOG("bindings accepted for %s (%u paths)", profile, (uint32_t)sb.size());
		return;
	}
	// If one optional button path (e.g. menu/click on Pico) was unsupported, keep every valid binding.
	std::vector<XrActionSuggestedBinding> valid;
	for(const auto& item : sb) {
		std::vector<XrActionSuggestedBinding> trial = valid;
		trial.push_back(item);
		s.countSuggestedBindings = (uint32_t)trial.size();
		s.suggestedBindings = trial.data();
		if(XR_SUCCEEDED(xrSuggestInteractionProfileBindings(g_instance, &s))) {
			valid.push_back(item);
		}
	}
	if(!valid.empty()) {
		s.countSuggestedBindings = (uint32_t)valid.size();
		s.suggestedBindings = valid.data();
		xrSuggestInteractionProfileBindings(g_instance, &s);
		XLOG("bindings partially accepted for %s (%u/%u paths)", profile, (uint32_t)valid.size(), (uint32_t)sb.size());
	} else {
		XERR("bindings for %s rejected: %d", profile, (int)r);
	}
}

void makeAction(XrAction* out, const char* name, const char* loc, XrActionType type) {
	XrActionCreateInfo ci = {XR_TYPE_ACTION_CREATE_INFO};
	ci.actionType = type;
	strcpy(ci.actionName, name);
	strcpy(ci.localizedActionName, loc);
	ci.countSubactionPaths = 2;
	ci.subactionPaths = g_handPath;
	ok(xrCreateAction(g_actionSet, &ci, out), name);
}

bool createActions() {
	XrActionSetCreateInfo asci = {XR_TYPE_ACTION_SET_CREATE_INFO};
	strcpy(asci.actionSetName, "gameplay");
	strcpy(asci.localizedActionSetName, "Gameplay");
	if(!ok(xrCreateActionSet(g_instance, &asci, &g_actionSet), "xrCreateActionSet")) return false;
	g_handPath[0] = path("/user/hand/left");
	g_handPath[1] = path("/user/hand/right");

	makeAction(&g_aGrip, "grip_pose", "Grip pose", XR_ACTION_TYPE_POSE_INPUT);
	makeAction(&g_aAim, "aim_pose", "Aim pose", XR_ACTION_TYPE_POSE_INPUT);
	makeAction(&g_aTrigger, "trigger", "Trigger", XR_ACTION_TYPE_FLOAT_INPUT);
	makeAction(&g_aSqueeze, "squeeze", "Grip button", XR_ACTION_TYPE_FLOAT_INPUT);
	makeAction(&g_aStick, "thumbstick", "Thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT);
	makeAction(&g_aStickClick, "thumbstick_click", "Thumbstick click", XR_ACTION_TYPE_BOOLEAN_INPUT);
	makeAction(&g_aPrimary, "primary", "A or X", XR_ACTION_TYPE_BOOLEAN_INPUT);
	makeAction(&g_aSecondary, "secondary", "B or Y", XR_ACTION_TYPE_BOOLEAN_INPUT);
	makeAction(&g_aMenu, "menu", "Menu", XR_ACTION_TYPE_BOOLEAN_INPUT);
	makeAction(&g_aHaptic, "haptic", "Vibration", XR_ACTION_TYPE_VIBRATION_OUTPUT);

	BindingList touch = {
		{g_aGrip, "/user/hand/left/input/grip/pose"}, {g_aGrip, "/user/hand/right/input/grip/pose"},
		{g_aAim, "/user/hand/left/input/aim/pose"}, {g_aAim, "/user/hand/right/input/aim/pose"},
		{g_aTrigger, "/user/hand/left/input/trigger/value"}, {g_aTrigger, "/user/hand/right/input/trigger/value"},
		{g_aSqueeze, "/user/hand/left/input/squeeze/value"}, {g_aSqueeze, "/user/hand/right/input/squeeze/value"},
		{g_aStick, "/user/hand/left/input/thumbstick"}, {g_aStick, "/user/hand/right/input/thumbstick"},
		{g_aStickClick, "/user/hand/left/input/thumbstick/click"}, {g_aStickClick, "/user/hand/right/input/thumbstick/click"},
		{g_aPrimary, "/user/hand/left/input/x/click"}, {g_aPrimary, "/user/hand/right/input/a/click"},
		{g_aSecondary, "/user/hand/left/input/y/click"}, {g_aSecondary, "/user/hand/right/input/b/click"},
		{g_aMenu, "/user/hand/left/input/menu/click"},
		{g_aHaptic, "/user/hand/left/output/haptic"}, {g_aHaptic, "/user/hand/right/output/haptic"},
	};
	suggest("/interaction_profiles/oculus/touch_controller", touch);
	if(g_extTouchPlus) suggest("/interaction_profiles/meta/touch_controller_plus", touch);
	if(g_extTouchPro) suggest("/interaction_profiles/facebook/touch_controller_pro", touch);
	if(g_extPico4) {
		BindingList pico = touch;
		pico.push_back({g_aMenu, "/user/hand/left/input/back/click"});
		suggest("/interaction_profiles/bytedance/pico4_controller", pico);
		suggest("/interaction_profiles/bytedance/pico_neo3_controller", pico);
	}
	if(g_extPicoUltra) {
		BindingList picoUltra = touch;
		suggest("/interaction_profiles/bytedance/pico4s_controller", picoUltra);
	}
	if(g_extHandInteraction) {
		BindingList handExt = {
			{g_aGrip, "/user/hand/left/input/grip/pose"}, {g_aGrip, "/user/hand/right/input/grip/pose"},
			{g_aAim, "/user/hand/left/input/aim/pose"}, {g_aAim, "/user/hand/right/input/aim/pose"},
			{g_aTrigger, "/user/hand/left/input/pinch_ext/value"}, {g_aTrigger, "/user/hand/right/input/pinch_ext/value"},
			{g_aSqueeze, "/user/hand/left/input/grasp_ext/value"}, {g_aSqueeze, "/user/hand/right/input/grasp_ext/value"},
		};
		suggest("/interaction_profiles/ext/hand_interaction_ext", handExt);
	}
	if(g_extMsftHand) {
		BindingList handMsft = {
			{g_aGrip, "/user/hand/left/input/grip/pose"}, {g_aGrip, "/user/hand/right/input/grip/pose"},
			{g_aAim, "/user/hand/left/input/aim/pose"}, {g_aAim, "/user/hand/right/input/aim/pose"},
			{g_aTrigger, "/user/hand/left/input/select/value"}, {g_aTrigger, "/user/hand/right/input/select/value"},
			{g_aSqueeze, "/user/hand/left/input/squeeze/value"}, {g_aSqueeze, "/user/hand/right/input/squeeze/value"},
		};
		suggest("/interaction_profiles/microsoft/hand_interaction", handMsft);
	}
	BindingList simple = {
		{g_aGrip, "/user/hand/left/input/grip/pose"}, {g_aGrip, "/user/hand/right/input/grip/pose"},
		{g_aAim, "/user/hand/left/input/aim/pose"}, {g_aAim, "/user/hand/right/input/aim/pose"},
		{g_aTrigger, "/user/hand/left/input/select/click"}, {g_aTrigger, "/user/hand/right/input/select/click"},
		{g_aMenu, "/user/hand/left/input/menu/click"},
		{g_aHaptic, "/user/hand/left/output/haptic"}, {g_aHaptic, "/user/hand/right/output/haptic"},
	};
	suggest("/interaction_profiles/khr/simple_controller", simple);

	for(int h = 0; h < 2; ++h) {
		XrActionSpaceCreateInfo sci = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
		sci.poseInActionSpace.orientation.w = 1.0f;
		sci.subactionPath = g_handPath[h];
		sci.action = g_aGrip;
		xrCreateActionSpace(g_session, &sci, &g_gripSpace[h]);
		sci.action = g_aAim;
		xrCreateActionSpace(g_session, &sci, &g_aimSpace[h]);
	}
	XrSessionActionSetsAttachInfo ai = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
	ai.countActionSets = 1;
	ai.actionSets = &g_actionSet;
	return ok(xrAttachSessionActionSets(g_session, &ai), "xrAttachSessionActionSets");
}

float getFloat(XrAction a, int h) {
	XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
	gi.action = a;
	gi.subactionPath = g_handPath[h];
	XrActionStateFloat st = {XR_TYPE_ACTION_STATE_FLOAT};
	if(XR_FAILED(xrGetActionStateFloat(g_session, &gi, &st)) || !st.isActive) return 0.0f;
	return st.currentState;
}

bool getBool(XrAction a, int h) {
	XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
	gi.action = a;
	gi.subactionPath = g_handPath[h];
	XrActionStateBoolean st = {XR_TYPE_ACTION_STATE_BOOLEAN};
	if(XR_FAILED(xrGetActionStateBoolean(g_session, &gi, &st)) || !st.isActive) return false;
	return st.currentState != 0;
}

void getStick(int h, float& x, float& y) {
	XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
	gi.action = g_aStick;
	gi.subactionPath = g_handPath[h];
	XrActionStateVector2f st = {XR_TYPE_ACTION_STATE_VECTOR2F};
	x = y = 0.0f;
	if(XR_FAILED(xrGetActionStateVector2f(g_session, &gi, &st)) || !st.isActive) return;
	x = st.currentState.x;
	y = st.currentState.y;
}

bool acquire(SwapchainFbo& sc, uint32_t* fbo, int* w, int* h) {
	if(!sc.handle) return false;
	XrSwapchainImageAcquireInfo ai = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
	if(XR_FAILED(xrAcquireSwapchainImage(sc.handle, &ai, &sc.acquired))) return false;
	XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
	wi.timeout = XR_INFINITE_DURATION;
	if(XR_FAILED(xrWaitSwapchainImage(sc.handle, &wi))) {
		XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
		xrReleaseSwapchainImage(sc.handle, &ri);
		return false;
	}
	sc.isAcquired = true;
	GLuint targetFbo = sc.msaaFbo ? sc.msaaFbo : sc.fbos[sc.acquired];
	rgl.BindFramebuffer(GL_FRAMEBUFFER, targetFbo);
	if(g_srgbControl) rgl.Disable(GL_FRAMEBUFFER_SRGB_EXT);
	rgl.Disable(GL_SCISSOR_TEST);
	rgl.Viewport(0, 0, sc.width, sc.height);
	*fbo = targetFbo;
	*w = sc.width;
	*h = sc.height;
	return true;
}

void release(SwapchainFbo& sc) {
	if(!sc.isAcquired) return;
	if(sc.msaaFbo && sc.acquired < sc.fbos.size() && rgl.BlitFramebuffer) {
		rgl.Disable(GL_SCISSOR_TEST);
		rgl.BindFramebuffer(GL_READ_FRAMEBUFFER, sc.msaaFbo);
		rgl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, sc.fbos[sc.acquired]);
		// GLES 3.0 multisample resolve converts sRGB read attachment -> linear when averaging;
		// GL_FRAMEBUFFER_SRGB_EXT MUST be enabled during BlitFramebuffer so the draw sRGB texture
		// re-encodes linear -> sRGB instead of storing darkened linear values.
		if(g_srgbControl && g_colorFormat == GL_SRGB8_ALPHA8) rgl.Enable(GL_FRAMEBUFFER_SRGB_EXT);
		rgl.BlitFramebuffer(0, 0, sc.width, sc.height, 0, 0, sc.width, sc.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		if(g_srgbControl) rgl.Disable(GL_FRAMEBUFFER_SRGB_EXT);
		if(rgl.InvalidateFramebuffer) {
			const GLenum discardAtt[3] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT};
			rgl.InvalidateFramebuffer(GL_READ_FRAMEBUFFER, sc.depth ? 3 : 1, discardAtt);
		}
		rgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
	} else if(sc.depth && sc.acquired < sc.fbos.size()) {
		if(rgl.InvalidateFramebuffer) {
			rgl.BindFramebuffer(GL_FRAMEBUFFER, sc.fbos[sc.acquired]);
			const GLenum discardAtt[2] = {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT};
			rgl.InvalidateFramebuffer(GL_FRAMEBUFFER, 2, discardAtt);
		}
		rgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
	}
	XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
	xrReleaseSwapchainImage(sc.handle, &ri);
	sc.isAcquired = false;
}

} // namespace

bool create(android_app* app, EGLDisplay display, EGLConfig config, EGLContext context) {
	g_state = XR_SESSION_STATE_UNKNOWN;
	g_running = false;
	g_exitRequested = false;
	g_localSpaceFallback = false;
	g_lastDisplayTime = 0;

	if(!loadRawGles3()) return false;

	PFN_xrInitializeLoaderKHR initLoader = nullptr;
	if(XR_FAILED(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction*)&initLoader)) || !initLoader) {
		XERR("no xrInitializeLoaderKHR");
		return false;
	}
	XrLoaderInitInfoAndroidKHR li = {XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
	li.applicationVM = app->activity->vm;
	li.applicationContext = app->activity->clazz;
	if(XR_FAILED(initLoader((XrLoaderInitInfoBaseHeaderKHR*)&li))) {
		XERR("xrInitializeLoaderKHR failed");
		return false;
	}

	uint32_t extCount = 0;
	if(XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &extCount, nullptr)) || extCount == 0) {
		XERR("no OpenXR runtime");
		return false;
	}
	XrExtensionProperties extProto = {XR_TYPE_EXTENSION_PROPERTIES};
	std::vector<XrExtensionProperties> exts(extCount, extProto);
	xrEnumerateInstanceExtensionProperties(nullptr, extCount, &extCount, exts.data());
	if(!hasExtension(exts, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME)) {
		XERR("runtime lacks GLES support");
		return false;
	}
	std::vector<const char*> enable = {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME};
	bool localFloorExt = hasExtension(exts, "XR_EXT_local_floor");
	if(localFloorExt) enable.push_back("XR_EXT_local_floor");
	bool refreshRateExt = hasExtension(exts, "XR_FB_display_refresh_rate");
	if(refreshRateExt) enable.push_back("XR_FB_display_refresh_rate");
	bool perfSettingsExt = hasExtension(exts, "XR_EXT_performance_settings");
	if(perfSettingsExt) enable.push_back("XR_EXT_performance_settings");
	bool colorSpaceExt = hasExtension(exts, XR_FB_COLOR_SPACE_EXTENSION_NAME);
	if(colorSpaceExt) enable.push_back(XR_FB_COLOR_SPACE_EXTENSION_NAME);
	g_extLayerSettings = hasExtension(exts, XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME);
	if(g_extLayerSettings) enable.push_back(XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME);
	g_extTouchPlus = hasExtension(exts, "XR_META_touch_controller_plus");
	if(g_extTouchPlus) enable.push_back("XR_META_touch_controller_plus");
	g_extTouchPro = hasExtension(exts, "XR_FB_touch_controller_pro");
	if(g_extTouchPro) enable.push_back("XR_FB_touch_controller_pro");
	g_extPico4 = hasExtension(exts, "XR_BD_controller_interaction");
	if(g_extPico4) enable.push_back("XR_BD_controller_interaction");
	g_extPicoUltra = hasExtension(exts, "XR_BD_ultra_controller_interaction");
	if(g_extPicoUltra) enable.push_back("XR_BD_ultra_controller_interaction");
	g_extHandInteraction = hasExtension(exts, XR_EXT_HAND_INTERACTION_EXTENSION_NAME);
	if(g_extHandInteraction) enable.push_back(XR_EXT_HAND_INTERACTION_EXTENSION_NAME);
	g_extMsftHand = hasExtension(exts, XR_MSFT_HAND_INTERACTION_EXTENSION_NAME);
	if(g_extMsftHand) enable.push_back(XR_MSFT_HAND_INTERACTION_EXTENSION_NAME);

	XrInstanceCreateInfoAndroidKHR aci = {XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
	aci.applicationVM = app->activity->vm;
	aci.applicationActivity = app->activity->clazz;
	XrInstanceCreateInfo ici = {XR_TYPE_INSTANCE_CREATE_INFO};
	ici.next = &aci;
	strcpy(ici.applicationInfo.applicationName, "OldPE VR");
	ici.applicationInfo.applicationVersion = 1;
	strcpy(ici.applicationInfo.engineName, "OldPE");
	ici.applicationInfo.engineVersion = 1;
	ici.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 34);
	ici.enabledExtensionCount = (uint32_t)enable.size();
	ici.enabledExtensionNames = enable.data();
	if(!ok(xrCreateInstance(&ici, &g_instance), "xrCreateInstance")) return false;

	XrInstanceProperties ip = {XR_TYPE_INSTANCE_PROPERTIES};
	if(XR_SUCCEEDED(xrGetInstanceProperties(g_instance, &ip))) g_runtimeName = ip.runtimeName;
	XLOG("OpenXR runtime: %s", g_runtimeName.c_str());

	XrSystemGetInfo sgi = {XR_TYPE_SYSTEM_GET_INFO};
	sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
	if(!ok(xrGetSystem(g_instance, &sgi, &g_system), "xrGetSystem")) {
		xrDestroyInstance(g_instance);
		g_instance = XR_NULL_HANDLE;
		return false;
	}

	xrGetInstanceProcAddr(g_instance, "xrGetOpenGLESGraphicsRequirementsKHR", (PFN_xrVoidFunction*)&pfnGetGLESReqs);
	if(refreshRateExt) {
		xrGetInstanceProcAddr(g_instance, "xrEnumerateDisplayRefreshRatesFB", (PFN_xrVoidFunction*)&pfnEnumRefreshRatesFB);
		xrGetInstanceProcAddr(g_instance, "xrRequestDisplayRefreshRateFB", (PFN_xrVoidFunction*)&pfnRequestRefreshRateFB);
	}
	if(perfSettingsExt) {
		xrGetInstanceProcAddr(g_instance, "xrPerfSettingsSetPerformanceLevelEXT", (PFN_xrVoidFunction*)&pfnPerfSetLevelEXT);
	}
	if(colorSpaceExt) {
		xrGetInstanceProcAddr(g_instance, "xrEnumerateColorSpacesFB", (PFN_xrVoidFunction*)&pfnEnumColorSpacesFB);
		xrGetInstanceProcAddr(g_instance, "xrSetColorSpaceFB", (PFN_xrVoidFunction*)&pfnSetColorSpaceFB);
	}
	if(pfnGetGLESReqs) {
		XrGraphicsRequirementsOpenGLESKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
		pfnGetGLESReqs(g_instance, g_system, &req);
	}

	uint32_t vcount = 0;
	xrEnumerateViewConfigurationViews(g_instance, g_system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &vcount, nullptr);
	if(vcount != 2) {
		XERR("unexpected view count %u", vcount);
		return false;
	}
	XrViewConfigurationView vcProto = {XR_TYPE_VIEW_CONFIGURATION_VIEW};
	g_viewCfg[0] = vcProto;
	g_viewCfg[1] = vcProto;
	xrEnumerateViewConfigurationViews(g_instance, g_system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &vcount, g_viewCfg);

	XrGraphicsBindingOpenGLESAndroidKHR gb = {XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
	gb.display = display;
	gb.config = config;
	gb.context = context;
	XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO};
	sci.next = &gb;
	sci.systemId = g_system;
	if(!ok(xrCreateSession(g_instance, &sci, &g_session), "xrCreateSession")) return false;

	// Declare Rec.709 / sRGB color space so Quest compositor displays MCPE 0.8.1's sRGB textures
	// without wide-gamut oversaturation or unmanaged color shift.
	if(pfnSetColorSpaceFB) {
		bool rec709Supported = true;
		if(pfnEnumColorSpacesFB) {
			uint32_t csc = 0;
			if(XR_SUCCEEDED(pfnEnumColorSpacesFB(g_session, 0, &csc, nullptr)) && csc > 0) {
				std::vector<XrColorSpaceFB> spaces(csc);
				if(XR_SUCCEEDED(pfnEnumColorSpacesFB(g_session, csc, &csc, spaces.data()))) {
					rec709Supported = false;
					for(auto s : spaces) {
						if(s == XR_COLOR_SPACE_REC709_FB) {
							rec709Supported = true;
							break;
						}
					}
				}
			}
		}
		if(rec709Supported && XR_SUCCEEDED(pfnSetColorSpaceFB(g_session, XR_COLOR_SPACE_REC709_FB))) {
			XLOG("OpenXR color space set to Rec.709 (sRGB)");
		}
	}

	// Floor-relative tracking space: LOCAL_FLOOR > STAGE > LOCAL (+1.6 m eye height guess).
	XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
	rs.poseInReferenceSpace.orientation.w = 1.0f;
	bool spaceOk = false;
	if(localFloorExt) {
		rs.referenceSpaceType = (XrReferenceSpaceType)1000426000; // XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT
		spaceOk = XR_SUCCEEDED(xrCreateReferenceSpace(g_session, &rs, &g_appSpace));
	}
	if(!spaceOk) {
		rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
		spaceOk = XR_SUCCEEDED(xrCreateReferenceSpace(g_session, &rs, &g_appSpace));
	}
	if(!spaceOk) {
		rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
		spaceOk = ok(xrCreateReferenceSpace(g_session, &rs, &g_appSpace), "LOCAL space");
		g_localSpaceFallback = true;
	}
	if(!spaceOk) return false;
	rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
	xrCreateReferenceSpace(g_session, &rs, &g_viewSpace);

	uint32_t fcount = 0;
	xrEnumerateSwapchainFormats(g_session, 0, &fcount, nullptr);
	std::vector<int64_t> formats(fcount);
	xrEnumerateSwapchainFormats(g_session, fcount, &fcount, formats.data());
	const char* glExt = (const char*)rgl.GetString(GL_EXTENSIONS);
	const char* glRenderer = (const char*)rgl.GetString(GL_RENDERER);
	XrSystemProperties sysProps = {XR_TYPE_SYSTEM_PROPERTIES};
	const char* sysName = nullptr;
	if(XR_SUCCEEDED(xrGetSystemProperties(g_instance, g_system, &sysProps))) {
		sysName = sysProps.systemName;
	}
	g_highTierDevice = detectHighTierDevice(glRenderer, sysName);
	XLOG("device system='%s' renderer='%s' tier=%s",
		 sysName ? sysName : "unknown", glRenderer ? glRenderer : "unknown", g_highTierDevice ? "high" : "mid");
	g_srgbControl = glExt && strstr(glExt, "GL_EXT_sRGB_write_control");
	g_msaaToTexExt = glExt && strstr(glExt, "GL_EXT_multisampled_render_to_texture") &&
					 rgl.FramebufferTexture2DMultisampleEXT && rgl.RenderbufferStorageMultisampleEXT;
	g_msaaSamples = 1;
	if(g_msaaToTexExt || (rgl.RenderbufferStorageMultisample && rgl.BlitFramebuffer)) {
		GLint maxSamples = 1;
		rgl.GetIntegerv(GL_MAX_SAMPLES, &maxSamples);
		int targetSamples = g_highTierDevice ? 4 : 2;
		g_msaaSamples = (maxSamples >= targetSamples) ? targetSamples : (maxSamples >= 2 ? 2 : 1);
	}
	g_colorFormat = 0;
	for(int64_t f : formats) {
		if(f == GL_SRGB8_ALPHA8 && g_srgbControl) {
			g_colorFormat = f;
			break;
		}
	}
	if(!g_colorFormat) {
		for(int64_t f : formats)
			if(f == GL_RGBA8) g_colorFormat = f;
	}
	if(!g_colorFormat && !formats.empty()) g_colorFormat = formats[0];
	XLOG("swapchain format 0x%llx srgbControl=%d msaaToTex=%d maxMSAA=%dx",
		 (long long)g_colorFormat, (int)g_srgbControl, (int)g_msaaToTexExt, g_msaaSamples);

	for(int e = 0; e < 2; ++e) {
		// Native 1.0x recommended eye resolution + on-tile 4x MSAA keeps Quest 3 razor-sharp
		// while hitting steady 90 FPS without halving to 60 FPS under ASW/VSync.
		int maxW = (int)g_viewCfg[e].maxImageRectWidth;
		int maxH = (int)g_viewCfg[e].maxImageRectHeight;
		int w = (int)g_viewCfg[e].recommendedImageRectWidth;
		int h = (int)g_viewCfg[e].recommendedImageRectHeight;
		if(maxW > 0 && w > maxW) w = maxW;
		if(maxH > 0 && h > maxH) h = maxH;
		w &= ~3;
		h &= ~3;
		if(!createSwapchain(g_eye[e], w, h, true, g_msaaSamples)) return false;
		XLOG("eye %d swapchain %dx%d (%dx MSAA, onTile=%d)", e, w, h, g_eye[e].samples, (int)g_eye[e].implicitMsaa);
	}
	if(!createSwapchain(g_ui, 1920, 1080, true, 1)) return false;
	if(!createActions()) return false;
	XrView viewProto = {XR_TYPE_VIEW};
	viewProto.pose.orientation.w = 1.0f;
	g_views[0] = viewProto;
	g_views[1] = viewProto;
	return true;
}

void destroy() {
	g_running = false;
	g_state = XR_SESSION_STATE_UNKNOWN;
	for(int h = 0; h < 2; ++h) {
		if(g_gripSpace[h]) { xrDestroySpace(g_gripSpace[h]); g_gripSpace[h] = XR_NULL_HANDLE; }
		if(g_aimSpace[h]) { xrDestroySpace(g_aimSpace[h]); g_aimSpace[h] = XR_NULL_HANDLE; }
	}
	if(g_viewSpace) { xrDestroySpace(g_viewSpace); g_viewSpace = XR_NULL_HANDLE; }
	if(g_appSpace) { xrDestroySpace(g_appSpace); g_appSpace = XR_NULL_HANDLE; }
	if(g_actionSet) { xrDestroyActionSet(g_actionSet); g_actionSet = XR_NULL_HANDLE; }
	if(g_session) {
		destroySwapchain(g_eye[0]);
		destroySwapchain(g_eye[1]);
		destroySwapchain(g_ui);
		xrDestroySession(g_session);
		g_session = XR_NULL_HANDLE;
	}
	if(g_instance) {
		xrDestroyInstance(g_instance);
		g_instance = XR_NULL_HANDLE;
	}
}

bool pollEvents() {
	if(!g_instance) return false;
	XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
	while(xrPollEvent(g_instance, &ev) == XR_SUCCESS) {
		switch(ev.type) {
			case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
				g_exitRequested = true;
				break;
			case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
				XrEventDataSessionStateChanged* sc = (XrEventDataSessionStateChanged*)&ev;
				g_state = sc->state;
				XLOG("session state %d", (int)g_state);
				if(g_state == XR_SESSION_STATE_READY) {
					XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
					bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
					if(ok(xrBeginSession(g_session, &bi), "xrBeginSession")) {
						g_running = true;
						if(pfnPerfSetLevelEXT) {
							if(XR_FAILED(pfnPerfSetLevelEXT(g_session, XR_PERF_SETTINGS_DOMAIN_CPU_EXT, XR_PERF_SETTINGS_LEVEL_BOOST_EXT))) {
								pfnPerfSetLevelEXT(g_session, XR_PERF_SETTINGS_DOMAIN_CPU_EXT, XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT);
							}
							if(XR_FAILED(pfnPerfSetLevelEXT(g_session, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, XR_PERF_SETTINGS_LEVEL_BOOST_EXT))) {
								pfnPerfSetLevelEXT(g_session, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT);
							}
						}
						if(pfnEnumRefreshRatesFB && pfnRequestRefreshRateFB) {
							uint32_t rc = 0;
							if(XR_SUCCEEDED(pfnEnumRefreshRatesFB(g_session, 0, &rc, nullptr)) && rc > 0) {
								std::vector<float> rates(rc, 0.0f);
								pfnEnumRefreshRatesFB(g_session, rc, &rc, rates.data());
								// Prefer 90 Hz (11.1 ms frame budget -> rock-solid 90 FPS without dropping to 120/2 = 60 FPS),
								// falling back to the highest rate <= 90 Hz or the lowest available rate above 90 Hz.
								float pick = 0.0f;
								for(float r : rates) {
									if(r >= 88.0f && r <= 92.0f) {
										pick = r;
										break;
									}
								}
								if(pick <= 0.0f) {
									for(float r : rates) {
										if(r <= 92.0f && r > pick) pick = r;
									}
								}
								if(pick <= 0.0f) {
									for(float r : rates) {
										if(pick <= 0.0f || r < pick) pick = r;
									}
								}
								if(pick > 0.0f) {
									if(XR_SUCCEEDED(pfnRequestRefreshRateFB(g_session, pick))) {
										g_targetRefreshRate = pick;
									}
									XLOG("requested refresh rate %.0f Hz", pick);
								}
							}
						}
					}
				} else if(g_state == XR_SESSION_STATE_STOPPING) {
					xrEndSession(g_session);
					g_running = false;
				} else if(g_state == XR_SESSION_STATE_EXITING || g_state == XR_SESSION_STATE_LOSS_PENDING) {
					g_exitRequested = true;
					g_running = false;
				}
				break;
			}
			default:
				break;
		}
		ev.type = XR_TYPE_EVENT_DATA_BUFFER;
		ev.next = nullptr;
	}
	return !g_exitRequested;
}

bool isSessionRunning() {
	return g_running;
}

bool isFocused() {
	return g_state == XR_SESSION_STATE_FOCUSED;
}

bool beginFrame(FrameState& fs) {
	fs = FrameState();
	XrFrameWaitInfo wi = {XR_TYPE_FRAME_WAIT_INFO};
	XrFrameState st = {XR_TYPE_FRAME_STATE};
	if(!ok(xrWaitFrame(g_session, &wi, &st), "xrWaitFrame")) return false;
	XrFrameBeginInfo bi = {XR_TYPE_FRAME_BEGIN_INFO};
	if(XR_FAILED(xrBeginFrame(g_session, &bi))) return false;
	fs.displayTime = st.predictedDisplayTime;
	fs.shouldRender = st.shouldRender != 0;
	float fallbackDt = (g_targetRefreshRate > 30.0f) ? (1.0f / g_targetRefreshRate) : (1.0f / 90.0f);
	fs.deltaSeconds = g_lastDisplayTime ? (float)((st.predictedDisplayTime - g_lastDisplayTime) * 1e-9) : fallbackDt;
	if(fs.deltaSeconds <= 0.0f || fs.deltaSeconds > 0.1f) fs.deltaSeconds = fallbackDt;
	g_lastDisplayTime = st.predictedDisplayTime;

	XrViewLocateInfo vli = {XR_TYPE_VIEW_LOCATE_INFO};
	vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
	vli.displayTime = st.predictedDisplayTime;
	vli.space = g_appSpace;
	XrViewState vs = {XR_TYPE_VIEW_STATE};
	uint32_t n = 0;
	XrView viewProto = {XR_TYPE_VIEW};
	g_views[0] = viewProto;
	g_views[1] = viewProto;
	if(XR_SUCCEEDED(xrLocateViews(g_session, &vli, &vs, 2, &n, g_views)) && (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT)) {
		for(int e = 0; e < 2; ++e) {
			fs.eye[e] = toPose(g_views[e].pose);
			fs.fov[e].left = g_views[e].fov.angleLeft;
			fs.fov[e].right = g_views[e].fov.angleRight;
			fs.fov[e].up = g_views[e].fov.angleUp;
			fs.fov[e].down = g_views[e].fov.angleDown;
		}
	} else {
		fs.shouldRender = false;
	}
	XrSpaceLocation hl = {XR_TYPE_SPACE_LOCATION};
	if(XR_SUCCEEDED(xrLocateSpace(g_viewSpace, g_appSpace, st.predictedDisplayTime, &hl)) && (hl.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
		fs.head = toPose(hl.pose);
		fs.headValid = true;
	}

	XrActiveActionSet aas;
	aas.actionSet = g_actionSet;
	aas.subactionPath = XR_NULL_PATH;
	XrActionsSyncInfo si = {XR_TYPE_ACTIONS_SYNC_INFO};
	si.countActiveActionSets = 1;
	si.activeActionSets = &aas;
	xrSyncActions(g_session, &si);
	for(int h = 0; h < 2; ++h) {
		HandInput& hi = fs.hand[h];
		XrSpaceLocation gl = {XR_TYPE_SPACE_LOCATION};
		XrSpaceLocation al = {XR_TYPE_SPACE_LOCATION};
		bool gOk = XR_SUCCEEDED(xrLocateSpace(g_gripSpace[h], g_appSpace, st.predictedDisplayTime, &gl)) &&
				   (gl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) && (gl.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
		bool aOk = XR_SUCCEEDED(xrLocateSpace(g_aimSpace[h], g_appSpace, st.predictedDisplayTime, &al)) &&
				   (al.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) && (al.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
		hi.active = gOk || aOk;
		if(gOk) hi.grip = toPose(gl.pose);
		if(aOk) hi.aim = toPose(al.pose);
		if(gOk && !aOk) hi.aim = hi.grip;
		if(aOk && !gOk) hi.grip = hi.aim;
		hi.trigger = getFloat(g_aTrigger, h);
		hi.squeeze = getFloat(g_aSqueeze, h);
		getStick(h, hi.stickX, hi.stickY);
		hi.stickClick = getBool(g_aStickClick, h);
		hi.primary = getBool(g_aPrimary, h);
		hi.secondary = getBool(g_aSecondary, h);
		hi.menu = (h == 0) && getBool(g_aMenu, h);
	}
	return true;
}

bool acquireEye(int eye, uint32_t* fbo, int* width, int* height) {
	return acquire(g_eye[eye], fbo, width, height);
}

void releaseEye(int eye) {
	release(g_eye[eye]);
}

bool acquireUi(uint32_t* fbo, int* width, int* height) {
	return acquire(g_ui, fbo, width, height);
}

void releaseUi() {
	release(g_ui);
}

void bindDefaultFramebuffer() {
	if(rgl.BindFramebuffer) rgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
}

void endFrame(const FrameState& fs, const UiPlacement& ui, bool uiRendered, bool uiUnderProjection) {
	XrCompositionLayerProjectionView pv[2];
	XrCompositionLayerProjection proj = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
	XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
	XrCompositionLayerSettingsFB quadSettings = {XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB};
	// Keep 2D UI quad super-sampled for sharp text, but omit sharpening/extra SS on the 3D eye
	// projection layer (avoids ringing halos on Minecraft voxel edges and saves compositor GPU time).
	quadSettings.layerFlags = XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SUPER_SAMPLING_BIT_FB;
	const XrCompositionLayerBaseHeader* layers[2];
	uint32_t layerCount = 0;
	if(fs.shouldRender) {
		bool hasQuad = (uiRendered && ui.mode != UiMode::Hidden);
		bool placeQuadUnder = (hasQuad && uiUnderProjection && ui.mode == UiMode::World);
		for(int e = 0; e < 2; ++e) {
			XrCompositionLayerProjectionView v = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
			v.pose = g_views[e].pose;
			v.fov = g_views[e].fov;
			v.subImage.swapchain = g_eye[e].handle;
			v.subImage.imageRect.offset.x = 0;
			v.subImage.imageRect.offset.y = 0;
			v.subImage.imageRect.extent.width = g_eye[e].width;
			v.subImage.imageRect.extent.height = g_eye[e].height;
			v.subImage.imageArrayIndex = 0;
			pv[e] = v;
		}
		proj.layerFlags = XR_COMPOSITION_LAYER_CORRECT_CHROMATIC_ABERRATION_BIT |
						  (placeQuadUnder ? XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT : 0);
		proj.space = g_appSpace;
		proj.viewCount = 2;
		proj.views = pv;
		if(hasQuad) {
			if(g_extLayerSettings) quad.next = &quadSettings;
			quad.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_CORRECT_CHROMATIC_ABERRATION_BIT;
			quad.space = (ui.mode == UiMode::Head) ? g_viewSpace : g_appSpace;
			quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
			quad.subImage.swapchain = g_ui.handle;
			quad.subImage.imageRect.offset.x = 0;
			quad.subImage.imageRect.offset.y = 0;
			quad.subImage.imageRect.extent.width = g_ui.width;
			quad.subImage.imageRect.extent.height = g_ui.height;
			quad.pose = fromPose(ui.pose, ui.mode == UiMode::World);
			quad.size.width = ui.width;
			quad.size.height = ui.height;
		}
		if(placeQuadUnder) {
			layers[layerCount++] = (const XrCompositionLayerBaseHeader*)&quad;
			layers[layerCount++] = (const XrCompositionLayerBaseHeader*)&proj;
		} else {
			layers[layerCount++] = (const XrCompositionLayerBaseHeader*)&proj;
			if(hasQuad) layers[layerCount++] = (const XrCompositionLayerBaseHeader*)&quad;
		}
	}
	XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
	ei.displayTime = fs.displayTime;
	ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
	ei.layerCount = layerCount;
	ei.layers = layers;
	XrResult er = xrEndFrame(g_session, &ei);
	if(XR_FAILED(er) && g_extLayerSettings && layerCount > 0) {
		XERR("xrEndFrame with layer settings failed (%d), retrying without layer settings", (int)er);
		g_extLayerSettings = false;
		proj.next = nullptr;
		quad.next = nullptr;
		er = xrEndFrame(g_session, &ei);
	}
	if(XR_FAILED(er)) XERR("xrEndFrame failed: %d", (int)er);
}

void vibrate(int hand, float amplitude, float seconds) {
	if(!g_session || hand < 0 || hand > 1) return;
	XrHapticVibration v = {XR_TYPE_HAPTIC_VIBRATION};
	v.amplitude = amplitude;
	v.duration = (XrDuration)(seconds * 1e9);
	v.frequency = XR_FREQUENCY_UNSPECIFIED;
	XrHapticActionInfo hi = {XR_TYPE_HAPTIC_ACTION_INFO};
	hi.action = g_aHaptic;
	hi.subactionPath = g_handPath[hand];
	xrApplyHapticFeedback(g_session, &hi, (XrHapticBaseHeader*)&v);
}

int uiWidth() {
	return g_ui.width;
}

int uiHeight() {
	return g_ui.height;
}

const char* runtimeName() {
	return g_runtimeName.c_str();
}

bool isHighTierDevice() {
	return g_highTierDevice;
}

} // namespace VrRt
