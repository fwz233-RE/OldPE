#include "OldPENet.hpp"

#include <android/log.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <random>
#include <thread>

#define NLOG(...) __android_log_print(ANDROID_LOG_INFO, "OldPENet", __VA_ARGS__)

namespace OldPENet {

#ifndef OLDPE_DEFAULT_SERVER_HOST
#define OLDPE_DEFAULT_SERVER_HOST "127.0.0.1"
#endif
#ifndef OLDPE_DEFAULT_SERVER_PORT
#define OLDPE_DEFAULT_SERVER_PORT 80
#endif

static ServerAddress g_server = {OLDPE_DEFAULT_SERVER_HOST, OLDPE_DEFAULT_SERVER_PORT};
static std::mutex g_serverMutex;

const ServerAddress& server() {
	return g_server;
}

void setServer(const std::string& hostPort) {
	std::lock_guard<std::mutex> lk(g_serverMutex);
	std::string s = hostPort;
	while(!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '/')) s.pop_back();
	size_t p = s.find("://");
	if(p != std::string::npos) s = s.substr(p + 3);
	size_t slash = s.find('/');
	if(slash != std::string::npos) s = s.substr(0, slash);
	if(s.empty()) return;
	size_t colon = s.rfind(':');
	if(colon != std::string::npos) {
		g_server.host = s.substr(0, colon);
		g_server.port = atoi(s.c_str() + colon + 1);
		if(g_server.port <= 0) g_server.port = 80;
	} else {
		g_server.host = s;
		g_server.port = 80;
	}
}

static uint32_t randomU32() {
	static std::mt19937 rng((uint32_t)std::random_device{}() ^ (uint32_t)time(nullptr));
	static std::mutex m;
	std::lock_guard<std::mutex> lk(m);
	return rng();
}

static int connectTcp(const std::string& host, int port, int timeoutMs) {
	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	struct addrinfo* res = nullptr;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", port);
	if(getaddrinfo(host.c_str(), portStr, &hints, &res) != 0 || !res) {
		NLOG("getaddrinfo failed for %s", host.c_str());
		return -1;
	}
	int fd = -1;
	for(struct addrinfo* ai = res; ai; ai = ai->ai_next) {
		fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
		if(fd < 0) continue;
		int flags = fcntl(fd, F_GETFL, 0);
		fcntl(fd, F_SETFL, flags | O_NONBLOCK);
		int rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
		if(rc < 0 && errno == EINPROGRESS) {
			fd_set wfds;
			FD_ZERO(&wfds);
			FD_SET(fd, &wfds);
			struct timeval tv;
			tv.tv_sec = timeoutMs / 1000;
			tv.tv_usec = (timeoutMs % 1000) * 1000;
			rc = select(fd + 1, nullptr, &wfds, nullptr, &tv);
			if(rc > 0) {
				int err = 0;
				socklen_t len = sizeof(err);
				getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
				rc = (err == 0) ? 0 : -1;
			} else {
				rc = -1;
			}
		}
		if(rc == 0) {
			fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
			int one = 1;
			setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
			break;
		}
		close(fd);
		fd = -1;
	}
	freeaddrinfo(res);
	return fd;
}

static void setTimeouts(int fd, int recvMs, int sendMs) {
	struct timeval tv;
	tv.tv_sec = recvMs / 1000;
	tv.tv_usec = (recvMs % 1000) * 1000;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	tv.tv_sec = sendMs / 1000;
	tv.tv_usec = (sendMs % 1000) * 1000;
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static bool sendAll(int fd, const void* data, size_t len) {
	const uint8_t* p = (const uint8_t*)data;
	while(len > 0) {
		ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
		if(n < 0) {
			if(errno == EINTR) continue;
			return false;
		}
		p += n;
		len -= (size_t)n;
	}
	return true;
}

static bool recvAll(int fd, void* data, size_t len) {
	uint8_t* p = (uint8_t*)data;
	while(len > 0) {
		ssize_t n = recv(fd, p, len, 0);
		if(n == 0) return false;
		if(n < 0) {
			if(errno == EINTR) continue;
			return false;
		}
		p += n;
		len -= (size_t)n;
	}
	return true;
}

static std::string hostHeader() {
	const ServerAddress& s = server();
	if(s.port == 80) return s.host;
	return s.host + ":" + std::to_string(s.port);
}

static std::string toLower(std::string s) {
	for(auto& c : s) c = (char)tolower((unsigned char)c);
	return s;
}

HttpResponse httpRequest(const std::string& method, const std::string& path, const std::string& jsonBody, const std::string& bearerToken) {
	HttpResponse out;
	ServerAddress s;
	{
		std::lock_guard<std::mutex> lk(g_serverMutex);
		s = g_server;
	}
	int fd = connectTcp(s.host, s.port, 8000);
	if(fd < 0) return out;
	setTimeouts(fd, 12000, 8000);
	std::string req = method + " " + path + " HTTP/1.1\r\n";
	req += "Host: " + hostHeader() + "\r\n";
	req += "User-Agent: OldPE-VR/1.0 (Android)\r\n";
	req += "Accept: application/json\r\n";
	req += "Connection: close\r\n";
	if(!bearerToken.empty()) req += "Authorization: Bearer " + bearerToken + "\r\n";
	if(method != "GET") {
		req += "Content-Type: application/json\r\n";
		req += "Content-Length: " + std::to_string(jsonBody.size()) + "\r\n";
	}
	req += "\r\n";
	if(method != "GET") req += jsonBody;
	if(!sendAll(fd, req.data(), req.size())) {
		close(fd);
		return out;
	}
	std::string raw;
	char buf[8192];
	for(;;) {
		ssize_t n = recv(fd, buf, sizeof(buf), 0);
		if(n < 0 && errno == EINTR) continue;
		if(n <= 0) break;
		raw.append(buf, (size_t)n);
		if(raw.size() > 4 * 1024 * 1024) break;
	}
	close(fd);
	size_t hdrEnd = raw.find("\r\n\r\n");
	if(hdrEnd == std::string::npos) return out;
	std::string head = raw.substr(0, hdrEnd);
	std::string body = raw.substr(hdrEnd + 4);
	size_t sp = head.find(' ');
	if(sp == std::string::npos) return out;
	out.status = atoi(head.c_str() + sp + 1);
	if(toLower(head).find("transfer-encoding: chunked") != std::string::npos) {
		std::string decoded;
		size_t pos = 0;
		while(pos < body.size()) {
			size_t le = body.find("\r\n", pos);
			if(le == std::string::npos) break;
			long sz = strtol(body.substr(pos, le - pos).c_str(), nullptr, 16);
			if(sz <= 0) break;
			pos = le + 2;
			if(pos + (size_t)sz > body.size()) break;
			decoded.append(body, pos, (size_t)sz);
			pos += (size_t)sz + 2;
		}
		body = decoded;
	}
	out.body = body;
	return out;
}

// ---------------- WebSocket ----------------
namespace {
struct WsConn {
	int fd = -1;
	std::mutex sendMtx;
	std::condition_variable sendCv;
	std::deque<std::vector<uint8_t>> outbox;
	size_t outboxBytes = 0;
	bool closing = false;
	explicit WsConn(int s) : fd(s) {}
	~WsConn() {
		if(fd >= 0) {
			::shutdown(fd, SHUT_RDWR);
			::close(fd);
		}
	}
};

struct WsState {
	std::mutex mutex;      // guards queue, conn, gen
	std::deque<WsEvent> queue;
	std::shared_ptr<WsConn> conn;
	uint32_t gen = 0;
	bool open = false;
};
WsState g_ws;
WsState g_voiceWs;

void pushEvent(WsState* st, uint32_t gen, WsEvent&& ev) {
	std::lock_guard<std::mutex> lk(st->mutex);
	if(gen != st->gen) return;
	if(st->queue.size() > 512) st->queue.pop_front();
	st->queue.push_back(std::move(ev));
}

std::vector<uint8_t> buildMaskedFrame(uint8_t opcode, const uint8_t* data, size_t len) {
	uint8_t hdr[14];
	size_t h = 0;
	hdr[h++] = 0x80 | opcode;
	if(len < 126) {
		hdr[h++] = 0x80 | (uint8_t)len;
	} else if(len < 65536) {
		hdr[h++] = 0x80 | 126;
		hdr[h++] = (uint8_t)(len >> 8);
		hdr[h++] = (uint8_t)len;
	} else {
		hdr[h++] = 0x80 | 127;
		for(int i = 7; i >= 0; --i) hdr[h++] = (uint8_t)((uint64_t)len >> (i * 8));
	}
	uint32_t mk = randomU32();
	uint8_t mask[4] = {(uint8_t)mk, (uint8_t)(mk >> 8), (uint8_t)(mk >> 16), (uint8_t)(mk >> 24)};
	memcpy(hdr + h, mask, 4);
	h += 4;
	std::vector<uint8_t> frame(h + len);
	memcpy(frame.data(), hdr, h);
	for(size_t i = 0; i < len; ++i) frame[h + i] = data[i] ^ mask[i & 3];
	return frame;
}

bool enqueueFrame(const std::shared_ptr<WsConn>& conn, uint8_t opcode, const uint8_t* data, size_t len) {
	if(!conn) return false;
	std::vector<uint8_t> frame = buildMaskedFrame(opcode, data, len);
	size_t fsz = frame.size();
	std::lock_guard<std::mutex> lk(conn->sendMtx);
	if(conn->closing) return false;
	if(conn->outboxBytes + fsz > 4u * 1024u * 1024u) {
		conn->closing = true;
		::shutdown(conn->fd, SHUT_RDWR);
		conn->sendCv.notify_all();
		return false;
	}
	conn->outboxBytes += fsz;
	conn->outbox.push_back(std::move(frame));
	conn->sendCv.notify_one();
	return true;
}

void writerThread(std::shared_ptr<WsConn> conn) {
	for(;;) {
		std::vector<uint8_t> frame;
		{
			std::unique_lock<std::mutex> lk(conn->sendMtx);
			conn->sendCv.wait(lk, [&]() { return conn->closing || !conn->outbox.empty(); });
			if(conn->outbox.empty()) break;
			frame = std::move(conn->outbox.front());
			conn->outbox.pop_front();
			conn->outboxBytes -= frame.size();
		}
		if(!sendAll(conn->fd, frame.data(), frame.size())) {
			std::lock_guard<std::mutex> lk(conn->sendMtx);
			conn->closing = true;
			conn->outbox.clear();
			conn->outboxBytes = 0;
			::shutdown(conn->fd, SHUT_RDWR);
			break;
		}
	}
}

void readerThread(WsState* st, uint32_t gen, std::string pathAndQuery) {
	ServerAddress s;
	{
		std::lock_guard<std::mutex> lk(g_serverMutex);
		s = g_server;
	}
	int fd = connectTcp(s.host, s.port, 8000);
	if(fd < 0) {
		pushEvent(st, gen, WsEvent{WsEventType::Closed, "connect_failed", {}});
		return;
	}
	setTimeouts(fd, 10000, 5000);
	uint8_t keyRaw[16];
	for(int i = 0; i < 16; i += 4) {
		uint32_t r = randomU32();
		memcpy(keyRaw + i, &r, 4);
	}
	static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string key;
	for(int i = 0; i < 16; i += 3) {
		uint32_t v = (uint32_t)keyRaw[i] << 16;
		if(i + 1 < 16) v |= (uint32_t)keyRaw[i + 1] << 8;
		if(i + 2 < 16) v |= keyRaw[i + 2];
		key += b64[(v >> 18) & 63];
		key += b64[(v >> 12) & 63];
		key += (i + 1 < 16) ? b64[(v >> 6) & 63] : '=';
		key += (i + 2 < 16) ? b64[v & 63] : '=';
	}
	std::string req = "GET " + pathAndQuery + " HTTP/1.1\r\n";
	req += "Host: " + hostHeader() + "\r\n";
	req += "Upgrade: websocket\r\nConnection: Upgrade\r\n";
	req += "Sec-WebSocket-Key: " + key + "\r\n";
	req += "Sec-WebSocket-Version: 13\r\n";
	req += "Origin: http://" + hostHeader() + "\r\n";
	req += "User-Agent: OldPE-VR/1.0 (Android)\r\n\r\n";
	if(!sendAll(fd, req.data(), req.size())) {
		close(fd);
		pushEvent(st, gen, WsEvent{WsEventType::Closed, "handshake_send_failed", {}});
		return;
	}
	std::string resp;
	char c;
	while(resp.size() < 8192) {
		ssize_t n = recv(fd, &c, 1, 0);
		if(n <= 0) break;
		resp += c;
		if(resp.size() >= 4 && resp.compare(resp.size() - 4, 4, "\r\n\r\n") == 0) break;
	}
	if(resp.find(" 101") == std::string::npos) {
		NLOG("ws handshake failed: %s", resp.substr(0, 120).c_str());
		close(fd);
		pushEvent(st, gen, WsEvent{WsEventType::Closed, "handshake_failed", {}});
		return;
	}
	// Long receive timeout guards against dead links while allowing quiet voice intervals (15s ping keeps alive).
	setTimeouts(fd, 45000, 5000);
	auto conn = std::make_shared<WsConn>(fd);
	{
		std::lock_guard<std::mutex> lk(st->mutex);
		if(gen != st->gen) {
			return;
		}
		st->conn = conn;
		st->open = true;
		st->queue.push_back(WsEvent{WsEventType::Open, "", {}});
	}
	std::thread(writerThread, conn).detach();

	std::vector<uint8_t> msg;
	uint8_t msgOpcode = 0;
	std::string closeReason = "closed";
	for(;;) {
		uint8_t h2[2];
		if(!recvAll(fd, h2, 2)) break;
		bool fin = (h2[0] & 0x80) != 0;
		uint8_t opcode = h2[0] & 0x0F;
		bool masked = (h2[1] & 0x80) != 0;
		uint64_t len = h2[1] & 0x7F;
		if(len == 126) {
			uint8_t e[2];
			if(!recvAll(fd, e, 2)) break;
			len = ((uint64_t)e[0] << 8) | e[1];
		} else if(len == 127) {
			uint8_t e[8];
			if(!recvAll(fd, e, 8)) break;
			len = 0;
			for(int i = 0; i < 8; ++i) len = (len << 8) | e[i];
		}
		if(len > 32ull * 1024 * 1024) {
			closeReason = "frame_too_big";
			break;
		}
		uint8_t mask[4] = {0, 0, 0, 0};
		if(masked && !recvAll(fd, mask, 4)) break;
		std::vector<uint8_t> payload((size_t)len);
		if(len && !recvAll(fd, payload.data(), (size_t)len)) break;
		if(masked) {
			for(size_t i = 0; i < payload.size(); ++i) payload[i] ^= mask[i & 3];
		}
		if(opcode == 0x8) {
			closeReason = "server_close";
			enqueueFrame(conn, 0x8, payload.data(), payload.size() >= 2 ? 2 : 0);
			break;
		}
		if(opcode == 0x9) {
			enqueueFrame(conn, 0xA, payload.data(), payload.size());
			continue;
		}
		if(opcode == 0xA) continue;
		if(opcode == 0x1 || opcode == 0x2) {
			msg = std::move(payload);
			msgOpcode = opcode;
		} else if(opcode == 0x0) {
			msg.insert(msg.end(), payload.begin(), payload.end());
		} else {
			continue;
		}
		if(!fin) continue;
		if(msgOpcode == 0x1) {
			pushEvent(st, gen, WsEvent{WsEventType::Text, std::string(msg.begin(), msg.end()), {}});
		} else {
			WsEvent ev{WsEventType::Binary, "", {}};
			ev.data = std::move(msg);
			pushEvent(st, gen, std::move(ev));
		}
		msg.clear();
	}
	{
		std::lock_guard<std::mutex> lk(conn->sendMtx);
		conn->closing = true;
		conn->sendCv.notify_all();
	}
	::shutdown(fd, SHUT_RDWR);
	{
		std::lock_guard<std::mutex> lk(st->mutex);
		if(gen == st->gen) {
			st->open = false;
			st->conn.reset();
			st->queue.push_back(WsEvent{WsEventType::Closed, closeReason, {}});
		}
	}
}

void wsCloseImpl(WsState& st) {
	std::shared_ptr<WsConn> conn;
	{
		std::lock_guard<std::mutex> lk(st.mutex);
		++st.gen;
		conn = std::move(st.conn);
		st.open = false;
		st.queue.clear();
	}
	if(conn) {
		uint8_t code[2] = {0x03, 0xE8};
		enqueueFrame(conn, 0x8, code, 2);
		{
			std::lock_guard<std::mutex> lk(conn->sendMtx);
			conn->closing = true;
			conn->sendCv.notify_all();
		}
		// Unblock readerThread's recv() immediately while letting writerThread flush the close frame.
		::shutdown(conn->fd, SHUT_RD);
	}
}

void wsConnectImpl(WsState& st, const std::string& pathAndQuery) {
	wsCloseImpl(st);
	uint32_t gen;
	{
		std::lock_guard<std::mutex> lk(st.mutex);
		gen = ++st.gen;
		st.queue.clear();
	}
	std::thread(readerThread, &st, gen, pathAndQuery).detach();
}

bool wsIsOpenImpl(WsState& st) {
	std::lock_guard<std::mutex> lk(st.mutex);
	return st.open;
}

bool wsSendImpl(WsState& st, uint8_t opcode, const uint8_t* data, size_t len) {
	std::shared_ptr<WsConn> conn;
	{
		std::lock_guard<std::mutex> lk(st.mutex);
		if(!st.open || !st.conn) return false;
		conn = st.conn;
	}
	return enqueueFrame(conn, opcode, data, len);
}

bool wsPollEventImpl(WsState& st, WsEvent& out) {
	std::lock_guard<std::mutex> lk(st.mutex);
	if(st.queue.empty()) return false;
	out = std::move(st.queue.front());
	st.queue.pop_front();
	return true;
}
} // namespace

void wsConnect(const std::string& pathAndQuery) { wsConnectImpl(g_ws, pathAndQuery); }
void wsClose() { wsCloseImpl(g_ws); }
bool wsIsOpen() { return wsIsOpenImpl(g_ws); }
bool wsSendBinary(const uint8_t* data, size_t len) { return wsSendImpl(g_ws, 0x2, data, len); }
bool wsSendText(const std::string& text) { return wsSendImpl(g_ws, 0x1, (const uint8_t*)text.data(), text.size()); }
bool wsPollEvent(WsEvent& out) { return wsPollEventImpl(g_ws, out); }

void voiceWsConnect(const std::string& pathAndQuery) { wsConnectImpl(g_voiceWs, pathAndQuery); }
void voiceWsClose() { wsCloseImpl(g_voiceWs); }
bool voiceWsIsOpen() { return wsIsOpenImpl(g_voiceWs); }
bool voiceWsSendBinary(const uint8_t* data, size_t len) { return wsSendImpl(g_voiceWs, 0x2, data, len); }
bool voiceWsSendText(const std::string& text) { return wsSendImpl(g_voiceWs, 0x1, (const uint8_t*)text.data(), text.size()); }
bool voiceWsPollEvent(WsEvent& out) { return wsPollEventImpl(g_voiceWs, out); }

// ---------------- helpers ----------------
std::string urlEncode(const std::string& s) {
	static const char* hex = "0123456789ABCDEF";
	std::string o;
	for(unsigned char c : s) {
		if(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
			o += (char)c;
		} else {
			o += '%';
			o += hex[c >> 4];
			o += hex[c & 15];
		}
	}
	return o;
}

static size_t findKey(const std::string& json, const std::string& key) {
	std::string pat = "\"" + key + "\"";
	size_t p = json.find(pat);
	if(p == std::string::npos) return p;
	p = json.find(':', p + pat.size());
	if(p == std::string::npos) return p;
	++p;
	while(p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\n' || json[p] == '\r')) ++p;
	return p;
}

std::string jsonGetString(const std::string& json, const std::string& key) {
	size_t p = findKey(json, key);
	if(p == std::string::npos || p >= json.size() || json[p] != '"') return "";
	std::string out;
	for(++p; p < json.size() && json[p] != '"'; ++p) {
		char c = json[p];
		if(c == '\\' && p + 1 < json.size()) {
			char e = json[++p];
			switch(e) {
				case 'n': out += '\n'; break;
				case 't': out += '\t'; break;
				case 'r': out += '\r'; break;
				case 'u': {
					if(p + 4 < json.size()) {
						unsigned cp = (unsigned)strtoul(json.substr(p + 1, 4).c_str(), nullptr, 16);
						p += 4;
						if(cp < 0x80) out += (char)cp;
						else if(cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
						else { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
					}
					break;
				}
				default: out += e; break;
			}
		} else {
			out += c;
		}
	}
	return out;
}

bool jsonGetBool(const std::string& json, const std::string& key, bool def) {
	size_t p = findKey(json, key);
	if(p == std::string::npos) return def;
	if(json.compare(p, 4, "true") == 0) return true;
	if(json.compare(p, 5, "false") == 0) return false;
	return def;
}

double jsonGetNumber(const std::string& json, const std::string& key, double def) {
	size_t p = findKey(json, key);
	if(p == std::string::npos) return def;
	char* end = nullptr;
	double v = strtod(json.c_str() + p, &end);
	if(end == json.c_str() + p) return def;
	return v;
}

std::string jsonEscape(const std::string& s) {
	std::string o;
	for(unsigned char c : s) {
		switch(c) {
			case '"': o += "\\\""; break;
			case '\\': o += "\\\\"; break;
			case '\n': o += "\\n"; break;
			case '\r': o += "\\r"; break;
			case '\t': o += "\\t"; break;
			default:
				if(c < 0x20) {
					char b[8];
					snprintf(b, sizeof(b), "\\u%04x", c);
					o += b;
				} else {
					o += (char)c;
				}
		}
	}
	return o;
}

} // namespace OldPENet
