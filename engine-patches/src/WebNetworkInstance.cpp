// Web-native transport replacing RakNet UDP/pthreads with JS-bridged WebRTC DataChannel / WebSocket.
#include <network/RakNetInstance.hpp>
#include <network/MinecraftPackets.hpp>
#include <network/NetEventCallback.hpp>
#include <network/Packet.hpp>
#include <GetTime.h>
#include <emscripten.h>
#include <deque>
#include <set>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <stdio.h>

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
uint64_t g_localGuid = 0x4F4C445045000001ULL; // "OLDPE\0\0\1", randomized on startup

EM_JS(void, js_oldpe_net_host, (int maxConnections), {
	if (typeof window !== 'undefined' && window.OldPENet && window.OldPENet.onHost) {
		window.OldPENet.onHost(maxConnections);
	}
});

EM_JS(void, js_oldpe_net_connect, (const char* addr, int port), {
	if (typeof window !== 'undefined' && window.OldPENet && window.OldPENet.onConnect) {
		window.OldPENet.onConnect(UTF8ToString(addr), port);
	}
});

EM_JS(void, js_oldpe_net_disconnect, (), {
	if (typeof window !== 'undefined' && window.OldPENet && window.OldPENet.onDisconnect) {
		window.OldPENet.onDisconnect();
	}
});

EM_JS(void, js_oldpe_net_close_peer, (uint32_t guidLo, uint32_t guidHi), {
	if (typeof window !== 'undefined' && window.OldPENet && window.OldPENet.onClosePeer) {
		window.OldPENet.onClosePeer(guidLo >>> 0, guidHi >>> 0);
	}
});

EM_JS(void, js_oldpe_net_send, (uint32_t guidLo, uint32_t guidHi, int broadcast, int reliable, const uint8_t* ptr, int len), {
	if (typeof window !== 'undefined' && window.OldPENet && window.OldPENet.onSend) {
		const copy = HEAPU8.slice(ptr, ptr + len);
		window.OldPENet.onSend(guidLo >>> 0, guidHi >>> 0, !!broadcast, !!reliable, copy);
	}
});

EM_JS(uint32_t, js_oldpe_random_u32, (), {
	return (Math.random() * 0xFFFFFFFF) >>> 0;
});

} // namespace

// Exported hooks callable from JS WebRTC/WebSocket layer:
extern "C" {

EMSCRIPTEN_KEEPALIVE
void oldpe_net_push_connect(uint32_t guidLo, uint32_t guidHi) {
	uint64_t g = ((uint64_t)guidHi << 32) | (uint64_t)guidLo;
	g_connectedPeers.insert(g);
	g_incomingEvents.push_back({WebNetEventType::ConnectedToHost, g, {}});
}

EMSCRIPTEN_KEEPALIVE
void oldpe_net_push_unable_to_connect() {
	g_incomingEvents.push_back({WebNetEventType::UnableToConnect, 0, {}});
}

EMSCRIPTEN_KEEPALIVE
void oldpe_net_push_new_client(uint32_t guidLo, uint32_t guidHi) {
	uint64_t g = ((uint64_t)guidHi << 32) | (uint64_t)guidLo;
	g_connectedPeers.insert(g);
	g_incomingEvents.push_back({WebNetEventType::NewClient, g, {}});
}

EMSCRIPTEN_KEEPALIVE
void oldpe_net_push_disconnect(uint32_t guidLo, uint32_t guidHi) {
	uint64_t g = ((uint64_t)guidHi << 32) | (uint64_t)guidLo;
	g_connectedPeers.erase(g);
	g_incomingEvents.push_back({WebNetEventType::Disconnected, g, {}});
}

EMSCRIPTEN_KEEPALIVE
void oldpe_net_push_packet(uint32_t guidLo, uint32_t guidHi, const uint8_t* data, int len) {
	if(!data || len <= 0) return;
	uint64_t g = ((uint64_t)guidHi << 32) | (uint64_t)guidLo;
	WebNetEvent ev;
	ev.type = WebNetEventType::PacketData;
	ev.guid = g;
	ev.data.assign(data, data + len);
	g_incomingEvents.push_back(std::move(ev));
}

} // extern "C"

namespace RakNet {

RakPeer::RakPeer() : _isProbablyBroken(0), active(false) {
	uint64_t hi = (uint64_t)js_oldpe_random_u32();
	uint64_t lo = (uint64_t)js_oldpe_random_u32();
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
	js_oldpe_net_disconnect();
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

ConnectionAttemptResult RakPeer::Connect(const char* host, unsigned short remotePort, const char*, int, void*, unsigned, unsigned, unsigned, TimeMS) {
	active = true;
	js_oldpe_net_connect(host ? host : "", (int)remotePort);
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

uint32_t RakPeer::Send(const char* data, const int length, PacketPriority, PacketReliability reliability, char, const AddressOrGUID systemIdentifier, bool broadcast, uint32_t) {
	if(!active || !data || length <= 0) return 0;
	if(g_connectedPeers.empty()) return 1; // Singleplayer host with no remote peers: skip JS crossing.
	bool reliable = (reliability != UNRELIABLE && reliability != UNRELIABLE_SEQUENCED);
	uint64_t targetGuid = systemIdentifier.rakNetGuid.g;
	uint32_t lo = (uint32_t)(targetGuid & 0xFFFFFFFFULL);
	uint32_t hi = (uint32_t)(targetGuid >> 32);
	js_oldpe_net_send(lo, hi, broadcast ? 1 : 0, reliable ? 1 : 0, (const uint8_t*)data, length);
	return 1;
}

void RakPeer::CloseConnection(const AddressOrGUID target, bool, unsigned char, PacketPriority) {
	uint64_t g = target.rakNetGuid.g;
	g_connectedPeers.erase(g);
	js_oldpe_net_close_peer((uint32_t)(g & 0xFFFFFFFFULL), (uint32_t)(g >> 32));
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

// ---- RakNetInstance implementation using WebNet events ----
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
	if(this->rakPeerInstance->IsActive()) {
		this->rakPeerInstance->Shutdown(0);
	}
	RakNet::SocketDescriptor sd((unsigned short)port, 0);
	this->rakPeerInstance->Startup((unsigned short)maxConnections, &sd, 1);
	this->_isServer = 1;
	this->isPingingHostsMaybe = 0;
	js_oldpe_net_host(maxConnections);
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
