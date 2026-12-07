#pragma once

#include <stdint.h>

#include "preset.h"

// Shared by the console's source files (console.cpp, web_ops.cpp).
namespace console_files {

void twoDigits(int n, char* out);
void copyText(char* dst, int cap, const char* src);
// "set", 3 -> "set_03.bin"
void fileName(char* out, const char* prefix, int slot);
// The project being saved or loaded, and its file image: static, main loop only.
extern ProjectData gProject;
extern uint8_t gProjectFile[kProjectBytes];

}  // namespace console_files
