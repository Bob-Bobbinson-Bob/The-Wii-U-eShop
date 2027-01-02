#pragma once

// wut's coreinit headers provide BOOL TRUE/FALSE and the HOME button menu call through this
// header. The syntax harness compiles the NUS sources on the host, so minimal declarations live
// here.
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

void OSEnableHomeButtonMenu(int enable);
