#ifndef ANDROID
#ifdef USEOPENAL
#include <sound/SoundSystemAL.hpp>
#include <AL/al.h>
#include <AL/alc.h>
#include <sound/SoundDesc.hpp>
#include <math.h>
#include <stdio.h>
#include <sounddata.hpp>

static constexpr int WEATHER_RAIN_VARIANTS = 4;
static constexpr int WEATHER_RAIN_VOICES = 4;
static constexpr int WEATHER_THUNDER_VARIANTS = 3;
static constexpr int WEATHER_THUNDER_VOICES = 2;

static ALuint s_weatherRainOutBufs[WEATHER_RAIN_VARIANTS] = {0, 0, 0, 0};
static ALuint s_weatherRainInBufs[WEATHER_RAIN_VARIANTS] = {0, 0, 0, 0};
static bool s_weatherRainOutReady[WEATHER_RAIN_VARIANTS] = {false, false, false, false};
static bool s_weatherRainInReady[WEATHER_RAIN_VARIANTS] = {false, false, false, false};
static ALuint s_weatherRainSrcs[WEATHER_RAIN_VOICES] = {0, 0, 0, 0};
static bool s_weatherRainSrcIndoor[WEATHER_RAIN_VOICES] = {false, false, false, false};
static float s_weatherRainSrcBaseGain[WEATHER_RAIN_VOICES] = {1.0f, 1.0f, 1.0f, 1.0f};
static int s_weatherRainNextVoice = 0;

static ALuint s_weatherThunderBufs[WEATHER_THUNDER_VARIANTS] = {0, 0, 0};
static bool s_weatherThunderBufReady[WEATHER_THUNDER_VARIANTS] = {false, false, false};
static ALuint s_weatherThunderSrcs[WEATHER_THUNDER_VOICES] = {0, 0};
static int s_weatherThunderNextVoice = 0;
static bool s_weatherAlReady = false;
#ifdef OLDPE_ANDROID
static ALCdevice* s_alDevice = nullptr;
static float s_listenerX = 0.0f;
static float s_listenerY = 0.0f;
static float s_listenerZ = 0.0f;
#endif

SoundSystemAL::SoundSystemAL(void) {
	this->init();
}
SoundSystemAL::~SoundSystemAL() {
	this->destroy();
}

bool_t SoundSystemAL::checkErr(uint32_t a2) {
	return a2 ? 1 : 0;
}

void SoundSystemAL::destroy(void) {
	if(s_weatherAlReady) {
		for(int i = 0; i < WEATHER_RAIN_VOICES; ++i) {
			if(s_weatherRainSrcs[i]) {
				alSourceStop(s_weatherRainSrcs[i]);
				alSourcei(s_weatherRainSrcs[i], AL_BUFFER, 0);
				alDeleteSources(1, &s_weatherRainSrcs[i]);
				s_weatherRainSrcs[i] = 0;
			}
		}
		for(int i = 0; i < WEATHER_RAIN_VARIANTS; ++i) {
			if(s_weatherRainOutBufs[i]) {
				alDeleteBuffers(1, &s_weatherRainOutBufs[i]);
				s_weatherRainOutBufs[i] = 0;
			}
			if(s_weatherRainInBufs[i]) {
				alDeleteBuffers(1, &s_weatherRainInBufs[i]);
				s_weatherRainInBufs[i] = 0;
			}
			s_weatherRainOutReady[i] = false;
			s_weatherRainInReady[i] = false;
		}
		for(int i = 0; i < WEATHER_THUNDER_VOICES; ++i) {
			if(s_weatherThunderSrcs[i]) {
				alSourceStop(s_weatherThunderSrcs[i]);
				alSourcei(s_weatherThunderSrcs[i], AL_BUFFER, 0);
				alDeleteSources(1, &s_weatherThunderSrcs[i]);
				s_weatherThunderSrcs[i] = 0;
			}
		}
		for(int i = 0; i < WEATHER_THUNDER_VARIANTS; ++i) {
			if(s_weatherThunderBufs[i]) {
				alDeleteBuffers(1, &s_weatherThunderBufs[i]);
				s_weatherThunderBufs[i] = 0;
			}
			s_weatherThunderBufReady[i] = false;
		}
		s_weatherAlReady = false;
	}
	if(this->context) {
		alcMakeContextCurrent(NULL);
		alcDestroyContext(this->context);
		this->context = 0;
	}
	if(this->device) {
		alcCloseDevice(this->device);
		this->device = 0;
	}
#ifdef OLDPE_ANDROID
	s_alDevice = nullptr;
#endif

	alDeleteBuffers(MAX_PLAYED, this->buffers);
	alDeleteSources(MAX_PLAYED, this->sources);
}

void SoundSystemAL::init(void) {
	this->device = alcOpenDevice(alcGetString(NULL, ALC_DEFAULT_DEVICE_SPECIFIER));
	if(!this->device) {
		fprintf(stderr, "unable to open default device\n");
		return;
	}
#ifdef OLDPE_ANDROID
	s_alDevice = this->device;
#endif

	this->context = alcCreateContext(this->device, NULL);
	if(!alcMakeContextCurrent(this->context)) {
		fprintf(stderr, "failed to make default context\n");
		return;
	}

	alGenBuffers(MAX_PLAYED, this->buffers);
	alGenSources(MAX_PLAYED, this->sources);
	alGenBuffers(WEATHER_RAIN_VARIANTS, s_weatherRainOutBufs);
	alGenBuffers(WEATHER_RAIN_VARIANTS, s_weatherRainInBufs);
	alGenSources(WEATHER_RAIN_VOICES, s_weatherRainSrcs);
	alGenBuffers(WEATHER_THUNDER_VARIANTS, s_weatherThunderBufs);
	alGenSources(WEATHER_THUNDER_VOICES, s_weatherThunderSrcs);
	for(int i = 0; i < WEATHER_RAIN_VARIANTS; ++i) {
		s_weatherRainOutReady[i] = false;
		s_weatherRainInReady[i] = false;
	}
	for(int i = 0; i < WEATHER_THUNDER_VARIANTS; ++i) {
		s_weatherThunderBufReady[i] = false;
	}
	for(int i = 0; i < WEATHER_RAIN_VOICES; ++i) {
		s_weatherRainSrcIndoor[i] = false;
		s_weatherRainSrcBaseGain[i] = 1.0f;
	}
	s_weatherRainNextVoice = 0;
	s_weatherThunderNextVoice = 0;
	s_weatherAlReady = true;
	alListener3f(AL_POSITION, 0, 0, 0);
	alDistanceModel(AL_LINEAR_DISTANCE_CLAMPED);
	float orient[] = {1, 0, 0, 0, 1, 0};
	alListenerfv(AL_ORIENTATION, orient);
}

void SoundSystemAL::removeStoppedSounds(void) {
	this->playedCnt = 0;
	for(int i = 0; i < MAX_PLAYED; ++i) {
		ALint state = AL_STOPPED;
		alGetSourcei(this->sources[i], AL_SOURCE_STATE, &state);
		if(state == AL_PLAYING) {
			++this->playedCnt;
		} else {
			alSourcei(this->sources[i], AL_BUFFER, 0);
		}
	}
}

void SoundSystemAL::setListenerPos(float x, float y, float z) {
#ifdef OLDPE_ANDROID
	s_listenerX = x;
	s_listenerY = y;
	s_listenerZ = z;
#else
	(void)x;
	(void)y;
	(void)z;
#endif
}

// On Web, all sources in SoundSystemAL::playAt are placed at (0,0,0) to avoid Safari WebKit AudioListener CPU cost.
// On Android/VR (native OpenAL Soft), full 3D directional panning and head rotation are enabled.
void SoundSystemAL::setListenerAngle(float yawDeg) {
#ifdef OLDPE_ANDROID
	if(!s_alDevice) return;
	float r = yawDeg * (3.14159265f / 180.0f);
	float orient[] = {-sinf(r), 0.0f, cosf(r), 0.0f, 1.0f, 0.0f};
	alListenerfv(AL_ORIENTATION, orient);
#else
	(void)yawDeg;
#endif
}

void SoundSystemAL::load(const std::string&) {
}
void SoundSystemAL::play(const std::string&) {
}
void SoundSystemAL::pause(const std::string&) {
}
void SoundSystemAL::stop(const std::string&) {
}

static inline ALenum to_al_format(short channels, short samples) {
	bool stereo = (channels > 1);
	switch(samples) {
		case 16:
			return stereo ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16;
		case 8:
			return stereo ? AL_FORMAT_STEREO8 : AL_FORMAT_MONO8;
		default:
			return -1;
	}
}

void SoundSystemAL::playAt(const struct SoundDesc& a2, float a3, float a4, float a5, float a6, float a7) {
	this->removeStoppedSounds();
	if(this->playedCnt < MAX_PLAYED) {
		for(int i = 0; i < MAX_PLAYED; ++i) {
			ALint state = AL_STOPPED;
			alGetSourcei(this->sources[i], AL_SOURCE_STATE, &state);
			if(state != AL_PLAYING) {
#ifdef OLDPE_ANDROID
				float pitch = (a7 > 0.25f && a7 < 4.0f) ? a7 : 1.0f;
				float sx = 0.0f, sy = 0.0f, sz = 0.0f;
				if(!(a3 == 0.0f && a4 == 0.0f && a5 == 0.0f)) {
					float dx = a3 - s_listenerX;
					float dy = a4 - s_listenerY;
					float dz = a5 - s_listenerZ;
					float d = sqrtf(dx * dx + dy * dy + dz * dz);
					if(d > 0.05f) {
						// Keep within AL_REFERENCE_DISTANCE (5.0) so SoundEngine's own distance gain isn't attenuated twice.
						float k = (d < 1.5f ? d : 1.5f) / d;
						sx = dx * k;
						sy = dy * k;
						sz = dz * k;
					}
				}
				alSourcef(this->sources[i], AL_PITCH, pitch);
				alSourcef(this->sources[i], AL_GAIN, a6);
				alSource3f(this->sources[i], AL_POSITION, sx, sy, sz);
#else
				(void)a3; (void)a4; (void)a5; (void)a7;
				alSourcef(this->sources[i], AL_PITCH, 1);
				alSourcef(this->sources[i], AL_GAIN, a6);
				alSource3f(this->sources[i], AL_POSITION, 0, 0, 0);
#endif
				alSourcei(this->sources[i], AL_LOOPING, AL_FALSE);
				alSource3f(this->sources[i], AL_VELOCITY, 0.0f, 0.0f, 0.0f);
				alSourcef(this->sources[i], AL_REFERENCE_DISTANCE, 5.0f);
				alSourcef(this->sources[i], AL_MAX_DISTANCE, 16.0f);
				alBufferData(this->buffers[i], to_al_format(a2.channels, a2.bytesPerSample * 8), a2.field_0, a2.field_4, a2.sampleRate);
				alSourcei(this->sources[i], AL_BUFFER, this->buffers[i]);
				alSourcePlay(this->sources[i]);
				break;
			}
		}
	}
}

#ifdef OLDPE_ANDROID
void oldpe_sound_set_suspended(bool suspended) {
	if(!s_alDevice) return;
	typedef void (ALC_APIENTRY *PFN_alcDevicePauseSOFT)(ALCdevice*);
	typedef void (ALC_APIENTRY *PFN_alcDeviceResumeSOFT)(ALCdevice*);
	static PFN_alcDevicePauseSOFT pfnPause = (PFN_alcDevicePauseSOFT)alcGetProcAddress(s_alDevice, "alcDevicePauseSOFT");
	static PFN_alcDeviceResumeSOFT pfnResume = (PFN_alcDeviceResumeSOFT)alcGetProcAddress(s_alDevice, "alcDeviceResumeSOFT");
	alListenerf(AL_GAIN, suspended ? 0.0f : 1.0f);
	if(suspended) {
		if(pfnPause) pfnPause(s_alDevice);
	} else {
		if(pfnResume) pfnResume(s_alDevice);
	}
}
#endif

bool oldpe_sound_weather_upload_rain(int variant, const SoundDesc* outdoorDesc, const SoundDesc* indoorDesc) {
	if(!s_weatherAlReady || variant < 0 || variant >= WEATHER_RAIN_VARIANTS) return false;
	if(outdoorDesc && outdoorDesc->field_0 && outdoorDesc->field_4 > 0 && !s_weatherRainOutReady[variant]) {
		ALenum fmt = to_al_format(outdoorDesc->channels, outdoorDesc->bytesPerSample * 8);
		if(fmt != (ALenum)-1) {
			alBufferData(s_weatherRainOutBufs[variant], fmt, outdoorDesc->field_0, outdoorDesc->field_4, outdoorDesc->sampleRate);
			s_weatherRainOutReady[variant] = true;
		}
	}
	if(indoorDesc && indoorDesc->field_0 && indoorDesc->field_4 > 0 && !s_weatherRainInReady[variant]) {
		ALenum fmt = to_al_format(indoorDesc->channels, indoorDesc->bytesPerSample * 8);
		if(fmt != (ALenum)-1) {
			alBufferData(s_weatherRainInBufs[variant], fmt, indoorDesc->field_0, indoorDesc->field_4, indoorDesc->sampleRate);
			s_weatherRainInReady[variant] = true;
		}
	}
	return s_weatherRainOutReady[variant];
}

void oldpe_sound_weather_play_rain_layer(int variant, bool indoor, float layerGain, float baseGain, float pitch, float posX, float posY, float posZ) {
	if(!s_weatherAlReady || variant < 0 || variant >= WEATHER_RAIN_VARIANTS) return;
	ALuint buf = 0;
	if(indoor && s_weatherRainInReady[variant]) {
		buf = s_weatherRainInBufs[variant];
	} else if(s_weatherRainOutReady[variant]) {
		buf = s_weatherRainOutBufs[variant];
		indoor = false;
	}
	if(!buf || layerGain <= 0.001f) return;

	int slot = -1;
	for(int i = 0; i < WEATHER_RAIN_VOICES; ++i) {
		int idx = (s_weatherRainNextVoice + i) % WEATHER_RAIN_VOICES;
		ALint state = AL_STOPPED;
		alGetSourcei(s_weatherRainSrcs[idx], AL_SOURCE_STATE, &state);
		if(state != AL_PLAYING) {
			slot = idx;
			break;
		}
	}
	if(slot < 0) {
		slot = s_weatherRainNextVoice;
		alSourceStop(s_weatherRainSrcs[slot]);
	}
	s_weatherRainNextVoice = (slot + 1) % WEATHER_RAIN_VOICES;

	ALuint src = s_weatherRainSrcs[slot];
	s_weatherRainSrcIndoor[slot] = indoor;
	s_weatherRainSrcBaseGain[slot] = baseGain;

	alSourcei(src, AL_BUFFER, buf);
	alSourcei(src, AL_LOOPING, AL_FALSE);
	alSource3f(src, AL_POSITION, posX, posY, posZ);
	alSource3f(src, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
	alSourcef(src, AL_REFERENCE_DISTANCE, 6.0f);
	alSourcef(src, AL_MAX_DISTANCE, 24.0f);
	alSourcef(src, AL_PITCH, pitch);
	alSourcef(src, AL_GAIN, layerGain * baseGain);
	alSourcePlay(src);
}

void oldpe_sound_weather_update_rain_gains(float outdoorGain, float indoorGain) {
	if(!s_weatherAlReady) return;
	for(int i = 0; i < WEATHER_RAIN_VOICES; ++i) {
		ALuint src = s_weatherRainSrcs[i];
		if(!src) continue;
		ALint state = AL_STOPPED;
		alGetSourcei(src, AL_SOURCE_STATE, &state);
		if(state != AL_PLAYING) continue;
		float g = (s_weatherRainSrcIndoor[i] ? indoorGain : outdoorGain) * s_weatherRainSrcBaseGain[i];
		if(g <= 0.0015f) {
			alSourceStop(src);
		} else {
			alSourcef(src, AL_GAIN, g);
		}
	}
}

void oldpe_sound_weather_stop_all_rain() {
	if(!s_weatherAlReady) return;
	for(int i = 0; i < WEATHER_RAIN_VOICES; ++i) {
		if(s_weatherRainSrcs[i]) {
			alSourceStop(s_weatherRainSrcs[i]);
		}
	}
	for(int i = 0; i < WEATHER_THUNDER_VOICES; ++i) {
		if(s_weatherThunderSrcs[i]) {
			alSourceStop(s_weatherThunderSrcs[i]);
		}
	}
}

void oldpe_sound_weather_play_thunder(int variant, const SoundDesc* desc, float gain, float pitch, float posX, float posY, float posZ) {
	if(!s_weatherAlReady || variant < 0 || variant >= WEATHER_THUNDER_VARIANTS) return;
	if(!desc || !desc->field_0 || desc->field_4 <= 0 || gain <= 0.002f) return;
	if(!s_weatherThunderBufReady[variant]) {
		ALenum fmt = to_al_format(desc->channels, desc->bytesPerSample * 8);
		if(fmt == (ALenum)-1) return;
		alBufferData(s_weatherThunderBufs[variant], fmt, desc->field_0, desc->field_4, desc->sampleRate);
		s_weatherThunderBufReady[variant] = true;
	}

	int slot = -1;
	for(int i = 0; i < WEATHER_THUNDER_VOICES; ++i) {
		int idx = (s_weatherThunderNextVoice + i) % WEATHER_THUNDER_VOICES;
		ALint state = AL_STOPPED;
		alGetSourcei(s_weatherThunderSrcs[idx], AL_SOURCE_STATE, &state);
		if(state != AL_PLAYING) {
			slot = idx;
			break;
		}
	}
	if(slot < 0) {
		slot = s_weatherThunderNextVoice;
		alSourceStop(s_weatherThunderSrcs[slot]);
	}
	s_weatherThunderNextVoice = (slot + 1) % WEATHER_THUNDER_VOICES;

	ALuint src = s_weatherThunderSrcs[slot];
	alSourcei(src, AL_BUFFER, s_weatherThunderBufs[variant]);
	alSourcei(src, AL_LOOPING, AL_FALSE);
	alSource3f(src, AL_POSITION, posX, posY, posZ);
	alSource3f(src, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
	alSourcef(src, AL_REFERENCE_DISTANCE, 8.0f);
	alSourcef(src, AL_MAX_DISTANCE, 32.0f);
	alSourcef(src, AL_PITCH, pitch);
	alSourcef(src, AL_GAIN, gain);
	alSourcePlay(src);
}
#endif
#endif
