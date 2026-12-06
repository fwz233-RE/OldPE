#include "OldPEAccount.hpp"
#include "OldPENet.hpp"

#include <android/log.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>

#define ALOG(...) __android_log_print(ANDROID_LOG_INFO, "OldPEAccount", __VA_ARGS__)

namespace OldPEAccount {

static std::mutex g_mutex;
static std::string g_dataDir;
static State g_state = State::Unknown;
static std::string g_token;
static std::string g_username;
static std::string g_error;
static std::string g_info;
static bool g_justLoggedIn = false;

static std::string tokenFile() {
	return g_dataDir + "/oldpe_account.txt";
}

static void saveLocked() {
	FILE* f = fopen(tokenFile().c_str(), "wb");
	if(!f) return;
	fprintf(f, "%s\n%s\n", g_token.c_str(), g_username.c_str());
	fclose(f);
}

void init(const std::string& dataDir) {
	std::lock_guard<std::mutex> lk(g_mutex);
	g_dataDir = dataDir;
	FILE* f = fopen(tokenFile().c_str(), "rb");
	if(f) {
		char a[512] = {0}, b[128] = {0};
		if(fgets(a, sizeof(a), f)) {
			g_token = a;
			while(!g_token.empty() && (g_token.back() == '\n' || g_token.back() == '\r')) g_token.pop_back();
		}
		if(fgets(b, sizeof(b), f)) {
			g_username = b;
			while(!g_username.empty() && (g_username.back() == '\n' || g_username.back() == '\r')) g_username.pop_back();
		}
		fclose(f);
	}
	g_state = g_token.empty() ? State::LoggedOut : State::Unknown;
}

State state() {
	std::lock_guard<std::mutex> lk(g_mutex);
	return g_state;
}
std::string token() {
	std::lock_guard<std::mutex> lk(g_mutex);
	return g_token;
}
std::string username() {
	std::lock_guard<std::mutex> lk(g_mutex);
	return g_username;
}
std::string lastError() {
	std::lock_guard<std::mutex> lk(g_mutex);
	return g_error;
}
std::string lastInfo() {
	std::lock_guard<std::mutex> lk(g_mutex);
	return g_info;
}
void setError(const std::string& msg) {
	std::lock_guard<std::mutex> lk(g_mutex);
	g_error = msg;
}

// The MCPE bitmap font only covers ASCII, so translate the gateway's (UTF-8 Chinese) errors.
// Server strings are matched by their UTF-8 bytes to keep this source file pure ASCII.
static std::string translateError(int status, const std::string& serverMsg, bool registerNew) {
	auto has = [&](const char* s) { return serverMsg.find(s) != std::string::npos; };
	if(status == 0) return "Cannot reach the OldPE server. Check your network.";
	if(has("\xe8\xb4\xa6\xe5\x8f\xb7\xe4\xb8\x8d\xe5\xad\x98\xe5\x9c\xa8")) return "Account not found. Tap Register to create it."; // zhanghao bucunzai
	if(has("\xe5\xaf\x86\xe7\xa0\x81\xe9\x94\x99\xe8\xaf\xaf")) return "Wrong password."; // mima cuowu
	if(has("\xe5\xb7\xb2\xe8\xa2\xab\xe6\xb3\xa8\xe5\x86\x8c")) return "That username is already taken."; // yi bei zhuce
	if(has("\xe5\xb0\x81\xe7\xa6\x81")) return "This account has been banned."; // fengjin
	if(has("\xe7\x94\xa8\xe6\x88\xb7\xe5\x90\x8d\xe9\x9c\x80\xe4\xb8\xba")) return "Username: 3-16 letters, digits or _"; // yonghuming xu wei
	if(has("\xe4\xb8\x8d\xe5\x8f\xaf\xe7\x94\xa8")) return "That username is not allowed."; // bu keyong
	if(has("\xe5\xaf\x86\xe7\xa0\x81\xe9\x95\xbf\xe5\xba\xa6")) return "Password must be 4-64 characters."; // mima changdu
	if(has("\xe8\xbf\x87\xe4\xba\x8e\xe9\xa2\x91\xe7\xb9\x81") || has("\xe6\xac\xa1\xe6\x95\xb0\xe8\xbf\x87\xe5\xa4\x9a") || status == 429)
		return "Too many attempts. Please wait a minute.";
	if(status == 401) return registerNew ? "Register failed." : "Login failed.";
	if(status >= 500) return "Server error, please try again later.";
	return registerNew ? "Register failed (HTTP " + std::to_string(status) + ")." : "Login failed (HTTP " + std::to_string(status) + ").";
}

void verifySavedToken() {
	std::string tok;
	{
		std::lock_guard<std::mutex> lk(g_mutex);
		if(g_token.empty()) {
			g_state = State::LoggedOut;
			return;
		}
		g_state = State::Checking;
		tok = g_token;
	}
	std::thread([tok]() {
		OldPENet::HttpResponse r = OldPENet::httpRequest("GET", "/api/me", "", tok);
		std::lock_guard<std::mutex> lk(g_mutex);
		if(tok != g_token) return;
		if(r.status == 200 && OldPENet::jsonGetBool(r.body, "ok")) {
			std::string u = OldPENet::jsonGetString(r.body, "username");
			if(!u.empty()) g_username = u;
			g_state = State::LoggedIn;
			g_justLoggedIn = true;
			saveLocked();
		} else if(r.status == 401) {
			g_token.clear();
			g_state = State::LoggedOut;
			g_error = "Your login expired. Please log in again.";
			saveLocked();
		} else {
			// Network trouble: keep the token and let the player retry joining.
			g_state = State::LoggedIn;
			g_justLoggedIn = true;
			if(r.status == 0) g_info = "Offline? Could not verify login.";
		}
	}).detach();
}

void login(const std::string& user, const std::string& pass, bool registerNew) {
	{
		std::lock_guard<std::mutex> lk(g_mutex);
		if(g_state == State::LoggingIn) return;
		g_state = State::LoggingIn;
		g_error.clear();
		g_info.clear();
	}
	std::thread([user, pass, registerNew]() {
		std::string body = "{\"username\":\"" + OldPENet::jsonEscape(user) + "\",\"password\":\"" + OldPENet::jsonEscape(pass) + "\"}";
		OldPENet::HttpResponse r = OldPENet::httpRequest("POST", registerNew ? "/api/register" : "/api/login", body, "");
		std::lock_guard<std::mutex> lk(g_mutex);
		std::string tok = OldPENet::jsonGetString(r.body, "token");
		if(r.status == 200 && OldPENet::jsonGetBool(r.body, "ok") && !tok.empty()) {
			g_token = tok;
			std::string u = OldPENet::jsonGetString(r.body, "username");
			g_username = u.empty() ? user : u;
			g_state = State::LoggedIn;
			g_justLoggedIn = true;
			g_info = OldPENet::jsonGetBool(r.body, "kickedPrevious") ? "Logged in. Your other device was signed out." : "";
			saveLocked();
			ALOG("logged in as %s", g_username.c_str());
		} else {
			g_state = State::LoggedOut;
			g_error = translateError(r.status, OldPENet::jsonGetString(r.body, "error"), registerNew);
			ALOG("login failed %d %s", r.status, r.body.substr(0, 200).c_str());
		}
	}).detach();
}

void logout() {
	std::string tok;
	{
		std::lock_guard<std::mutex> lk(g_mutex);
		tok = g_token;
		g_token.clear();
		g_state = State::LoggedOut;
		g_error.clear();
		g_info.clear();
		saveLocked();
	}
	if(!tok.empty()) {
		std::thread([tok]() { OldPENet::httpRequest("POST", "/api/logout", "{}", tok); }).detach();
	}
}

void markTokenInvalid(const std::string& reason) {
	std::lock_guard<std::mutex> lk(g_mutex);
	g_token.clear();
	g_state = State::LoggedOut;
	g_error = reason;
	saveLocked();
}

bool pollJustLoggedIn() {
	std::lock_guard<std::mutex> lk(g_mutex);
	bool v = g_justLoggedIn;
	g_justLoggedIn = false;
	return v;
}

} // namespace OldPEAccount
