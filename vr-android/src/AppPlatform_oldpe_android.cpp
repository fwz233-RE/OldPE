// OldPE Android / Quest platform layer: NativeActivity + EGL (GLES3) + gl4es, touch input for
// phones, OpenXR VR mode for Quest, native login, and the same shared engine patches as the web build.
#include <AppPlatform.hpp>
#include <AppContext.hpp>
#include <NinecraftApp.hpp>
#include <Options.hpp>
#include <unigl.hpp>
#include <gl4esinit.h>
#include <stb_image.h>
#include <input/Mouse.hpp>
#include <input/Keyboard.hpp>
#include <input/Multitouch.hpp>
#include <input/TouchscreenInput.hpp>
#include <entity/LocalPlayer.hpp>
#include <entity/player/User.hpp>
#include <inventory/Inventory.hpp>
#include <level/Level.hpp>
#include <level/gen/ChunkSource.hpp>
#include <gui/Screen.hpp>
#include <gui/screens/ProgressScreen.hpp>
#include <network/PingedCompatibleServer.hpp>
#include <network/RakNetInstance.hpp>
#include <network/mco/LoginInformation.hpp>
#include <sound/SoundDesc.hpp>
#include <sound/SoundEngine.hpp>
#include <sounddata.hpp>
#include <pcm_data.h>
#include <util/CMutex.hpp>
#include "WebOverlayUI.hpp"

#include "LoginScreen.hpp"
#include "OldPEAccount.hpp"
#include "OldPENet.hpp"
#include "PlatformShared.hpp"
#include "VirtualKeyboard.hpp"
#include "VrGame.hpp"
#include "VrRuntime.hpp"
#include "VrUpdater.hpp"
#include "VrVoice.hpp"

#include <android_native_app_glue.h>
#include <android/asset_manager.h>
#include <android/log.h>
#include <jni.h>
#include <EGL/egl.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "OldPE", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "OldPE", __VA_ARGS__)

// ---------------------------------------------------------------------------------------------
// Asset paths: the shared engine code opens "/assets/..." and "/sounds/..." (web MEMFS layout).
// On Android those files are extracted from the APK to internal storage and fopen() is wrapped.
// ---------------------------------------------------------------------------------------------
static std::string g_dataDir;
static std::string g_gameRoot;

extern "C" FILE* __real_fopen(const char* path, const char* mode);
extern "C" FILE* __wrap_fopen(const char* path, const char* mode) {
	if(path && !g_gameRoot.empty() && (strncmp(path, "/assets/", 8) == 0 || strncmp(path, "/sounds/", 8) == 0)) {
		std::string p = g_gameRoot + path;
		return __real_fopen(p.c_str(), mode);
	}
	return __real_fopen(path, mode);
}

const std::string& oldpe_android_data_dir() {
	return g_dataDir;
}

static void mkdirs(const std::string& path) {
	std::string cur;
	for(size_t i = 0; i < path.size(); ++i) {
		cur += path[i];
		if(path[i] == '/' && cur.size() > 1) mkdir(cur.c_str(), 0755);
	}
	mkdir(path.c_str(), 0755);
}

static std::string readAssetText(AAssetManager* am, const char* name) {
	AAsset* a = AAssetManager_open(am, name, AASSET_MODE_BUFFER);
	if(!a) return "";
	std::string s((const char*)AAsset_getBuffer(a), (size_t)AAsset_getLength(a));
	AAsset_close(a);
	return s;
}

static void pumpLooperNonBlocking(android_app* app) {
	if(!app) return;
	int events = 0;
	android_poll_source* source = nullptr;
	while(ALooper_pollOnce(0, nullptr, &events, (void**)&source) >= 0) {
		if(source) source->process(app, source);
		if(app->destroyRequested) break;
	}
}

static void extractAssets(android_app* app, AAssetManager* am) {
	std::string manifest = readAssetText(am, "oldpe/manifest.txt");
	if(manifest.empty()) {
		LOGE("asset manifest missing");
		return;
	}
	size_t nl = manifest.find('\n');
	std::string version = manifest.substr(0, nl);
	std::string stampPath = g_gameRoot + "/.assets_version";
	FILE* f = __real_fopen(stampPath.c_str(), "rb");
	if(f) {
		char buf[128] = {0};
		fgets(buf, sizeof(buf), f);
		fclose(f);
		std::string cur(buf);
		while(!cur.empty() && (cur.back() == '\n' || cur.back() == '\r')) cur.pop_back();
		if(cur == version) {
			LOGI("assets up to date (%s)", version.c_str());
			return;
		}
	}
	LOGI("extracting assets %s", version.c_str());
	size_t pos = (nl == std::string::npos) ? manifest.size() : nl + 1;
	int count = 0;
	while(pos < manifest.size()) {
		size_t e = manifest.find('\n', pos);
		if(e == std::string::npos) e = manifest.size();
		std::string rel = manifest.substr(pos, e - pos);
		pos = e + 1;
		while(!rel.empty() && (rel.back() == '\r' || rel.back() == ' ')) rel.pop_back();
		if(rel.empty()) continue;
		std::string src = "oldpe/" + rel;
		AAsset* a = AAssetManager_open(am, src.c_str(), AASSET_MODE_STREAMING);
		if(!a) {
			LOGE("missing asset %s", src.c_str());
			continue;
		}
		std::string dst = g_gameRoot + "/" + rel;
		size_t slash = dst.rfind('/');
		if(slash != std::string::npos) mkdirs(dst.substr(0, slash));
		FILE* out = __real_fopen(dst.c_str(), "wb");
		if(out) {
			char buf[65536];
			int n;
			while((n = AAsset_read(a, buf, sizeof(buf))) > 0) fwrite(buf, 1, (size_t)n, out);
			fclose(out);
			if((++count % 20) == 0) pumpLooperNonBlocking(app);
		}
		AAsset_close(a);
		if(app && app->destroyRequested) return;
	}
	f = __real_fopen(stampPath.c_str(), "wb");
	if(f) {
		fprintf(f, "%s\n", version.c_str());
		fclose(f);
	}
	LOGI("extracted %d asset files", count);
}

// ---- Minimal RIFF WAV loader (same as the web build) ----
static void loadSoundWav(const char* name, char_t** bufptr, SoundDesc* desc) {
	std::string path = std::string("/sounds/") + name + ".wav";
	FILE* f = fopen(path.c_str(), "rb");
	if(!f) return;
	fseek(f, 0, SEEK_END);
	long fileSize = ftell(f);
	fseek(f, 0, SEEK_SET);
	if(fileSize < 44) {
		fclose(f);
		return;
	}
	uint8_t* raw = (uint8_t*)malloc(fileSize);
	if(!raw) {
		fclose(f);
		return;
	}
	fread(raw, 1, fileSize, f);
	fclose(f);
	if(memcmp(raw, "RIFF", 4) != 0 || memcmp(raw + 8, "WAVE", 4) != 0) {
		free(raw);
		return;
	}
	uint16_t channels = 1;
	uint32_t sampleRate = 22050;
	uint16_t bitsPerSample = 16;
	const uint8_t* pcmPtr = nullptr;
	uint32_t pcmLen = 0;
	long pos = 12;
	while(pos + 8 <= fileSize) {
		const uint8_t* ch = raw + pos;
		uint32_t chunkSize = (uint32_t)ch[4] | ((uint32_t)ch[5] << 8) | ((uint32_t)ch[6] << 16) | ((uint32_t)ch[7] << 24);
		if(pos + 8 + (long)chunkSize > fileSize) break;
		if(memcmp(ch, "fmt ", 4) == 0 && chunkSize >= 16) {
			channels = (uint16_t)ch[10] | ((uint16_t)ch[11] << 8);
			sampleRate = (uint32_t)ch[12] | ((uint32_t)ch[13] << 8) | ((uint32_t)ch[14] << 16) | ((uint32_t)ch[15] << 24);
			bitsPerSample = (uint16_t)ch[22] | ((uint16_t)ch[23] << 8);
		} else if(memcmp(ch, "data", 4) == 0) {
			pcmPtr = ch + 8;
			pcmLen = chunkSize;
			break;
		}
		pos += 8 + chunkSize + (chunkSize & 1);
	}
	if(!pcmPtr || pcmLen == 0) {
		free(raw);
		return;
	}
	int bps = (bitsPerSample <= 8) ? 1 : 2;
	*bufptr = (char_t*)malloc(pcmLen + sizeof(int32_t) * 4);
	((int32_t*)*bufptr)[0] = channels;
	((int32_t*)*bufptr)[1] = bps;
	((int32_t*)*bufptr)[2] = (int32_t)sampleRate;
	((int32_t*)*bufptr)[3] = (int32_t)(pcmLen / (bps * channels));
	memcpy(*bufptr + 16, pcmPtr, pcmLen);
	*desc = SoundDesc(*bufptr);
	free(raw);
}

void oldpe_load_custom_sound_wav(const char* name, char_t** bufptr, SoundDesc* desc) {
	loadSoundWav(name, bufptr, desc);
}

static void loadAllDynamicSounds() {
#define S(n) loadSoundWav(#n, &PCM_##n, &SA_##n)
	S(fuse); S(eat3); S(eat2); S(eat1); S(creeperdeath); S(creeper4); S(creeper3); S(creeper2); S(creeper1);
	S(spiderdeath); S(spider4); S(spider3); S(spider2); S(spider1); S(skeletonhurt4); S(skeletonhurt3);
	S(skeletonhurt2); S(skeletonhurt1); S(skeletondeath); S(skeleton3); S(skeleton2); S(skeleton1);
	S(fallsmall); S(fallbig2); S(fallbig1); S(bowhit4); S(bowhit3); S(bowhit2); S(bowhit1); S(bow);
	S(zpighurt2); S(zpighurt1); S(zpigdeath); S(zpigangry4); S(zpigangry3); S(zpigangry2); S(zpigangry1);
	S(zpig4); S(zpig3); S(zpig2); S(zpig1); S(zombiehurt2); S(zombiehurt1); S(zombiedeath); S(zombie3);
	S(zombie2); S(zombie1); S(cowhurt3); S(cowhurt2); S(cowhurt1); S(cow4); S(cow3); S(cow2); S(cow1);
	S(chickenhurt2); S(chickenhurt1); S(chicken3); S(chicken2); S(pigdeath); S(pig3); S(pig2); S(pig1);
	S(sheep3); S(sheep2); S(sheep1); S(ignite); S(fire); S(burp); S(break); S(glass3); S(glass2); S(glass1);
	S(chestopen); S(chestclosed); S(door_close); S(door_open); S(hurt); S(pop2); S(pop); S(splash);
	S(explode); S(click); S(wood4); S(wood3); S(wood2); S(wood1); S(stone4); S(stone3); S(stone2); S(stone1);
	S(sand4); S(sand3); S(sand2); S(sand1); S(gravel4); S(gravel3); S(gravel2); S(gravel1); S(grass4);
	S(grass3); S(grass2); S(grass1); S(cloth4); S(cloth3); S(cloth2); S(cloth1);
#undef S
}

// ---------------------------------------------------------------------------------------------
// AppPlatform
// ---------------------------------------------------------------------------------------------
struct AppPlatform_oldpe_android : AppPlatform {
	int32_t screenWidth = 1280;
	int32_t screenHeight = 720;
	bool touchMode = true;
	bool vrMode = false;

	virtual std::string getImagePath(const std::string& name, bool_t) override {
		return "/assets/images/" + name;
	}
	virtual AssetFile readAssetFile(const std::string& path) override {
		return AppPlatform::readAssetFile("/assets/" + path);
	}
	virtual void loadPNG(ImageData& data, const std::string& path, bool_t) override {
		int32_t channels = 0;
		uint8_t* pixels = stbi_load(path.c_str(), &data.width, &data.height, &channels, STBI_rgb_alpha);
		if(!pixels) {
			LOGE("failed to load image: %s", path.c_str());
			data.pixels = nullptr;
			data.width = 0;
			data.height = 0;
			return;
		}
		data.field_C = 0;
		data.pixels = pixels;
	}
	virtual int32_t getScreenWidth(void) override {
		return screenWidth;
	}
	virtual int32_t getScreenHeight(void) override {
		return screenHeight;
	}
	virtual bool supportsTouchscreen() override {
		return touchMode;
	}
	virtual float getPixelsPerMillimeter(void) override {
		if(vrMode) return 16.0f; // Gui::GuiScale = 6 at 1920x1080 -> crisp 320x180 logical layout
		return (screenWidth < 1400) ? 6.5f : 9.0f;
	}
	virtual LoginInformation getLoginInformation(void) override {
		return LoginInformation();
	}
	virtual bool_t supportsVibration(void) override {
		return 0;
	}
	virtual void showKeyboard(const std::string&, int32_t maxLen, bool_t numbersOnly) override {
		this->keyboardShown = 1;
		VirtualKeyboard::show(maxLen, numbersOnly != 0);
	}
	virtual void hideKeyboard(void) override {
		this->keyboardShown = 0;
		VirtualKeyboard::hide();
	}
	virtual void updateTextBoxText(const std::string&) override {
	}
	virtual void finish(void) override {
	}
};

static AppPlatform_oldpe_android g_platform;
static NinecraftApp* g_mc = nullptr;
static android_app* g_app = nullptr;
static bool g_wantSwitchAccount = false;
static bool g_loginPromptDone = false;
static float g_pendingWheelY = 0.0f;
static bool g_wasInWorld = false;
static Screen* g_prevScreen = nullptr;
static uint32_t g_prevKeyboardEpoch = 0;

NinecraftApp* oldpe_android_mc() {
	return g_mc;
}

// ---- hooks referenced by the shared web patches ----
bool oldpe_is_pointer_locked() {
	return true;
}
bool oldpe_get_virtual_cursor(float*, float*) {
	return false;
}
void oldpe_notify_chat_closed() {
}
void oldpe_android_set_keyboard_close_sends_back(bool closeSendsBack) {
	VirtualKeyboard::setCloseSendsBack(closeSendsBack);
}
float oldpe_get_keyboard_inset_ratio() {
	return VirtualKeyboard::isVisible() ? VirtualKeyboard::heightRatio() : 0.0f;
}
float oldpe_peek_wheel_y() {
	return g_pendingWheelY;
}
float oldpe_consume_wheel_y() {
	float v = g_pendingWheelY;
	g_pendingWheelY = 0.0f;
	return v;
}
void oldpe_android_add_wheel(float dy) {
	g_pendingWheelY += dy;
}

extern "C" int oldpe_android_em_asm_hook(const char* code) {
	if(!code) return 0;
	if(strstr(code, "requestSwitchAccount")) {
		g_wantSwitchAccount = true;
		return 0;
	}
	if(strstr(code, "getShowFps")) return 0;
	if(strstr(code, "getShowNet")) return 0;
	return 0;
}

extern "C" void oldpe_join_default_server() {
	if(!g_mc) return;
	WebOverlayUI::closeMenu();
	if(OldPEAccount::token().empty()) {
		g_mc->setScreen(oldpe_create_login_screen(true));
		return;
	}
	std::string uname = OldPEAccount::username();
	if(!uname.empty()) {
		g_mc->options.username = uname;
		if(g_mc->user) g_mc->user->username = uname;
	}
	g_mc->locateMultiplayer();
	PingedCompatibleServer srv;
	srv.field_4.FromStringExplicitPort("127.0.0.1", 19132, 0);
	srv.field_0 = RakNet::RakString("OldPE Survival Server");
	g_mc->joinMultiplayer(srv, 0);
	g_mc->setScreen(new ProgressScreen());
}

extern void oldpe_tesselator_begin_frame();
extern void oldpe_init_portal_support(NinecraftApp* mc);
extern void oldpe_init_jukebox_support(NinecraftApp* mc);
extern void oldpe_init_weather_support();
extern void oldpe_sound_set_suspended(bool suspended);

// ---------------------------------------------------------------------------------------------
// Native Android / VR 3D Jukebox streaming via android.media.MediaPlayer (streams /music/<slug>.mp3)
// ---------------------------------------------------------------------------------------------
namespace {
struct JniEnvScope {
	JavaVM* vm = nullptr;
	JNIEnv* env = nullptr;
	bool attached = false;
	explicit JniEnvScope(JavaVM* v) : vm(v) {
		if(!vm) return;
		if(vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
			if(vm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
		}
	}
	~JniEnvScope() {
		if(vm && attached) vm->DetachCurrentThread();
	}
};

struct ActiveAndroidJukebox {
	int32_t x = 0, y = 0, z = 0;
	uint32_t gen = 0;
	jobject mp = nullptr;
	int64_t startedAtMs = 0;
	int32_t durationMs = 0;
	float lastVolL = -1.0f;
	float lastVolR = -1.0f;
};

int64_t steadyNowMs() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::mutex g_jbMutex;
std::vector<ActiveAndroidJukebox> g_jukeboxes;
uint32_t g_jbNextGen = 1;
float g_jbPx = 0.0f, g_jbPy = 0.0f, g_jbPz = 0.0f, g_jbYaw = 0.0f, g_jbMaster = 1.0f;
bool g_jbPaused = false;

bool jniClearEx(JNIEnv* env) {
	if(env->ExceptionCheck()) {
		env->ExceptionClear();
		return true;
	}
	return false;
}

void calcJukeboxStereo(int32_t bx, int32_t by, int32_t bz, float px, float py, float pz, float yawDeg, float masterVol, float& volL, float& volR) {
	float dx = ((float)bx + 0.5f) - px;
	float dy = ((float)by + 0.5f) - py;
	float dz = ((float)bz + 0.5f) - pz;
	float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
	if(dist >= 64.0f || masterVol <= 0.001f) {
		volL = volR = 0.0f;
		return;
	}
	float att = std::pow(1.0f - dist / 64.0f, 1.35f) * masterVol;
	if(att > 1.0f) att = 1.0f;
	float r = yawDeg * (3.14159265f / 180.0f);
	float pan = 0.0f;
	float hd = std::sqrt(dx * dx + dz * dz);
	if(hd > 0.25f) {
		pan = (-std::cos(r) * (dx / hd) - std::sin(r) * (dz / hd)) * 0.65f;
	}
	volL = att * (pan > 0.0f ? (1.0f - pan) : 1.0f);
	volR = att * (pan < 0.0f ? (1.0f + pan) : 1.0f);
}

void releaseMediaPlayerAsync(JavaVM* vm, jobject mpGlobal) {
	if(!vm || !mpGlobal) return;
	std::thread([vm, mpGlobal]() {
		JniEnvScope js(vm);
		JNIEnv* env = js.env;
		if(!env) return;
		jclass cls = env->FindClass("android/media/MediaPlayer");
		if(cls && !jniClearEx(env)) {
			jmethodID mStop = env->GetMethodID(cls, "stop", "()V");
			jmethodID mRel = env->GetMethodID(cls, "release", "()V");
			jniClearEx(env);
			if(mStop) { env->CallVoidMethod(mpGlobal, mStop); jniClearEx(env); }
			if(mRel) { env->CallVoidMethod(mpGlobal, mRel); jniClearEx(env); }
			env->DeleteLocalRef(cls);
		}
		env->DeleteGlobalRef(mpGlobal);
	}).detach();
}

void jukeboxSetPaused(bool paused) {
	JavaVM* vm = (g_app && g_app->activity) ? g_app->activity->vm : nullptr;
	if(!vm) return;
	std::vector<jobject> expiredToRelease;
	{
		std::lock_guard<std::mutex> lk(g_jbMutex);
		g_jbPaused = paused;
		if(g_jukeboxes.empty()) return;
		JniEnvScope js(vm);
		JNIEnv* env = js.env;
		if(!env) return;
		jclass cls = env->FindClass("android/media/MediaPlayer");
		bool clsEx = jniClearEx(env);
		if(!cls || clsEx) return;
		jmethodID mPause = env->GetMethodID(cls, "pause", "()V");
		jmethodID mStart = env->GetMethodID(cls, "start", "()V");
		jmethodID mSeek = env->GetMethodID(cls, "seekTo", "(I)V");
		jniClearEx(env);
		int64_t nowMs = steadyNowMs();
		for(auto it = g_jukeboxes.begin(); it != g_jukeboxes.end(); ) {
			if(!it->mp) {
				++it;
				continue;
			}
			if(paused) {
				if(mPause) { env->CallVoidMethod(it->mp, mPause); jniClearEx(env); }
				++it;
			} else {
				int64_t elapsedMs = nowMs - it->startedAtMs;
				if(it->durationMs > 1000 && elapsedMs >= (int64_t)(it->durationMs - 400)) {
					expiredToRelease.push_back(it->mp);
					it = g_jukeboxes.erase(it);
					continue;
				}
				if(mSeek && elapsedMs > 0) {
					env->CallVoidMethod(it->mp, mSeek, (jint)elapsedMs);
					jniClearEx(env);
				}
				if(mStart) { env->CallVoidMethod(it->mp, mStart); jniClearEx(env); }
				++it;
			}
		}
		env->DeleteLocalRef(cls);
	}
	for(jobject mp : expiredToRelease) releaseMediaPlayerAsync(vm, mp);
}
} // namespace

void oldpe_android_jukebox_stop(int32_t x, int32_t y, int32_t z) {
	JavaVM* vm = (g_app && g_app->activity) ? g_app->activity->vm : nullptr;
	jobject toRelease = nullptr;
	{
		std::lock_guard<std::mutex> lk(g_jbMutex);
		for(auto it = g_jukeboxes.begin(); it != g_jukeboxes.end(); ++it) {
			if(it->x == x && it->y == y && it->z == z) {
				toRelease = it->mp;
				g_jukeboxes.erase(it);
				break;
			}
		}
	}
	releaseMediaPlayerAsync(vm, toRelease);
}

void oldpe_android_jukebox_stop_all() {
	JavaVM* vm = (g_app && g_app->activity) ? g_app->activity->vm : nullptr;
	std::vector<jobject> toRelease;
	{
		std::lock_guard<std::mutex> lk(g_jbMutex);
		for(auto& jb : g_jukeboxes) {
			if(jb.mp) toRelease.push_back(jb.mp);
		}
		g_jukeboxes.clear();
	}
	for(jobject mp : toRelease) releaseMediaPlayerAsync(vm, mp);
}

void oldpe_android_jukebox_play(int32_t x, int32_t y, int32_t z, const char* slug, int32_t offsetSec) {
	if(!slug || !slug[0] || !g_app || !g_app->activity || !g_app->activity->vm) return;
	JavaVM* vm = g_app->activity->vm;
	oldpe_android_jukebox_stop(x, y, z);

	int64_t startedMs = steadyNowMs() - (int64_t)(offsetSec > 0 ? offsetSec : 0) * 1000LL;
	uint32_t gen;
	{
		std::lock_guard<std::mutex> lk(g_jbMutex);
		gen = ++g_jbNextGen;
		g_jukeboxes.push_back({x, y, z, gen, nullptr, startedMs, 0, -1.0f, -1.0f});
	}
	OldPENet::ServerAddress srv = OldPENet::server();
	std::string url;
	if(srv.tls) {
		if(srv.port == 443 || srv.port <= 0) {
			url = "https://" + srv.host + "/music/" + std::string(slug) + ".mp3";
		} else {
			url = "https://" + srv.host + ":" + std::to_string(srv.port) + "/music/" + std::string(slug) + ".mp3";
		}
	} else if(srv.port == 80 || srv.port <= 0) {
		url = "http://" + srv.host + "/music/" + std::string(slug) + ".mp3";
	} else {
		url = "http://" + srv.host + ":" + std::to_string(srv.port) + "/music/" + std::string(slug) + ".mp3";
	}

	std::thread([vm, x, y, z, gen, url, startedMs]() {
		JniEnvScope js(vm);
		JNIEnv* env = js.env;
		if(!env) return;
		jclass cls = env->FindClass("android/media/MediaPlayer");
		bool clsEx = jniClearEx(env);
		if(!cls || clsEx) return;
		jmethodID mInit = env->GetMethodID(cls, "<init>", "()V");
		jmethodID mSetDs = env->GetMethodID(cls, "setDataSource", "(Ljava/lang/String;)V");
		jmethodID mPrep = env->GetMethodID(cls, "prepare", "()V");
		jmethodID mSeek = env->GetMethodID(cls, "seekTo", "(I)V");
		jmethodID mDur = env->GetMethodID(cls, "getDuration", "()I");
		jmethodID mVol = env->GetMethodID(cls, "setVolume", "(FF)V");
		jmethodID mStart = env->GetMethodID(cls, "start", "()V");
		jmethodID mRel = env->GetMethodID(cls, "release", "()V");
		if(jniClearEx(env) || !mInit || !mSetDs || !mPrep || !mStart || !mRel) {
			env->DeleteLocalRef(cls);
			return;
		}
		jobject mpLocal = nullptr;
		bool prepared = false;
		for(int attempt = 0; attempt < 2 && !prepared; ++attempt) {
			if(attempt > 0) {
				std::this_thread::sleep_for(std::chrono::milliseconds(500));
			}
			mpLocal = env->NewObject(cls, mInit);
			bool initEx = jniClearEx(env);
			if(!mpLocal || initEx) {
				if(mpLocal) env->DeleteLocalRef(mpLocal);
				mpLocal = nullptr;
				continue;
			}
			// Explicitly mark stream as MUSIC so Android/Quest audio focus & volume slider work reliably
			jmethodID mStream = env->GetMethodID(cls, "setAudioStreamType", "(I)V");
			bool streamEx = jniClearEx(env);
			if(mStream && !streamEx) {
				env->CallVoidMethod(mpLocal, mStream, (jint)3); // AudioManager.STREAM_MUSIC
				jniClearEx(env);
			}
			jstring jurl = env->NewStringUTF(url.c_str());
			env->CallVoidMethod(mpLocal, mSetDs, jurl);
			env->DeleteLocalRef(jurl);
			if(jniClearEx(env)) {
				__android_log_print(ANDROID_LOG_WARN, "OldPE", "Jukebox setDataSource failed (attempt %d): %s", attempt + 1, url.c_str());
				env->CallVoidMethod(mpLocal, mRel);
				jniClearEx(env);
				env->DeleteLocalRef(mpLocal);
				mpLocal = nullptr;
				continue;
			}
			env->CallVoidMethod(mpLocal, mPrep);
			if(jniClearEx(env)) {
				__android_log_print(ANDROID_LOG_WARN, "OldPE", "Jukebox prepare failed (attempt %d): %s", attempt + 1, url.c_str());
				env->CallVoidMethod(mpLocal, mRel);
				jniClearEx(env);
				env->DeleteLocalRef(mpLocal);
				mpLocal = nullptr;
				continue;
			}
			prepared = true;
		}
		if(!prepared || !mpLocal) {
			std::lock_guard<std::mutex> lk(g_jbMutex);
			for(auto it = g_jukeboxes.begin(); it != g_jukeboxes.end(); ++it) {
				if(it->x == x && it->y == y && it->z == z && it->gen == gen) {
					g_jukeboxes.erase(it);
					break;
				}
			}
			env->DeleteLocalRef(cls);
			return;
		}
		int32_t durMs = mDur ? (int32_t)env->CallIntMethod(mpLocal, mDur) : 0;
		jniClearEx(env);
		int64_t liveElapsedMs = steadyNowMs() - startedMs;
		if(durMs > 1000 && liveElapsedMs >= (int64_t)(durMs - 400)) {
			env->CallVoidMethod(mpLocal, mRel);
			jniClearEx(env);
			env->DeleteLocalRef(mpLocal);
			env->DeleteLocalRef(cls);
			std::lock_guard<std::mutex> lk(g_jbMutex);
			for(auto it = g_jukeboxes.begin(); it != g_jukeboxes.end(); ++it) {
				if(it->x == x && it->y == y && it->z == z && it->gen == gen) {
					g_jukeboxes.erase(it);
					break;
				}
			}
			return;
		}
		if(liveElapsedMs > 250 && mSeek) {
			env->CallVoidMethod(mpLocal, mSeek, (jint)liveElapsedMs);
			jniClearEx(env);
		}

		jobject mpGlobal = env->NewGlobalRef(mpLocal);
		env->DeleteLocalRef(mpLocal);
		bool keep = false;
		{
			std::lock_guard<std::mutex> lk(g_jbMutex);
			for(auto& jb : g_jukeboxes) {
				if(jb.x == x && jb.y == y && jb.z == z && jb.gen == gen) {
					jb.mp = mpGlobal;
					jb.durationMs = durMs;
					float vl = 0.5f, vr = 0.5f;
					calcJukeboxStereo(x, y, z, g_jbPx, g_jbPy, g_jbPz, g_jbYaw, g_jbMaster, vl, vr);
					jb.lastVolL = vl;
					jb.lastVolR = vr;
					if(mVol) { env->CallVoidMethod(mpGlobal, mVol, vl, vr); jniClearEx(env); }
					if(!g_jbPaused) { env->CallVoidMethod(mpGlobal, mStart); jniClearEx(env); }
					keep = true;
					break;
				}
			}
		}
		if(!keep) {
			env->CallVoidMethod(mpGlobal, mRel);
			jniClearEx(env);
			env->DeleteGlobalRef(mpGlobal);
		}
		env->DeleteLocalRef(cls);
	}).detach();
}

void oldpe_android_jukebox_update_listener(float px, float py, float pz, float yawDeg, float masterVol) {
	JavaVM* vm = (g_app && g_app->activity) ? g_app->activity->vm : nullptr;
	std::lock_guard<std::mutex> lk(g_jbMutex);
	g_jbPx = px; g_jbPy = py; g_jbPz = pz; g_jbYaw = yawDeg; g_jbMaster = masterVol;
	if(!vm || g_jukeboxes.empty()) return;

	// Pre-check whether any active MediaPlayer's stereo volume changed enough to warrant JNI thread attach
	bool anyChanged = false;
	for(const auto& jb : g_jukeboxes) {
		if(!jb.mp) continue;
		float vl = 0.0f, vr = 0.0f;
		calcJukeboxStereo(jb.x, jb.y, jb.z, px, py, pz, yawDeg, masterVol, vl, vr);
		if(std::fabs(vl - jb.lastVolL) >= 0.005f || std::fabs(vr - jb.lastVolR) >= 0.005f) {
			anyChanged = true;
			break;
		}
	}
	if(!anyChanged) return;

	JniEnvScope js(vm);
	JNIEnv* env = js.env;
	if(!env) return;
	jclass cls = env->FindClass("android/media/MediaPlayer");
	if(!cls || jniClearEx(env)) return;
	jmethodID mVol = env->GetMethodID(cls, "setVolume", "(FF)V");
	bool volEx = jniClearEx(env);
	if(!mVol || volEx) {
		env->DeleteLocalRef(cls);
		return;
	}
	for(auto& jb : g_jukeboxes) {
		if(!jb.mp) continue;
		float vl = 0.0f, vr = 0.0f;
		calcJukeboxStereo(jb.x, jb.y, jb.z, px, py, pz, yawDeg, masterVol, vl, vr);
		if(std::fabs(vl - jb.lastVolL) < 0.005f && std::fabs(vr - jb.lastVolR) < 0.005f) continue;
		jb.lastVolL = vl;
		jb.lastVolR = vr;
		env->CallVoidMethod(jb.mp, mVol, vl, vr);
		jniClearEx(env);
	}
	env->DeleteLocalRef(cls);
}

static void flushWorld() {
	if(!g_mc) return;
	if(g_mc->level && g_mc->levelGenerated && !g_mc->level->isClient) {
		ChunkSource* cs = g_mc->level->getChunkSource();
		if(cs) cs->saveAll(1);
		g_mc->level->savePlayers();
		g_mc->level->saveGame();
	}
}

static void disconnectMultiplayerIfOnline(bool goToTitle) {
	if(g_mc && g_mc->level) {
		if(g_mc->isOnline() || g_mc->level->isClient) {
			LOGI("Leaving multiplayer session (VR stop/exit)");
			g_mc->leaveGame(0, goToTitle ? 1 : 0);
		} else {
			flushWorld();
		}
	}
	OldPENet::wsClose();
	VrVoice::disconnect();
}

void oldpe_android_frame_begin() {
	if(!g_mc) return;
	oldpe_tesselator_begin_frame();

	if(OldPEAccount::pollJustLoggedIn()) {
		std::string u = OldPEAccount::username();
		if(!u.empty()) {
			g_mc->options.username = u;
			if(g_mc->user) g_mc->user->username = u;
			g_mc->options.save();
		}
	}

	if(g_wantSwitchAccount) {
		g_wantSwitchAccount = false;
		VirtualKeyboard::hide();
		if(g_mc->level) g_mc->leaveGame(0, 0);
		OldPEAccount::logout();
		g_mc->setScreen(oldpe_create_login_screen(false));
	}

	// First time we reach the title screen without a valid account, ask the player to log in.
	if(!g_loginPromptDone && !g_mc->level && g_mc->currentScreen) {
		OldPEAccount::State st = OldPEAccount::state();
		if(st == OldPEAccount::State::LoggedOut) {
			g_loginPromptDone = true;
			g_mc->setScreen(oldpe_create_login_screen(false));
		} else if(st == OldPEAccount::State::LoggedIn) {
			g_loginPromptDone = true;
		}
	}

	// Auto-prompt once on the title screen when a newer GitHub Release APK is detected.
	if(g_loginPromptDone && !g_mc->level && g_mc->currentScreen && !VirtualKeyboard::isVisible()
		&& WebOverlayUI::isUpdateAvailable() && !WebOverlayUI::hasShownUpdatePrompt()) {
		WebOverlayUI::markUpdatePromptShown();
		g_mc->setScreen(VrUpdater::createUpdateScreen(false));
	}

	if(!g_platform.vrMode && g_mc->currentScreen && !g_mc->currentScreen->renderGameBehind()) {
		glDisable(GL_SCISSOR_TEST);
		glViewport(0, 0, g_mc->width, g_mc->height);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	}
}

void oldpe_android_frame_end() {
	if(!g_mc) return;
	g_pendingWheelY = 0.0f;
	bool inWorld = (g_mc->level != nullptr && g_mc->levelGenerated != 0);
	Screen* curScreen = g_mc->currentScreen.get();
	if(inWorld && g_prevScreen == nullptr && curScreen != nullptr && curScreen->isPauseScreen()) {
		flushWorld();
	}
	uint32_t kbEpoch = VirtualKeyboard::showEpoch();
	if(!curScreen || (curScreen != g_prevScreen && kbEpoch == g_prevKeyboardEpoch)) {
		if(VirtualKeyboard::isVisible()) {
			VirtualKeyboard::hide();
			g_platform.keyboardShown = 0;
		}
	}
	g_prevKeyboardEpoch = VirtualKeyboard::showEpoch();
	g_wasInWorld = inWorld;
	g_prevScreen = curScreen;
}

void oldpe_android_render_overlays() {
	if(!g_mc) return;
	WebOverlayUI::render(g_mc);
	VirtualKeyboard::render(g_mc);
}

// ---- pointer input (touch on phones, laser pointer in VR) ----
static bool g_slotUsed[12] = {false};
static int g_slotId[12] = {0};
static bool g_overlayActive = false;
static int g_overlayId = -1;
static bool g_vkActive = false;
static int g_vkId = -1;

static char mapSlot(int id, bool allocate, bool release) {
	for(int i = 0; i < 12; ++i) {
		if(g_slotUsed[i] && g_slotId[i] == id) {
			if(release) g_slotUsed[i] = false;
			return (char)i;
		}
	}
	if(allocate) {
		for(int i = 0; i < 12; ++i) {
			if(!g_slotUsed[i]) {
				g_slotUsed[i] = true;
				g_slotId[i] = id;
				return (char)i;
			}
		}
	}
	return (char)(((unsigned)id) % 12);
}

void oldpe_android_pointer(int action, int id, int x, int y) {
	if(!g_mc) return;
	int16_t tx = (int16_t)x, ty = (int16_t)y;
	bool isStart = action == 0, isMove = action == 1, isEnd = action == 2;

	if(isStart && !g_vkActive && VirtualKeyboard::pointerDown(g_mc, x, y)) {
		g_vkActive = true;
		g_vkId = id;
		return;
	}
	if(g_vkActive && id == g_vkId) {
		if(isMove) VirtualKeyboard::pointerMove(g_mc, x, y);
		else if(isEnd) {
			VirtualKeyboard::pointerUp(g_mc, x, y);
			g_vkActive = false;
		}
		return;
	}

	if(isStart && !g_overlayActive) {
		if(WebOverlayUI::handlePointerDown(g_mc, tx, ty)) {
			g_overlayActive = true;
			g_overlayId = id;
			return;
		}
	} else if(g_overlayActive && id == g_overlayId) {
		if(isMove) WebOverlayUI::handlePointerMove(g_mc, tx, ty);
		else if(isEnd) {
			WebOverlayUI::handlePointerUp(g_mc, tx, ty);
			g_overlayActive = false;
		}
		return;
	}

	char pid = mapSlot(id, isStart, isEnd);
	if(isStart) {
		Mouse::feed(1, 1, tx, ty);
		Multitouch::feed(1, 1, tx, ty, pid);
	} else if(isMove) {
		Mouse::feed(0, 0, tx, ty);
		Multitouch::feed(0, 0, tx, ty, pid);
	} else {
		WebOverlayUI::handlePointerUp(g_mc, tx, ty);
		Mouse::feed(1, 0, tx, ty);
		Multitouch::feed(1, 0, tx, ty, pid);
	}
}

void oldpe_android_back() {
	if(!g_mc) return;
	if(VirtualKeyboard::isVisible() && !g_mc->currentScreen) {
		VirtualKeyboard::hide();
		return;
	}
	bool wasQuitting = (g_mc->wantsToQuit != 0);
	g_mc->handleBack(0);
	// In VR mode, Back/Menu/B must never kill the Activity (users exit via the headset system menu).
	if(g_platform.vrMode && !wasQuitting && g_mc->wantsToQuit) {
		g_mc->wantsToQuit = 0;
	}
}

void oldpe_android_resize(int w, int h) {
	if(w <= 0 || h <= 0) return;
	g_platform.screenWidth = w;
	g_platform.screenHeight = h;
	if(g_mc) g_mc->setSize(w, h);
}

// ---------------------------------------------------------------------------------------------
// EGL / gl4es
// ---------------------------------------------------------------------------------------------
static EGLDisplay g_display = EGL_NO_DISPLAY;
static EGLConfig g_config = nullptr;
static EGLContext g_context = EGL_NO_CONTEXT;
static EGLSurface g_surface = EGL_NO_SURFACE;
static EGLSurface g_pbuffer = EGL_NO_SURFACE;
static void* g_glesLib = nullptr;
static bool g_gl4esReady = false;
static bool g_focused = true;
static bool g_resumed = true;

static bool isExtensionName(const char* name) {
	static const char* suffixes[] = {"OES", "EXT", "KHR", "ARB", "NV", "AMD", "QCOM", "ANGLE", "APPLE", "IMG", "ARM", "INTEL", "MESA", "OVR"};
	size_t n = strlen(name);
	for(const char* s : suffixes) {
		size_t l = strlen(s);
		if(n > l && strcmp(name + n - l, s) == 0) return true;
	}
	return false;
}

static void* APIENTRY_GL4ES android_getProcAddress(const char* name) {
	// Core entry points must come from libGLESv2/v3 only: eglGetProcAddress may hand out GLES1 stubs
	// (e.g. glShadeModel) that crash on an ES2/ES3 context. gl4es emulates those itself when NULL.
	void* p = nullptr;
	if(g_glesLib) p = dlsym(g_glesLib, name);
	if(!p && isExtensionName(name)) p = (void*)eglGetProcAddress(name);
	return p;
}

static void APIENTRY_GL4ES android_getMainFBSize(int* width, int* height) {
	if(width) *width = g_platform.screenWidth;
	if(height) *height = g_platform.screenHeight;
}

static bool initEGL() {
	if(g_context != EGL_NO_CONTEXT) return true;
	g_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if(g_display == EGL_NO_DISPLAY || !eglInitialize(g_display, nullptr, nullptr)) {
		LOGE("eglInitialize failed");
		return false;
	}
	struct Attempt {
		EGLint renderable, surface, depth, stencil, alpha;
	};
	const Attempt attempts[] = {
		{0x40 /* EGL_OPENGL_ES3_BIT_KHR */, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, 24, 8, 8},
		{0x40, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, 16, 0, 8},
		{0x40, EGL_WINDOW_BIT, 24, 8, 8},
		{0x40, EGL_WINDOW_BIT, 16, 0, 0},
		{EGL_OPENGL_ES2_BIT, EGL_WINDOW_BIT, 16, 0, 0},
	};
	EGLint num = 0;
	bool found = false;
	for(const Attempt& at : attempts) {
		const EGLint attribs[] = {
			EGL_RENDERABLE_TYPE, at.renderable,
			EGL_SURFACE_TYPE, at.surface,
			EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, at.alpha,
			EGL_DEPTH_SIZE, at.depth, EGL_STENCIL_SIZE, at.stencil,
			EGL_NONE
		};
		if(eglChooseConfig(g_display, attribs, &g_config, 1, &num) && num >= 1) {
			found = true;
			LOGI("EGL config: renderable=0x%x surface=0x%x depth=%d", at.renderable, at.surface, at.depth);
			break;
		}
	}
	if(!found) {
		LOGE("eglChooseConfig failed (0x%x)", eglGetError());
		return false;
	}
	const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
	g_context = eglCreateContext(g_display, g_config, EGL_NO_CONTEXT, ctxAttribs);
	if(g_context == EGL_NO_CONTEXT) {
		// gl4es only needs GLES2; old phones / emulators may lack ES3 (VR mode then stays disabled).
		const EGLint es2Attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
		g_context = eglCreateContext(g_display, g_config, EGL_NO_CONTEXT, es2Attribs);
		LOGI("ES3 context unavailable, using ES2");
	}
	if(g_context == EGL_NO_CONTEXT) {
		LOGE("eglCreateContext failed (0x%x)", eglGetError());
		return false;
	}
	const EGLint pbAttribs[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
	g_pbuffer = eglCreatePbufferSurface(g_display, g_config, pbAttribs);
	if(g_pbuffer == EGL_NO_SURFACE) LOGI("no pbuffer support, using surfaceless context");
	if(!eglMakeCurrent(g_display, g_pbuffer, g_pbuffer, g_context)) {
		LOGE("eglMakeCurrent failed (0x%x)", eglGetError());
		return false;
	}
	g_glesLib = dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL);
	if(!g_glesLib) g_glesLib = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);
	return true;
}

static void initGl4es() {
	if(g_gl4esReady) return;
	setenv("LIBGL_NOERROR", "1", 1);
	setenv("LIBGL_NOBANNER", "1", 1);
	set_getprocaddress(android_getProcAddress);
	set_getmainfbsize(android_getMainFBSize);
	initialize_gl4es();
	g_gl4esReady = true;
	AppPlatform::TEXTURE_MAX_LEVEL = 0;
	AppPlatform::ANISOTROPIC_MAX_LEVEL = 0;
}

static void createWindowSurface(ANativeWindow* win) {
	if(g_surface != EGL_NO_SURFACE) {
		eglMakeCurrent(g_display, g_pbuffer, g_pbuffer, g_context);
		eglDestroySurface(g_display, g_surface);
		g_surface = EGL_NO_SURFACE;
	}
	g_surface = eglCreateWindowSurface(g_display, g_config, win, nullptr);
	if(g_surface == EGL_NO_SURFACE) {
		LOGE("eglCreateWindowSurface failed");
		return;
	}
	eglMakeCurrent(g_display, g_surface, g_surface, g_context);
	EGLint w = 0, h = 0;
	eglQuerySurface(g_display, g_surface, EGL_WIDTH, &w);
	eglQuerySurface(g_display, g_surface, EGL_HEIGHT, &h);
	LOGI("window surface %dx%d", w, h);
	if(w > 0 && h > 0 && (w != g_platform.screenWidth || h != g_platform.screenHeight)) {
		oldpe_android_resize(w, h);
	}
	eglSwapInterval(g_display, 1);
}

static void destroyWindowSurface() {
	if(g_surface != EGL_NO_SURFACE) {
		eglMakeCurrent(g_display, g_pbuffer, g_pbuffer, g_context);
		eglDestroySurface(g_display, g_surface);
		g_surface = EGL_NO_SURFACE;
	}
}

// ---------------------------------------------------------------------------------------------
// Game creation
// ---------------------------------------------------------------------------------------------
static void createGame() {
	if(g_mc) return;
	loadAllDynamicSounds();
	g_mc = new NinecraftApp();
	AppContext ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.platform = &g_platform;
	g_mc->context = ctx;
	g_mc->dataPathMaybe = g_dataDir;
	g_mc->field_CC4 = g_dataDir;
	g_mc->init();
	oldpe_init_portal_support(g_mc);
	oldpe_init_jukebox_support(g_mc);
	oldpe_init_weather_support();
	if(g_platform.vrMode) {
		g_mc->options.useTouchscreen = 0;
		g_mc->_reloadInput();
	} else {
		g_mc->options.useTouchscreen = 1;
		g_mc->_reloadInput();
		if(g_mc->options.pixelDensity > 7.5f && g_platform.screenWidth < 1400) g_mc->options.pixelDensity = 6.5f;
	}
	std::string uname = OldPEAccount::username();
	if(!uname.empty()) {
		g_mc->options.username = uname;
		if(g_mc->user) g_mc->user->username = uname;
	}
	g_mc->options.save();
	g_mc->setSize(g_platform.screenWidth, g_platform.screenHeight);
	WebOverlayUI::init(g_mc, true, true);
	if(g_platform.vrMode) VrGame::attachGame(g_mc);
	LOGI("game created %dx%d vr=%d", g_platform.screenWidth, g_platform.screenHeight, (int)g_platform.vrMode);
}

// ---------------------------------------------------------------------------------------------
// Android glue
// ---------------------------------------------------------------------------------------------
static bool g_startupDone = false;

static void handleCmd(android_app* app, int32_t cmd) {
	switch(cmd) {
		case APP_CMD_INIT_WINDOW:
			if(g_startupDone && app->window && !g_platform.vrMode) {
				createWindowSurface(app->window);
			}
			break;
		case APP_CMD_TERM_WINDOW:
			if(g_startupDone && !g_platform.vrMode) destroyWindowSurface();
			break;
		case APP_CMD_GAINED_FOCUS:
			g_focused = true;
			break;
		case APP_CMD_LOST_FOCUS:
			g_focused = false;
			break;
		case APP_CMD_RESUME:
			g_resumed = true;
			oldpe_sound_set_suspended(false);
			VrVoice::setSuspended(false);
			jukeboxSetPaused(false);
			if(g_platform.vrMode) VrGame::onResume();
			break;
		case APP_CMD_PAUSE:
			g_resumed = false;
			flushWorld();
			oldpe_sound_set_suspended(true);
			VrVoice::setSuspended(true);
			jukeboxSetPaused(true);
			if(g_platform.vrMode) VrGame::onPause();
			break;
		case APP_CMD_STOP:
			g_resumed = false;
			flushWorld();
			disconnectMultiplayerIfOnline(true);
			break;
		case APP_CMD_SAVE_STATE:
			flushWorld();
			break;
		case APP_CMD_DESTROY:
			flushWorld();
			disconnectMultiplayerIfOnline(false);
			break;
		default:
			break;
	}
}

static int32_t handleInput(android_app* app, AInputEvent* event) {
	int32_t type = AInputEvent_getType(event);
	if(type == AINPUT_EVENT_TYPE_KEY) {
		int32_t code = AKeyEvent_getKeyCode(event);
		int32_t action = AKeyEvent_getAction(event);
		if(g_platform.vrMode) {
			// In VR mode, returning 0 for BACK / ESCAPE / BUTTON_B lets Android NativeActivity run
			// Activity.onBackPressed() -> finish(), which kills the app when screenshot/menu/back keys
			// emit Android key fallbacks. Consume navigation keys, while passing through volume/power/sysrq.
			if(code == AKEYCODE_BACK || code == AKEYCODE_ESCAPE || code == AKEYCODE_BUTTON_B ||
			   code == AKEYCODE_BUTTON_SELECT || code == AKEYCODE_MENU) {
				LOGI("VR consumed Android nav key code=%d action=%d", code, action);
				return 1;
			}
			return 0;
		}
		if(!g_mc) return 0;
		if(code == AKEYCODE_BACK || code == AKEYCODE_ESCAPE) {
			if(action == AKEY_EVENT_ACTION_UP) oldpe_android_back();
			return 1;
		}
		if(code == AKEYCODE_DEL && action == AKEY_EVENT_ACTION_DOWN) {
			if(g_mc->currentScreen) g_mc->currentScreen->keyPressed(8);
			return 1;
		}
		if((code == AKEYCODE_ENTER || code == AKEYCODE_NUMPAD_ENTER) && action == AKEY_EVENT_ACTION_DOWN) {
			if(g_mc->currentScreen) g_mc->currentScreen->keyPressed(13);
			return 1;
		}
		if(action == AKEY_EVENT_ACTION_DOWN && g_platform.keyboardShown) {
			int32_t meta = AKeyEvent_getMetaState(event);
			bool shift = (meta & AMETA_SHIFT_ON) != 0;
			char c = 0;
			if(code >= AKEYCODE_A && code <= AKEYCODE_Z) c = (char)((shift ? 'A' : 'a') + (code - AKEYCODE_A));
			else if(code >= AKEYCODE_0 && code <= AKEYCODE_9) c = (char)('0' + (code - AKEYCODE_0));
			else if(code == AKEYCODE_SPACE) c = ' ';
			else if(code == AKEYCODE_MINUS) c = shift ? '_' : '-';
			else if(code == AKEYCODE_PERIOD) c = '.';
			if(c) {
				Keyboard::feedText(std::string(1, c), 0);
				return 1;
			}
		}
		return 0;
	}
	if(!g_mc) return 0;
	if(type == AINPUT_EVENT_TYPE_MOTION && !g_platform.vrMode) {
		int32_t action = AMotionEvent_getAction(event);
		int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
		int32_t idx = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
		switch(masked) {
			case AMOTION_EVENT_ACTION_DOWN:
			case AMOTION_EVENT_ACTION_POINTER_DOWN:
				oldpe_android_pointer(0, AMotionEvent_getPointerId(event, idx), (int)AMotionEvent_getX(event, idx), (int)AMotionEvent_getY(event, idx));
				break;
			case AMOTION_EVENT_ACTION_UP:
			case AMOTION_EVENT_ACTION_POINTER_UP:
				oldpe_android_pointer(2, AMotionEvent_getPointerId(event, idx), (int)AMotionEvent_getX(event, idx), (int)AMotionEvent_getY(event, idx));
				break;
			case AMOTION_EVENT_ACTION_CANCEL: {
				size_t n = AMotionEvent_getPointerCount(event);
				for(size_t i = 0; i < n; ++i) oldpe_android_pointer(2, AMotionEvent_getPointerId(event, i), (int)AMotionEvent_getX(event, i), (int)AMotionEvent_getY(event, i));
				break;
			}
			case AMOTION_EVENT_ACTION_MOVE: {
				size_t n = AMotionEvent_getPointerCount(event);
				for(size_t i = 0; i < n; ++i) oldpe_android_pointer(1, AMotionEvent_getPointerId(event, i), (int)AMotionEvent_getX(event, i), (int)AMotionEvent_getY(event, i));
				break;
			}
			default:
				break;
		}
		return 1;
	}
	return 0;
}

static void loadServerOverride() {
	std::string p = g_dataDir + "/server.txt";
	FILE* f = __real_fopen(p.c_str(), "rb");
	if(!f) return;
	char buf[256] = {0};
	if(fgets(buf, sizeof(buf), f)) OldPENet::setServer(buf);
	fclose(f);
}

extern "C" void android_main(android_app* app) {
	g_app = app;
	app->onAppCmd = handleCmd;
	app->onInputEvent = handleInput;
	g_startupDone = false;
	g_focused = true;
	g_resumed = false;
	g_wantSwitchAccount = false;
	g_loginPromptDone = false;
	g_overlayActive = false;
	g_vkActive = false;
	for(int i = 0; i < 12; ++i) g_slotUsed[i] = false;
	if(g_mc) g_mc->wantsToQuit = 0;

	// Pump NativeActivity lifecycle (APP_CMD_START / APP_CMD_RESUME / APP_CMD_INIT_WINDOW) FIRST so
	// Android's UI thread is not blocked in pthread_cond_wait when OpenXR binds to the Activity.
	for(int waitIter = 0; waitIter < 80 && !app->destroyRequested; ++waitIter) {
		int events = 0;
		android_poll_source* source = nullptr;
		while(ALooper_pollOnce(10, nullptr, &events, (void**)&source) >= 0) {
			if(source) source->process(app, source);
			if(app->destroyRequested) break;
		}
		if(g_resumed && app->window != nullptr) break;
	}
	if(app->destroyRequested) return;

	g_dataDir = app->activity->internalDataPath ? app->activity->internalDataPath : "/data/local/tmp";
	g_gameRoot = g_dataDir + "/game";
	mkdirs(g_gameRoot);
	LOGI("OldPE starting, data=%s resumed=%d win=%p", g_dataDir.c_str(), (int)g_resumed, (void*)app->window);
	extractAssets(app, app->activity->assetManager);
	if(app->destroyRequested) return;
	OldPENet::init(app->activity);
	loadServerOverride();
	OldPEAccount::init(g_dataDir);
	OldPEAccount::verifySavedToken();
#ifndef OLDPE_VR_VERSION
#define OLDPE_VR_VERSION "1.0.0"
#endif
#ifndef OLDPE_VR_GITHUB_REPO
#define OLDPE_VR_GITHUB_REPO "fwz233-RE/OldPE"
#endif
	VrUpdater::init(app->activity, OLDPE_VR_VERSION, OLDPE_VR_GITHUB_REPO);
	VrUpdater::checkForUpdates(false);
	VrVoice::init(app->activity);

	if(!initEGL()) {
		LOGE("no EGL, exiting");
		ANativeActivity_finish(app->activity);
		return;
	}
	initGl4es();
	oldpe_sound_set_suspended(false);

	if(VrGame::init(app, g_display, g_config, g_context)) {
		g_platform.vrMode = true;
		g_platform.touchMode = false;
		g_platform.screenWidth = VrRt::uiWidth() > 0 ? VrRt::uiWidth() : 1920;
		g_platform.screenHeight = VrRt::uiHeight() > 0 ? VrRt::uiHeight() : 1080;
		if(g_mc) {
			g_mc->options.useTouchscreen = 0;
			g_mc->_reloadInput();
			g_mc->setSize(g_platform.screenWidth, g_platform.screenHeight);
			VrGame::attachGame(g_mc);
		}
		g_startupDone = true;
		LOGI("OpenXR VR mode (%dx%d UI)", g_platform.screenWidth, g_platform.screenHeight);
	} else {
		g_platform.vrMode = false;
		g_platform.touchMode = true;
		g_startupDone = true;
		if(app->window) createWindowSurface(app->window);
		if(g_mc) {
			g_mc->options.useTouchscreen = 1;
			g_mc->_reloadInput();
		}
		LOGI("flat Android mode");
	}

	bool quitRequested = false;
	int64_t vrNotRenderingSinceMs = 0;
	while(!app->destroyRequested) {
		bool active = g_platform.vrMode ? VrGame::shouldRender() : (g_surface != EGL_NO_SURFACE && g_resumed);
		int timeout = active ? 0 : (g_resumed ? 16 : 100);
		int events;
		android_poll_source* source;
		while(ALooper_pollOnce(timeout, nullptr, &events, (void**)&source) >= 0) {
			if(source) source->process(app, source);
			if(app->destroyRequested) break;
			timeout = 0;
		}
		if(app->destroyRequested) break;

		if(g_platform.vrMode) {
			if(!VrGame::pollEvents()) {
				if(!quitRequested) {
					quitRequested = true;
					flushWorld();
					disconnectMultiplayerIfOnline(false);
					ANativeActivity_finish(app->activity);
				}
				break;
			}
			if(!VrGame::shouldRender()) {
				int64_t nowMs = steadyNowMs();
				if(vrNotRenderingSinceMs == 0) vrNotRenderingSinceMs = nowMs;
				if(nowMs - vrNotRenderingSinceMs >= 6000) {
					// User exited VR / left headset off: disconnect cleanly so no ghost stays in the world.
					if(g_mc && g_mc->level && (g_mc->isOnline() || g_mc->level->isClient)) {
						disconnectMultiplayerIfOnline(true);
					}
				} else if(g_mc && g_mc->rakNetInstance && g_mc->cmutex) {
					// Brief grace window (<6s) for momentary system overlay / passthrough glance.
					g_mc->cmutex->lock();
					g_mc->rakNetInstance->runEvents(g_mc->serverSideNetworkHandler);
					g_mc->cmutex->unlock();
				}
				continue;
			}
			vrNotRenderingSinceMs = 0;
			if(!g_mc) createGame();
			VrGame::frame(g_mc);
		} else {
			if(g_surface == EGL_NO_SURFACE || !g_resumed) continue;
			if(!g_mc) createGame();
			oldpe_android_frame_begin();
			VrVoice::tick(g_mc, false);
			g_mc->update();
			oldpe_android_frame_end();
			oldpe_android_render_overlays();
			eglSwapBuffers(g_display, g_surface);
		}
		if(g_mc && g_mc->wantToQuit() && !quitRequested) {
			quitRequested = true;
			flushWorld();
			disconnectMultiplayerIfOnline(false);
			ANativeActivity_finish(app->activity);
		}
	}
	flushWorld();
	disconnectMultiplayerIfOnline(false);
	VrVoice::shutdown();
	oldpe_android_jukebox_stop_all();
	oldpe_sound_set_suspended(true);
	if(g_platform.vrMode) VrGame::shutdown();
}
