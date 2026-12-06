#pragma once

#include <android/native_activity.h>
#include <cstdint>
#include <string>

struct Screen;

namespace VrUpdater {

enum class State {
	Idle,
	Checking,
	UpToDate,
	UpdateAvailable,
	Downloading,
	NeedPermission,
	Installing,
	Error
};

struct Snapshot {
	State state = State::Idle;
	std::string currentVersion;
	std::string latestVersion;
	std::string releaseTag;
	std::string releaseTitle;
	std::string apkUrl;
	int64_t apkSize = 0;
	int percent = 0;
	int64_t downloadedBytes = 0;
	int64_t totalBytes = 0;
	bool apkReady = false;
	std::string error;
};

void init(ANativeActivity* activity, const char* currentVersion, const char* githubRepo);
void checkForUpdates(bool userInitiated);
void startDownloadAndInstall();
void installNow();
Snapshot snapshot();
std::string currentVersion();

// Native MCPE pixel-art update dialog screen (check, download progress bar, install).
Screen* createUpdateScreen(bool returnToWorld);

} // namespace VrUpdater
