#include "horizon_target.h"
// ПТК «Горизонт» - векторные значки интерфейса (см. HorizonTheme::icon).
//
// Зачем свои значки: на 5"/7" шрифты без эмодзи (ui_font_gm_* генерируются
// из Montserrat без emoji-блока), а символы вроде ★ ⚙ ☢ нет ни в одном из
// шрифтов device-ui. Вместо сборки шрифта с эмодзи (он весит мегабайты и
// всё равно не масштабируется) значки рисуются кодом: одна и та же геометрия
// даёт чёткую пиктограмму и на 480x320, и на 800x480.
//
// Как это работает: значок - набор отрезков и окружностей в нормированной
// системе [0..1]. Растеризация - с покрытием: для каждого пикселя считается
// расстояние до ближайшего отрезка, из него берётся альфа. Результат кладётся
// в A8-маску (lv_canvas), а цвет задаётся штатным image_recolor, поэтому один
// и тот же значок красится в акцент любой темы без перерисовки.
//
// Стоимость: 34x34 = 1156 пикселей * ~20 примитивов ≈ 20 тыс. операций на
// значок, 8 плиток меню - единицы миллисекунд на слабом ядре, и только при
// построении экрана (не в цикле LVGL).
#ifdef HORIZON_UI

#include "horizon/HorizonTheme.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HzTacticalMenuMasks.h"

#include "lvgl.h"
#include <math.h>
#include <stdlib.h>

using namespace HorizonStrings;

namespace {

// --- геометрия значка в нормированных координатах -------------------------
struct Seg {
    float x0, y0, x1, y1;
    float w; // толщина в долях стороны
};

constexpr int kMaxPrim = 48;

struct Shape {
    Seg segs[kMaxPrim];
    int n = 0;
    void line(float x0, float y0, float x1, float y1, float w = 0.09f)
    {
        if (n < kMaxPrim)
            segs[n++] = {x0, y0, x1, y1, w};
    }
    void rect(float x, float y, float w, float h, float t = 0.09f)
    {
        line(x, y, x + w, y, t);
        line(x + w, y, x + w, y + h, t);
        line(x + w, y + h, x, y + h, t);
        line(x, y + h, x, y, t);
    }
    void rectFill(float x, float y, float w, float h, float t = 0.09f) { rect(x, y, w, h, t); }
    // Окружность как 20-угольник: для 34px этого достаточно, а код простой.
    void circle(float cx, float cy, float r, float t = 0.09f, int steps = 20)
    {
        float px = cx + r, py = cy;
        for (int i = 1; i <= steps; i++) {
            float a = 6.2831853f * (float)i / (float)steps;
            float x = cx + r * cosf(a), y = cy + r * sinf(a);
            line(px, py, x, y, t);
            px = x;
            py = y;
        }
    }
    // Дуга (для «волн» эфира и дужки замка), углы в градусах.
    void arc(float cx, float cy, float r, float a0, float a1, float t = 0.09f, int steps = 10)
    {
        float px = cx + r * cosf(a0 * 0.0174533f), py = cy + r * sinf(a0 * 0.0174533f);
        for (int i = 1; i <= steps; i++) {
            float a = (a0 + (a1 - a0) * (float)i / (float)steps) * 0.0174533f;
            float x = cx + r * cosf(a), y = cy + r * sinf(a);
            line(px, py, x, y, t);
            px = x;
            py = y;
        }
    }
};

void buildShape(HorizonIcon::Id id, Shape &s)
{
    switch (id) {
    case HorizonIcon::GeneralChat: // общий канал: мегафон с волнами
        s.line(0.08f, 0.36f, 0.34f, 0.36f);
        s.line(0.34f, 0.36f, 0.62f, 0.16f);
        s.line(0.62f, 0.16f, 0.62f, 0.84f);
        s.line(0.62f, 0.84f, 0.34f, 0.64f);
        s.line(0.34f, 0.64f, 0.08f, 0.64f);
        s.line(0.08f, 0.64f, 0.08f, 0.36f);
        s.line(0.30f, 0.64f, 0.30f, 0.88f, 0.08f);  // рукоять
        s.arc(0.56f, 0.50f, 0.30f, -32.f, 32.f, 0.06f); // волна 1
        s.arc(0.56f, 0.50f, 0.44f, -30.f, 30.f, 0.06f); // волна 2
        break;
    case HorizonIcon::Refresh: // clockwise arrow, independent of the selected font
        s.arc(0.50f, 0.50f, 0.35f, 25.f, 335.f, 0.105f, 24);
        s.line(0.64f, 0.35f, 0.84f, 0.35f, 0.105f);
        s.line(0.84f, 0.14f, 0.84f, 0.35f, 0.105f);
        break;
    case HorizonIcon::FavoriteOutline:
    case HorizonIcon::FavoriteFilled:
    case HorizonIcon::SquadChat:
        // Пятилуч без цикла: вершины посчитаны заранее (r=0.40, центр 0.5/0.54).
        // Так геометрию видно в коде без вычислений в уме - и её можно
        // проверить офлайн-растеризатором (tools or preview).
        s.line(0.500f, 0.140f, 0.594f, 0.404f, 0.09f);
        s.line(0.594f, 0.404f, 0.878f, 0.404f, 0.09f);
        s.line(0.878f, 0.404f, 0.648f, 0.568f, 0.09f);
        s.line(0.648f, 0.568f, 0.734f, 0.830f, 0.09f);
        s.line(0.734f, 0.830f, 0.500f, 0.668f, 0.09f);
        s.line(0.500f, 0.668f, 0.266f, 0.830f, 0.09f);
        s.line(0.266f, 0.830f, 0.352f, 0.568f, 0.09f);
        s.line(0.352f, 0.568f, 0.122f, 0.404f, 0.09f);
        s.line(0.122f, 0.404f, 0.406f, 0.404f, 0.09f);
        s.line(0.406f, 0.404f, 0.500f, 0.140f, 0.09f);
        break;
    case HorizonIcon::Announce: // объявления: вымпел на древке
        s.line(0.20f, 0.10f, 0.20f, 0.90f, 0.09f);
        s.line(0.20f, 0.14f, 0.82f, 0.14f, 0.09f);
        s.line(0.82f, 0.14f, 0.64f, 0.34f, 0.09f);
        s.line(0.64f, 0.34f, 0.82f, 0.54f, 0.09f);
        s.line(0.82f, 0.54f, 0.20f, 0.54f, 0.09f);
        s.circle(0.20f, 0.10f, 0.05f, 0.09f, 8); // навершие
        break;
    case HorizonIcon::Contacts: // две фигуры
        s.circle(0.35f, 0.30f, 0.13f);
        s.arc(0.35f, 0.82f, 0.27f, 190.f, 350.f, 0.09f);
        s.circle(0.70f, 0.36f, 0.10f, 0.07f);
        s.arc(0.70f, 0.80f, 0.20f, 200.f, 340.f, 0.07f);
        break;
    case HorizonIcon::Chats: // открытые чаты: два облачка
        s.rect(0.08f, 0.20f, 0.62f, 0.40f, 0.08f);
        s.line(0.22f, 0.60f, 0.22f, 0.78f, 0.08f); // хвост
        s.line(0.22f, 0.78f, 0.40f, 0.60f, 0.08f);
        s.line(0.62f, 0.20f, 0.86f, 0.20f, 0.07f);
        s.line(0.86f, 0.20f, 0.86f, 0.72f, 0.07f);
        s.line(0.86f, 0.72f, 0.72f, 0.72f, 0.07f);
        break;
    case HorizonIcon::Dossier: // планшет с документом
        s.rect(0.20f, 0.10f, 0.60f, 0.80f);
        s.line(0.32f, 0.32f, 0.68f, 0.32f, 0.07f);
        s.line(0.32f, 0.46f, 0.68f, 0.46f, 0.07f);
        s.line(0.32f, 0.60f, 0.56f, 0.60f, 0.07f);
        break;
    case HorizonIcon::Wallet: // кошелёк
        s.rect(0.10f, 0.28f, 0.80f, 0.54f, 0.09f);
        s.line(0.10f, 0.40f, 0.90f, 0.40f, 0.07f);
        s.rect(0.60f, 0.48f, 0.24f, 0.18f, 0.07f);
        s.circle(0.72f, 0.57f, 0.025f, 0.06f, 8);
        break;
    case HorizonIcon::Settings: // шестерня
        s.circle(0.50f, 0.50f, 0.26f, 0.08f);
        s.circle(0.50f, 0.50f, 0.09f, 0.07f, 12);
        for (int i = 0; i < 8; i++) {
            float a = 6.2831853f * (float)i / 8.f;
            float c = cosf(a), sn = sinf(a);
            s.line(0.50f + 0.28f * c, 0.50f + 0.28f * sn, 0.50f + 0.42f * c, 0.50f + 0.42f * sn, 0.11f);
        }
        break;
    case HorizonIcon::Maps: // складка карты
        s.line(0.08f, 0.24f, 0.36f, 0.14f, 0.08f);
        s.line(0.36f, 0.14f, 0.64f, 0.26f, 0.08f);
        s.line(0.64f, 0.26f, 0.92f, 0.14f, 0.08f);
        s.line(0.92f, 0.14f, 0.92f, 0.78f, 0.08f);
        s.line(0.92f, 0.78f, 0.64f, 0.88f, 0.08f);
        s.line(0.64f, 0.88f, 0.36f, 0.76f, 0.08f);
        s.line(0.36f, 0.76f, 0.08f, 0.88f, 0.08f);
        s.line(0.08f, 0.88f, 0.08f, 0.24f, 0.08f);
        s.line(0.36f, 0.14f, 0.36f, 0.76f, 0.05f);
        s.line(0.64f, 0.26f, 0.64f, 0.88f, 0.05f);
        break;
    case HorizonIcon::Battery: // батарея
        s.rect(0.08f, 0.30f, 0.72f, 0.40f);
        s.rectFill(0.80f, 0.42f, 0.10f, 0.16f, 0.10f);
        s.line(0.18f, 0.40f, 0.18f, 0.60f, 0.10f);
        s.line(0.30f, 0.40f, 0.30f, 0.60f, 0.10f);
        s.line(0.42f, 0.40f, 0.42f, 0.60f, 0.10f);
        break;
    case HorizonIcon::Radio: // антенна и волны
        s.line(0.50f, 0.86f, 0.50f, 0.40f);
        s.line(0.36f, 0.86f, 0.64f, 0.86f);
        s.circle(0.50f, 0.34f, 0.07f, 0.08f, 12);
        s.arc(0.50f, 0.34f, 0.20f, -60.f, 60.f, 0.06f);
        s.arc(0.50f, 0.34f, 0.32f, -50.f, 50.f, 0.06f);
        break;
    case HorizonIcon::Beacons: // маяк-булавка
        s.circle(0.50f, 0.36f, 0.20f, 0.08f);
        s.line(0.33f, 0.48f, 0.50f, 0.86f, 0.08f);
        s.line(0.67f, 0.48f, 0.50f, 0.86f, 0.08f);
        s.circle(0.50f, 0.36f, 0.06f, 0.06f, 10);
        break;
    case HorizonIcon::Warning: // треугольник с «!»
        s.line(0.50f, 0.12f, 0.94f, 0.86f);
        s.line(0.94f, 0.86f, 0.06f, 0.86f);
        s.line(0.06f, 0.86f, 0.50f, 0.12f);
        s.line(0.50f, 0.38f, 0.50f, 0.62f, 0.11f);
        s.line(0.50f, 0.72f, 0.50f, 0.76f, 0.11f);
        break;
    case HorizonIcon::Lock: // замок
        s.rect(0.18f, 0.46f, 0.64f, 0.42f, 0.08f);
        s.arc(0.50f, 0.46f, 0.17f, 180.f, 360.f, 0.08f);
        s.circle(0.50f, 0.66f, 0.05f, 0.09f, 8); // скважина
        break;
    case HorizonIcon::Trash: // корзина
        s.line(0.12f, 0.26f, 0.88f, 0.26f);
        s.line(0.36f, 0.26f, 0.40f, 0.14f, 0.08f);
        s.line(0.40f, 0.14f, 0.60f, 0.14f, 0.08f);
        s.line(0.60f, 0.14f, 0.64f, 0.26f, 0.08f);
        s.line(0.20f, 0.26f, 0.28f, 0.88f, 0.08f);
        s.line(0.80f, 0.26f, 0.72f, 0.88f, 0.08f);
        s.line(0.28f, 0.88f, 0.72f, 0.88f, 0.08f);
        break;
    case HorizonIcon::Clock: // часы
        s.circle(0.50f, 0.50f, 0.38f, 0.08f);
        s.line(0.50f, 0.50f, 0.50f, 0.26f, 0.07f);
        s.line(0.50f, 0.50f, 0.68f, 0.58f, 0.07f);
        break;
    case HorizonIcon::Edit: // карандаш с остриём и линией ввода
        s.line(0.23f, 0.66f, 0.68f, 0.21f, 0.10f);
        s.line(0.36f, 0.79f, 0.81f, 0.34f, 0.10f);
        s.line(0.68f, 0.21f, 0.81f, 0.34f, 0.09f);
        s.line(0.23f, 0.66f, 0.18f, 0.84f, 0.07f);
        s.line(0.18f, 0.84f, 0.36f, 0.79f, 0.07f);
        s.line(0.61f, 0.28f, 0.74f, 0.41f, 0.06f);
        s.line(0.48f, 0.85f, 0.86f, 0.85f, 0.06f);
        break;
    case HorizonIcon::Home: // дом с открытым дверным проёмом
        s.line(0.08f, 0.47f, 0.50f, 0.11f);
        s.line(0.50f, 0.11f, 0.92f, 0.47f);
        s.line(0.20f, 0.37f, 0.20f, 0.87f);
        s.line(0.20f, 0.87f, 0.40f, 0.87f);
        s.line(0.40f, 0.87f, 0.40f, 0.58f);
        s.line(0.40f, 0.58f, 0.60f, 0.58f);
        s.line(0.60f, 0.58f, 0.60f, 0.87f);
        s.line(0.60f, 0.87f, 0.80f, 0.87f);
        s.line(0.80f, 0.87f, 0.80f, 0.37f);
        break;
    default:
        s.rect(0.2f, 0.2f, 0.6f, 0.6f);
        break;
    }
}

// Расстояние от точки до отрезка.
float distSeg(float px, float py, const Seg &s)
{
    float dx = s.x1 - s.x0, dy = s.y1 - s.y0;
    float len2 = dx * dx + dy * dy;
    float t = 0.f;
    if (len2 > 1e-9f)
        t = ((px - s.x0) * dx + (py - s.y0) * dy) / len2;
    if (t < 0.f)
        t = 0.f;
    if (t > 1.f)
        t = 1.f;
    float qx = s.x0 + t * dx - px, qy = s.y0 + t * dy - py;
    return sqrtf(qx * qx + qy * qy);
}

// Растеризация в A8-маску: альфа = покрытие пикселя штрихом.
void rasterize(HorizonIcon::Id id, uint8_t *buf, int size)
{
    Shape sh;
    buildShape(id, sh);
    const float inv = 1.f / (float)size;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            // Центр пикселя в нормированных координатах.
            float px = ((float)x + 0.5f) * inv;
            float py = ((float)y + 0.5f) * inv;
            float best = 1e9f, bestW = 0.09f;
            for (int i = 0; i < sh.n; i++) {
                float d = distSeg(px, py, sh.segs[i]);
                if (d < best) {
                    best = d;
                    bestW = sh.segs[i].w;
                }
            }
            if (id == HorizonIcon::FavoriteFilled) {
                // Same five-point contour on both panels, irrespective of font.
                bool inside = false;
                for (int i = 0; i < sh.n; ++i) {
                    const auto &s = sh.segs[i];
                    if ((s.y0 > py) != (s.y1 > py) &&
                        px < s.x0 + (py - s.y0) * (s.x1 - s.x0) / (s.y1 - s.y0))
                        inside = !inside;
                }
                if (inside) best = 0;
            }
            float half = bestW * 0.5f;
            float a = (half + inv * 0.5f - best) / inv; // покрытие в долях пикселя
            if (a <= 0.f)
                buf[y * size + x] = 0;
            else if (a >= 1.f)
                buf[y * size + x] = 255;
            else
                buf[y * size + x] = (uint8_t)(a * 255.f);
        }
    }
}

bool rasterizeTactical(HorizonIcon::Id id, uint8_t menuSet, uint8_t *buf, int size)
{
    if (!menuSet || menuSet > 3 || id > HorizonIcon::Maps) return false;
    const unsigned index = id == HorizonIcon::Wallet ? 8 :
                           id >= HorizonIcon::Settings ? unsigned(id) - 1 : unsigned(id);
    const auto &mask = HzTacticalMenu::Masks[menuSet - 1][index];
    constexpr unsigned samples = 4;
    const unsigned denominator = size * samples;
    for (unsigned y = 0; y < unsigned(size); ++y) {
        for (unsigned x = 0; x < unsigned(size); ++x) {
            unsigned covered = 0;
            for (unsigned sy = 0; sy < samples; ++sy) {
                const auto row = mask[((y * samples + sy) * HzTacticalMenu::Size) / denominator];
                for (unsigned sx = 0; sx < samples; ++sx)
                    covered += (row >> (((x * samples + sx) * HzTacticalMenu::Size) / denominator)) & 1u;
            }
            buf[y * size + x] = covered * 255 / (samples * samples);
        }
    }
    return true;
}

void cbIconDelete(lv_event_t *e)
{
    void *buf = lv_event_get_user_data(e);
    if (buf)
        lv_free(buf);
}

} // namespace

#ifdef HORIZON_ICON_HOST_TOOL
// Хостовый дамп маски: используется tools/preview_icons.py, чтобы проверять
// геометрию значков тем же кодом, что и прошивка (без LVGL и без экрана).
bool horizonIconRasterDump(uint8_t id, uint8_t *buf, int size)
{
    if (!buf || size <= 0 || id >= (uint8_t)HorizonIcon::Count)
        return false;
    rasterize((HorizonIcon::Id)id, buf, size);
    return true;
}
#endif

lv_obj_t *HorizonTheme::icon(lv_obj_t *parent, HorizonIcon::Id id, int16_t size, uint32_t color, uint8_t menuSet)
{
    if (size < 8)
        size = 8;
    if (size > 96)
        size = 96;
    size_t bytes = (size_t)size * (size_t)size;
    uint8_t *buf = (uint8_t *)lv_malloc(bytes);
    if (!buf) {
        // Нет памяти - отдаём пустой объект того же размера, вёрстка не поедет.
        lv_obj_t *ph = lv_obj_create(parent);
        lv_obj_set_size(ph, size, size);
        lv_obj_set_style_bg_opa(ph, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(ph, 0, LV_PART_MAIN);
        lv_obj_remove_flag(ph, LV_OBJ_FLAG_CLICKABLE);
        return ph;
    }
    if (!rasterizeTactical(id, menuSet, buf, size))
        rasterize(id, buf, size);

    lv_obj_t *cv = lv_canvas_create(parent);
    lv_canvas_set_buffer(cv, buf, size, size, LV_COLOR_FORMAT_A8);
    lv_obj_remove_flag(cv, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(cv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(cv, size, size);
    // A8 - это маска: цвет подставляется реколором, поэтому значок сразу
    // в цвете темы и перекрашивается без перерисовки маски.
    lv_obj_set_style_image_recolor(cv, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(cv, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(cv, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(cv, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(cv, cbIconDelete, LV_EVENT_DELETE, buf);
    return cv;
}

#endif // HORIZON_UI
