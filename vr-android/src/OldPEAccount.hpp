#pragma once
#include <string>

// Account state for the Android/VR client: same /api/login, /api/register, /api/me endpoints and
// bearer token as the website, persisted in the app's private storage.
namespace OldPEAccount {

enum class State { Unknown, Checking, LoggedOut, LoggingIn, LoggedIn };

void init(const std::string& dataDir);
State state();
std::string token();
std::string username();
// Human-readable (ASCII, MCPE font safe) message of the last failure, empty if none.
std::string lastError();
std::string lastInfo();
void setError(const std::string& msg);

void verifySavedToken(); // async, Unknown -> Checking -> LoggedIn/LoggedOut
void login(const std::string& user, const std::string& pass, bool registerNew); // async
void logout();
void markTokenInvalid(const std::string& reason);
// Must be called on the game thread each frame: applies finished async results.
// Returns true once when a login just succeeded.
bool pollJustLoggedIn();

} // namespace OldPEAccount
