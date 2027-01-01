#pragma once
/**
 * The NUS backend as the store front-end sees it: a few JSON endpoints on the plugin's own
 * local server, next to the store's own /dl endpoint.
 *
 *   /nus/info?tid=<16 hex>       real title.tmd metadata (version, size, contents, availability)
 *   /nus/download?tid=&to=&install=&keep=&key=   starts a download (and install) job
 *   /nus/system?tid=&to=&key=&ver=   hands the title to the Download Management (nn::nim)
 *   /nus/system?tid=&remove=1    removes the title's task from the Download Management
 *   /nus/status                  progress of the running job
 *   /nus/cancel                  cancels the running job
 *   /nus/installed?tid=          asks MCP whether the title is installed
 *   /nus/version                 backend availability (CDN host, OTP/common key)
 *
 * Nothing here simulates: /nus/info reads the NUS, /nus/download runs the NUSspli pipeline,
 * /nus/status reports its real counters.
 */
#include <cstdint>

typedef void (*NusReplyJsonFn)(int client, const char *json);

// Returns true when the path was handled.
bool nus_api_dispatch(int client, const char *path, const char *query, NusReplyJsonFn reply);

// True on threads owned by the backend (the plugin's hooks must ignore them).
bool nus_api_own_thread();

// The eShop is closing its socket library / the applet is gone.
void nus_api_closing();
void nus_api_forget();

// Short description of the backend state for the store's /ping answer (never blocks).
const char *nus_api_summary();
