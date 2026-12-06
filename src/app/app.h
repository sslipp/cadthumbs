#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

// Command line mode (--register, --render, ...). Returns the exit code.
int runCommandLine(int argc, wchar_t** argv);

// The settings window. `initialFile` is shown in the preview if not empty.
int runWindow(HINSTANCE instance, int show, const std::wstring& initialFile);

// A small made-up part, as a binary STL, for the preview.
std::vector<std::uint8_t> sampleModel();

// Starts another copy of this program with administrator rights and waits
// for it. Returns false if the user declined or it reported a failure.
bool runElevated(HWND owner, const std::wstring& arguments);
