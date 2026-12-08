#pragma once
#include <gtk/gtk.h>
#include <functional>
/// Bildirim alanı simgesi ve menüsü (macOS menü çubuğu / Windows tepsi menüsü ile aynı)
void TrayCreate(GtkApplication* app, void (*quit)(), std::function<void()> showSettings);
void TrayUpdate();   // açık/kapalı işaretini güncelle
void TrayDestroy();
