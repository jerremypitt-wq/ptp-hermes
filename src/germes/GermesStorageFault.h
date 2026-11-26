#pragma once

// Межзадачный индикатор ошибки записи радио в сборке с PacketAPI. Он намеренно
// липкий до перезагрузки: поздний успешный повтор не доказывает, что другие
// изменения были сохранены. Отсутствие флага не доказывает исправность ФС.
namespace GermesStorageFault {
void noteRadioSaveFailure();
bool radioSaveFailed();
} // namespace GermesStorageFault
