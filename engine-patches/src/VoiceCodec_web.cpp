#include <cstdint>
#include <emscripten.h>
#include <opus.h>

extern "C" {

EMSCRIPTEN_KEEPALIVE
int oldpe_opus_enc_create(int sampleRate, int bitrate) {
	if(sampleRate <= 0) sampleRate = 16000;
	if(bitrate <= 0) bitrate = 20000;
	int err = 0;
	OpusEncoder* enc = opus_encoder_create(sampleRate, 1, OPUS_APPLICATION_VOIP, &err);
	if(err != OPUS_OK || !enc) return 0;
	opus_encoder_ctl(enc, OPUS_SET_BITRATE(bitrate));
	opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(5));
	opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
	opus_encoder_ctl(enc, OPUS_SET_INBAND_FEC(1));
	opus_encoder_ctl(enc, OPUS_SET_PACKET_LOSS_PERC(5));
	return (int)(uintptr_t)enc;
}

EMSCRIPTEN_KEEPALIVE
void oldpe_opus_enc_destroy(int handle) {
	if(!handle) return;
	opus_encoder_destroy((OpusEncoder*)(uintptr_t)handle);
}

EMSCRIPTEN_KEEPALIVE
int oldpe_opus_encode_f32(int handle, const float* pcmIn, int frameSize, uint8_t* outBuf, int maxOutBytes) {
	if(!handle || !pcmIn || !outBuf || frameSize <= 0 || maxOutBytes <= 0) return -1;
	return opus_encode_float((OpusEncoder*)(uintptr_t)handle, pcmIn, frameSize, outBuf, maxOutBytes);
}

EMSCRIPTEN_KEEPALIVE
int oldpe_opus_dec_create(int sampleRate) {
	if(sampleRate <= 0) sampleRate = 16000;
	int err = 0;
	OpusDecoder* dec = opus_decoder_create(sampleRate, 1, &err);
	if(err != OPUS_OK || !dec) return 0;
	return (int)(uintptr_t)dec;
}

EMSCRIPTEN_KEEPALIVE
void oldpe_opus_dec_destroy(int handle) {
	if(!handle) return;
	opus_decoder_destroy((OpusDecoder*)(uintptr_t)handle);
}

EMSCRIPTEN_KEEPALIVE
int oldpe_opus_decode_f32(int handle, const uint8_t* inBuf, int inLen, float* pcmOut, int frameSize) {
	if(!handle || !pcmOut || frameSize <= 0) return -1;
	const unsigned char* data = (inBuf && inLen > 0) ? (const unsigned char*)inBuf : nullptr;
	int len = (data && inLen > 0) ? inLen : 0;
	return opus_decode_float((OpusDecoder*)(uintptr_t)handle, data, len, pcmOut, frameSize, 0);
}

} // extern "C"
