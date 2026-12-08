#pragma once
/// Sistem imleçlerini boş imleçle değiştir / kullanıcının şemasını geri yükle
void SetSystemCursorsHidden(bool hide);
/// Çökme sonrası güvenlik: açılışta ve çıkışta her zaman çağrılır
void RestoreSystemCursors();
