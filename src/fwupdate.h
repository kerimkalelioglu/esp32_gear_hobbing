#pragma once
// SD-card firmware update. At boot, if the SD root holds a valid ESP32 image
// named fw_v*.bin, the operator is asked to confirm. The image is written to
// the inactive OTA slot and only booted after verification, so a bad file or
// an interrupted write never touches the running firmware.

namespace FwUpdate {

bool imagePresent();

// Prompts (OK = update, DOWN = skip, 30 s timeout = skip). On success the board
// reboots and this never returns.
void promptAndApply();

}  // namespace FwUpdate
