#pragma once
// Minimal native HTTP/1.1 + RFC 6455 WebSocket client (plain TCP or Android TLS via OldPENetBridge)
// used by the OldPE Android/VR client to talk to the same serve.mjs gateway as the web client.
#include <cstdint>
#include <string>
#include <vector>

struct ANativeActivity;

namespace OldPENet {

struct ServerAddress {
	std::string host;
	int port = 80;
	bool tls = false;
};

// Initializes the JNI TLS bridge (OldPENetBridge). Must be called before HTTPS/WSS requests.
void init(ANativeActivity* activity);

// Server the APK talks to (same gateway as the website). Can be overridden by a "server.txt" file
// containing "[http(s)://]host[:port]" in the app's internal data directory.
ServerAddress server();
void setServer(const std::string& hostPort);

struct HttpResponse {
	int status = 0; // 0 = network error
	std::string body;
};

// Blocking request; call from a worker thread.
HttpResponse httpRequest(const std::string& method, const std::string& path, const std::string& jsonBody, const std::string& bearerToken);

enum class WsEventType { Open, Text, Binary, Closed };

struct WsEvent {
	WsEventType type;
	std::string text;
	std::vector<uint8_t> data;
};

// One game WebSocket at a time. Events are queued from the reader thread and drained on the game thread.
void wsConnect(const std::string& pathAndQuery);
void wsClose();
bool wsIsOpen();
bool wsSendBinary(const uint8_t* data, size_t len);
bool wsSendText(const std::string& text);
bool wsPollEvent(WsEvent& out);

// Independent voice WebSocket (/ws/voice?token=...) so voice traffic never stalls MCPE game packets.
void voiceWsConnect(const std::string& pathAndQuery);
void voiceWsClose();
bool voiceWsIsOpen();
bool voiceWsSendBinary(const uint8_t* data, size_t len);
bool voiceWsSendText(const std::string& text);
bool voiceWsPollEvent(WsEvent& out);

std::string urlEncode(const std::string& s);
// Tiny JSON helpers for flat server replies.
std::string jsonGetString(const std::string& json, const std::string& key);
bool jsonGetBool(const std::string& json, const std::string& key, bool def = false);
double jsonGetNumber(const std::string& json, const std::string& key, double def = 0.0);
std::string jsonEscape(const std::string& s);

} // namespace OldPENet
