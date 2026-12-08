#pragma once
#include <gtk/gtk.h>
class Backend;
/// Ayarlar penceresi (açıksa öne getirir). Arka uç, desteklenmeyen seçenekleri pasif göstermek için
void ShowSettingsWindow(GtkApplication* app, const Backend* backend);
/// Ayarlar dışarıdan değişince (hazır ayar, başka kopya) kontrolleri güncelle
void RefreshSettingsWindow();
