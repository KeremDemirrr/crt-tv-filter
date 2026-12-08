// Uygulamanın ortak durumu (main.cpp'de tanımlı)
#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include "params.h"

CRTParams GetParams(uint64_t* version = nullptr);   // her thread'den okunabilir
void SetParams(const CRTParams& p);                 // ana thread: belleğe yaz, kısa gecikmeyle dosyaya kaydet
bool FilterEnabled();
void SetFilterEnabled(bool on);                     // ana thread
void PostToMain(std::function<void()> fn);          // başka thread'den ana thread'e iş gönder
double NowSeconds();
void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string ExecutablePath();
void ShowError(const std::string& title, const std::string& text);   // ana thread
