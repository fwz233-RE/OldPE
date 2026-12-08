#include "VrUpdater.hpp"
#include "OldPENet.hpp"
#include "WebOverlayUI.hpp"

#include <Minecraft.hpp>
#include <NinecraftApp.hpp>
#include <cpputils.hpp>
#include <gui/Screen.hpp>
#include <gui/ScreenChooser.hpp>
#include <gui/buttons/Touch_TButton.hpp>
#include <gui/buttons/Touch_THeader.hpp>
#include <gui/screens/PauseScreen.hpp>
#include <rendering/Font.hpp>
#include <rendering/Tesselator.hpp>
#include <unigl.hpp>

#include <android/log.h>
#include <jni.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

#define ULOG(...) __android_log_print(ANDROID_LOG_INFO, "OldPEUpdater", __VA_ARGS__)

namespace VrUpdater {

namespace {

struct JniScope {
	JavaVM* vm = nullptr;
	JNIEnv* env = nullptr;
	bool attached = false;

	explicit JniScope(JavaVM* v) : vm(v) {
		if(!vm) return;
		jint st = vm->GetEnv((void**)&env, JNI_VERSION_1_6);
		if(st == JNI_EDETACHED) {
			if(vm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
			else env = nullptr;
		} else if(st != JNI_OK) {
			env = nullptr;
		}
	}
	~JniScope() {
		if(attached && vm) vm->DetachCurrentThread();
	}
};

static bool clearEx(JNIEnv* env) {
	if(env && env->ExceptionCheck()) {
		env->ExceptionDescribe();
		env->ExceptionClear();
		return true;
	}
	return false;
}

static std::string fromJString(JNIEnv* env, jstring js) {
	if(!env || !js) return "";
	const char* chars = env->GetStringUTFChars(js, nullptr);
	std::string res = chars ? chars : "";
	if(chars) env->ReleaseStringUTFChars(js, chars);
	return res;
}

static std::mutex g_mutex;
static JavaVM* g_vm = nullptr;
static jobject g_activity = nullptr;
static jclass g_updaterCls = nullptr;
static std::string g_repo = "fwz233-RE/OldPE";
static Snapshot g_snap;
static std::string g_downloadedTag;
static std::atomic<bool> g_busy{false};

static void fillRect(float x0, float y0, float x1, float y1, uint32_t argb) {
	glDisable(GL_TEXTURE_2D);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	float a = (float)((argb >> 24) & 0xFF) / 255.0f;
	float r = (float)((argb >> 16) & 0xFF) / 255.0f;
	float g = (float)((argb >> 8) & 0xFF) / 255.0f;
	float b = (float)(argb & 0xFF) / 255.0f;
	glColor4f(r, g, b, a);
	Tesselator& t = Tesselator::instance;
	t.begin(0);
	t.vertex(x0, y1, 0.0f);
	t.vertex(x1, y1, 0.0f);
	t.vertex(x1, y0, 0.0f);
	t.vertex(x0, y0, 0.0f);
	t.draw(1);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glEnable(GL_TEXTURE_2D);
}

static void pollJavaProgressLocked() {
	if(!g_vm || !g_updaterCls) return;
	JniScope js(g_vm);
	JNIEnv* env = js.env;
	if(!env) return;
	jmethodID mPct = env->GetStaticMethodID(g_updaterCls, "getDownloadPercent", "()I");
	jmethodID mDl = env->GetStaticMethodID(g_updaterCls, "getDownloadedBytes", "()J");
	jmethodID mTot = env->GetStaticMethodID(g_updaterCls, "getTotalBytes", "()J");
	if(clearEx(env) || !mPct || !mDl || !mTot) return;
	int pct = (int)env->CallStaticIntMethod(g_updaterCls, mPct);
	int64_t dl = (int64_t)env->CallStaticLongMethod(g_updaterCls, mDl);
	int64_t tot = (int64_t)env->CallStaticLongMethod(g_updaterCls, mTot);
	if(clearEx(env)) return;
	g_snap.percent = pct;
	g_snap.downloadedBytes = dl;
	if(tot > 0) g_snap.totalBytes = tot;
}

static std::string formatMB(int64_t bytes) {
	char buf[32];
	double mb = (double)bytes / (1024.0 * 1024.0);
	std::snprintf(buf, sizeof(buf), "%.1f MB", mb);
	return std::string(buf);
}

static std::string invokeInstallApk() {
	if(!g_vm || !g_activity || !g_updaterCls) return "ERR:Updater not ready";
	JniScope js(g_vm);
	JNIEnv* env = js.env;
	if(!env) return "ERR:No JNIEnv";
	jmethodID mInst = env->GetStaticMethodID(g_updaterCls, "installDownloadedApk", "(Landroid/app/Activity;)Ljava/lang/String;");
	if(clearEx(env) || !mInst) return "ERR:Missing install method";
	jstring jres = (jstring)env->CallStaticObjectMethod(g_updaterCls, mInst, g_activity);
	if(clearEx(env)) return "ERR:Install call threw";
	std::string res = fromJString(env, jres);
	if(jres) env->DeleteLocalRef(jres);
	return res;
}

class VrUpdateScreen : public Screen {
public:
	bool returnToWorld;
	Touch::THeader* header = nullptr;
	Touch::TButton* primaryBtn = nullptr;
	Touch::TButton* backBtn = nullptr;
	int tickCounter = 0;

	explicit VrUpdateScreen(bool returnToWorld_) : Screen(), returnToWorld(returnToWorld_) {}

	virtual ~VrUpdateScreen() {
		WebOverlayUI::setUpdatePromptActive(false);
		safeRemove<Touch::THeader>(this->header);
		safeRemove<Touch::TButton>(this->primaryBtn);
		safeRemove<Touch::TButton>(this->backBtn);
	}

	virtual void init() override {
		WebOverlayUI::setUpdatePromptActive(true);
		WebOverlayUI::markUpdatePromptShown();
		this->header = new Touch::THeader(0, "OldPE VR Updater");
		this->primaryBtn = new Touch::TButton(1, "Check Updates", 0);
		this->backBtn = new Touch::TButton(2, "Back", 0);
		this->primaryBtn->init(this->minecraft);
		this->backBtn->init(this->minecraft);
		this->buttons.push_back(this->header);
		this->buttons.push_back(this->primaryBtn);
		this->buttons.push_back(this->backBtn);
		this->field_2C.push_back(this->primaryBtn);
		this->field_2C.push_back(this->backBtn);
		refreshButtons(snapshot());
	}

	virtual void setupPositions() override {
		this->header->posX = 0;
		this->header->posY = 0;
		this->header->width = this->width;

		int32_t boxW = (this->width > 260) ? 240 : (this->width - 18);
		if(boxW < 168) boxW = 168;
		int32_t boxH = 114;
		int32_t bx = (this->width - boxW) / 2;
		int32_t by = 26 + (this->height - 26 - boxH) / 2;
		if(by < 26) by = 26;

		int32_t gap = 8;
		int32_t btnW = (boxW - 24 - gap) / 2;
		int32_t btnH = 24;
		int32_t btnY = by + boxH - btnH - 10;

		this->primaryBtn->posX = bx + 12;
		this->primaryBtn->posY = btnY;
		this->primaryBtn->width = btnW;
		this->primaryBtn->height = btnH;

		this->backBtn->posX = bx + 12 + btnW + gap;
		this->backBtn->posY = btnY;
		this->backBtn->width = btnW;
		this->backBtn->height = btnH;
	}

	void refreshButtons(const Snapshot& s) {
		if(!this->primaryBtn || !this->backBtn) return;
		switch(s.state) {
			case State::Checking:
				this->primaryBtn->setMsg("Checking...");
				this->primaryBtn->active = 0;
				this->backBtn->setMsg("Later");
				break;
			case State::Downloading:
				this->primaryBtn->setMsg("Downloading...");
				this->primaryBtn->active = 0;
				this->backBtn->setMsg("Hide");
				break;
			case State::UpdateAvailable:
				this->primaryBtn->setMsg(s.apkReady ? "Install Now" : "Download APK");
				this->primaryBtn->active = 1;
				this->backBtn->setMsg("Later");
				break;
			case State::NeedPermission:
				this->primaryBtn->setMsg("Install Now");
				this->primaryBtn->active = 1;
				this->backBtn->setMsg("Later");
				break;
			case State::Installing:
				this->primaryBtn->setMsg("Reopen Install");
				this->primaryBtn->active = 1;
				this->backBtn->setMsg("Close");
				break;
			case State::UpToDate:
				this->primaryBtn->setMsg("Check Again");
				this->primaryBtn->active = 1;
				this->backBtn->setMsg("Back");
				break;
			case State::Error:
				this->primaryBtn->setMsg(s.apkUrl.empty() ? "Retry Check" : "Retry Download");
				this->primaryBtn->active = 1;
				this->backBtn->setMsg("Back");
				break;
			default:
				this->primaryBtn->setMsg("Check Updates");
				this->primaryBtn->active = 1;
				this->backBtn->setMsg("Back");
				break;
		}
	}

	virtual void tick() override {
		++tickCounter;
		Snapshot s = snapshot();
		if(s.state == State::Downloading && (tickCounter % 2) == 0) {
			std::lock_guard<std::mutex> lk(g_mutex);
			if(g_snap.state == State::Downloading) {
				pollJavaProgressLocked();
			}
			s = g_snap;
		}
		refreshButtons(s);
	}

	virtual bool_t renderGameBehind() override {
		return this->returnToWorld ? 1 : 0;
	}

	virtual bool_t isPauseScreen() override {
		return this->returnToWorld ? 1 : 0;
	}

	void closeDialog() {
		WebOverlayUI::setUpdatePromptActive(false);
		if(this->returnToWorld && this->minecraft->level && this->minecraft->levelGenerated) {
			this->minecraft->setScreen(new PauseScreen(0));
		} else {
			this->minecraft->screenChooser.setScreen(START_MENU_SCREEN);
		}
	}

	virtual bool_t handleBackEvent(bool_t a2) override {
		if(!a2) closeDialog();
		return 1;
	}

	virtual void buttonClicked(Button* b) override {
		if(b == this->backBtn) {
			closeDialog();
			return;
		}
		if(b == this->primaryBtn) {
			Snapshot s = snapshot();
			if(s.state == State::UpdateAvailable) {
				startDownloadAndInstall();
			} else if(s.state == State::NeedPermission || s.state == State::Installing) {
				installNow();
			} else if(s.state == State::Error && !s.apkUrl.empty()) {
				startDownloadAndInstall();
			} else {
				checkForUpdates(true);
			}
		}
	}

	void drawCentered(Font* f, const std::string& text, float cx, float y, uint32_t col, int maxW) {
		std::string s = text;
		while((int)f->width(s) > maxW && s.size() > 4) {
			s.resize(s.size() - 4);
			s += "...";
		}
		f->drawShadow(s, cx - (float)f->width(s) * 0.5f, y, col);
	}

	virtual void render(int32_t mx, int32_t my, float pt) override {
		this->renderBackground(0);
		int32_t boxW = (this->width > 260) ? 240 : (this->width - 18);
		if(boxW < 168) boxW = 168;
		int32_t boxH = 114;
		int32_t bx = (this->width - boxW) / 2;
		int32_t by = 26 + (this->height - 26 - boxH) / 2;
		if(by < 26) by = 26;

		// Authentic Minecraft pixel stone dialog frame
		fillRect((float)(bx - 2), (float)(by - 2), (float)(bx + boxW + 2), (float)(by + boxH + 2), 0xFF000000u);
		fillRect((float)(bx - 1), (float)(by - 1), (float)(bx + boxW + 1), (float)(by + boxH + 1), 0xFF707070u);
		fillRect((float)bx, (float)by, (float)(bx + boxW), (float)(by + boxH), 0xE6222222u);

		Snapshot s = snapshot();
		Font* f = this->minecraft->font;
		float cx = (float)bx + (float)boxW * 0.5f;
		int maxW = boxW - 18;

		std::string titleLine;
		uint32_t titleCol = 0xFFFFFF55u;
		std::string line1;
		uint32_t col1 = 0xFFE0E0E0u;
		std::string line2;
		uint32_t col2 = 0xFFA0A0A0u;

		switch(s.state) {
			case State::Checking:
				titleLine = "Checking GitHub Releases...";
				titleCol = 0xFF88DDFFu;
				line1 = "Current: v" + s.currentVersion;
				line2 = g_repo;
				break;
			case State::UpToDate:
				titleLine = "You are up to date!";
				titleCol = 0xFF55FF55u;
				line1 = "Current: v" + s.currentVersion;
				line2 = "Source: github.com/" + g_repo;
				break;
			case State::UpdateAvailable:
				titleLine = "New VR Version Available!";
				titleCol = 0xFFFFFF55u;
				line1 = "v" + s.currentVersion + " -> v" + s.latestVersion +
						(s.apkSize > 0 ? ("  (" + formatMB(s.apkSize) + ")") : "");
				col1 = 0xFF55FF55u;
				line2 = s.releaseTitle.empty() ? "Ready to download from GitHub" : s.releaseTitle;
				col2 = 0xFFD0D0D0u;
				break;
			case State::Downloading:
				titleLine = "Downloading v" + s.latestVersion + "...";
				titleCol = 0xFF55FF55u;
				if(s.totalBytes > 0) {
					char pbuf[64];
					std::snprintf(pbuf, sizeof(pbuf), "%d%%  (%s / %s)",
						s.percent, formatMB(s.downloadedBytes).c_str(), formatMB(s.totalBytes).c_str());
					line1 = pbuf;
				} else {
					line1 = "Downloaded " + formatMB(s.downloadedBytes);
				}
				col1 = 0xFFFFFFFFu;
				line2 = "Please keep headset awake until complete";
				break;
			case State::NeedPermission:
				titleLine = "Allow Unknown Apps";
				titleCol = 0xFFFFCC44u;
				line1 = "Enable 'Allow from this source' in Android Settings";
				col1 = 0xFFFFFFFFu;
				line2 = "Then return here and tap Install Now";
				col2 = 0xFF55FF55u;
				break;
			case State::Installing:
				titleLine = "Installer Opened";
				titleCol = 0xFF55FF55u;
				line1 = "Confirm Update in the Android system popup";
				col1 = 0xFFFFFFFFu;
				line2 = "v" + s.currentVersion + " -> v" + s.latestVersion;
				break;
			case State::Error:
				titleLine = "Update Failed";
				titleCol = 0xFFFF6666u;
				line1 = s.error.empty() ? "Network or GitHub error" : s.error;
				col1 = 0xFFFFB0B0u;
				line2 = "Current: v" + s.currentVersion;
				break;
			default:
				titleLine = "OldPE VR Auto-Updater";
				line1 = "Current: v" + s.currentVersion;
				line2 = "Checks GitHub Releases for new APKs";
				break;
		}

		drawCentered(f, titleLine, cx, (float)(by + 10), titleCol, maxW);
		drawCentered(f, line1, cx, (float)(by + 27), col1, maxW);

		if(s.state == State::Downloading) {
			float barX = (float)(bx + 16);
			float barY = (float)(by + 44);
			float barW = (float)(boxW - 32);
			float barH = 11.0f;
			float frac = (float)s.percent / 100.0f;
			if(frac < 0.0f) frac = 0.0f;
			if(frac > 1.0f) frac = 1.0f;
			fillRect(barX - 1.0f, barY - 1.0f, barX + barW + 1.0f, barY + barH + 1.0f, 0xFF000000u);
			fillRect(barX, barY, barX + barW, barY + barH, 0xFF3A3A3Au);
			if(frac > 0.005f) {
				fillRect(barX, barY, barX + barW * frac, barY + barH, 0xFF45C645u);
				fillRect(barX, barY, barX + barW * frac, barY + 3.0f, 0xFF72E872u);
			}
			drawCentered(f, line2, cx, (float)(by + 61), col2, maxW);
		} else {
			drawCentered(f, line2, cx, (float)(by + 46), col2, maxW);
		}

		Screen::render(mx, my, pt);
	}
};

} // namespace

void init(ANativeActivity* activity, const char* curVer, const char* githubRepo) {
	std::lock_guard<std::mutex> lk(g_mutex);
	if(curVer && curVer[0]) g_snap.currentVersion = curVer;
	else g_snap.currentVersion = "1.0.0";
	if(githubRepo && githubRepo[0]) g_repo = githubRepo;

	if(!activity || !activity->vm || !activity->clazz) return;
	g_vm = activity->vm;

	JniScope js(g_vm);
	JNIEnv* env = js.env;
	if(!env) return;

	if(g_activity) {
		env->DeleteGlobalRef(g_activity);
		g_activity = nullptr;
	}
	g_activity = env->NewGlobalRef(activity->clazz);

	if(g_updaterCls) {
		env->DeleteGlobalRef(g_updaterCls);
		g_updaterCls = nullptr;
	}

	// Load com.fwz233.oldpe.vr.OldPEUpdater using the Activity's ClassLoader so worker threads can call it.
	jclass actCls = env->GetObjectClass(activity->clazz);
	bool actEx = clearEx(env);
	if(actCls && !actEx) {
		jmethodID mGetCl = env->GetMethodID(actCls, "getClassLoader", "()Ljava/lang/ClassLoader;");
		clearEx(env);
		jobject cl = mGetCl ? env->CallObjectMethod(activity->clazz, mGetCl) : nullptr;
		bool clEx = clearEx(env);
		if(cl && !clEx) {
			jclass clCls = env->GetObjectClass(cl);
			clearEx(env);
			jmethodID mLoad = clCls ? env->GetMethodID(clCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
			clearEx(env);
			jstring clsName = env->NewStringUTF("com.fwz233.oldpe.vr.OldPEUpdater");
			clearEx(env);
			jobject loaded = (mLoad && clsName) ? env->CallObjectMethod(cl, mLoad, clsName) : nullptr;
			bool loadEx = clearEx(env);
			if(loaded && !loadEx) {
				g_updaterCls = (jclass)env->NewGlobalRef(loaded);
				env->DeleteLocalRef(loaded);
				ULOG("Updater initialized (ver=%s repo=%s)", g_snap.currentVersion.c_str(), g_repo.c_str());
			} else {
				if(loaded) env->DeleteLocalRef(loaded);
				ULOG("Failed to load OldPEUpdater class via ClassLoader");
			}
			if(clsName) env->DeleteLocalRef(clsName);
			if(clCls) env->DeleteLocalRef(clCls);
			env->DeleteLocalRef(cl);
		} else if(cl) {
			env->DeleteLocalRef(cl);
		}
		env->DeleteLocalRef(actCls);
	} else if(actCls) {
		env->DeleteLocalRef(actCls);
	}
}

void checkForUpdates(bool userInitiated) {
	if(g_busy.exchange(true)) return;
	std::string repo;
	std::string curVer;
	{
		std::lock_guard<std::mutex> lk(g_mutex);
		repo = g_repo;
		curVer = g_snap.currentVersion;
		if(userInitiated || g_snap.state == State::Idle || g_snap.state == State::Error) {
			g_snap.state = State::Checking;
			g_snap.error.clear();
		}
	}

	std::thread([repo, curVer, userInitiated]() {
		std::string json;
		if(!g_vm || !g_updaterCls) {
			json = "{\"ok\":false,\"error\":\"Updater class unavailable\"}";
		} else {
			JniScope js(g_vm);
			JNIEnv* env = js.env;
			if(env) {
				jmethodID mCheck = env->GetStaticMethodID(
					g_updaterCls, "checkLatestRelease",
					"(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
				if(!clearEx(env) && mCheck) {
					jstring jRepo = env->NewStringUTF(repo.c_str());
					jstring jVer = env->NewStringUTF(curVer.c_str());
					jstring jRes = (jstring)env->CallStaticObjectMethod(g_updaterCls, mCheck, jRepo, jVer);
					if(!clearEx(env) && jRes) {
						json = fromJString(env, jRes);
						env->DeleteLocalRef(jRes);
					}
					if(jRepo) env->DeleteLocalRef(jRepo);
					if(jVer) env->DeleteLocalRef(jVer);
				}
			}
		}

		bool ok = OldPENet::jsonGetBool(json, "ok", false);
		if(ok) {
			bool hasUpdate = OldPENet::jsonGetBool(json, "hasUpdate", false);
			std::string latest = OldPENet::jsonGetString(json, "latest");
			std::string tag = OldPENet::jsonGetString(json, "tag");
			std::string title = OldPENet::jsonGetString(json, "title");
			std::string apkUrl = OldPENet::jsonGetString(json, "apkUrl");
			int64_t apkSize = (int64_t)OldPENet::jsonGetNumber(json, "apkSize", 0.0);

			{
				std::lock_guard<std::mutex> lk(g_mutex);
				g_snap.latestVersion = latest;
				g_snap.releaseTag = tag;
				g_snap.releaseTitle = title;
				g_snap.apkUrl = apkUrl;
				g_snap.apkSize = apkSize;
				g_snap.apkReady = (!tag.empty() && tag == g_downloadedTag);
				g_snap.error.clear();
				g_snap.state = hasUpdate ? State::UpdateAvailable : State::UpToDate;
			}
			ULOG("check ok: hasUpdate=%d cur=%s latest=%s tag=%s", (int)hasUpdate, curVer.c_str(), latest.c_str(), tag.c_str());
			if(hasUpdate && !latest.empty()) {
				WebOverlayUI::setUpdateAvailable(curVer.c_str(), latest.c_str(), false);
			}
		} else {
			std::string err = OldPENet::jsonGetString(json, "error");
			if(err.empty()) err = "Could not reach GitHub Releases";
			ULOG("check failed: %s", err.c_str());
			std::lock_guard<std::mutex> lk(g_mutex);
			if(userInitiated) {
				g_snap.state = State::Error;
				g_snap.error = err;
			} else if(g_snap.state == State::Checking) {
				g_snap.state = State::Idle;
			}
		}
		g_busy.store(false);
	}).detach();
}

void installNow() {
	std::string res = invokeInstallApk();
	ULOG("installNow -> %s", res.c_str());
	std::lock_guard<std::mutex> lk(g_mutex);
	if(res == "INSTALLING") {
		g_snap.state = State::Installing;
		g_snap.error.clear();
	} else if(res == "NEED_PERMISSION") {
		g_snap.state = State::NeedPermission;
		g_snap.error.clear();
	} else {
		g_snap.state = State::Error;
		g_snap.error = (res.rfind("ERR:", 0) == 0) ? res.substr(4) : res;
	}
}

void startDownloadAndInstall() {
	std::string url;
	std::string tag;
	int64_t expectedSize = 0;
	bool alreadyReady = false;
	{
		std::lock_guard<std::mutex> lk(g_mutex);
		alreadyReady = g_snap.apkReady && !g_snap.releaseTag.empty() && g_snap.releaseTag == g_downloadedTag;
		url = g_snap.apkUrl;
		tag = g_snap.releaseTag;
		expectedSize = g_snap.apkSize;
	}
	if(alreadyReady) {
		installNow();
		return;
	}
	if(url.empty()) {
		checkForUpdates(true);
		return;
	}
	if(g_busy.exchange(true)) return;
	{
		std::lock_guard<std::mutex> lk(g_mutex);
		g_snap.state = State::Downloading;
		g_snap.percent = 0;
		g_snap.downloadedBytes = 0;
		g_snap.totalBytes = expectedSize;
		g_snap.error.clear();
	}

	std::thread([url, tag, expectedSize]() {
		std::string dlRes = "ERR:Updater unavailable";
		if(g_vm && g_activity && g_updaterCls) {
			JniScope js(g_vm);
			JNIEnv* env = js.env;
			if(env) {
				jmethodID mDl = env->GetStaticMethodID(
					g_updaterCls, "downloadApk",
					"(Landroid/app/Activity;Ljava/lang/String;J)Ljava/lang/String;");
				if(!clearEx(env) && mDl) {
					jstring jUrl = env->NewStringUTF(url.c_str());
					jstring jRes = (jstring)env->CallStaticObjectMethod(g_updaterCls, mDl, g_activity, jUrl, (jlong)expectedSize);
					if(!clearEx(env) && jRes) {
						dlRes = fromJString(env, jRes);
						env->DeleteLocalRef(jRes);
					}
					if(jUrl) env->DeleteLocalRef(jUrl);
				}
			}
		}
		ULOG("downloadApk -> %s", dlRes.c_str());
		if(dlRes == "OK") {
			{
				std::lock_guard<std::mutex> lk(g_mutex);
				g_downloadedTag = tag;
				g_snap.apkReady = true;
				g_snap.percent = 100;
			}
			std::string instRes = invokeInstallApk();
			ULOG("post-download install -> %s", instRes.c_str());
			std::lock_guard<std::mutex> lk(g_mutex);
			if(instRes == "INSTALLING") {
				g_snap.state = State::Installing;
				g_snap.error.clear();
			} else if(instRes == "NEED_PERMISSION") {
				g_snap.state = State::NeedPermission;
				g_snap.error.clear();
			} else {
				g_snap.state = State::Error;
				g_snap.error = (instRes.rfind("ERR:", 0) == 0) ? instRes.substr(4) : instRes;
			}
		} else {
			std::lock_guard<std::mutex> lk(g_mutex);
			g_snap.state = State::Error;
			g_snap.error = (dlRes.rfind("ERR:", 0) == 0) ? dlRes.substr(4) : dlRes;
		}
		g_busy.store(false);
	}).detach();
}

Snapshot snapshot() {
	std::lock_guard<std::mutex> lk(g_mutex);
	return g_snap;
}

std::string currentVersion() {
	std::lock_guard<std::mutex> lk(g_mutex);
	return g_snap.currentVersion;
}

Screen* createUpdateScreen(bool returnToWorld) {
	return new VrUpdateScreen(returnToWorld);
}

} // namespace VrUpdater
