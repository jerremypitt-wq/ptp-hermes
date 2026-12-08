#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» / CFT «Hermes» - два бренда одного прибора (см. GermesBrand.h).
#ifdef GERMES_UI

#include "germes/GermesBrand.h"
#include "germes/HzDossierProfileRuntime.h"
#include <stdio.h>

namespace GermesBrand {

// Пункт «Лого» в настройках. Порядок совпадает с Id: 0 - светлая сторона
// (по умолчанию), 1 - тёмная. Строки короткие: на 3.5" в списке видно
// первые ~20 символов.
const char *const kNames[(int)Id::COUNT] = {
    "ПТК «Гермес»",
    "CFT \"Hermes\"",
};

const char *title(Id id)
{
    const char *profileTitle = HzDossierProfileRuntime::appTitle();
    if (profileTitle && profileTitle[0]) return profileTitle;
    return id == Id::CFT ? "CFT \"Hermes\"" : "ПТК «Гермес»";
}

const char *abbr(Id id)
{
    return id == Id::CFT ? "CFT" : "ПТК";
}

const char *meaning(Id id)
{
    const char *profileSubtitle = HzDossierProfileRuntime::subtitle();
    if (profileSubtitle && profileSubtitle[0]) return profileSubtitle;
    return id == Id::CFT ? "Combat Field Tablet" : "Полевой тактический комплекс";
}

void footer(Id id, const char *version, char *out, size_t cap)
{
    if (!out || cap == 0)
        return;
    // Формат «<название> v.<версия>»: так подпись читается и на 3.5",
    // и не зависит от того, какая сторона выбрана.
    snprintf(out, cap, "%s v.%s", title(id), version ? version : "");
}

} // namespace GermesBrand

#endif // GERMES_UI
