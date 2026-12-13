#pragma once
#include <string>

struct ANativeActivity;
struct Minecraft;
struct Screen;

namespace VrVoice {

enum class Mode {
	Live = 0, // VR default: real-time voice with VAD
	PTT = 1   // Hold Left-Stick to record, release to send
};

enum class Scope {
	Proximity3D = 0, // 3D positional audio (<= 32 blocks, same dimension)
	Global = 1       // Server-wide broadcast channel
};

void init(ANativeActivity* activity);
void shutdown();

void connect(const std::string& token);
void disconnect();
void setSuspended(bool suspended);

// Called once per frame on the main/OpenAL thread.
void tick(Minecraft* mc, bool pttHeld);

Mode mode();
void setMode(Mode m);
Scope scope();
void setScope(Scope s);
bool isMicMuted();
void setMicMuted(bool m);
bool isDeafened();
void setDeafened(bool d);
bool isConnected();
bool isPttMode();

// Short single-line HUD status (empty when disconnected/idle).
std::string hudStatusLine();

// Native MCPE Touch::TButton voice settings screen for Pause -> Account & HUD.
Screen* createSettingsScreen(bool inWorld);

} // namespace VrVoice
