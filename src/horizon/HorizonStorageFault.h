#pragma once

// Межзадачный индикатор отдельных ошибок загрузки/записи встроенного радио.
// Он липкий до перезагрузки: успешный повтор не доказывает сохранность данных.
// Отсутствие флага не доказывает исправность ФС.
namespace HorizonStorageFault {
void noteRadioSaveFailure();
bool radioSaveFailed();
// Непроверенная загрузка warm.dat также блокирует автоматическую запись NodeDB.
void noteWarmLoadFailure();
bool warmLoadFailed();
// Отдельно: радио отказалось добавить неизвестный узел из-за лимита/памяти.
void noteRadioAdmissionBlocked();
bool radioAdmissionBlocked();
} // namespace HorizonStorageFault
