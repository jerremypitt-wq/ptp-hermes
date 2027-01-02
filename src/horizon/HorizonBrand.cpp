#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПДА «Горизонт» / CFT «Hermes» - два бренда одного прибора (см. HorizonBrand.h).
#ifdef HORIZON_UI

#include "horizon/HorizonBrand.h"
#include <stdio.h>

namespace HorizonBrand {

// Пункт «Лого» в настройках. Порядок совпадает с Id: 0 - светлая сторона
// (по умолчанию), 1 - тёмная. Строки короткие: на 3.5" в списке видно
// первые ~20 символов.
const char *const kNames[(int)Id::COUNT] = {
    "ПДА «Горизонт»",
    "CFT \"Hermes\"",
};

const char *title(Id id)
{
    return id == Id::CFT ? "CFT \"Hermes\"" : "ПДА «Горизонт»";
}

const char *abbr(Id id)
{
    return id == Id::CFT ? "CFT" : "ПДА";
}

const char *meaning(Id id)
{
    return id == Id::CFT ? "Combat Field Tablet" : "Персональный цифровой ассистент";
}

void footer(Id id, const char *version, char *out, size_t cap)
{
    if (!out || cap == 0)
        return;
    // Формат «<название> v.<версия>»: так подпись читается и на 3.5",
    // и не зависит от того, какая сторона выбрана.
    snprintf(out, cap, "%s v.%s", title(id), version ? version : "");
}

} // namespace HorizonBrand

#endif // HORIZON_UI
