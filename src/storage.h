#pragma once
// Settings, tool library and job library in the ESP32's internal flash (NVS).
// Works without an SD card. Each record carries a format version; a record
// from an incompatible firmware is ignored and replaced by defaults.

#include "model.h"

namespace Storage {

void begin();  // loads everything; seeds examples on the very first boot

Hob::Settings& settings();
void saveSettings();
void resetSettings();  // factory defaults (tools and jobs are kept)

Hob::Tool& tool(int slot);
void saveTool(int slot);
void deleteTool(int slot);

Hob::Job& job(int slot);
void saveJob(int slot);
void deleteJob(int slot);

int firstFreeTool();  // -1 when full
int firstFreeJob();

}  // namespace Storage
