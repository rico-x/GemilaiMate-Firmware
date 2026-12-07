#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <functional>

class AsyncWebServerRequest;
class Settings;
struct SystemInfo;

// Finds a profile by id in the built-in and imported catalogs.
using MachineProfileLookup = std::function<bool(const String &id, JsonDocument &profile)>;

// Profiles use the ordinary settings API; this only validates their envelope and subset.
bool validateMachineProfile(JsonVariantConst value, String &error);
// A selection given as an id + hash reference is checked against the profile `lookup` finds, unless it equals
// `currentSelection`, the one already saved.
bool validateMachineProfileRequest(AsyncWebServerRequest *request, const SystemInfo &system, bool hardwareSupported,
                                   const String &currentSelection, const MachineProfileLookup &lookup, String &error);
bool addMachineProfileSettings(JsonDocument &doc, const Settings &settings, const SystemInfo &system, bool hardwareSupported);

void logMachineProfile(const char *event, const String &selection);

String machineProfileHash(JsonVariantConst profile);
bool machineProfileReference(const String &selection, String &result);
bool isMachineProfileReference(JsonVariantConst value);

bool loadBuiltinMachineProfile(const String &id, JsonDocument &profile);
void addBuiltinMachineProfiles(JsonArray result);
