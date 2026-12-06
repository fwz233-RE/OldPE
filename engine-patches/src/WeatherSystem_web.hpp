#pragma once
#include <stdint.h>

struct Minecraft;

void oldpe_init_weather_support();
void oldpe_weather_reset();
void oldpe_weather_set_server_state(bool isRaining, bool isThundering, bool isNether);
void oldpe_weather_spawn_lightning(int32_t x, int32_t y, int32_t z, int32_t seed, Minecraft* mc);
void oldpe_weather_tick(Minecraft* mc);
void oldpe_weather_render(Minecraft* mc, float partialTick);

float oldpe_weather_get_rain_level(float partialTick);
float oldpe_weather_get_thunder_level(float partialTick);
float oldpe_weather_get_lightning_flash(float partialTick);
