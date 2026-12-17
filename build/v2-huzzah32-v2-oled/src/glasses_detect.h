#pragma once

#include <stddef.h>
#include <stdint.h>

struct GlassesMatch
{
  uint8_t confidence = 0;
  const char *label = "";
  const char *reason = "";
  const char *gatedReason = nullptr;
};

void classifyGlassesPayload(const uint8_t *payload, size_t payloadLength,
                            bool enableExperimentalGlassesToken, GlassesMatch &match);
