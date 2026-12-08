#pragma once
#include <windows.h>
void ShowSettingsWindow(HINSTANCE inst);
/// Ayarlar dışarıdan değişince (hazır ayar menüsü) kontrolleri güncelle
void RefreshSettingsWindow();
/// Tab ile kontroller arasında gezinmek için mesaj döngüsünden çağrılır
bool IsSettingsDialogMessage(MSG* msg);
