#include "VrVoice.hpp"
#include "OldPENet.hpp"

#include <AL/al.h>
#include <AL/alc.h>
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <android/native_activity.h>
#include <jni.h>
#include <opus.h>

#include <Minecraft.hpp>
#include <NinecraftApp.hpp>
#include <cpputils.hpp>
#include <entity/LocalPlayer.hpp>
#include <gui/Screen.hpp>
#include <gui/ScreenChooser.hpp>
#include <gui/buttons/Touch_TButton.hpp>
#include <gui/buttons/Touch_THeader.hpp>
#include <gui/screens/PauseScreen.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <vector>

#define VLOG(...) __android_log_print(ANDROID_LOG_INFO, "OldPEVoice", __VA_ARGS__)
#define VERR(...) __android_log_print(ANDROID_LOG_ERROR, "OldPEVoice", __VA_ARGS__)

namespace VrVoice {
namespace {

static constexpr uint8_t CODEC_OPUS = 1;
static constexpr uint8_t SCOPE_3D = 0;
static constexpr uint8_t FLAG_EOS = 0x01;
static constexpr uint8_t FLAG_CLIP = 0x02;

static constexpr int SAMPLE_RATE = 16000;
static constexpr int FRAME_SAMPLES = 320; // 20ms @ 16kHz
static constexpr int MAX_PTT_FRAMES = 750; // 15s max clip
static constexpr size_t UP_HDR = 6;
static constexpr size_t DOWN_HDR = 20;
static constexpr int AL_RING_BUFS = 16;

static double nowMs() {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static uint16_t readU16LE(const uint8_t* p) {
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static float readF32LE(const uint8_t* p) {
	float v = 0.0f;
	memcpy(&v, p, 4);
	return v;
}

static void writeU16LE(uint8_t* p, uint16_t v) {
	p[0] = (uint8_t)(v & 0xFF);
	p[1] = (uint8_t)((v >> 8) & 0xFF);
}

// ---- JNI helper for Android RECORD_AUDIO runtime permission ----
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

static JavaVM* g_vm = nullptr;
static jobject g_activity = nullptr;
static bool g_permGranted = false;
static bool g_permRequested = false;
static double g_lastPermCheckMs = 0.0;

static bool checkMicPermission() {
	if(g_permGranted) return true;
	if(!g_vm || !g_activity) return false;
	JniScope js(g_vm);
	JNIEnv* env = js.env;
	if(!env) return false;
	jclass cls = env->GetObjectClass(g_activity);
	if(!cls) return false;
	jmethodID mid = env->GetMethodID(cls, "checkSelfPermission", "(Ljava/lang/String;)I");
	if(env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(cls); return false; }
	if(!mid) { env->DeleteLocalRef(cls); return false; }
	jstring perm = env->NewStringUTF("android.permission.RECORD_AUDIO");
	jint r = env->CallIntMethod(g_activity, mid, perm);
	if(env->ExceptionCheck()) { env->ExceptionClear(); r = -1; }
	env->DeleteLocalRef(perm);
	env->DeleteLocalRef(cls);
	if(r == 0) {
		g_permGranted = true;
		VLOG("RECORD_AUDIO permission granted");
	}
	return g_permGranted;
}

static void requestMicPermissionOnce() {
	if(g_permGranted || g_permRequested || !g_vm || !g_activity) return;
	g_permRequested = true;
	JniScope js(g_vm);
	JNIEnv* env = js.env;
	if(!env) return;
	jclass cls = env->GetObjectClass(g_activity);
	if(!cls) return;
	jmethodID mid = env->GetMethodID(cls, "requestPermissions", "([Ljava/lang/String;I)V");
	if(env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(cls); return; }
	if(!mid) { env->DeleteLocalRef(cls); return; }
	jclass strCls = env->FindClass("java/lang/String");
	jobjectArray arr = env->NewObjectArray(1, strCls, nullptr);
	jstring perm = env->NewStringUTF("android.permission.RECORD_AUDIO");
	env->SetObjectArrayElement(arr, 0, perm);
	env->CallVoidMethod(g_activity, mid, arr, (jint)1001);
	if(env->ExceptionCheck()) env->ExceptionClear();
	env->DeleteLocalRef(perm);
	env->DeleteLocalRef(arr);
	env->DeleteLocalRef(strCls);
	env->DeleteLocalRef(cls);
	VLOG("Requested RECORD_AUDIO runtime permission");
}

// ---- Peer playback state (owned strictly by main/OpenAL thread) ----
struct PeerPlayer {
	uint16_t id = 0;
	std::string username;
	OpusDecoder* dec = nullptr;
	ALuint source = 0;
	ALuint buffers[AL_RING_BUFS] = {};
	std::deque<ALuint> freeBufs;
	int queuedWhileStopped = 0;
	int lastSeq = -1;
	int lastUtt = -1;
	double lastRxMs = 0.0;
	float x = 0.0f, y = 64.0f, z = 0.0f;
	uint8_t lastScope = SCOPE_3D;
	bool speaking = false;
	bool alReady = false;

	void ensureAudio() {
		if(!dec) {
			int err = 0;
			dec = opus_decoder_create(SAMPLE_RATE, 1, &err);
			if(err != OPUS_OK) dec = nullptr;
		}
		if(!alReady && alcGetCurrentContext() != nullptr) {
			alGenSources(1, &source);
			alGenBuffers(AL_RING_BUFS, buffers);
			if(alGetError() == AL_NO_ERROR && source != 0) {
				alSourcei(source, AL_LOOPING, AL_FALSE);
				alSource3f(source, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
				alSourcef(source, AL_REFERENCE_DISTANCE, 8.0f);
				alSourcef(source, AL_MAX_DISTANCE, 32.0f);
				alSourcef(source, AL_ROLLOFF_FACTOR, 0.85f);
				alSourcef(source, AL_MAX_GAIN, 4.0f);
				freeBufs.clear();
				for(int i = 0; i < AL_RING_BUFS; ++i) freeBufs.push_back(buffers[i]);
				alReady = true;
			}
		}
	}

	void reclaimBuffers() {
		if(!alReady || !source) return;
		ALint processed = 0;
		alGetSourcei(source, AL_BUFFERS_PROCESSED, &processed);
		while(processed > 0) {
			ALuint b = 0;
			alSourceUnqueueBuffers(source, 1, &b);
			if(b) freeBufs.push_back(b);
			--processed;
		}
	}

	void queuePcm(const int16_t* pcm, int samples, bool forceStart) {
		if(!alReady || !source || !pcm || samples <= 0) return;
		reclaimBuffers();
		if(freeBufs.empty()) {
			// Buffer ring full -> drop oldest to stay low-latency
			return;
		}
		ALuint b = freeBufs.front();
		freeBufs.pop_front();
		alBufferData(b, AL_FORMAT_MONO16, pcm, samples * (ALsizei)sizeof(int16_t), SAMPLE_RATE);
		alSourceQueueBuffers(source, 1, &b);

		ALint state = AL_STOPPED;
		alGetSourcei(source, AL_SOURCE_STATE, &state);
		if(state != AL_PLAYING) {
			++queuedWhileStopped;
			if(queuedWhileStopped >= 3 || forceStart) {
				alSourcePlay(source);
				queuedWhileStopped = 0;
			}
		} else {
			queuedWhileStopped = 0;
		}
	}

	void applySpatial(float lx, float ly, float lz, bool deafened, float boostGain) {
		if(!alReady || !source) return;
		if(deafened) {
			alSourcef(source, AL_GAIN, 0.0f);
			return;
		}
		float dx = x - lx;
		float dy = y - ly;
		float dz = z - lz;
		float dist = sqrtf(dx * dx + dy * dy + dz * dz);
		float extraFade = 1.0f;
		if(dist >= 32.0f) extraFade = 0.0f;
		else if(dist > 28.0f) extraFade = (32.0f - dist) / 4.0f;
		// Compensate Android VOICE_COMMUNICATION ducking and OpenAL 3D stereo panning attenuation.
		float alGain = extraFade * boostGain;
		if(alGain > 4.0f) alGain = 4.0f;
		alSourcei(source, AL_SOURCE_RELATIVE, AL_FALSE);
		alSource3f(source, AL_POSITION, dx, dy, dz);
		alSourcef(source, AL_GAIN, alGain);
	}

	void destroy() {
		if(alReady) {
			if(source) {
				alSourceStop(source);
				alSourcei(source, AL_BUFFER, 0);
				alDeleteSources(1, &source);
			}
			alDeleteBuffers(AL_RING_BUFS, buffers);
			source = 0;
			alReady = false;
			freeBufs.clear();
		}
		if(dec) {
			opus_decoder_destroy(dec);
			dec = nullptr;
		}
	}
};

// ---- Global VR Voice state (3D proximity only) ----
static std::atomic<int> g_mode{(int)Mode::Live};          // VR defaults to Live!
static std::atomic<bool> g_micMuted{false};
static std::atomic<bool> g_deafened{false};
static std::atomic<int> g_volumePct{250};                  // 100..400% (default 250% to counter Android VOIP ducking)
static std::atomic<bool> g_suspended{false};
static std::atomic<bool> g_wantConnected{false};
static std::atomic<bool> g_wsConnected{false};
static std::atomic<bool> g_pttHeld{false};
static std::atomic<bool> g_txActive{false};
static std::mutex g_noticeMtx;
static std::deque<std::string> g_pendingNotices;

static void pushLocalNotice(const std::string& msg) {
	std::lock_guard<std::mutex> lk(g_noticeMtx);
	if(g_pendingNotices.size() > 8) g_pendingNotices.pop_front();
	g_pendingNotices.push_back(msg);
}

static std::string g_token;
static double g_nextReconnectMs = 0.0;
static double g_lastPingMs = 0.0;
static uint16_t g_selfId = 0;
static std::map<uint16_t, PeerPlayer> g_peers;

// ---- Capture thread state ----
static std::atomic<bool> g_capRunning{false};
static std::thread g_capThread;
static std::mutex g_capMtx;

static std::atomic<uint16_t> g_seq{0};
static std::atomic<uint16_t> g_uttId{1};

static void sendVoiceFrame(const uint8_t* opusData, size_t opusLen, uint8_t flags, uint16_t uttId) {
	if(!g_wsConnected.load()) return;
	std::vector<uint8_t> pkt(UP_HDR + opusLen);
	pkt[0] = (uint8_t)((SCOPE_3D << 4) | CODEC_OPUS);
	pkt[1] = flags;
	uint16_t seq = g_seq.fetch_add(1);
	writeU16LE(pkt.data() + 2, seq);
	writeU16LE(pkt.data() + 4, uttId);
	if(opusLen > 0 && opusData) memcpy(pkt.data() + UP_HDR, opusData, opusLen);
	OldPENet::voiceWsSendBinary(pkt.data(), pkt.size());
}

static void sendConfigJson() {
	if(!g_wsConnected.load()) return;
	const char* df = g_deafened.load() ? "true" : "false";
	char buf[96];
	snprintf(buf, sizeof(buf), "{\"type\":\"config\",\"deafened\":%s}", df);
	OldPENet::voiceWsSendText(buf);
}

static void captureLoop() {
	int opusErr = 0;
	OpusEncoder* enc = opus_encoder_create(SAMPLE_RATE, 1, OPUS_APPLICATION_VOIP, &opusErr);
	if(opusErr != OPUS_OK || !enc) {
		VERR("opus_encoder_create failed: %d", opusErr);
		g_capRunning.store(false);
		return;
	}
	opus_encoder_ctl(enc, OPUS_SET_BITRATE(20000));
	opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(5));
	opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
	opus_encoder_ctl(enc, OPUS_SET_INBAND_FEC(1));
	opus_encoder_ctl(enc, OPUS_SET_PACKET_LOSS_PERC(5));

	AAudioStreamBuilder* builder = nullptr;
	AAudioStream* stream = nullptr;
	int inRate = SAMPLE_RATE;

	auto closeStream = [&]() {
		if(stream) {
			AAudioStream_requestStop(stream);
			AAudioStream_close(stream);
			stream = nullptr;
		}
	};

	auto openStream = [&]() -> bool {
		closeStream();
		if(AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) return false;
		AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_INPUT);
		AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
		AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
		AAudioStreamBuilder_setChannelCount(builder, 1);
		AAudioStreamBuilder_setSampleRate(builder, SAMPLE_RATE);
		AAudioStreamBuilder_setInputPreset(builder, AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION);
		AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
		aaudio_result_t r = AAudioStreamBuilder_openStream(builder, &stream);
		AAudioStreamBuilder_delete(builder);
		builder = nullptr;
		if(r != AAUDIO_OK || !stream) {
			VERR("AAudio open input failed: %d", (int)r);
			stream = nullptr;
			return false;
		}
		inRate = AAudioStream_getSampleRate(stream);
		if(inRate <= 0) inRate = SAMPLE_RATE;
		r = AAudioStream_requestStart(stream);
		if(r != AAUDIO_OK) {
			VERR("AAudio start input failed: %d", (int)r);
			closeStream();
			return false;
		}
		VLOG("AAudio mic opened: rate=%d preset=VOICE_COMMUNICATION", inRate);
		return true;
	};

	std::vector<int16_t> rawBuf(1024);
	int16_t frame16k[FRAME_SAMPLES];
	int frameLen = 0;
	double rsPos = 0.0;

	bool vadActive = false;
	int vadHangover = 0;
	uint16_t curUtt = 1;

	bool pttRecording = false;
	std::vector<std::vector<uint8_t>> pttRecorded;
	std::deque<std::vector<uint8_t>> pttOutQueue;
	uint16_t pttOutUtt = 1;
	double nextPttSendMs = 0.0;
	uint8_t opusOut[512];

	auto flushPttQueueTick = [&]() {
		if(pttOutQueue.empty()) return;
		double now = nowMs();
		while(!pttOutQueue.empty() && now >= nextPttSendMs) {
			auto f = std::move(pttOutQueue.front());
			pttOutQueue.pop_front();
			bool isLast = pttOutQueue.empty();
			uint8_t flags = FLAG_CLIP | (isLast ? FLAG_EOS : 0);
			sendVoiceFrame(f.data(), f.size(), flags, pttOutUtt);
			nextPttSendMs = now + 18.0;
			if(isLast) break;
		}
	};

	while(g_capRunning.load()) {
		if(g_suspended.load() || !g_wsConnected.load() || g_micMuted.load()) {
			if(vadActive) {
				vadActive = false;
				sendVoiceFrame(nullptr, 0, FLAG_EOS, curUtt);
			}
			pttRecording = false;
			pttRecorded.clear();
			pttOutQueue.clear();
			g_txActive.store(false);
			if(stream) closeStream();
			usleep(50000);
			continue;
		}

		if(!stream) {
			if(!openStream()) {
				usleep(500000);
				continue;
			}
			frameLen = 0;
			rsPos = 0.0;
		}

		flushPttQueueTick();

		int32_t wantFrames = (inRate / 50); // ~20ms of input rate
		if(wantFrames < 160) wantFrames = 160;
		if(wantFrames > (int32_t)rawBuf.size()) rawBuf.resize((size_t)wantFrames);

		aaudio_result_t got = AAudioStream_read(stream, rawBuf.data(), wantFrames, 50 * 1000000LL);
		if(got < 0) {
			VERR("AAudio read err=%d, reopening", (int)got);
			closeStream();
			usleep(100000);
			continue;
		}
		if(got == 0) continue;

		Mode curMode = (Mode)g_mode.load();
		bool pttNow = g_pttHeld.load();

		// Detect PTT release
		if(curMode == Mode::PTT) {
			if(vadActive) {
				vadActive = false;
				sendVoiceFrame(nullptr, 0, FLAG_EOS, curUtt);
			}
			if(pttNow && !pttRecording) {
				pttRecording = true;
				pttRecorded.clear();
				pttOutQueue.clear();
			} else if(!pttNow && pttRecording) {
				pttRecording = false;
				if(pttRecorded.size() >= 1) {
					double secs = (double)pttRecorded.size() * 0.02;
					char nbuf[96];
					snprintf(nbuf, sizeof(nbuf), "[Voice] Sent %.1fs nearby", secs);
					pushLocalNotice(nbuf);
					pttOutUtt = g_uttId.fetch_add(1);
					if(pttOutUtt == 0) pttOutUtt = g_uttId.fetch_add(1);
					pttOutQueue.clear();
					for(auto& f : pttRecorded) pttOutQueue.push_back(std::move(f));
					// Prefill 4 frames immediately, then pace every 18ms
					for(int i = 0; i < 4 && !pttOutQueue.empty(); ++i) {
						auto f = std::move(pttOutQueue.front());
						pttOutQueue.pop_front();
						bool isLast = pttOutQueue.empty();
						sendVoiceFrame(f.data(), f.size(), FLAG_CLIP | (isLast ? FLAG_EOS : 0), pttOutUtt);
					}
					nextPttSendMs = nowMs() + 18.0;
				}
				pttRecorded.clear();
			}
		} else {
			if(pttRecording) {
				pttRecording = false;
				pttRecorded.clear();
			}
		}

		// Resample to 16000Hz and process 320-sample (20ms) frames
		double ratio = (double)inRate / (double)SAMPLE_RATE;
		double pos = rsPos;
		while(pos < (double)got) {
			int i0 = (int)pos;
			int i1 = (i0 + 1 < got) ? (i0 + 1) : i0;
			double frac = pos - (double)i0;
			double s = (double)rawBuf[i0] * (1.0 - frac) + (double)rawBuf[i1] * frac;
			int32_t si = (int32_t)lrint(s);
			if(si > 32767) si = 32767;
			if(si < -32768) si = -32768;
			frame16k[frameLen++] = (int16_t)si;
			if(frameLen >= FRAME_SAMPLES) {
				frameLen = 0;
				if(curMode == Mode::PTT) {
					if(pttRecording && (int)pttRecorded.size() < MAX_PTT_FRAMES) {
						int n = opus_encode(enc, frame16k, FRAME_SAMPLES, opusOut, sizeof(opusOut));
						if(n > 0) pttRecorded.emplace_back(opusOut, opusOut + n);
					}
				} else {
					// Live VAD (RMS threshold + 320ms hangover)
					double sumSq = 0.0;
					for(int k = 0; k < FRAME_SAMPLES; ++k) {
						double nf = (double)frame16k[k] / 32768.0;
						sumSq += nf * nf;
					}
					double rms = sqrt(sumSq / (double)FRAME_SAMPLES);
					if(rms > 0.014) {
						if(!vadActive) {
							vadActive = true;
							curUtt = g_uttId.fetch_add(1);
							if(curUtt == 0) curUtt = g_uttId.fetch_add(1);
						}
						vadHangover = 16;
					} else if(vadActive) {
						if(vadHangover > 0) {
							--vadHangover;
						} else {
							vadActive = false;
							sendVoiceFrame(nullptr, 0, FLAG_EOS, curUtt);
						}
					}
					if(vadActive) {
						int n = opus_encode(enc, frame16k, FRAME_SAMPLES, opusOut, sizeof(opusOut));
						if(n > 0) sendVoiceFrame(opusOut, (size_t)n, 0, curUtt);
					}
				}
			}
			pos += ratio;
		}
		rsPos = pos - (double)got;
		g_txActive.store(vadActive || pttRecording || !pttOutQueue.empty());
	}

	closeStream();
	opus_encoder_destroy(enc);
	g_txActive.store(false);
}

static void startCaptureIfPermitted() {
	std::lock_guard<std::mutex> lk(g_capMtx);
	if(g_capRunning.load()) return;
	if(!checkMicPermission()) return;
	g_capRunning.store(true);
	g_capThread = std::thread(captureLoop);
}

static void stopCapture() {
	std::lock_guard<std::mutex> lk(g_capMtx);
	if(!g_capRunning.load()) return;
	g_capRunning.store(false);
	if(g_capThread.joinable()) g_capThread.join();
}

static void clearPeers() {
	for(auto& kv : g_peers) kv.second.destroy();
	g_peers.clear();
}

// Parse peers array inside {"type":"hello",...,"peers":[{"id":1,"username":"foo"},...]}
static void parseHelloPeers(const std::string& json) {
	size_t arrPos = json.find("\"peers\"");
	if(arrPos == std::string::npos) return;
	size_t lb = json.find('[', arrPos);
	size_t rb = json.find(']', lb == std::string::npos ? arrPos : lb);
	if(lb == std::string::npos || rb == std::string::npos) return;
	size_t pos = lb + 1;
	while(pos < rb) {
		size_t ob = json.find('{', pos);
		if(ob == std::string::npos || ob >= rb) break;
		size_t cb = json.find('}', ob);
		if(cb == std::string::npos || cb > rb) break;
		std::string item = json.substr(ob, cb - ob + 1);
		uint16_t id = (uint16_t)OldPENet::jsonGetNumber(item, "id", 0);
		std::string name = OldPENet::jsonGetString(item, "username");
		if(id > 0 && id != g_selfId) {
			PeerPlayer& p = g_peers[id];
			p.id = id;
			p.username = name.empty() ? ("Player#" + std::to_string(id)) : name;
		}
		pos = cb + 1;
	}
}

static void handleControlText(const std::string& text) {
	std::string type = OldPENet::jsonGetString(text, "type");
	if(type == "hello") {
		g_selfId = (uint16_t)OldPENet::jsonGetNumber(text, "selfId", 0);
		clearPeers();
		parseHelloPeers(text);
		sendConfigJson();
		VLOG("Voice hello selfId=%u peers=%zu", (unsigned)g_selfId, g_peers.size());
	} else if(type == "peer_join") {
		uint16_t id = (uint16_t)OldPENet::jsonGetNumber(text, "id", 0);
		std::string name = OldPENet::jsonGetString(text, "username");
		if(id > 0 && id != g_selfId) {
			PeerPlayer& p = g_peers[id];
			p.id = id;
			p.username = name.empty() ? ("Player#" + std::to_string(id)) : name;
		}
	} else if(type == "peer_leave") {
		uint16_t id = (uint16_t)OldPENet::jsonGetNumber(text, "id", 0);
		auto it = g_peers.find(id);
		if(it != g_peers.end()) {
			it->second.destroy();
			g_peers.erase(it);
		}
	}
}

static void handleAudioPacket(const std::vector<uint8_t>& pkt, float lx, float ly, float lz) {
	if(pkt.size() < DOWN_HDR || g_deafened.load()) return;
	uint8_t meta = pkt[0];
	uint8_t codec = meta & 0x0F;
	uint8_t scope = (meta >> 4) & 0x0F;
	uint8_t flags = pkt[1];
	if(codec != CODEC_OPUS) return;

	uint16_t speakerId = readU16LE(pkt.data() + 2);
	uint16_t seq = readU16LE(pkt.data() + 4);
	uint16_t uttId = readU16LE(pkt.data() + 6);
	float sx = readF32LE(pkt.data() + 8);
	float sy = readF32LE(pkt.data() + 12);
	float sz = readF32LE(pkt.data() + 16);
	size_t payloadLen = pkt.size() - DOWN_HDR;
	bool isEos = (flags & FLAG_EOS) != 0;

	PeerPlayer& peer = g_peers[speakerId];
	if(peer.id == 0) {
		peer.id = speakerId;
		peer.username = "Player#" + std::to_string(speakerId);
	}
	peer.x = sx;
	peer.y = sy;
	peer.z = sz;
	peer.lastScope = scope;

	if(payloadLen == 0 && isEos) {
		peer.speaking = false;
		peer.lastSeq = -1;
		return;
	}

	peer.ensureAudio();
	if(!peer.dec || !peer.alReady) return;

	uint16_t gap = (peer.lastUtt == (int)uttId && peer.lastSeq >= 0)
		? (uint16_t)((seq - (uint16_t)peer.lastSeq) & 0xFFFF)
		: 1;
	if(gap == 0 || gap > 32768) return;

	auto boostPcm = [](int16_t* samples, int count, float gain) {
		if(gain <= 1.01f) return;
		// Soft tanh limiter boosts quiet desktop mics cleanly without harsh int16 clipping.
		for(int i = 0; i < count; ++i) {
			float x = ((float)samples[i] / 32768.0f) * gain;
			float y = tanhf(x);
			int32_t v = (int32_t)lrintf(y * 32767.0f);
			if(v > 32767) v = 32767;
			else if(v < -32768) v = -32768;
			samples[i] = (int16_t)v;
		}
	};
	float volScale = (float)g_volumePct.load() / 100.0f;
	float pcmBoost = volScale * 1.15f;
	float alBoost = (volScale >= 2.0f) ? 1.8f : (1.0f + (volScale - 1.0f) * 0.8f);
	if(alBoost < 1.0f) alBoost = 1.0f;

	int16_t pcm[FRAME_SAMPLES];
	if(gap > 1 && gap <= 3 && peer.lastUtt == (int)uttId) {
		for(uint16_t m = 1; m < gap; ++m) {
			int nPlc = opus_decode(peer.dec, nullptr, 0, pcm, FRAME_SAMPLES, 0);
			if(nPlc > 0) {
				boostPcm(pcm, nPlc, pcmBoost);
				peer.queuePcm(pcm, nPlc, false);
			}
		}
	}

	int nDec = opus_decode(peer.dec, pkt.data() + DOWN_HDR, (opus_int32)payloadLen, pcm, FRAME_SAMPLES, 0);
	if(nDec > 0) {
		boostPcm(pcm, nDec, pcmBoost);
		peer.queuePcm(pcm, nDec, isEos);
	}
	peer.lastSeq = (int)seq;
	peer.lastUtt = (int)uttId;
	peer.lastRxMs = nowMs();
	peer.speaking = !isEos;
	peer.applySpatial(lx, ly, lz, g_deafened.load(), alBoost);
}

// ---- Native MCPE Touch::TButton Voice Settings Screen for VR (3D proximity only) ----
class VoiceSettingsScreen : public Screen {
public:
	bool inWorld;
	Touch::THeader* header = nullptr;
	Touch::TButton* backBtn = nullptr;
	Touch::TButton* modeBtn = nullptr;
	Touch::TButton* micBtn = nullptr;
	Touch::TButton* deafenBtn = nullptr;
	Touch::TButton* volBtn = nullptr;

	explicit VoiceSettingsScreen(bool inWorld_) : Screen(), inWorld(inWorld_) {}

	virtual ~VoiceSettingsScreen() {
		safeRemove<Touch::THeader>(header);
		safeRemove<Touch::TButton>(backBtn);
		safeRemove<Touch::TButton>(modeBtn);
		safeRemove<Touch::TButton>(micBtn);
		safeRemove<Touch::TButton>(deafenBtn);
		safeRemove<Touch::TButton>(volBtn);
	}

	void refreshLabels() {
		if(modeBtn) {
			modeBtn->setMsg(mode() == Mode::Live ? "Mode: Live Voice (VR Default)" : "Mode: Hold X to Talk");
		}
		if(micBtn) {
			micBtn->setMsg(isMicMuted() ? "Microphone: MUTED" : "Microphone: ON");
		}
		if(deafenBtn) {
			deafenBtn->setMsg(isDeafened() ? "Voice Audio: MUTED" : "Voice Audio: ON");
		}
		if(volBtn) {
			volBtn->setMsg("Voice Volume: " + std::to_string(g_volumePct.load()) + "%");
		}
	}

	virtual void init() override {
		header = new Touch::THeader(0, "Voice Chat Settings");
		backBtn = new Touch::TButton(1, "Back", 0);
		modeBtn = new Touch::TButton(2, "Mode", 0);
		micBtn = new Touch::TButton(4, "Mic", 0);
		deafenBtn = new Touch::TButton(5, "Audio", 0);
		volBtn = new Touch::TButton(6, "Volume", 0);

		backBtn->init(minecraft);
		modeBtn->init(minecraft);
		micBtn->init(minecraft);
		deafenBtn->init(minecraft);
		volBtn->init(minecraft);

		buttons.push_back(header);
		buttons.push_back(backBtn);
		buttons.push_back(modeBtn);
		buttons.push_back(micBtn);
		buttons.push_back(deafenBtn);
		buttons.push_back(volBtn);

		field_2C.push_back(backBtn);
		field_2C.push_back(modeBtn);
		field_2C.push_back(micBtn);
		field_2C.push_back(deafenBtn);
		field_2C.push_back(volBtn);
		refreshLabels();
	}

	virtual void setupPositions() override {
		header->posX = 0;
		header->posY = 0;
		header->width = width;

		backBtn->width = 44;
		backBtn->height = 18;
		backBtn->posX = 4;
		backBtn->posY = 4;

		int32_t btnW = (width > 240) ? 196 : (width - 28);
		if(btnW < 130) btnW = 130;
		int32_t btnH = 24;
		int32_t gap = 5;
		int32_t bx = (width - btnW) / 2;
		int32_t totalH = btnH * 4 + gap * 3;
		int32_t startY = 28 + (height - 32 - totalH) / 2;
		if(startY < 30) startY = 30;

		Touch::TButton* rows[4] = {modeBtn, micBtn, deafenBtn, volBtn};
		for(int i = 0; i < 4; ++i) {
			rows[i]->posX = bx;
			rows[i]->posY = startY + (btnH + gap) * i;
			rows[i]->width = btnW;
			rows[i]->height = btnH;
		}
	}

	virtual void render(int32_t a2, int32_t a3, float a4) override {
		renderBackground(0);
		Screen::render(a2, a3, a4);
	}

	virtual bool_t renderGameBehind() override { return inWorld ? 1 : 0; }
	virtual bool_t isPauseScreen() override { return inWorld ? 1 : 0; }

	void closeScreen() {
		if(inWorld) minecraft->setScreen(new PauseScreen(0));
		else minecraft->screenChooser.setScreen(START_MENU_SCREEN);
	}

	virtual bool_t handleBackEvent(bool_t a2) override {
		if(!a2) closeScreen();
		return 1;
	}

	virtual void buttonClicked(Button* b) override {
		if(!b) return;
		if(b == backBtn) {
			closeScreen();
		} else if(b == modeBtn) {
			setMode(mode() == Mode::Live ? Mode::PTT : Mode::Live);
			refreshLabels();
		} else if(b == micBtn) {
			setMicMuted(!isMicMuted());
			refreshLabels();
		} else if(b == deafenBtn) {
			setDeafened(!isDeafened());
			refreshLabels();
		} else if(b == volBtn) {
			int cur = g_volumePct.load();
			int next = (cur < 150) ? 150 : ((cur < 200) ? 200 : ((cur < 250) ? 250 : ((cur < 300) ? 300 : ((cur < 400) ? 400 : 100))));
			g_volumePct.store(next);
			refreshLabels();
		}
	}
};

} // namespace

void init(ANativeActivity* activity) {
	if(!activity) return;
	g_vm = activity->vm;
	if(g_vm && activity->clazz) {
		JniScope js(g_vm);
		if(js.env) {
			g_activity = js.env->NewGlobalRef(activity->clazz);
		}
	}
	checkMicPermission();
}

void shutdown() {
	disconnect();
	stopCapture();
	clearPeers();
	if(g_vm && g_activity) {
		JniScope js(g_vm);
		if(js.env) js.env->DeleteGlobalRef(g_activity);
		g_activity = nullptr;
	}
}

void connect(const std::string& token) {
	if(token.empty()) return;
	g_token = token;
	g_wantConnected.store(true);
	g_wsConnected.store(false);
	g_nextReconnectMs = 0.0;
	OldPENet::voiceWsConnect("/ws/voice?token=" + OldPENet::urlEncode(token));
	if(!checkMicPermission()) {
		requestMicPermissionOnce();
	} else {
		startCaptureIfPermitted();
	}
}

void disconnect() {
	g_wantConnected.store(false);
	g_wsConnected.store(false);
	g_pttHeld.store(false);
	OldPENet::voiceWsClose();
	stopCapture();
	clearPeers();
}

void setSuspended(bool suspended) {
	g_suspended.store(suspended);
}

void tick(Minecraft* mc, bool pttHeld) {
	g_pttHeld.store(pttHeld);

	double now = nowMs();
	float lx = 0.0f, ly = 64.0f, lz = 0.0f;
	if(mc && mc->player) {
		lx = mc->player->posX;
		ly = mc->player->posY;
		lz = mc->player->posZ;
	}

	// Poll runtime mic permission until granted so mic starts automatically once user accepts dialog
	if(g_wantConnected.load() && !g_permGranted && (now - g_lastPermCheckMs > 1200.0)) {
		g_lastPermCheckMs = now;
		if(checkMicPermission()) {
			startCaptureIfPermitted();
		}
	}

	// Reconnect if disconnected while still in game
	if(g_wantConnected.load() && !g_wsConnected.load() && !OldPENet::voiceWsIsOpen() && g_nextReconnectMs > 0.0 && now >= g_nextReconnectMs) {
		g_nextReconnectMs = 0.0;
		OldPENet::voiceWsConnect("/ws/voice?token=" + OldPENet::urlEncode(g_token));
	}

	// Drain voice WebSocket events
	OldPENet::WsEvent ev;
	while(OldPENet::voiceWsPollEvent(ev)) {
		if(!g_wantConnected.load()) continue;
		switch(ev.type) {
			case OldPENet::WsEventType::Open:
				g_wsConnected.store(true);
				g_lastPingMs = now;
				sendConfigJson();
				if(checkMicPermission()) startCaptureIfPermitted();
				VLOG("Voice WebSocket connected");
				break;
			case OldPENet::WsEventType::Text:
				handleControlText(ev.text);
				break;
			case OldPENet::WsEventType::Binary:
				handleAudioPacket(ev.data, lx, ly, lz);
				break;
			case OldPENet::WsEventType::Closed:
				g_wsConnected.store(false);
				clearPeers();
				if(g_wantConnected.load()) {
					g_nextReconnectMs = now + 2500.0;
				}
				VLOG("Voice WebSocket closed (%s)", ev.text.c_str());
				break;
		}
	}

	// Keepalive ping every 15s
	if(g_wsConnected.load() && (now - g_lastPingMs > 15000.0)) {
		g_lastPingMs = now;
		OldPENet::voiceWsSendText("{\"type\":\"ping\"}");
	}

	// Flush any local private chat notices on the main thread
	if(mc) {
		std::deque<std::string> notices;
		{
			std::lock_guard<std::mutex> lk(g_noticeMtx);
			notices.swap(g_pendingNotices);
		}
		for(const auto& msg : notices) {
			mc->gui.addMessage("", msg, 180);
		}
	}

	// Update 3D spatial positions & speaking timeout for all peers
	bool deaf = g_deafened.load();
	float volScale = (float)g_volumePct.load() / 100.0f;
	float alBoost = (volScale >= 2.0f) ? 1.8f : (1.0f + (volScale - 1.0f) * 0.8f);
	if(alBoost < 1.0f) alBoost = 1.0f;
	for(auto& kv : g_peers) {
		PeerPlayer& p = kv.second;
		p.reclaimBuffers();
		if(p.speaking && (now - p.lastRxMs > 420.0)) {
			p.speaking = false;
		}
		if(p.alReady && (p.speaking || (now - p.lastRxMs < 700.0))) {
			p.applySpatial(lx, ly, lz, deaf, alBoost);
		}
	}
}

Mode mode() { return (Mode)g_mode.load(); }
void setMode(Mode m) { g_mode.store((int)m); }
bool isMicMuted() { return g_micMuted.load(); }
void setMicMuted(bool m) { g_micMuted.store(m); }
bool isDeafened() { return g_deafened.load(); }
void setDeafened(bool d) {
	g_deafened.store(d);
	sendConfigJson();
}
bool isConnected() { return g_wsConnected.load(); }
bool isPttMode() { return mode() == Mode::PTT; }

std::string hudStatusLine() {
	if(!g_wsConnected.load()) return "";
	std::string speakers;
	int cnt = 0;
	for(const auto& kv : g_peers) {
		if(kv.second.speaking && !g_deafened.load()) {
			if(cnt > 0) speakers += ", ";
			speakers += kv.second.username;
			++cnt;
			if(cnt >= 2) break;
		}
	}
	if(!speakers.empty()) {
		return "Voice: " + speakers;
	}
	if(g_txActive.load()) {
		return "Mic: Talking";
	}
	if(mode() == Mode::PTT && g_pttHeld.load()) {
		return "Mic: Recording...";
	}
	return "";
}

Screen* createSettingsScreen(bool inWorld) {
	return new VoiceSettingsScreen(inWorld);
}

} // namespace VrVoice
