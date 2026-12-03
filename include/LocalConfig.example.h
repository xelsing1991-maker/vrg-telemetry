#pragma once

// 1: при загрузке записывать эти данные в настройки устройства.
// 0: использовать Wi-Fi, сохранённый через веб-панель.
#define VRG_CONFIG_WIFI_ENABLED 0
#define VRG_CONFIG_WIFI_SSID ""
#define VRG_CONFIG_WIFI_PASSWORD ""

// 1: всегда запускать собственную точку и не подключаться к роутеру.
// 0: подключаться к Wi-Fi; recovery AP включится только при ошибке.
#define VRG_FORCE_ACCESS_POINT 0

// Пустые значения создают VRG-Setup-XXXXXX / vrg-XXXXXX.
// Пользовательский пароль точки должен содержать минимум 8 символов.
#define VRG_CONFIG_AP_SSID ""
#define VRG_CONFIG_AP_PASSWORD ""
