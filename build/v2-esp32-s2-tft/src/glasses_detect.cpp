#include "glasses_detect.h"

#include <string.h>

namespace
{
const uint16_t META_COMPANY_ID = 0x01AB;
const uint16_t META_TECHNOLOGIES_COMPANY_ID = 0x058E;
const uint16_t LUXOTTICA_COMPANY_ID = 0x0D53;
const uint16_t META_QUEST_SERVICE_UUID = 0xFD5F;
const uint16_t META_SERVICE_UUIDS[] = {0xFEB7, 0xFEB8};
const char META_GLASSES_TOKEN[] = "META_RB_GLASS";

const uint8_t CONFIDENCE_META = 45;
const uint8_t CONFIDENCE_LUXOTTICA = 49;
const uint8_t CONFIDENCE_HEYCYAN = 65;
const uint8_t CONFIDENCE_TOKEN = 72;

// 7905FFF0-B5CE-4E99-A40F-4B1E122D00D0, little-endian on the wire.
const uint8_t HEYCYAN_SERVICE_UUID_LE[16] = {
    0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4,
    0x99, 0x4E, 0xCE, 0xB5, 0xF0, 0xFF, 0x05, 0x79,
};

void considerMatch(GlassesMatch &match, uint8_t confidence, const char *label, const char *reason)
{
  if (confidence > match.confidence)
  {
    match.confidence = confidence;
    match.label = label;
    match.reason = reason;
  }
}

void setGatedReason(GlassesMatch &match, const char *reason)
{
  if (match.gatedReason == nullptr)
    match.gatedReason = reason;
}

bool containsGlassesToken(const uint8_t *data, size_t length)
{
  const size_t tokenLength = sizeof(META_GLASSES_TOKEN) - 1;
  if (length < tokenLength)
    return false;

  for (size_t offset = 0; offset + tokenLength <= length; ++offset)
  {
    if (memcmp(data + offset, META_GLASSES_TOKEN, tokenLength) == 0)
      return true;
  }
  return false;
}

void considerServiceUuid(uint16_t serviceUuid, GlassesMatch &match)
{
  if (serviceUuid == META_QUEST_SERVICE_UUID)
  {
    setGatedReason(match, "service UUID 0xFD5F requires a company-ID glasses token");
    return;
  }

  for (uint16_t metaServiceUuid : META_SERVICE_UUIDS)
  {
    if (serviceUuid == metaServiceUuid)
    {
      considerMatch(match, CONFIDENCE_META, "Meta UUID", "Meta member service UUID");
      return;
    }
  }
}

void considerHeyCyanUuid(const uint8_t *data, bool serviceData, GlassesMatch &match)
{
  if (memcmp(data, HEYCYAN_SERVICE_UUID_LE, sizeof(HEYCYAN_SERVICE_UUID_LE)) == 0)
  {
    considerMatch(match, CONFIDENCE_HEYCYAN, "HeyCyan SDK",
                  serviceData ? "HeyCyan SDK service-data UUID" : "HeyCyan SDK service UUID");
  }
}

void considerManufacturerData(const uint8_t *data, size_t dataLength,
                              bool enableExperimentalGlassesToken, GlassesMatch &match)
{
  if (dataLength < 2)
    return;

  const uint16_t companyId = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
  const bool metaCompany = companyId == META_COMPANY_ID || companyId == META_TECHNOLOGIES_COMPANY_ID;

  if (enableExperimentalGlassesToken && metaCompany &&
      containsGlassesToken(data + 2, dataLength - 2))
  {
    considerMatch(match, CONFIDENCE_TOKEN, "Glasses?", "experimental META_RB_GLASS token");
  }

  if (companyId == META_COMPANY_ID)
    considerMatch(match, CONFIDENCE_META, "Meta/Quest", "Meta company ID 0x01AB");
  else if (companyId == META_TECHNOLOGIES_COMPANY_ID)
    setGatedReason(match, "company ID 0x058E requires glasses token");
  else if (companyId == LUXOTTICA_COMPANY_ID)
    considerMatch(match, CONFIDENCE_LUXOTTICA, "Luxottica?", "Luxottica company ID 0x0D53");
}
}

void classifyGlassesPayload(const uint8_t *payload, size_t payloadLength,
                            bool enableExperimentalGlassesToken, GlassesMatch &match)
{
  match = GlassesMatch{};
  if (payload == nullptr || payloadLength == 0)
    return;

  size_t offset = 0;
  while (offset + 1 < payloadLength)
  {
    const uint8_t adLength = payload[offset];
    if (adLength == 0 || adLength > payloadLength - offset - 1)
      break;

    const uint8_t adType = payload[offset + 1];
    const uint8_t *data = payload + offset + 2;
    const size_t dataLength = adLength - 1;

    if (adType == 0x02 || adType == 0x03)
    {
      for (size_t i = 0; i + 1 < dataLength; i += 2)
        considerServiceUuid((uint16_t)data[i] | ((uint16_t)data[i + 1] << 8), match);
    }
    else if (adType == 0x16)
    {
      if (dataLength >= 2)
        considerServiceUuid((uint16_t)data[0] | ((uint16_t)data[1] << 8), match);
    }
    else if (adType == 0x06 || adType == 0x07)
    {
      for (size_t i = 0; i + sizeof(HEYCYAN_SERVICE_UUID_LE) <= dataLength;
           i += sizeof(HEYCYAN_SERVICE_UUID_LE))
      {
        considerHeyCyanUuid(data + i, false, match);
      }
    }
    else if (adType == 0x21)
    {
      if (dataLength >= sizeof(HEYCYAN_SERVICE_UUID_LE))
        considerHeyCyanUuid(data, true, match);
    }
    else if (adType == 0xFF)
    {
      considerManufacturerData(data, dataLength, enableExperimentalGlassesToken, match);
    }

    offset += 1 + adLength;
  }
}
