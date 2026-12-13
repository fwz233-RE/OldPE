// Native transport for the OldPE Android/VR client: the same RakPeer shim as WebNetworkInstance.cpp,
// but the browser WebSocket bridge is replaced by a native WebSocket to serve.mjs (/ws?token=...).
// Wire format is identical to the web client: binary frames carry raw MCPE packets, text frames carry
// JSON control messages (connected / pong / kicked / disconnected).
#include <network/RakNetInstance.hpp>
#include <network/MinecraftPackets.hpp>
#include <network/NetEventCallback.hpp>
#include <network/Packet.hpp>
#include <GetTime.h>
#include <deque>
#include <set>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <stdio.h>
#include <time.h>
#include <random>
#include <android/log.h>

#include "OldPENet.hpp"
#include "OldPEAccount.hpp"
#include "VrVoice.hpp"
#include "WebOverlayUI.hpp"

#define NLOG(...) __android_log_print(ANDROID_LOG_INFO, "OldPENetInst", __VA_ARGS__)

namespace {

enum class WebNetEventType {
	ConnectedToHost,
	UnableToConnect,
	NewClient,
	Disconnected,
	PacketData
};

struct WebNetEvent {
	WebNetEventType type;
	uint64_t guid;
	std::vector<uint8_t> data;
};

std::deque<WebNetEvent> g_incomingEvents;
std::set<uint64_t> g_connectedPeers;
uint64_t g_localGuid = 0x4F4C445045000001ULL;
uint64_t g_serverGuid = 1;
bool g_wsWanted = false;
bool g_wsGameConnected = false;
double g_lastPingSentMs = 0.0;
double g_lastStatsMs = 0.0;
uint64_t g_rxBytes = 0, g_txBytes = 0;
int g_pingMs = -1;
std::string g_lastKickReason;

double nowMs() {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

uint32_t randomU32() {
	static std::mt19937 rng((uint32_t)std::random_device{}());
	return rng();
}

void closeGameWs() {
	g_wsWanted = false;
	g_wsGameConnected = false;
	OldPENet::wsClose();
	VrVoice::disconnect();
	WebOverlayUI::setNetStats(false, -1, 0, 0);
}

void pumpWebSocket() {
	OldPENet::WsEvent ev;
	while(OldPENet::wsPollEvent(ev)) {
		if(!g_wsWanted) continue;
		switch(ev.type) {
			case OldPENet::WsEventType::Open:
				NLOG("websocket open, waiting for bridge");
				break;
			case OldPENet::WsEventType::Text: {
				std::string type = OldPENet::jsonGetString(ev.text, "type");
				if(type == "connected") {
					uint32_t lo = (uint32_t)OldPENet::jsonGetNumber(ev.text, "guidLo", 1);
					uint32_t hi = (uint32_t)OldPENet::jsonGetNumber(ev.text, "guidHi", 0);
					if(!lo && !hi) lo = 1;
					g_serverGuid = ((uint64_t)hi << 32) | lo;
					g_wsGameConnected = true;
					g_connectedPeers.insert(g_serverGuid);
					g_incomingEvents.push_back({WebNetEventType::ConnectedToHost, g_serverGuid, {}});
					g_lastPingSentMs = 0.0;
					VrVoice::connect(OldPEAccount::token());
					NLOG("bridge connected");
				} else if(type == "pong") {
					double t = OldPENet::jsonGetNumber(ev.text, "t", 0.0);
					if(t > 0.0) {
						int p = (int)(nowMs() - t + 0.5);
						g_pingMs = p < 1 ? 1 : p;
					}
				} else if(type == "kicked") {
					// Token invalid / banned / signed in elsewhere: same as the web client, back to login.
					g_lastKickReason = "Signed out: this account logged in elsewhere or the login expired.";
					OldPEAccount::markTokenInvalid(g_lastKickReason);
					bool wasConn = g_wsGameConnected;
					closeGameWs();
					g_connectedPeers.erase(g_serverGuid);
					g_incomingEvents.push_back({wasConn ? WebNetEventType::Disconnected : WebNetEventType::UnableToConnect, g_serverGuid, {}});
				} else if(type == "disconnected") {
					bool wasConn = g_wsGameConnected;
					closeGameWs();
					g_connectedPeers.erase(g_serverGuid);
					g_incomingEvents.push_back({wasConn ? WebNetEventType::Disconnected : WebNetEventType::UnableToConnect, g_serverGuid, {}});
				}
				break;
			}
			case OldPENet::WsEventType::Binary:
				if(!ev.data.empty()) {
					g_rxBytes += ev.data.size();
					WebNetEvent e;
					e.type = WebNetEventType::PacketData;
					e.guid = g_serverGuid;
					e.data = std::move(ev.data);
					g_incomingEvents.push_back(std::move(e));
				}
				break;
			case OldPENet::WsEventType::Closed: {
				NLOG("websocket closed: %s", ev.text.c_str());
				bool wasConn = g_wsGameConnected;
				g_wsWanted = false;
				g_wsGameConnected = false;
				g_connectedPeers.erase(g_serverGuid);
				g_incomingEvents.push_back({wasConn ? WebNetEventType::Disconnected : WebNetEventType::UnableToConnect, g_serverGuid, {}});
				WebOverlayUI::setNetStats(false, -1, 0, 0);
				break;
			}
		}
	}
	if(g_wsGameConnected) {
		double now = nowMs();
		if(now - g_lastPingSentMs > 3000.0) {
			g_lastPingSentMs = now;
			char buf[96];
			snprintf(buf, sizeof(buf), "{\"type\":\"ping\",\"t\":%.0f}", now);
			OldPENet::wsSendText(buf);
		}
		if(now - g_lastStatsMs > 1000.0) {
			double dt = (g_lastStatsMs > 0.0) ? (now - g_lastStatsMs) / 1000.0 : 1.0;
			g_lastStatsMs = now;
			WebOverlayUI::setNetStats(true, g_pingMs, (int)(g_rxBytes / dt), (int)(g_txBytes / dt));
			g_rxBytes = 0;
			g_txBytes = 0;
		}
	}
}

} // namespace

std::string oldpe_android_last_kick_reason() {
	return g_lastKickReason;
}

namespace RakNet {

RakPeer::RakPeer() : _isProbablyBroken(0), active(false) {
	uint64_t hi = (uint64_t)randomU32();
	uint64_t lo = (uint64_t)randomU32();
	g_localGuid = (hi << 32) | (lo ? lo : 1);
	myGuid.g = g_localGuid;
}

RakPeer::~RakPeer() {
	Shutdown(0);
}

StartupResult RakPeer::Startup(unsigned short, SocketDescriptor*, unsigned, int) {
	active = true;
	return RAKNET_STARTED;
}

void RakPeer::Shutdown(unsigned int, unsigned char, PacketPriority) {
	active = false;
	g_connectedPeers.clear();
	g_incomingEvents.clear();
	closeGameWs();
}

bool RakPeer::IsActive() const {
	return active;
}

void RakPeer::SetMaximumIncomingConnections(unsigned short) {
}

void RakPeer::SetTimeoutTime(TimeMS, const SystemAddress) {
}

void RakPeer::SetOccasionalPing(bool) {
}

void RakPeer::SetOfflinePingResponse(const char*, const unsigned int) {
}

ConnectionAttemptResult RakPeer::Connect(const char*, unsigned short, const char*, int, void*, unsigned, unsigned, unsigned, TimeMS) {
	active = true;
	closeGameWs();
	g_lastKickReason.clear();
	std::string tok = OldPEAccount::token();
	if(tok.empty()) {
		g_incomingEvents.push_back({WebNetEventType::UnableToConnect, 0, {}});
		return CONNECTION_ATTEMPT_STARTED;
	}
	g_wsWanted = true;
	g_wsGameConnected = false;
	g_pingMs = -1;
	g_rxBytes = g_txBytes = 0;
	g_lastStatsMs = 0.0;
	OldPENet::wsConnect("/ws?token=" + OldPENet::urlEncode(tok) + "&client=vr-android");
	return CONNECTION_ATTEMPT_STARTED;
}

bool RakPeer::Ping(const char*, unsigned short, bool, unsigned) {
	return false;
}

unsigned short RakPeer::NumberOfConnections() const {
	return (unsigned short)g_connectedPeers.size();
}

const RakNetGUID& RakPeer::GetMyGUID() const {
	return myGuid;
}

uint32_t RakPeer::Send(const BitStream* bitStream, PacketPriority priority, PacketReliability reliability, char orderingChannel, const AddressOrGUID systemIdentifier, bool broadcast, uint32_t forceReceiptNumber) {
	if(!bitStream || bitStream->GetNumberOfBytesUsed() == 0) return 0;
	return Send((const char*)bitStream->GetData(), (int)bitStream->GetNumberOfBytesUsed(), priority, reliability, orderingChannel, systemIdentifier, broadcast, forceReceiptNumber);
}

uint32_t RakPeer::Send(const char* data, const int length, PacketPriority, PacketReliability, char, const AddressOrGUID, bool, uint32_t) {
	if(!active || !data || length <= 0) return 0;
	if(!g_wsGameConnected) return 1;
	if(OldPENet::wsSendBinary((const uint8_t*)data, (size_t)length)) {
		g_txBytes += (uint64_t)length;
	}
	return 1;
}

void RakPeer::CloseConnection(const AddressOrGUID target, bool, unsigned char, PacketPriority) {
	g_connectedPeers.erase(target.rakNetGuid.g);
}

Packet* RakPeer::Receive() {
	return nullptr;
}

void RakPeer::DeallocatePacket(Packet*) {
}

RakPeer* RakPeerInterface::GetInstance() {
	return new RakPeer();
}

void RakPeerInterface::DestroyInstance(RakPeer* i) {
	delete i;
}

class SocketLayer {
public:
	static const char* DomainNameToIP(const char* domainName);
};

const char* SocketLayer::DomainNameToIP(const char* domainName) {
	return domainName ? domainName : "127.0.0.1";
}

} // namespace RakNet

RakNetInstance::RakNetInstance() {
	this->rakPeerInstance = RakNet::RakPeerInterface::GetInstance();
	this->_isServer = 0;
	this->loggedIn = 0;
	this->isPingingHostsMaybe = 0;
}

RakNetInstance::~RakNetInstance() {
	if(this->rakPeerInstance) {
		this->rakPeerInstance->Shutdown(0);
		RakNet::RakPeerInterface::DestroyInstance(this->rakPeerInstance);
		this->rakPeerInstance = 0;
	}
}

int32_t RakNetInstance::handleUnconnectedPong(const RakNet::RakString&, const RakNet::Packet*, const char_t*, bool_t) {
	return -1;
}

bool_t RakNetInstance::host(const std::string&, int32_t port, int32_t maxConnections) {
	// Local single player: no remote peers are ever accepted on Android.
	if(this->rakPeerInstance->IsActive()) {
		this->rakPeerInstance->Shutdown(0);
	}
	RakNet::SocketDescriptor sd((unsigned short)port, 0);
	this->rakPeerInstance->Startup((unsigned short)maxConnections, &sd, 1);
	this->_isServer = 1;
	this->isPingingHostsMaybe = 0;
	return 1;
}

bool_t RakNetInstance::connect(const char_t* host, int32_t port) {
	this->loggedIn = 0;
	if(this->rakPeerInstance->IsActive()) {
		this->rakPeerInstance->Shutdown(0);
	}
	RakNet::SocketDescriptor sd(0, 0);
	this->rakPeerInstance->Startup(4, &sd, 1);
	this->_isServer = 0;
	this->isPingingHostsMaybe = 0;
	return this->rakPeerInstance->Connect(host, (unsigned short)port, 0, 0) == RakNet::CONNECTION_ATTEMPT_STARTED;
}

void RakNetInstance::setIsLoggedIn(bool_t v) {
	this->loggedIn = v;
}

void RakNetInstance::pingForHosts(int32_t) {
	this->isPingingHostsMaybe = 0;
}

void RakNetInstance::stopPingForHosts() {
	this->isPingingHostsMaybe = 0;
}

std::vector<PingedCompatibleServer>* RakNetInstance::getServerList() {
	return &this->serverList;
}

void RakNetInstance::clearServerList() {
	this->serverList.clear();
}

void RakNetInstance::disconnect() {
	if(this->rakPeerInstance && this->rakPeerInstance->IsActive()) {
		this->rakPeerInstance->Shutdown(0);
	}
	this->loggedIn = 0;
	this->_isServer = 0;
	this->isPingingHostsMaybe = 0;
}

void RakNetInstance::announceServer(const std::string&) {
}

RakNet::RakPeer* RakNetInstance::getPeer() {
	return this->rakPeerInstance;
}

bool_t RakNetInstance::isMyLocalGuid(const RakNet::RakNetGUID& g) {
	if(this->rakPeerInstance && this->rakPeerInstance->IsActive()) {
		return this->rakPeerInstance->GetMyGUID() == g;
	}
	return 1;
}

void RakNetInstance::runEvents(NetEventCallback* cb) {
	pumpWebSocket();
	while(!g_incomingEvents.empty()) {
		WebNetEvent ev = std::move(g_incomingEvents.front());
		g_incomingEvents.pop_front();
		if(!cb) continue;

		RakNet::RakNetGUID guid;
		guid.g = ev.guid;

		switch(ev.type) {
			case WebNetEventType::ConnectedToHost:
				this->field_8 = guid;
				cb->onConnect(guid);
				break;
			case WebNetEventType::UnableToConnect:
				cb->onUnableToConnect();
				break;
			case WebNetEventType::NewClient:
				cb->onNewClient(guid);
				break;
			case WebNetEventType::Disconnected:
				cb->onDisconnect(guid);
				break;
			case WebNetEventType::PacketData:
				if(!ev.data.empty()) {
					int pid = ev.data[0];
					if(pid > 128) {
						if(pid - 129 <= 3 || (this->_isServer && cb->allowIncomingPacketId(guid, pid - 129)) || this->loggedIn) {
							RakNet::BitStream bs(ev.data.data() + 1, (unsigned int)(ev.data.size() - 1), false);
							Packet* packet = MinecraftPackets::createPacket(pid);
							if(packet) {
								packet->read(&bs);
								packet->handle(guid, cb);
								delete packet;
							}
						}
					}
				}
				break;
		}
	}
}

void RakNetInstance::send(Packet& pkt) {
	RakNet::BitStream bs;
	pkt.write(&bs);
	if(this->_isServer) {
		this->rakPeerInstance->Send(&bs, pkt.packetPriority, pkt.packetReliability, 0, RakNet::UNASSIGNED_SYSTEM_ADDRESS, true, 0);
	} else {
		this->rakPeerInstance->Send(&bs, pkt.packetPriority, pkt.packetReliability, 0, RakNet::AddressOrGUID(this->field_8), false, 0);
	}
}

void RakNetInstance::send(const RakNet::RakNetGUID& guid, Packet& pkt) {
	RakNet::BitStream bs;
	pkt.write(&bs);
	this->rakPeerInstance->Send(&bs, pkt.packetPriority, pkt.packetReliability, 0, RakNet::AddressOrGUID(guid), false, 0);
}

void RakNetInstance::send(Packet* pkt) {
	if(pkt) {
		this->send(*pkt);
		delete pkt;
	}
}

void RakNetInstance::send(const RakNet::RakNetGUID& guid, Packet* pkt) {
	if(pkt) {
		this->send(guid, *pkt);
		delete pkt;
	}
}

bool_t RakNetInstance::isProbablyBroken() {
	return this->rakPeerInstance ? (this->rakPeerInstance->_isProbablyBroken < -100) : 0;
}

void RakNetInstance::resetIsBroken() {
	if(this->rakPeerInstance) this->rakPeerInstance->_isProbablyBroken = 0;
}
