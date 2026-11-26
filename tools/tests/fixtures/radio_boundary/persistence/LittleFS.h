#pragma once
// Подмена LittleFS тем же in-memory double: не настоящая реализация ESP32.
#include "PortduinoFS.h"
#define LittleFS PortduinoFS
