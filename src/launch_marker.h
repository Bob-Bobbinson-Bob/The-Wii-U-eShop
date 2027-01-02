#pragma once
#include <cstdint>

// Per-instance launch marker: wiiu/wiiu-eshop/wiiu-eshop-launch-<instance>.txt
// The Wii U Menu writes the header when an applet takes the foreground. The eShop hooks
// add timestamped lines to shared memory and a small eShop thread writes them to the SD
// card, so the file shows how far a launch got even if the eShop later hangs.
void launch_marker_release(uint32_t instance);                 // Wii U Menu only (ON_RELEASE_FOREGROUND)
void launch_marker_menu_closed(uint32_t closedInstance);       // Wii U Menu only (ON_ACQUIRED_FOREGROUND)
void launch_marker_mark(const char *fmt, ...);                 // any hook/thread; shared memory only
void launch_marker_open(char kind, const char *path);          // FSOpenFile hook entry
void launch_marker_connect(uint32_t port);                     // loopback connect hook entry
bool launch_marker_own_thread();                               // true on the eShop marker writer thread
