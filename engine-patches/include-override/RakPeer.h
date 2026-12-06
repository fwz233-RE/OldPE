#ifndef __RAK_PEER_H
#define __RAK_PEER_H

#include <BitStream.h>
#include <PacketPriority.h>
#include <RakNetTypes.h>
#include <RakString.h>
#include <stdint.h>

namespace RakNet {

class RakPeer {
public:
	int _isProbablyBroken;

	RakPeer();
	virtual ~RakPeer();

	virtual StartupResult Startup(unsigned short maxConnections, SocketDescriptor* socketDescriptors, unsigned socketDescriptorCount, int threadPriority = -99999);
	virtual void Shutdown(unsigned int blockDuration, unsigned char orderingChannel = 0, PacketPriority disconnectionNotificationPriority = LOW_PRIORITY);
	virtual bool IsActive() const;
	virtual void SetMaximumIncomingConnections(unsigned short numberAllowed);
	virtual void SetTimeoutTime(TimeMS timeMS, const SystemAddress target);
	virtual void SetOccasionalPing(bool doPing);
	virtual void SetOfflinePingResponse(const char* data, const unsigned int length);
	virtual ConnectionAttemptResult Connect(const char* host, unsigned short remotePort, const char* passwordData, int passwordDataLength, void* publicKey = 0, unsigned connectionSocketIndex = 0, unsigned sendConnectionAttemptCount = 12, unsigned timeBetweenSendConnectionAttemptMS = 500, TimeMS timeoutTime = 0);
	virtual bool Ping(const char* host, unsigned short remotePort, bool onlyReplyOnAcceptingConnections, unsigned connectionSocketIndex = 0);
	virtual unsigned short NumberOfConnections() const;
	virtual const RakNetGUID& GetMyGUID() const;
	virtual uint32_t Send(const BitStream* bitStream, PacketPriority priority, PacketReliability reliability, char orderingChannel, const AddressOrGUID systemIdentifier, bool broadcast, uint32_t forceReceiptNumber = 0);
	virtual uint32_t Send(const char* data, const int length, PacketPriority priority, PacketReliability reliability, char orderingChannel, const AddressOrGUID systemIdentifier, bool broadcast, uint32_t forceReceiptNumber = 0);
	virtual void CloseConnection(const AddressOrGUID target, bool sendDisconnectionNotification, unsigned char orderingChannel = 0, PacketPriority disconnectionNotificationPriority = LOW_PRIORITY);
	virtual Packet* Receive();
	virtual void DeallocatePacket(Packet* packet);

private:
	bool active;
	RakNetGUID myGuid;
};

class RakPeerInterface {
public:
	static RakPeer* GetInstance();
	static void DestroyInstance(RakPeer* i);
};

} // namespace RakNet

#endif
