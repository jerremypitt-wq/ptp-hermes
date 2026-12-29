#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - экран карты и форма точки (см. docs/MAP.md).
#ifdef HORIZON_UI

#include "horizon/HorizonBoard.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonProfileRuntime.h"
#include "horizon/HorizonDisplay.h"
#include "horizon/HorizonMap.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonUI.h"
#include "horizon/HorizonView.h"
#include "util/ILog.h"
#include "horizon/HorizonLangWrap.h" // перевод строк: после lvgl.h
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &mapFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &mapFs = LittleFS;
#endif

// Обзор и кадр (~600 КБ) нужны сразу; исходник 1.2 МБ — только при зуме.
// Буферы изображения — PSRAM; при нехватке памяти строки читаются из LittleFS.
// Освобождать обычным free() (годен для ps_malloc).
#if defined(ARDUINO_ARCH_ESP32)
#define HZMAP_ALLOC(n) ps_malloc(n)
#else
#define HZMAP_ALLOC(n) malloc(n)
#endif

namespace {
// Геометрия экрана - из HorizonBoard::ui() (см. HorizonBoard.h): на 5"/7"
// (800x480) статусбар/шапка/строка ввода крупнее, на 3.5" - прежние числа.
inline int16_t gStatusH() { return HorizonBoard::ui().statusH; }
inline int16_t gHeaderH() { return HorizonBoard::ui().headerH; }
inline int16_t gInputH() { return HorizonBoard::ui().inputH; }
inline int16_t gRowH() { return HorizonBoard::ui().rowH; }
inline int16_t gPad() { return HorizonBoard::ui().pad; }
} // namespace

using namespace HorizonStrings;

namespace {
// 20x20 alpha-mask triangle, independent of font coverage.
LV_ATTRIBUTE_MEM_ALIGN const uint8_t kFilterPixels[] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,
    0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
// В C++17 вложенные designated initializers (.header.magic) недопустимы.
// Заполняем заголовок по полям, сохраняя дескриптор неизменным для LVGL.
const lv_image_dsc_t kFilterIcon = []() {
    lv_image_dsc_t icon{};
    icon.header.magic = LV_IMAGE_HEADER_MAGIC;
    icon.header.cf = LV_COLOR_FORMAT_A8;
    icon.header.flags = 0;
    icon.header.w = 20;
    icon.header.h = 20;
    icon.header.stride = 20;
    icon.data_size = sizeof(kFilterPixels);
    icon.data = kFilterPixels;
    return icon;
}();

// Карта 3:2 от 480×320 до 960×640 (12·k·k байт, k = 160…320).
// Для строго 3:2: W=3*k, H=2*k, RGB565 = 12*k*k байт.
constexpr int kMinMapUnit = 160;
constexpr int kMaxMapUnit = 320;
constexpr int kOldMapW = 480;
constexpr int kOldMapH = 320;
// Обзор для масштаба 1x: новые пакеты пишут 800x480 (5:3), старые —
// 480x320 (3:2). Оба содержат всю карту; коэффициенты по осям различаются.
constexpr int kPrevMapW = 800;
constexpr int kPrevMapH = 480;
// Уровни лупы (множитель к базовому масштабу cover).
constexpr float kZoomSteps[] = {1.0f, 1.5f, 2.0f, 3.0f};
constexpr int kZoomCount = 4;
// Цвета маркеров по типам (порядок = GmPoiType, docs/MAP.md §3).
constexpr uint32_t kPoiColors[5] = {
    0xE8C33A, // точка интереса - жёлтый
    0x3FA34D, // база - зелёный
    0xC0392B, // опасность - красный
    0x8E44AD, // аномалия - фиолетовый
    0x2E86DE, // схрон - синий
};
constexpr int kTapSlopPx = 12;   // сдвиг меньше - это тап, а не драг
constexpr int kMarkerHitPx = 26; // радиус попадания в маркер, px
constexpr uint32_t kPanFrameMs = 40; // не пересчитывать полный кадр на каждом опросе тача

void styleDropdownListLocal(lv_obj_t *dd)
{
    lv_obj_t *lst = lv_dropdown_get_list(dd);
    if (lst) {
        const HorizonPalette &p = HorizonTheme::current();
        HorizonTheme::stylePanel(lst);
        lv_obj_set_style_bg_color(lst, gmColor(p.accent), LV_PART_SELECTED);
        lv_obj_set_style_text_color(lst, gmColor(p.accentText), LV_PART_SELECTED);
    }
}

bool readMapFile(const char *path, uint8_t *dst, size_t len)
{
    File f = mapFs.open(path, "r");
    if (!f)
        return false;
    size_t n = f.size() == len ? f.readBytes((char *)dst, len) : 0;
    f.close();
    return n == len;
}
} // namespace

// Состояние экрана карты: виджеты умирают с экраном (mapDropWidgets),
// буферы и вид (зум/сдвиг) живут между MAP и MAP_FORM.
struct GmMapMarker {
    lv_obj_t *dot;
    uint16_t x, y; // координаты точки в тысячных долях
};

struct GmMapUi {
    lv_obj_t *img = nullptr;
    lv_obj_t *markers = nullptr;
    lv_obj_t *popup = nullptr;
    lv_obj_t *zin = nullptr;
    lv_obj_t *zout = nullptr;
    lv_obj_t *tag = nullptr;         // бирка с именем выбранной точки
    lv_obj_t *filterPanel = nullptr; // панель фильтров справа
    lv_obj_t *filterRows[7] = {nullptr}; // строки фильтров, без заголовков разделов
    bool filterOpen = false;
    uint8_t tab = 0; // постоянный ID, не индекс в списке
    lv_obj_t *tabBtn = nullptr;
    lv_obj_t *tabPanel = nullptr;
    bool fType[5] = {true, true, true, true, true};
    bool fShared = true;
    bool fPriv = true;
    char selId[28] = ""; // выбранная точка (первый тап показал имя)
    // Пульс вокруг точки, к которой пришла ссылка: без него после перехода
    // непонятно, какую из десятка меток только что имели в виду.
    char pulseId[28] = "";
    uint32_t pulseStartedMs = 0;
    lv_obj_t *pulseRings[2] = {nullptr, nullptr};
    uint32_t lastEmptyMs = 0; // последний тап по пустому (двойной тап)
    int lastEmptyX = 0;
    int lastEmptyY = 0;
    lv_obj_t *formName = nullptr;
    lv_obj_t *formComment = nullptr;
    uint8_t formTypeIds[HZ_POI_COUNT]{};
    lv_obj_t *formType = nullptr;
    lv_obj_t *formVis = nullptr;      // Публичная/Частная
    lv_obj_t *formDestRow = nullptr;  // строка списка назначения
    lv_obj_t *formDest = nullptr;     // Общая/Подразделение (кому видна)
    uint8_t formDestFirst = 1; // 1 если доступно только подразделение, иначе 0
    lv_obj_t *formPeerRow = nullptr;  // строка выбора контакта
    lv_obj_t *formPeerLabel = nullptr;
    bool destRowShown = true;
    bool peerRowShown = false;
    uint32_t formPeerShown = 0xFFFFFFFFu; // подпись контакта уже отрисована для
    // Черновик формы (пережить выбор контакта на соседнем экране).
    bool formDraft = false;
    bool drawing = false;
    bool areaKind = false;
    GmArea shape, drawingShape;
    lv_obj_t *kind = nullptr;
    lv_obj_t *areaCount = nullptr;
    struct Fill { GmArea shape; uint32_t color; };
    std::vector<Fill> fills;
    uint32_t draftColor = 0;
    char draftName[96] = "";
    char draftComment[640] = "";
    uint8_t draftType = 0;
    uint8_t draftVis = 0;
    uint8_t draftDest = 0;
    uint8_t *mapBuf = nullptr;  // полный исходник, если поместился в PSRAM
    bool mapReady = false;      // файл проверен, даже если большой буфер не выделен
    bool mapLoadTried = false;  // не пробовать ps_malloc(1.2 МБ) на каждом кадре
    uint8_t *previewBuf = nullptr; // сглаженный обзор для масштаба 1x (480x320 или 800x480)
    int previewW = kOldMapW;       // фактический размер обзора (см. openMap)
    int previewH = kOldMapH;
    int mapW = 0, mapH = 0;
    std::vector<GmMapMarker> dots;
    std::vector<int16_t> sampleX; // кэш колонок для пересчёта кадра
    std::vector<uint16_t> rowCache; // до 1920 Б, запасной путь без большой PSRAM
    uint8_t *viewBuf = nullptr; // кадр под текущий вид
    lv_image_dsc_t dsc;
    int viewY = 0;
    int viewW = 0;
    int viewH = 0;
    float baseScale = 1.0f; // базовый масштаб cover (без полей)
    float scale = 1.0f;     // px экрана на px карты
    uint8_t zoomIdx = 0;
    float ox = 0.0f; // какой px карты в левом верхнем углу вида
    float oy = 0.0f;
    bool down = false;
    int lastX = 0;
    int lastY = 0;
    int moved = 0;
    uint32_t lastFrameMs = 0;
    bool framePending = false;
    bool frameReady = false; // кадр соответствует текущему виду и живёт до удаления LVGL-изображения
    char popupId[28] = "";
    GmPoi openedPoint; // detect an intervening edit while the form is open
    char formEditId[28] = ""; // "" = новая точка
    int formX = 0;            // тысячные доли для новой точки
    int formY = 0;
};

namespace {
// Индекс списка зависит от ранга, а сохранённое значение назначения - нет.
uint8_t mapFormDestination(const GmMapUi *m, lv_obj_t *dropdown)
{
    const uint8_t first = m ? m->formDestFirst : 1;
    return dropdown ? (uint8_t)lv_dropdown_get_selected(dropdown) + first : first;
}

// Округление, честное и для отрицательных (кромка вида): (int) режет к нулю.
int rndPx(float v)
{
    return (int)(v + (v >= 0 ? 0.5f : -0.5f));
}

// Точка (тысячные доли) -> px вида.
void poiToScreen(const GmMapUi *m, const GmPoi *p, int *sx, int *sy)
{
    float px = (p->x * (m->mapW - 1)) / 1000.0f;
    float py = (p->y * (m->mapH - 1)) / 1000.0f;
    *sx = rndPx((px - m->ox) * m->scale);
    *sy = rndPx((py - m->oy) * m->scale);
}

// Px вида -> тысячные доли (для новой точки; за краем - clamp).
void screenToPm(const GmMapUi *m, int lx, int ly, int *xPm, int *yPm)
{
    float px = m->ox + lx / m->scale;
    float py = m->oy + ly / m->scale;
    if (px < 0)
        px = 0;
    if (px > m->mapW - 1)
        px = m->mapW - 1;
    if (py < 0)
        py = 0;
    if (py > m->mapH - 1)
        py = m->mapH - 1;
    *xPm = (int)(px * 1000.0f / (m->mapW - 1) + 0.5f);
    *yPm = (int)(py * 1000.0f / (m->mapH - 1) + 0.5f);
}

// Видна ли точка с учётом фильтров (запечённые - общие).
bool mapShown(const GmMapUi *m, const GmPoi &p)
{
    if (p.tab != m->tab || p.type >= HZ_POI_COUNT || !m->fType[p.type])
        return false;
    if (p.shared)
        return m->fShared;
    return m->fPriv;
}

void clampView(GmMapUi *m)
{
    float maxOx = m->mapW - m->viewW / m->scale;
    float maxOy = m->mapH - m->viewH / m->scale;
    if (maxOx < 0)
        m->ox = maxOx / 2; // вид шире карты - по центру
    else {
        if (m->ox < 0)
            m->ox = 0;
        if (m->ox > maxOx)
            m->ox = maxOx;
    }
    if (maxOy < 0)
        m->oy = maxOy / 2;
    else {
        if (m->oy < 0)
            m->oy = 0;
        if (m->oy > maxOy)
            m->oy = maxOy;
    }
}

// Пересчёт кадра. На масштабе 1x — сглаженный обзор, без загрузки
// исходника 1.2 МБ в PSRAM. При увеличении пробуем кешировать исходник;
// если памяти мало, читаем нужные строки LittleFS по одной (~2 КБ RAM).
// Возвращает false при ошибке чтения; плохой файл не должен ронять UI.
bool renderView(GmMapUi *m)
{
    if (!m->viewBuf)
        return false;
    // Кадр можно подготовить и до создания виджета: это позволяет сменить
    // вкладку только после успешного чтения, не разрушая старый экран.
    m->frameReady = false;
    bool preview = m->previewBuf && m->zoomIdx == 0;
    size_t mapBytes = (size_t)m->mapW * m->mapH * 2;
    char path[48];
    gmMapFilePath(path, sizeof(path), m->tab, false);
    if (!preview && !m->mapBuf && !m->mapLoadTried) {
        m->mapLoadTried = true;
        uint8_t *buf = (uint8_t *)HZMAP_ALLOC(mapBytes);
        if (buf && readMapFile(path, buf, mapBytes))
            m->mapBuf = buf;
        else {
            if (buf)
                free(buf);
            ILOG_INFO("Horizon: map: full PSRAM cache unavailable; use LittleFS rows");
        }
    }
    File file;
    bool stream = !preview && !m->mapBuf;
    if (stream) {
        file = mapFs.open(path, "r");
        if (!file || file.size() != mapBytes) {
            if (file)
                file.close();
            ILOG_ERROR("Horizon: map: stream open/size failed");
            return false;
        }
    }
    uint16_t *dst = (uint16_t *)m->viewBuf;
    const uint16_t *src = (const uint16_t *)(preview ? m->previewBuf : m->mapBuf);
    int srcW = preview ? m->previewW : m->mapW;
    int srcH = preview ? m->previewH : m->mapH;
    // Обзор 800x480 сжат из 3:2 в 5:3; используем отдельный масштаб
    // каждой оси, чтобы изображение совпало с координатами маркеров.
    float factorX = preview ? m->previewW / (float)m->mapW : 1.0f;
    float factorY = preview ? m->previewH / (float)m->mapH : 1.0f;
    float invX = factorX / m->scale;
    float invY = factorY / m->scale;
    float left = factorX * m->ox;
    float top = factorY * m->oy;
    m->sampleX.resize(m->viewW); // сохраняет ёмкость между кадрами
    for (int x = 0; x < m->viewW; x++)
        m->sampleX[x] = (int16_t)(left + x * invX);
    if (stream)
        m->rowCache.resize(srcW);
    int lastSy = -1;
    for (int y = 0; y < m->viewH; y++) {
        int sy = (int)(top + y * invY);
        const uint16_t *row = nullptr;
        if (sy >= 0 && sy < srcH) {
            if (stream) {
                if (sy != lastSy) {
                    size_t offset = (size_t)sy * srcW * 2;
                    if (!file.seek(offset) || file.read((uint8_t *)m->rowCache.data(), srcW * 2) != (size_t)srcW * 2) {
                        file.close();
                        ILOG_ERROR("Horizon: map: row read failed at %u", (unsigned)offset);
                        return false;
                    }
                    lastSy = sy;
                }
                row = m->rowCache.data();
            } else {
                row = src + sy * srcW;
            }
        }
        for (int x = 0; x < m->viewW; x++) {
            int sx = m->sampleX[x];
            *dst++ = row && sx >= 0 && sx < srcW ? row[sx] : 0x0000;
        }
    }
    if (stream)
        file.close();
    for (const auto &fill : m->fills)
        fill.shape.paint((uint16_t *)m->viewBuf, m->viewW, m->viewH, m->mapW, m->mapH,
                         m->ox, m->oy, m->scale, fill.color);
    if (m->drawing)
        m->drawingShape.paint((uint16_t *)m->viewBuf, m->viewW, m->viewH, m->mapW, m->mapH,
                              m->ox, m->oy, m->scale, m->draftColor, true);
    if (m->img && lv_obj_is_valid(m->img))
        lv_obj_invalidate(m->img);
    m->lastFrameMs = millis();
    m->framePending = false;
    m->frameReady = true;
    return true;
}

// Переставляем уже созданные маркеры, не удаляя/создавая LVGL-объекты
// каждые 40 мс. В том числе показываем маркеры, вошедшие в вид при панораме.
void moveMarkers(GmMapUi *m)
{
    for (const GmMapMarker &mark : m->dots) {
        float px = (mark.x * (m->mapW - 1)) / 1000.0f;
        float py = (mark.y * (m->mapH - 1)) / 1000.0f;
        int sx = rndPx((px - m->ox) * m->scale);
        int sy = rndPx((py - m->oy) * m->scale);
        if (sx < -20 || sy < -20 || sx > m->viewW + 20 || sy > m->viewH + 20)
            lv_obj_add_flag(mark.dot, LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_set_pos(mark.dot, sx - 7, sy - 7);
            lv_obj_remove_flag(mark.dot, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void addMarkersFor(GmMapUi *m, const std::vector<GmPoi> &v, GmMapStore &st, bool baked)
{
    for (const GmPoi &p : v) {
        if ((baked && st.isTombstoned(p.id)) || !mapShown(m, p))
            continue;
        if (m->drawing && !strcmp(p.id, m->formEditId))
            continue;
        const uint32_t col = kPoiColors[p.type];
        if (p.area.count) {
            m->fills.push_back({p.area,col});
            continue;
        }
        lv_obj_t *dot = lv_obj_create(m->markers);
        lv_obj_set_size(dot, 14, 14);
        lv_obj_set_style_bg_color(dot, gmColor(col), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(dot, 2, LV_PART_MAIN);
        lv_obj_set_style_border_color(dot, gmColor(0x000000), LV_PART_MAIN);
        lv_obj_set_style_radius(dot, 7, LV_PART_MAIN);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        m->dots.push_back({dot, p.x, p.y});
    }
}

// Сначала обычная точка в радиусе kMarkerHitPx, затем верхняя зона под пальцем.
// Указатель - в пулы стора: жив, пока пулы не правили (здесь - сразу в дело).
const GmPoi *pickAt(GmMapUi *m, GmMapStore &st, int lx, int ly)
{
    const GmPoi *best = nullptr;
    const GmPoi *inside = nullptr;
    int tapX = 0, tapY = 0;
    screenToPm(m, lx, ly, &tapX, &tapY);
    int bestD2 = kMarkerHitPx * kMarkerHitPx;
    const std::vector<GmPoi> *pools[3] = {&st.baked(), &st.net(), &st.my()};
    for (int i = 0; i < 3; i++) {
        for (const GmPoi &p : *pools[i]) {
            if (i == 0 && st.isTombstoned(p.id))
                continue;
            if (!mapShown(m, p))
                continue;
            if (p.area.count) {
                if (p.area.contains(tapX, tapY)) inside = &p;
                continue;
            }
            int sx = 0, sy = 0;
            poiToScreen(m, &p, &sx, &sy);
            int dx = sx - lx, dy = sy - ly;
            int d2 = dx * dx + dy * dy;
            if (d2 < bestD2) {
                bestD2 = d2;
                best = &p;
            }
        }
    }
    return best ? best : inside;
}
} // namespace

void HorizonUI::mapDropWidgets(void)
{
    if (!mapUi)
        return;
    mapUi->img = nullptr;
    mapUi->markers = nullptr;
    mapUi->pulseRings[0] = mapUi->pulseRings[1] = nullptr;
    mapUi->dots.clear();
    mapUi->popup = nullptr;
    mapUi->zin = nullptr;
    mapUi->zout = nullptr;
    mapUi->formName = mapUi->kind = mapUi->areaCount = nullptr;
    mapUi->formComment = nullptr;
    mapUi->formType = nullptr;
    mapUi->formVis = nullptr;
    mapUi->formDestRow = nullptr;
    mapUi->formDest = nullptr;
    mapUi->formPeerRow = nullptr;
    mapUi->formPeerLabel = nullptr;
    mapUi->tag = nullptr;
    mapUi->filterPanel = nullptr;
    mapUi->tabBtn = nullptr;
    mapUi->tabPanel = nullptr;
    for (lv_obj_t *&row : mapUi->filterRows)
        row = nullptr;
    mapUi->filterOpen = false;
}

void HorizonUI::mapCleanup(void)
{
    if (!mapUi)
        return;
    if (mapUi->mapBuf) {
        free(mapUi->mapBuf);
        mapUi->mapBuf = nullptr;
    }
    if (mapUi->previewBuf) {
        free(mapUi->previewBuf);
        mapUi->previewBuf = nullptr;
    }
    if (mapUi->viewBuf) {
        free(mapUi->viewBuf);
        mapUi->viewBuf = nullptr;
    }
    delete mapUi;
    mapUi = nullptr;
}

// Сменить вкладку транзакционно. Пока старое изображение живо в LVGL,
// его дескриптор и viewBuf нельзя освобождать или переназначать.
bool HorizonUI::mapSelectTab(uint8_t id)
{
    GmMapStore &st = view->getMapStore();
    if (!st.loaded)
        st.loadAll();
    if (!st.hasTab(id)) {
        toast("Вкладка карты недоступна");
        return false;
    }
    if (mapUi && mapUi->tab == id && mapUi->mapReady)
        return true;

    char path[48];
    gmMapFilePath(path, sizeof(path), id, false);
    File f = mapFs.open(path, "r");
    size_t bytes = f ? f.size() : 0;
    int unit = 0;
    for (int u = kMinMapUnit; u <= kMaxMapUnit; ++u)
        if (bytes == (size_t)12 * u * u) {
            unit = u;
            break;
        }
    // Одного корректного размера недостаточно: файл может давать короткое
    // чтение в середине. Проверяем ВСЕ байты до смены состояния.
    uint8_t block[512];
    size_t left = bytes;
    bool readable = f && unit;
    while (readable && left) {
        const size_t want = left < sizeof(block) ? left : sizeof(block);
        if (f.read(block, want) != want)
            readable = false;
        else
            left -= want;
    }
    if (f)
        f.close();
    if (!readable) {
        toast("Файл карты вкладки недоступен или повреждён");
        return false;
    }

    if (!mapUi)
        mapUi = new GmMapUi();
    GmMapUi *m = mapUi;
    if (m->mapReady && m->viewBuf && m->viewW > 0 && m->viewH > 0) {
        // Подготовка в отдельном кадре даёт полный откат при ошибке чтения
        // или нехватке памяти. Старый viewBuf остаётся на месте до удаления
        // старого изображения; в LVGL нельзя передавать временный дескриптор.
        GmMapUi next;
        next.tab = id;
        next.mapW = 3 * unit;
        next.mapH = 2 * unit;
        next.viewW = m->viewW;
        next.viewH = m->viewH;
        const size_t viewBytes = (size_t)next.viewW * next.viewH * 2;
        next.viewBuf = (uint8_t *)HZMAP_ALLOC(viewBytes);
        if (!next.viewBuf) {
            toast("Карта: не хватает памяти для экрана");
            return false;
        }
        float fit = next.viewW / (float)next.mapW;
        float fitH = next.viewH / (float)next.mapH;
        next.baseScale = fitH > fit ? fitH : fit;
        next.scale = next.baseScale;
        clampView(&next);
        // Кэш исходника здесь не обязателен: при нехватке PSRAM рендерим
        // построчно. Кэш можно будет запросить позже при увеличении.
        next.mapLoadTried = true;
        if (next.mapW > kOldMapW) {
            char previewPath[48];
            gmMapFilePath(previewPath, sizeof(previewPath), id, true);
            File pf = mapFs.open(previewPath, "r");
            size_t previewBytes = pf ? pf.size() : 0;
            if (pf)
                pf.close();
            const size_t newSize = (size_t)kPrevMapW * kPrevMapH * 2;
            const size_t oldSize = (size_t)kOldMapW * kOldMapH * 2;
            if (previewBytes == newSize || previewBytes == oldSize) {
                next.previewBuf = (uint8_t *)HZMAP_ALLOC(previewBytes);
                if (next.previewBuf && readMapFile(previewPath, next.previewBuf, previewBytes)) {
                    next.previewW = previewBytes == newSize ? kPrevMapW : kOldMapW;
                    next.previewH = previewBytes == newSize ? kPrevMapH : kOldMapH;
                } else {
                    free(next.previewBuf);
                    next.previewBuf = nullptr;
                }
            }
        }
        if (!renderView(&next)) {
            free(next.previewBuf);
            free(next.mapBuf);
            free(next.viewBuf);
            toast("Файл карты вкладки недоступен или повреждён");
            return false;
        }
        // UI и LVGL работают в одном потоке: копирование завершается до
        // следующей отрисовки, а адрес живого viewBuf не меняется.
        memcpy(m->viewBuf, next.viewBuf, viewBytes);
        free(next.viewBuf);
        free(m->mapBuf);
        free(m->previewBuf);
        m->mapBuf = next.mapBuf;
        m->previewBuf = next.previewBuf;
        m->previewW = next.previewW;
        m->previewH = next.previewH;
        m->mapW = next.mapW;
        m->mapH = next.mapH;
        m->baseScale = next.baseScale;
        m->scale = next.scale;
        m->ox = next.ox;
        m->oy = next.oy;
        m->mapReady = true;
        m->mapLoadTried = false;
        m->frameReady = true;
    } else {
        // Ещё нет открытого вида (например, переход из чата). Его обычная
        // сборка выделит первый кадр после переключения ориентации.
        if (m->img && lv_obj_is_valid(m->img)) {
            toast("Карта: ошибка чтения данных");
            return false;
        }
        free(m->mapBuf);
        free(m->previewBuf);
        free(m->viewBuf);
        m->mapBuf = m->previewBuf = m->viewBuf = nullptr;
        m->mapReady = false;
        m->mapLoadTried = false;
        m->frameReady = false;
        m->mapW = m->mapH = 0;
        m->ox = m->oy = 0;
    }
    m->tab = id;
    m->zoomIdx = 0;
    m->selId[0] = m->pulseId[0] = m->popupId[0] = '\0';
    m->lastEmptyMs = 0;
    m->down = false;
    m->framePending = false;
    return true;
}

void HorizonUI::showMap(void)
{
    buildMap();
}

void HorizonUI::buildEmptyMap()
{
    clearScreen(Screen::MAP);
    addStatusBar(scr);
    addNavHeader(scr, profileSectionTitle("maps", "Карта"), nullptr);
    addFooterHint(scr, "Загрузите карту из Сервисного Центра");
    refreshStatus();
}

void HorizonUI::buildMap(void)
{
    GmMapStore &st = view->getMapStore();
    if (!st.loaded)
        st.loadAll(); // страховка (обычно уже загружено в init)
    if (!mapUi)
        mapUi = new GmMapUi();
    GmMapUi *m = mapUi;
    if (!m->drawing) m->formDraft = false;
    char mapPath[48], previewPath[48];
    gmMapFilePath(mapPath, sizeof(mapPath), m->tab, false);
    gmMapFilePath(previewPath, sizeof(previewPath), m->tab, true);
    // Пока не трогать ориентацию: ошибка файла не должна мигать экраном.
    if (!m->mapReady) {
        File mf = mapFs.open(mapPath, "r");
        if (!mf) {
            buildEmptyMap();
            return;
        }
        size_t bytes = mf.size();
        if (mf)
            mf.close();
        for (int unit = kMinMapUnit; unit <= kMaxMapUnit; unit++) {
            if (bytes == (size_t)12 * unit * unit) {
                m->mapW = 3 * unit;
                m->mapH = 2 * unit;
                break;
            }
        }
        if (!m->mapW) {
            ILOG_ERROR("Horizon: map: invalid file size %u (expected 3:2, 480x320..960x640)", (unsigned)bytes);
            showMenu();
            toast("Карта: неверный размер файла (%u)", (unsigned)bytes);
            return;
        }
        if (m->mapW > kOldMapW) {
            // Обзор - необязательный файл: пробуем сначала 800x480 (пакеты
            // для планшета), потом 480x320 (пакеты прежних версий). На 800x480
            // обзор 480x320 пришлось бы растягивать на 1.67 - это видимая каша,
            // поэтому новый размер предпочтителен, а старый остаётся рабочим.
            const size_t nNew = (size_t)kPrevMapW * kPrevMapH * 2;
            const size_t nOld = (size_t)kOldMapW * kOldMapH * 2;
            m->previewBuf = (uint8_t *)HZMAP_ALLOC(nNew);
            if (!m->previewBuf) {
                // На 3.5" (без PSRAM) 750 КБ может не найтись одним куском -
                // тогда честно откатываемся на прежний обзор 480x320.
                m->previewBuf = (uint8_t *)HZMAP_ALLOC(nOld);
                if (m->previewBuf && readMapFile(previewPath, m->previewBuf, nOld)) {
                    m->previewW = kOldMapW;
                    m->previewH = kOldMapH;
                } else {
                    if (m->previewBuf)
                        free(m->previewBuf);
                    m->previewBuf = nullptr;
                }
            } else {
                if (readMapFile(previewPath, m->previewBuf, nNew)) {
                    m->previewW = kPrevMapW;
                    m->previewH = kPrevMapH;
                } else if (readMapFile(previewPath, m->previewBuf, nOld)) {
                    m->previewW = kOldMapW;
                    m->previewH = kOldMapH;
                } else {
                    free(m->previewBuf);
                    m->previewBuf = nullptr; // обзор необязателен: запасной путь — строки карты
                }
            }
        }
        // Старый файл маленький: кешируем, если есть память. Неуспех не
        // критичен — renderView сможет читать строки и старого формата.
        if (m->mapW == kOldMapW) {
            m->mapLoadTried = true;
            m->mapBuf = (uint8_t *)HZMAP_ALLOC(bytes);
            if (m->mapBuf && !readMapFile(mapPath, m->mapBuf, bytes)) {
                free(m->mapBuf);
                m->mapBuf = nullptr;
            }
        }
        m->mapReady = true;
        ILOG_INFO("Horizon: map: %ux%u, preview %ux%u %s, cache %s",
                  (unsigned)m->mapW, (unsigned)m->mapH,
                  (unsigned)(m->previewBuf ? m->previewW : 0),
                  (unsigned)(m->previewBuf ? m->previewH : 0),
                  m->previewBuf ? "yes" : "no", m->mapBuf ? "yes" : "no");
    }
    // Карта всегда альбомная. При выходе clearScreen вернёт настройку экрана.
    horizonSetMapLandscape(view->getDisplayDriver(), true);
    // Карта занимает и область статусбара: затемнённый полупрозрачный бар поверх картинки.
    m->viewY = 0;
    m->viewW = W();
    m->viewH = H();
    if (!m->viewBuf) {
        // Cover, не fit: карта всегда заливает вид целиком, фона не видно
        // вообще (лишнее обрезается и доступно двигом).
        float fit = m->viewW / (float)m->mapW;
        float fitH = m->viewH / (float)m->mapH;
        if (fitH > fit)
            fit = fitH;
        m->baseScale = fit;
        m->scale = fit * kZoomSteps[m->zoomIdx];
        clampView(m);
        size_t viewBytes = (size_t)m->viewW * m->viewH * 2;
        m->viewBuf = (uint8_t *)HZMAP_ALLOC(viewBytes);
        if (!m->viewBuf && m->previewBuf) {
            // Последний шанс: освободить обзор и читать карту из ФС построчно.
            free(m->previewBuf);
            m->previewBuf = nullptr;
            m->viewBuf = (uint8_t *)HZMAP_ALLOC(viewBytes);
        }
        if (!m->viewBuf && m->mapBuf) {
            free(m->mapBuf);
            m->mapBuf = nullptr;
            m->mapLoadTried = true;
            m->viewBuf = (uint8_t *)HZMAP_ALLOC(viewBytes);
        }
        if (!m->viewBuf) {
            ILOG_ERROR("Horizon: map: view alloc failed (%u bytes)",
                       (unsigned)((size_t)m->viewW * m->viewH * 2));
            showMenu(); // сам освободит карту и вернёт ориентацию
            toast("Карта: не хватает памяти для экрана");
            return;
        }
        m->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        m->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        m->dsc.header.flags = 0;
        m->dsc.header.w = m->viewW;
        m->dsc.header.h = m->viewH;
        m->dsc.header.stride = m->viewW * 2;
        m->dsc.data_size = (uint32_t)((size_t)m->viewW * m->viewH * 2);
        m->dsc.data = m->viewBuf;
    }

    clearScreen(Screen::MAP); // сносит виджеты (mapDropWidgets), буферы целы

    // Картинка рисуется первой; полупрозрачный статусбар добавим последним поверх.
    // Нулевые отступы обязательны: тапы и маркеры
    // считаются от начала картинки, любой pad темы даст сдвиг.
    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_set_pos(box, 0, m->viewY);
    lv_obj_set_size(box, m->viewW, m->viewH);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(box, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(box, 0, LV_PART_MAIN);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    m->img = lv_image_create(box);
    lv_image_set_src(m->img, &m->dsc);
    lv_obj_set_pos(m->img, 0, 0);
    lv_obj_set_size(m->img, m->viewW, m->viewH); // хит-зона - весь вид
    // lv_image по умолчанию не кликабельна: без флага тапы/драг мёртвые.
    lv_obj_add_flag(m->img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(m->img, cbMapTouch, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(m->img, cbMapTouch, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(m->img, cbMapTouch, LV_EVENT_RELEASED, this);

    m->markers = lv_obj_create(box);
    lv_obj_set_pos(m->markers, 0, 0);
    lv_obj_set_size(m->markers, m->viewW, m->viewH);
    lv_obj_set_style_bg_opa(m->markers, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(m->markers, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(m->markers, 0, LV_PART_MAIN); // точки ровно на местах
    lv_obj_remove_flag(m->markers, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(m->markers, LV_OBJ_FLAG_CLICKABLE); // тапы проваливаются к виду

    // Бирка с именем выбранной точки (фон - по ширине имени).
    m->tag = lv_label_create(box);
    lv_label_set_text(m->tag, "");
    lv_obj_set_style_text_font(m->tag, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(m->tag, gmColor(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_bg_color(m->tag, gmColor(0x000000), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(m->tag, LV_OPA_70, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(m->tag, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(m->tag, 2, LV_PART_MAIN);
    lv_obj_remove_flag(m->tag, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(m->tag, LV_OBJ_FLAG_HIDDEN);

    // Управление ниже прозрачного бара, чтобы не закрыть показатели.
    // На планшете кнопки крупнее и стоят с отступом от края: карту листают
    // в перчатках, и «<» в 44 px там не попадается.
    const HorizonBoard::Metrics &mm = HorizonBoard::ui();
    const int16_t ctrlH = mm.compact ? 32 : 48;
    const int16_t ctrlW = mm.compact ? 44 : 60;
    const int16_t ctrlX = mm.compact ? 4 : mm.pad;
    lv_obj_t *back = lv_btn_create(box);
    HorizonTheme::styleButton(back, true);
    lv_obj_set_size(back, ctrlW, ctrlH);
    lv_obj_set_pos(back, ctrlX, gStatusH() + (mm.compact ? 4 : mm.gap));
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, "<");
    lv_obj_set_style_text_font(bl, HorizonTheme::fontBig(), LV_PART_MAIN);
    lv_obj_center(bl);
    lv_obj_add_event_cb(back, m->drawing ? cbAreaTool : cbBack, LV_EVENT_CLICKED, this);

    lv_obj_t *flt = lv_btn_create(box);
    HorizonTheme::styleButton(flt, true);
    lv_obj_set_size(flt, ctrlW, ctrlH);
    lv_obj_set_pos(flt, W() - ctrlW - ctrlX, gStatusH() + (mm.compact ? 4 : mm.gap));
    lv_obj_t *fl = lv_image_create(flt);
    lv_image_set_src(fl, &kFilterIcon);
    lv_obj_set_style_image_recolor(fl, gmColor(HorizonTheme::current().accentText), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(fl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_center(fl);
    lv_obj_add_event_cb(flt, cbMapFilter, LV_EVENT_CLICKED, this);

    // Лупа - слева посередине вида.
    int midY = m->viewH / 2;
    m->zin = lv_btn_create(box);
    HorizonTheme::styleButton(m->zin, true);
    lv_obj_set_size(m->zin, ctrlW, mm.compact ? 40 : 56);
    lv_obj_set_pos(m->zin, ctrlX, midY - (mm.compact ? 44 : 60));
    lv_obj_t *zl2 = lv_label_create(m->zin);
    lv_label_set_text(zl2, "+");
    lv_obj_set_style_text_font(zl2, HorizonTheme::fontBig(), LV_PART_MAIN);
    lv_obj_center(zl2);
    lv_obj_set_user_data(m->zin, (void *)(intptr_t)1);
    lv_obj_add_event_cb(m->zin, cbMapZoom, LV_EVENT_CLICKED, this);

    // Минус - ASCII (U+2212 нет в шрифтах).
    m->zout = lv_btn_create(box);
    HorizonTheme::styleButton(m->zout, true);
    lv_obj_set_size(m->zout, ctrlW, mm.compact ? 40 : 56);
    lv_obj_set_pos(m->zout, ctrlX, midY + (mm.compact ? 2 : 4));
    lv_obj_t *zl1 = lv_label_create(m->zout);
    lv_label_set_text(zl1, "-");
    lv_obj_set_style_text_font(zl1, HorizonTheme::fontBig(), LV_PART_MAIN);
    lv_obj_center(zl1);
    lv_obj_set_user_data(m->zout, (void *)(intptr_t)(-1));
    lv_obj_add_event_cb(m->zout, cbMapZoom, LV_EVENT_CLICKED, this);

    if (m->drawing) {
        lv_obj_add_flag(flt, LV_OBJ_FLAG_HIDDEN);
        const int width = (m->viewW - 4 * ctrlX) / 3;
        for (int i = 0; i < 3; ++i) {
            lv_obj_t *tool = lv_btn_create(box);
            HorizonTheme::styleButton(tool, i == 2);
            lv_obj_set_size(tool, width, ctrlH);
            lv_obj_align(tool, LV_ALIGN_BOTTOM_LEFT, ctrlX + i*(width+ctrlX), -ctrlX);
            lv_obj_set_user_data(tool, (void *)(intptr_t)(i+1));
            lv_obj_add_event_cb(tool, cbAreaTool, LV_EVENT_CLICKED, this);
            auto *label = lv_label_create(tool);
            lv_obj_set_style_text_font(label, HorizonTheme::fontSmall(), LV_PART_MAIN);
            if (i == 1) {
                m->areaCount = label;
                lv_label_set_text_fmt(label, "%u / 6", (unsigned)m->drawingShape.count);
                lv_obj_remove_flag(tool, LV_OBJ_FLAG_CLICKABLE);
            } else lv_label_set_text(label, i == 0 ? "Убрать" : "Готово");
            lv_obj_center(label);
        }
    } else if (st.tabs().size() > 1) {
        m->tabBtn = lv_btn_create(box);
        HorizonTheme::styleButton(m->tabBtn, true);
        lv_obj_set_size(m->tabBtn, ctrlW, mm.compact ? 40 : 56);
        lv_obj_align(m->tabBtn, LV_ALIGN_BOTTOM_LEFT, ctrlX, -ctrlX);
        lv_obj_t *arrow = lv_label_create(m->tabBtn);
        lv_label_set_text(arrow, "^");
        lv_obj_set_style_text_font(arrow, HorizonTheme::fontBig(), LV_PART_MAIN);
        lv_obj_center(arrow);
        lv_obj_add_event_cb(m->tabBtn, cbMapTabs, LV_EVENT_CLICKED, this);
    }

    // Бар поверх картинки: тёмная полупрозрачная подложка только под белым текстом.
    // Карта по-прежнему заполняет весь экран, включая область под баром.
    lv_obj_t *bar = addStatusBar(scr);
    lv_obj_set_style_bg_color(bar, gmColor(0x0A0D0C), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_border_width(bar, 0, LV_PART_MAIN);
    lv_obj_set_style_text_color(bar, gmColor(0xFFFFFF), LV_PART_MAIN);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE); // тап по карте проходит сквозь бар

    // Для новой вкладки кадр уже успешно подготовлен до уничтожения старого
    // экрана. Не перечитывать файл между commit и удалением LVGL-виджетов.
    if ((!m->frameReady || m->framePending) && !renderView(m)) {
        showMenu();
        toast("Карта: ошибка чтения данных");
        return;
    }
    mapRefreshMarkers();
    mapPlaceTag();
}

void HorizonUI::mapShowTabPanel(void)
{
    GmMapUi *m = mapUi;
    if (!m || current != Screen::MAP)
        return;
    if (m->tabPanel && lv_obj_is_valid(m->tabPanel)) {
        if (lv_obj_has_flag(m->tabPanel, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(m->tabPanel, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(m->tabPanel);
        } else {
            lv_obj_add_flag(m->tabPanel, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    const HorizonBoard::Metrics &metrics = HorizonBoard::ui();
    const int rowH = metrics.compact ? 38 : 48;
    const int width = metrics.compact ? 210 : 280;
    const auto &tabs = view->getMapStore().tabs();
    lv_obj_t *panel = lv_obj_create(scr);
    HorizonTheme::stylePanel(panel);
    lv_obj_set_size(panel, width, (int)tabs.size() * (rowH + 4) + 16);
    lv_obj_align(panel, LV_ALIGN_BOTTOM_LEFT, metrics.compact ? 4 : metrics.pad,
                 -(metrics.compact ? 48 : 68));
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(panel, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_row(panel, 4, LV_PART_MAIN);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);
    for (const GmMapTab &tab : tabs) {
        lv_obj_t *button = lv_btn_create(panel);
        HorizonTheme::styleButton(button, tab.id == m->tab);
        lv_obj_set_size(button, lv_pct(100), rowH);
        lv_obj_t *label = lv_label_create(button);
        lv_obj_set_style_text_font(label, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_width(label, lv_pct(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_label_set_text(label, tab.name.c_str());
        lv_obj_center(label);
        lv_obj_set_user_data(button, (void *)(uintptr_t)tab.id);
        lv_obj_add_event_cb(button, cbMapTabPick, LV_EVENT_CLICKED, this);
    }
    m->tabPanel = panel;
}

void HorizonUI::cbMapTabs(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (self)
        self->mapShowTabPanel();
}

void HorizonUI::cbMapTabPick(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (!self || !self->mapUi)
        return;
    uint8_t id = (uint8_t)(uintptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    if (id == self->mapUi->tab) {
        if (self->mapUi->tabPanel && lv_obj_is_valid(self->mapUi->tabPanel))
            lv_obj_add_flag(self->mapUi->tabPanel, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (self->mapSelectTab(id)) {
        self->pendingMapId[0] = '\0'; // пользователь выбрал другой этаж вручную
        self->showMap();
    }
}

void HorizonUI::mapRefreshMarkers(void)
{
    if (!mapUi || !mapUi->markers || !lv_obj_is_valid(mapUi->markers))
        return;
    lv_obj_clean(mapUi->markers);
    mapUi->pulseRings[0] = mapUi->pulseRings[1] = nullptr;
    mapUi->dots.clear();
    const bool hadFills = !mapUi->fills.empty();
    mapUi->fills.clear();
    GmMapStore &st = view->getMapStore();
    addMarkersFor(mapUi, st.baked(), st, true);
    addMarkersFor(mapUi, st.net(), st, false);
    addMarkersFor(mapUi, st.my(), st, false);
    if ((hadFills || !mapUi->fills.empty() || mapUi->drawing) && !renderView(mapUi))
        toast("Карта: ошибка чтения данных");
    moveMarkers(mapUi);
}

// Точка прилетела/удалилась из эфира: обновить открытый экран карты.
void HorizonUI::mapOnNetUpdate(void)
{
    if (current != Screen::MAP || !mapUi) {
        mapNetDirty = false;
        return;
    }
    if (refreshAfterSleep || horizonPanelAsleep()) {
        mapNetDirty = true;
        return;
    }
    const bool deferred = mapNetDirty;
    mapNetDirty = false;
    GmMapStore &st = view->getMapStore();
    if (deferred && pendingMapId[0] && !mapUi->drawing) {
        // Resolve a previously tapped link once, from the final store state.
        const GmPoi *target = pendingMapDirect ? nullptr : st.find(pendingMapId);
        if (!target) target = st.findBySource(pendingMapId);
        if (target && st.hasTab(target->tab)) {
            mapOpenPoint(target->id);
            return;
        }
    }
    const GmPoi *shown = mapUi->popupId[0] ? st.find(mapUi->popupId) : nullptr;
    if (mapUi->popupId[0] && (!shown || shown->tab != mapUi->tab))
        mapClosePopup(); // точка удалена или переехала на другой этаж
    mapRefreshMarkers();
    mapPlaceTag();
}

// Точка пришла по эфиру или на неё ссылаются в чате: показываем тост с
// переходом на карту. Тост - не отдельный экран: командир может быть в чате,
// и выдёргивать его на карту без спроса нельзя.
void HorizonUI::onMapPoint(const char *id, const char *name, bool preferDirect)
{
    if (current == Screen::LOCK || refreshAfterSleep || horizonPanelAsleep() ||
        (mapUi && mapUi->drawing) || !id || !gmPoiIdOk(id))
        return;
    // Ожидание включается только после явного нажатия ссылки. Если параллельно
    // приходит публичная версия, входящую личку ждём до личной копии.
    const GmPoi *point = view->getMapStore().find(id);
    if (current == Screen::MAP && pendingMapId[0] && point) {
        const bool copyMatches = point->sourceId[0] && !strcmp(pendingMapId, point->sourceId);
        const bool exactMatches = !strcmp(pendingMapId, point->id);
        if (copyMatches || (!pendingMapDirect && exactMatches)) {
            pendingMapId[0] = '\0';
            pendingMapDirect = false;
            mapOpenPoint(point->id); // ID личной копии уже известен
            return;
        }
    }
    const char *label = name && *name ? name : "без названия";
    toast("Точка: %s (нажмите - открыть)", label);
    // toast() очищает предыдущую цель, поэтому назначаем новую после него.
    strncpy(toastMapId, id, sizeof(toastMapId) - 1);
    toastMapId[sizeof(toastMapId) - 1] = '\0';
    toastMapDirect = preferDirect;
    toastHasTarget = true;
    if (toastBtn && lv_obj_is_valid(toastBtn))
        lv_obj_add_flag(toastBtn, LV_OBJ_FLAG_CLICKABLE); // в отличие от инфо-тоста
}

// Открыть карту на точке. У входящей лички публичная точка с тем же ID
// не подменяет ожидаемую личную копию; исходящая ссылка ищет оригинал.
void HorizonUI::mapOpenPoint(const char *id, bool preferDirect)
{
    if (current == Screen::LOCK || (mapUi && mapUi->drawing) || !id || !gmPoiIdOk(id))
        return;
    GmMapStore &st = view->getMapStore();
    if (!st.loaded)
        st.loadAll();
    const GmPoi *point = preferDirect ? st.findBySource(id) : st.find(id);
    if (!point && !preferDirect)
        point = st.findBySource(id);
    if (!point) {
        if ((preferDirect && st.directDismissed(id)) || id[0] == 'B' ||
            gmPoiAuthorNode(id) == view->getMyNodeNum()) {
            toast("Точка удалена"); // ссылка осталась в истории, копии уже нет
            return;
        }
        strncpy(pendingMapId, id, sizeof(pendingMapId) - 1);
        pendingMapId[sizeof(pendingMapId) - 1] = '\0';
        pendingMapDirect = preferDirect;
        showMap();
        if (current == Screen::MAP)
            toast("Точка ещё принимается");
        return;
    }
    char localId[28];
    strncpy(localId, point->id, sizeof(localId) - 1);
    localId[sizeof(localId) - 1] = '\0';
    if (!mapSelectTab(point->tab))
        return;
    pendingMapId[0] = '\0';
    pendingMapDirect = false;
    showMap();
    if (current != Screen::MAP || !mapUi)
        return;
    GmMapUi *m = mapUi;
    // После перехода указатели на пулы не держим: ищем заново по ID.
    point = st.find(localId);
    if (!point)
        return;
    m->fType[point->type < HZ_POI_COUNT ? point->type : 0] = true;
    if (point->shared)
        m->fShared = true;
    else
        m->fPriv = true;
    m->ox = point->x * (m->mapW - 1) / 1000.0f - m->viewW / (2 * m->scale);
    m->oy = point->y * (m->mapH - 1) / 1000.0f - m->viewH / (2 * m->scale);
    clampView(m);
    renderView(m);
    mapRefreshMarkers();
    strncpy(m->selId, localId, sizeof(m->selId) - 1);
    m->selId[sizeof(m->selId) - 1] = '\0';
    mapPlaceTag();
    strncpy(m->pulseId, localId, sizeof(m->pulseId) - 1);
    m->pulseId[sizeof(m->pulseId) - 1] = '\0';
    m->pulseStartedMs = nowMs();
    mapPulseTick(m->pulseStartedMs);
}

// Две расходящиеся волны вокруг точки ~2.5 с. Полупрозрачные, без заливки:
// маркер под ними должен оставаться читаемым.
void HorizonUI::mapPulseTick(uint32_t now)
{
    GmMapUi *m = mapUi;
    if (!m || current != Screen::MAP || !m->pulseId[0] || !m->markers || !lv_obj_is_valid(m->markers))
        return;
    const GmPoi *point = view->getMapStore().find(m->pulseId);
    uint32_t elapsed = now - m->pulseStartedMs;
    if (!point || point->area.count || point->tab != m->tab || elapsed >= 2500) {
        for (lv_obj_t *&ring : m->pulseRings) {
            if (ring && lv_obj_is_valid(ring))
                lv_obj_delete(ring);
            ring = nullptr;
        }
        m->pulseId[0] = '\0';
        return;
    }
    int sx = 0, sy = 0;
    poiToScreen(m, point, &sx, &sy);
    uint32_t phase = elapsed % 500;
    for (int i = 0; i < 2; i++) {
        if (!m->pulseRings[i]) {
            lv_obj_t *ring = lv_obj_create(m->markers);
            lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, LV_PART_MAIN);
            lv_obj_set_style_border_width(ring, 2, LV_PART_MAIN);
            lv_obj_set_style_border_color(ring, gmColor(HorizonTheme::current().accent), LV_PART_MAIN);
            lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, LV_PART_MAIN);
            lv_obj_set_style_pad_all(ring, 0, LV_PART_MAIN);
            lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(ring, LV_OBJ_FLAG_SCROLLABLE);
            m->pulseRings[i] = ring;
        }
        int age = (int)phase - i * 150;
        if (age < 0 || age >= 450) {
            lv_obj_add_flag(m->pulseRings[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        int radius = 10 + age * 30 / 450; // расходятся недалеко от маркера
        lv_obj_set_size(m->pulseRings[i], radius * 2, radius * 2);
        lv_obj_set_pos(m->pulseRings[i], sx - radius, sy - radius);
        lv_obj_set_style_border_opa(m->pulseRings[i], (lv_opa_t)(220 - age * 190 / 450), LV_PART_MAIN);
        lv_obj_remove_flag(m->pulseRings[i], LV_OBJ_FLAG_HIDDEN);
    }
}

void HorizonUI::mapTap(int lx, int ly)
{
    GmMapUi *m = mapUi;
    if (!m)
        return;
    if (m->popup && lv_obj_is_valid(m->popup))
        return; // попап открыт: сначала закрыть
    GmMapStore &st = view->getMapStore();
    if (m->drawing) {
        if (m->drawingShape.count == 6) {
            toast("Максимум 6 вершин");
            return;
        }
        int x, y;
        screenToPm(m,lx,ly,&x,&y);
        auto &area = m->drawingShape;
        for (unsigned i = 0; i < area.count; ++i)
            if (area.v[i].x == x && area.v[i].y == y) return;
        area.v[area.count++] = {(uint16_t)x,(uint16_t)y};
        lv_label_set_text_fmt(m->areaCount, "%u / 6", (unsigned)area.count);
        if (!renderView(m)) toast("Карта: ошибка чтения данных");
        return;
    }
    const GmPoi *hit = pickAt(m, st, lx, ly);
    if (hit) {
        m->lastEmptyMs = 0; // сбить двойной тап
        if (m->selId[0] && !strcmp(m->selId, hit->id))
            mapOpenPopup(hit->id); // второй тап - карточка
        else {
            strncpy(m->selId, hit->id, sizeof(m->selId) - 1);
            m->selId[sizeof(m->selId) - 1] = '\0';
            mapPlaceTag(); // первый тап - имя
        }
        return;
    }
    // Пустое: двойной тап рядом и быстро - новая точка.
    uint32_t now = nowMs();
    int dx = lx - m->lastEmptyX, dy = ly - m->lastEmptyY;
    if (m->lastEmptyMs && now - m->lastEmptyMs < 400 && dx * dx + dy * dy < 24 * 24) {
        m->lastEmptyMs = 0;
        m->selId[0] = '\0';
        // Двойной тап по пустому срабатывает по РАЗНЫМ точкам: два пальца
        // командира в перчатках не попадают в один пиксель. Место новой
        // метки берём по центру между нажатиями, а не по второму.
        screenToPm(m, (lx + m->lastEmptyX) / 2, (ly + m->lastEmptyY) / 2, &m->formX, &m->formY);
        m->formEditId[0] = '\0';
        buildMapForm();
        return;
    }
    m->lastEmptyMs = now;
    m->lastEmptyX = lx;
    m->lastEmptyY = ly;
    if (m->selId[0]) {
        m->selId[0] = '\0'; // тап по пустому снимает выбор
        mapPlaceTag();
    }
}

void HorizonUI::mapClosePopup(void)
{
    GmMapUi *m = mapUi;
    if (!m || !m->popup)
        return;
    if (lv_obj_is_valid(m->popup))
        lv_obj_delete(m->popup);
    m->popup = nullptr;
    m->popupId[0] = '\0';
}

void HorizonUI::mapOpenPopup(const char *id)
{
    GmMapUi *m = mapUi;
    if (!m || !id || !*id)
        return;
    m->selId[0] = '\0';
    if (m->tag && lv_obj_is_valid(m->tag))
        lv_obj_add_flag(m->tag, LV_OBJ_FLAG_HIDDEN); // карточка вместо бирки
    GmMapStore &st = view->getMapStore();
    const GmPoi *p = st.find(id);
    if (!p)
        return;
    mapClosePopup();
    strncpy(m->popupId, id, sizeof(m->popupId) - 1);
    m->popupId[sizeof(m->popupId) - 1] = '\0';
    const HorizonPalette &pal = HorizonTheme::current();
    bool mine = st.isMine(id);
    const HorizonConfig &cfg = HorizonConfig::instance();
    const uint8_t pointCh = p->ch > 7 ? cfg.generalCh : p->ch;
    bool canEdit = mine || (p->isGlobal(cfg.generalCh) &&
                            cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiEditAny));
    bool canDel = mine || (pointCh == cfg.generalCh &&
                           cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiDeleteAny));

    lv_obj_t *card = lv_obj_create(scr);
    HorizonTheme::stylePanel(card);
    lv_obj_set_width(card, W() - 60);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(card, 120, LV_PART_MAIN);
    lv_obj_set_style_max_height(card, m->viewH - 16, LV_PART_MAIN); // длинный комментарий прокручивается
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(card, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(card, 4, LV_PART_MAIN);
    lv_obj_set_style_border_color(card, gmColor(pal.accent), LV_PART_MAIN);
    lv_obj_set_style_border_width(card, 2, LV_PART_MAIN);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE); // тапы гаснут в карточке
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 8);

    // Только название точки (тип и точку-маркер не пишем).
    lv_obj_t *nm = lv_label_create(card);
    lv_label_set_text(nm, p->name.c_str());
    lv_obj_set_style_text_font(nm, HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_width(nm, lv_pct(100));
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);

    lv_obj_t *snd = lv_label_create(card);
    lv_label_set_text_fmt(snd, "Автор: %s", p->sender.c_str());
    lv_obj_set_style_text_font(snd, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(snd, gmColor(pal.textDim), LV_PART_MAIN);
    lv_obj_set_width(snd, lv_pct(100));

    if (!p->comment.empty()) {
        lv_obj_t *cm = lv_label_create(card);
        lv_label_set_text(cm, p->comment.c_str());
        lv_obj_set_style_text_font(cm, HorizonTheme::fontNormal(), LV_PART_MAIN);
        lv_obj_set_width(cm, lv_pct(100));
        lv_label_set_long_mode(cm, LV_LABEL_LONG_WRAP);
    }

    lv_obj_t *row = lv_obj_create(card);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 40);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(row, 4, LV_PART_MAIN);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    // Кнопки: закрыть всегда; редактирование и удаление - по правам звания.
    int order[3];
    int nb = 0;
    order[nb++] = 0;
    if (canEdit)
        order[nb++] = 1;
    if (canDel)
        order[nb++] = 2;
    for (int i = 0; i < nb; i++) {
        int bid = order[i];
        lv_obj_t *b = lv_btn_create(row);
        if (bid == 2)
            HorizonTheme::styleDangerButton(b);
        else
            HorizonTheme::styleButton(b, bid == 1);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_height(b, 36);
        lv_obj_t *bl = lv_label_create(b);
        lv_label_set_text(bl, bid == 0 ? "Закрыть" : (bid == 1 ? "Править" : "Удалить"));
        lv_obj_set_style_text_font(bl, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_center(bl);
        lv_obj_set_user_data(b, (void *)(intptr_t)bid);
        lv_obj_add_event_cb(b, cbMapPopup, LV_EVENT_CLICKED, this);
    }
    m->popup = card;
}

namespace {
bool pointTypeEnabled(GmMapStore &store, unsigned code)
{
    const auto *profile = HorizonProfileRuntime::active();
    return profile && profile->hasPointTypes ? profile->pointTypes[code][0] != 0 : store.typeActive(code);
}

const char *pointLabel(GmMapStore &store, unsigned code)
{
    const auto *profile = HorizonProfileRuntime::active();
    if (profile && profile->hasPointTypes && profile->pointTypes[code][0])
        return profile->pointTypes[code];
    return store.typeName(code, kPoiTypes[code]);
}
}

void HorizonUI::buildMapForm(void)
{
    GmMapUi *m = mapUi;
    if (!m) {
        showMap();
        return;
    }
    GmMapStore &st = view->getMapStore();
    bool editing = m->formEditId[0] != '\0';
    const GmPoi *cur = editing ? st.find(m->formEditId) : nullptr;
    const bool foreign = editing && !st.isMine(m->formEditId);
    const auto &permissions = HorizonConfig::instance();
    if (editing && (!cur || (foreign && (!cur->isGlobal(permissions.generalCh) ||
        !permissions.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiEditAny))))) {
        showMap(); // точку уже снесли или чужая
        return;
    }
    if (!m->formDraft) m->openedPoint = cur ? *cur : GmPoi{};
    clearScreen(Screen::MAP_FORM); // виджеты умерли, буферы карты целы
    HorizonConfig &cfg = HorizonConfig::instance();

    addStatusBar(scr);
    addNavHeader(scr, editing ? "Точка: правка" : "Новая точка", nullptr);

    // Значения: черновик (возврат с выбора контакта) > точка (правка) > дефолты.
    const char *vName = "";
    const char *vComment = "";
    uint8_t vType = 0, vVis = 0, vDest = 0;
    if (m->formDraft) {
        vName = m->draftName;
        vComment = m->draftComment;
        vType = m->draftType;
        vVis = m->draftVis;
        vDest = m->draftDest;
    } else if (cur) {
        mapPickPeer = 0;
        vName = cur->name.c_str();
        vComment = cur->comment.c_str();
        vType = cur->type;
        // Принятая личная копия уже принадлежит мне: показываем её как
        // частную, не предлагаем выбор получателя и не рассылаем правки.
        vVis = cur->sourceId[0] ? 1 : (cur->dmPeer ? 2 : (cur->shared ? 0 : 1));
        if (cur->dmPeer)
            mapPickPeer = cur->dmPeer;
        vDest = (cur->ch == cfg.groupCh && cfg.groupCh != cfg.generalCh) ? 1 : 0;
    } else {
        mapPickPeer = 0;
    }
    if (vType >= HZ_POI_COUNT)
        vType = 0;
    if (vVis > 2)
        vVis = 0;
    if (vDest > 1)
        vDest = 0;
    const bool canCreateGlobal = cfg.hasRankPermission(
        HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiCreateGlobal);
    const bool canEditAny = cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiEditAny);
    const uint8_t curChannel = cur ? (cur->ch > 7 ? cfg.generalCh : cur->ch) : cfg.generalCh;
    const bool canKeepThisGlobal = cur && cur->shared && curChannel == cfg.generalCh &&
                                   (st.isMine(cur->id) || canEditAny);
    const bool canSelectGlobal = canCreateGlobal || canKeepThisGlobal;
    m->formDestFirst = canSelectGlobal ? 0 : 1;
    if (!canSelectGlobal && vDest == 0)
        vDest = 1; // общая точка остаётся недоступна без права создания/редактирования

    lv_obj_t *body = lv_obj_create(scr);
    lv_obj_set_pos(body, 0, gStatusH() + gHeaderH() + 2);
    lv_obj_set_size(body, lv_pct(100), H() - (gStatusH() + gHeaderH() + 2) - 56);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(body, 4, LV_PART_MAIN);

    sectionLabel(body, "Название (до 20 букв)");
    m->formName = lv_textarea_create(body);
    HorizonTheme::styleField(m->formName);
    lv_textarea_set_one_line(m->formName, true);
    lv_textarea_set_max_length(m->formName, 20);
    if (*vName)
        lv_textarea_set_text(m->formName, vName);
    else
        lv_textarea_set_placeholder_text(m->formName, "Например: Бар");
    lv_obj_set_width(m->formName, lv_pct(100));
    lv_obj_set_height(m->formName, 40);
    lv_obj_add_event_cb(m->formName, cbInputFocus, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(m->formName, cbInputFocus, LV_EVENT_DEFOCUSED, this);

    if (!m->formDraft) {
        m->shape = cur ? cur->area : GmArea{};
        m->areaKind = m->shape.count != 0;
        if (cur) { m->formX = cur->x; m->formY = cur->y; }
    }
    sectionLabel(body, "Вид");
    m->kind = lv_dropdown_create(body);
    HorizonTheme::styleField(m->kind);
    lv_dropdown_set_options(m->kind, "Точка\nПлощадь");
    lv_dropdown_set_selected(m->kind, m->areaKind ? 1 : 0);
    lv_obj_set_width(m->kind, lv_pct(100));
    styleDropdownListLocal(m->kind);
    lv_obj_add_event_cb(m->kind, cbAreaEdit, LV_EVENT_VALUE_CHANGED, this);
    if (m->areaKind) {
        auto *edit = lv_btn_create(body);
        lv_obj_set_size(edit, lv_pct(100), 40);
        HorizonTheme::styleButton(edit, false);
        auto *title = lv_label_create(edit);
        lv_label_set_text(title, "Изменить контур");
        lv_obj_center(title);
        lv_obj_add_event_cb(edit, cbAreaEdit, LV_EVENT_CLICKED, this);
    }
    sectionLabel(body, "Тип");
    m->formType = lv_dropdown_create(body);
    HorizonTheme::styleField(m->formType);
    std::string typeOptions;
    uint8_t selectedType = 0, typeCount = 0;
    for (uint8_t i = 0; i < kPoiTypeCount; ++i) {
        // Preserve the ID on pre-existing local points from an older catalog.
        if (!pointTypeEnabled(st, i) && !(cur && cur->type == i)) continue;
        if (typeCount) typeOptions += '\n';
        if (i == vType) selectedType = typeCount;
        m->formTypeIds[typeCount++] = i;
        typeOptions += pointLabel(st, i);
    }
    lv_dropdown_set_options(m->formType, typeOptions.c_str());
    lv_dropdown_set_selected(m->formType, selectedType);
    lv_obj_set_width(m->formType, lv_pct(100));
    styleDropdownListLocal(m->formType);

    sectionLabel(body, "Комментарий (до 150 букв)");
    m->formComment = lv_textarea_create(body);
    HorizonTheme::styleField(m->formComment);
    lv_textarea_set_one_line(m->formComment, false);
    lv_textarea_set_max_length(m->formComment, 150);
    if (*vComment)
        lv_textarea_set_text(m->formComment, vComment);
    else
        lv_textarea_set_placeholder_text(m->formComment, "Что здесь?");
    lv_obj_set_width(m->formComment, lv_pct(100));
    lv_obj_set_height(m->formComment, 64);
    lv_obj_add_event_cb(m->formComment, cbInputFocus, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(m->formComment, cbInputFocus, LV_EVENT_DEFOCUSED, this);

    sectionLabel(body, "Видимость");
    m->formVis = lv_dropdown_create(body);
    HorizonTheme::styleField(m->formVis);
    lv_dropdown_set_options(m->formVis, "Публичная\nЧастная\nПоделиться");
    lv_dropdown_set_selected(m->formVis, vVis);
    // Чужую копию правим только локально: у неё нет своего автора в эфире,
    // и «поделиться» ею заново значило бы выдать её за свою.
    if (foreign || (cur && cur->sourceId[0]))
        lv_obj_add_state(m->formVis, LV_STATE_DISABLED);
    lv_obj_set_width(m->formVis, lv_pct(100));
    styleDropdownListLocal(m->formVis);

    // Строка назначения (видна только для публичной).
    m->formDestRow = lv_obj_create(body);
    lv_obj_set_width(m->formDestRow, lv_pct(100));
    lv_obj_set_height(m->formDestRow, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(m->formDestRow, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(m->formDestRow, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(m->formDestRow, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(m->formDestRow, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(m->formDestRow, 4, LV_PART_MAIN);
    sectionLabel(m->formDestRow, "Кому видна точка");
    m->formDest = lv_dropdown_create(m->formDestRow);
    HorizonTheme::styleField(m->formDest);
    std::string group = chatSectionTitle(1);
    // A profile label must never inject an extra destination into the list.
    for (char &ch : group)
        if (ch == '\n' || ch == '\r') ch = ' ';
    const std::string destinations = canSelectGlobal ? "Общая\n" + group : group;
    lv_dropdown_set_options(m->formDest, destinations.c_str());
    lv_dropdown_set_selected(m->formDest, vDest - (canSelectGlobal ? 0 : 1));
    if (foreign) lv_obj_add_state(m->formDest, LV_STATE_DISABLED);
    lv_obj_set_width(m->formDest, lv_pct(100));
    styleDropdownListLocal(m->formDest);

    // Строка выбора контакта (видна только в режиме «Поделиться»).
    m->formPeerRow = lv_btn_create(body);
    HorizonTheme::styleButton(m->formPeerRow, false);
    lv_obj_set_width(m->formPeerRow, lv_pct(100));
    lv_obj_set_height(m->formPeerRow, 44);
    m->formPeerLabel = lv_label_create(m->formPeerRow);
    lv_obj_set_style_text_font(m->formPeerLabel, HorizonTheme::fontNormal(), LV_PART_MAIN);
    lv_obj_align(m->formPeerLabel, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_add_event_cb(m->formPeerRow, cbMapPeerPick, LV_EVENT_CLICKED, this);

    // Начальное состояние строк - против значений, чтобы синхронизация применила.
    m->destRowShown = (vVis != 0);
    m->peerRowShown = (vVis != 2);
    m->formPeerShown = 0xFFFFFFFFu;
    mapSyncFormRows();

    lv_obj_t *row = lv_obj_create(scr);
    lv_obj_set_size(row, lv_pct(100), 52);
    lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *cancel = lv_btn_create(row);
    HorizonTheme::styleButton(cancel, false);
    lv_obj_set_size(cancel, 130, 40);
    lv_obj_t *cl = lv_label_create(cancel);
    lv_label_set_text(cl, "Отмена");
    lv_obj_center(cl);
    lv_obj_add_event_cb(cancel, cbBack, LV_EVENT_CLICKED, this);

    lv_obj_t *save = lv_btn_create(row);
    HorizonTheme::styleButton(save, true);
    lv_obj_set_size(save, 130, 40);
    lv_obj_t *sl = lv_label_create(save);
    lv_label_set_text(sl, "Сохранить");
    lv_obj_center(sl);
    lv_obj_add_event_cb(save, cbMapFormSave, LV_EVENT_CLICKED, this);
}

void HorizonUI::mapSaveForm(void)
{
    GmMapUi *m = mapUi;
    if (!m)
        return;
    const char *nm = m->formName ? lv_textarea_get_text(m->formName) : "";
    const char *cm = m->formComment ? lv_textarea_get_text(m->formComment) : "";
    if (!nm)
        nm = "";
    if (!cm)
        cm = "";
    if (!*nm) {
        toast("Введи название точки");
        return;
    }
    if (gmUtf8Len(nm) > GmMapStore::kMaxNameChars) {
        toast("Название - до 20 букв");
        return;
    }
    if (gmUtf8Len(cm) > GmMapStore::kMaxCommentChars) {
        toast("Комментарий - до 150 букв");
        return;
    }
    uint8_t type = m->formType ? (uint8_t)lv_dropdown_get_selected(m->formType) : 0;
    if (type >= HZ_POI_COUNT) return;
    type = m->formTypeIds[type];
    // Видимость: 0 - публичная (в канал), 1 - только у меня, 2 - поделиться
    // с конкретным контактом (в канал не уходит).
    uint8_t vis = m->formVis ? (uint8_t)lv_dropdown_get_selected(m->formVis) : 0;
    if (vis > 2)
        vis = 0;
    GmMapStore &st = view->getMapStore();
    const GmPoi *existing = m->formEditId[0] ? st.find(m->formEditId) : nullptr;
    const bool areaKind = m->kind && lv_dropdown_get_selected(m->kind) == 1;
    if (areaKind && !m->shape.valid(m->formX,m->formY)) {
        toast("Нужны 3–6 вершин без пересечений");
        return;
    }
    const bool imported = existing && existing->sourceId[0];
    if (imported)
        vis = 1; // даже при подменённом виджете чужая копия остаётся личной
    bool shared = (vis != 1); // личная - только та, что «частная»
    HorizonConfig &cfg = HorizonConfig::instance();
    uint8_t dest = mapFormDestination(m, m->formDest);
    if (dest > 1)
        dest = cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiCreateGlobal) ? 0 : 1;
    const bool editing = m->formEditId[0] != '\0';
    const bool editingMine = editing && st.isMine(m->formEditId);
    const bool toGlobal = dest == 0 || (dest == 1 && cfg.groupCh == cfg.generalCh);
    if (editing && !existing) {
        showMap();
        return;
    }
    if (editing && !editingMine) {
        if (vis != 0 || !toGlobal || !existing->isGlobal(cfg.generalCh) ||
            !cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiEditAny)) {
            toast("Нет права редактировать общие точки");
            return;
        }
    } else if (vis == 0 && toGlobal && (!existing || !existing->isGlobal(cfg.generalCh)) &&
               !cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiCreateGlobal)) {
        toast("Нет права создавать общие точки");
        return;
    }
    uint32_t peer = (vis == 2) ? mapPickPeer : 0;
    if (vis == 2 && (!peer || peer == 0xFFFFFFFFu)) {
        toast("Выбери контакт");
        return;
    }
    uint8_t ch = cfg.generalCh;
    if (vis == 0 && dest == 1)
        ch = cfg.groupCh;
    else if (peer)
        ch = view->mapDmChannel(peer);
    // Отправка общей точки: в канал или в личку.
    auto sendShared = [&](GmPoi &e) -> bool {
        if (e.dmPeer)
            return view->mapSendPointDm(e, e.dmPeer);
        return view->mapSendPoint(e);
    };
    char name[96], comment[640], sender[96];
    gmUtf8Trunc(name, sizeof(name), nm, GmMapStore::kMaxNameChars);
    gmUtf8Trunc(comment, sizeof(comment), cm, GmMapStore::kMaxCommentChars);
    gmUtf8Trunc(sender, sizeof(sender), cfg.callsign, 20);
    gmSanitizeField(name);
    gmSanitizeField(comment);
    gmSanitizeField(sender);

    if (editing) {
        if (m->openedPoint.id[0] && !m->openedPoint.sameContent(*existing)) {
            toast("Точка изменена. Откройте её заново");
            return;
        }
        GmPoi edited = *existing; // keep the author's identity, layer and ID
        GmPoi *e = &edited;
        bool wasShared = e->shared;
        uint8_t oldCh = e->ch;
        uint32_t oldPeer = e->dmPeer;
        // Смена пула: места считаем без себя (точка пока в другом пуле).
        if (shared != wasShared) {
            if (shared && st.sharedCount() >= GmMapStore::kMaxShared) {
                toast("Нет места для точек");
                return;
            }
            if (!shared && st.privCount() >= GmMapStore::kMaxPriv) {
                toast("Нет места для точек");
                return;
            }
        }
        e->type = type;
        e->area = areaKind ? m->shape : GmArea{};
        e->x = (uint16_t)m->formX;
        e->y = (uint16_t)m->formY;
        e->name = name;
        e->comment = comment;
        e->shared = shared;
        if (!imported) {
            e->ch = ch;
            e->dmPeer = peer;
        } else {
            e->dmPeer = 0;
        }
        if (existing->sameContent(edited)) {
            m->formDraft = false;
            mapPickPeer = 0;
            showMap();
            return;
        }
        if (!view->mapCommitLocal(edited, editingMine)) {
            toast("Не удалось сохранить точку");
            return;
        }
        bool destChanged = (peer != oldPeer) || (!peer && ch != oldCh);
        if (!imported && wasShared && (!shared || destChanged)) {
            if (oldPeer)
                view->mapSendDeleteDm(e->id, oldPeer); // убрать DM-копию у пира
            else
                view->mapSendDelete(m->formEditId, oldCh); // убрать копии из эфира
        }
        if (shared) {
            if (!sendShared(*e))
                toast("Сохранено, но не отправлено");
            else
                toast("Сохранено");
        } else {
            toast("Сохранено");
        }
        m->formDraft = false;
        mapPickPeer = 0;
        showMap();
        return;
    }
    // Новая точка.
    GmPoi p;
    if (!view->mapAllocId(p.id, sizeof(p.id))) {
        toast("Нет связи"); // своего номера ещё нет (радио не представлялось)
        return;
    }
    p.type = type;
    p.tab = m->tab;
    if (areaKind) p.area = m->shape;
    p.name = name;
    p.x = (uint16_t)m->formX;
    p.y = (uint16_t)m->formY;
    p.sender = sender;
    p.comment = comment;
    p.shared = shared;
    p.ch = ch;
    p.dmPeer = peer;
    if (!view->mapCommitLocal(p, true)) {
        toast("Не удалось сохранить точку");
        return;
    }
    if (shared && !sendShared(p))
        toast("Сохранено, но не отправлено"); // связь или размер пакета
    else
        toast("Точка создана");
    m->formDraft = false;
    mapPickPeer = 0;
    showMap();
}

void HorizonUI::cbMapTouch(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (!self->mapUi)
        return;
    GmMapUi *m = self->mapUi;
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_RELEASED && m->popup && lv_obj_is_valid(m->popup))
        return; // попап открыт: вид заморожен
    lv_indev_t *indev = lv_indev_active();
    if (!indev)
        return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    if (!m->img || !lv_obj_is_valid(m->img))
        return;
    // Начало вида - от самой картинки (переживёт любые отступы темы).
    lv_area_t crd;
    lv_obj_get_coords(m->img, &crd);
    int lx = pt.x - crd.x1;
    int ly = pt.y - crd.y1;
    if (code == LV_EVENT_PRESSED) {
        m->down = true;
        m->lastX = lx;
        m->lastY = ly;
        m->moved = 0;
    } else if (code == LV_EVENT_PRESSING) {
        if (!m->down)
            return;
        int dx = lx - m->lastX, dy = ly - m->lastY;
        m->lastX = lx;
        m->lastY = ly;
        m->moved += abs(dx) + abs(dy);
        if (dx || dy) {
            m->ox -= dx / m->scale;
            m->oy -= dy / m->scale;
            clampView(m);
            m->framePending = true;
            if (nowMs() - m->lastFrameMs >= kPanFrameMs) {
                renderView(m);
                moveMarkers(m);
                self->mapPlaceTag(); // бирка едет за маркером
            }
        }
    } else if (code == LV_EVENT_RELEASED) {
        bool tap = m->down && m->moved < kTapSlopPx;
        m->down = false;
        if (m->framePending)
            renderView(m); // последнее положение пальца всегда отрисовано
        moveMarkers(m);
        self->mapPlaceTag();
        if (tap)
            self->mapTap(lx, ly);
    }
}

void HorizonUI::cbMapZoom(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (!self->mapUi)
        return;
    GmMapUi *m = self->mapUi;
    int dir = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    int ni = (int)m->zoomIdx + dir;
    if (ni < 0)
        ni = 0;
    if (ni >= kZoomCount)
        ni = kZoomCount - 1;
    if (ni == m->zoomIdx)
        return;
    // Держать центр вида на месте.
    float cx = m->ox + (m->viewW / m->scale) / 2;
    float cy = m->oy + (m->viewH / m->scale) / 2;
    m->zoomIdx = (uint8_t)ni;
    m->scale = m->baseScale * kZoomSteps[m->zoomIdx];
    m->ox = cx - (m->viewW / m->scale) / 2;
    m->oy = cy - (m->viewH / m->scale) / 2;
    clampView(m);
    renderView(m);
    moveMarkers(m);
    self->mapPlaceTag();
}

void HorizonUI::cbMapPopup(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (!self->mapUi)
        return;
    int bid = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    std::string pid = self->mapUi->popupId;
    if (bid == 1) {
        const HorizonConfig &cfg = HorizonConfig::instance();
        const GmPoi *point = self->view->getMapStore().find(pid.c_str());
        if (!point)
            return;
        const bool mine = self->view->getMapStore().isMine(pid.c_str());
        if (!mine && (!point->isGlobal(cfg.generalCh) ||
                      !cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiEditAny)))
            return;
        strncpy(self->mapUi->formEditId, pid.c_str(), sizeof(self->mapUi->formEditId) - 1);
        self->mapUi->formEditId[sizeof(self->mapUi->formEditId) - 1] = '\0';
        self->buildMapForm();
    } else if (bid == 2) {
        const GmPoi *p = self->view->getMapStore().find(pid.c_str());
        char q[160];
        gsnprintf(q, sizeof(q), "Удалить точку «%s»?", p ? p->name.c_str() : pid.c_str());
        self->askConfirm(q, "Удалить", [self, pid]() {
            if (!self->view->mapDeletePoint(pid.c_str()))
                return;
            self->mapClosePopup();
            self->mapRefreshMarkers();
            self->toast("Точка удалена");
        });
    } else {
        self->mapClosePopup();
    }
}

void HorizonUI::cbMapFormSave(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->mapSaveForm();
}

// Бирка с именем выбранной точки (над маркером, фон - по ширине имени).
void HorizonUI::mapPlaceTag(void)
{
    GmMapUi *m = mapUi;
    if (!m || !m->tag || !lv_obj_is_valid(m->tag))
        return;
    const GmPoi *p = nullptr;
    if (m->selId[0]) {
        p = view->getMapStore().find(m->selId);
        if (p && !mapShown(m, *p))
            p = nullptr; // точку скрыл фильтр
    }
    if (!p) {
        m->selId[0] = '\0';
        lv_obj_add_flag(m->tag, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int sx = 0, sy = 0;
    poiToScreen(m, p, &sx, &sy);
    // Ширина бирки - оценка 7 px/символ (fontSmall), clamp в вид.
    int est = (int)gmUtf8Len(p->name.c_str()) * 7 + 12;
    int tx = sx - est / 2;
    if (tx < 2)
        tx = 2;
    if (tx + est > m->viewW - 2)
        tx = m->viewW - 2 - est;
    if (tx < 2)
        tx = 2;
    int ty = sy - 30;
    if (ty < 2)
        ty = sy + 14;
    lv_label_set_text(m->tag, p->name.c_str());
    lv_obj_set_pos(m->tag, tx, ty);
    lv_obj_remove_flag(m->tag, LV_OBJ_FLAG_HIDDEN);
}

static void styleMapFilter(lv_obj_t *button, bool enabled)
{
    const auto &palette = HorizonTheme::current();
    lv_obj_set_style_bg_color(button, gmColor(enabled ? palette.accent : palette.panel), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 0, LV_PART_MAIN);
    lv_obj_set_style_text_color(button, gmColor(enabled ? palette.accentText : palette.text), LV_PART_MAIN);
}

void HorizonUI::mapToggleFilter(void)
{
    GmMapUi *m = mapUi;
    if (!m)
        return;
    if (!m->filterPanel || !lv_obj_is_valid(m->filterPanel))
        m->filterOpen = false;
    if (!m->filterOpen) {
        mapBuildFilterPanel(); // заново: свежие счётчики
        return;
    }
    m->filterOpen = false;
    if (m->filterPanel && lv_obj_is_valid(m->filterPanel))
        lv_obj_add_flag(m->filterPanel, LV_OBJ_FLAG_HIDDEN);
}

// Панель фильтров справа под кнопкой. Прокрутка нужна, чтобы все 7 строк
// и «Сбросить все» помещались даже на невысоком экране.
void HorizonUI::mapBuildFilterPanel(void)
{
    GmMapUi *m = mapUi;
    if (!m)
        return;
    if (m->filterPanel && lv_obj_is_valid(m->filterPanel))
        lv_obj_delete(m->filterPanel);
    m->filterPanel = nullptr;
    for (lv_obj_t *&row : m->filterRows)
        row = nullptr;
    GmMapStore &st = view->getMapStore();
    // Счётчики: по типам + общие/личные (могилы не считаем).
    int cntType[5] = {0, 0, 0, 0, 0};
    int cntShared = 0, cntPriv = 0;
    const std::vector<GmPoi> *pools[3] = {&st.baked(), &st.net(), &st.my()};
    for (int i = 0; i < 3; i++) {
        for (const GmPoi &p : *pools[i]) {
            if (p.tab != m->tab || (i == 0 && st.isTombstoned(p.id)))
                continue;
            if (p.type < HZ_POI_COUNT)
                cntType[p.type]++;
            if (p.shared)
                cntShared++;
            else
                cntPriv++;
        }
    }

    lv_obj_t *panel = lv_obj_create(scr);
    HorizonTheme::stylePanel(panel);
    // Ширина панели: 200 px на 3.5", 280 на планшете (строка «Мина/растяжка (12)»
    // должна влезать целиком, а не резаться).
    const HorizonBoard::Metrics &pm = HorizonBoard::ui();
    const int16_t pw = pm.compact ? 200 : 280;
    lv_obj_set_pos(panel, W() - pw - pm.pad, gStatusH() + (pm.compact ? 38 : 44));
    lv_obj_set_size(panel, pw, m->viewH - gStatusH() - (pm.compact ? 42 : 52));
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(panel, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(panel, 4, LV_PART_MAIN);
    lv_obj_set_style_border_color(panel, gmColor(HorizonTheme::current().accent), LV_PART_MAIN);
    lv_obj_set_style_border_width(panel, 1, LV_PART_MAIN);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE); // тапы гаснут в панели

    lv_obj_t *t = lv_label_create(panel);
    lv_label_set_text(t, "Фильтры");
    lv_obj_set_style_text_font(t, HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_width(t, lv_pct(100));
    sectionLabel(panel, "По типу");

    for (int i = 0; i < 7; i++) {
        if (i == 5)
            sectionLabel(panel, "По доступу");
        bool on = i < 5 ? m->fType[i] : (i == 5 ? m->fShared : m->fPriv);
        int cnt = i < 5 ? cntType[i] : (i == 5 ? cntShared : cntPriv);
        if (i < 5 && !pointTypeEnabled(st, i) && !cnt) continue;
        const char *nm = i < 5 ? pointLabel(st, i) : (i == 5 ? "Общие" : "Личные");
        char cap[64];
        gsnprintf(cap, sizeof(cap), "%s (%d)", nm, cnt);
        lv_obj_t *b = lv_btn_create(panel);
        HorizonTheme::styleButton(b, false);
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_height(b, 34);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, cap);
        lv_obj_set_style_text_font(l, HorizonTheme::fontNormal(), LV_PART_MAIN);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 6, 0);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, cbMapFilterRow, LV_EVENT_CLICKED, this);
        styleMapFilter(b, on);
        m->filterRows[i] = b;
    }

    lv_obj_t *rst = lv_btn_create(panel);
    HorizonTheme::styleButton(rst, true);
    lv_obj_set_width(rst, lv_pct(100));
    lv_obj_set_height(rst, 34);
    lv_obj_t *rl = lv_label_create(rst);
    lv_label_set_text(rl, "Сбросить все");
    lv_obj_set_style_text_font(rl, HorizonTheme::fontNormal(), LV_PART_MAIN);
    lv_obj_center(rl);
    lv_obj_add_event_cb(rst, cbMapFilterReset, LV_EVENT_CLICKED, this);

    // These actions belong to the scrolling list. Never reserve a blank
    // row or install a publish callback when the current role cannot send.
    auto action = [&](const char *title, lv_event_cb_t callback) {
        auto *button = lv_btn_create(panel);
        HorizonTheme::styleButton(button, false);
        lv_obj_set_size(button, lv_pct(100), pm.compact ? 32 : 36);
        lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN);
        auto *label = lv_label_create(button);
        lv_obj_set_style_text_font(label, pm.compact ? HorizonTheme::fontSmall() : HorizonTheme::fontNormal(), LV_PART_MAIN);
        lv_label_set_text(label, title);
        lv_obj_center(label);
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, this);
    };
    action("Обновить точки", [](lv_event_t *event) {
        auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
        if (!self->view->radioConnected()) self->toast("Нет связи");
        else self->toast(self->view->mapRequestRefresh() ? "Запрошены общие точки" : "Повторите запрос позже");
    });
    if (view->mapCanPublish()) {
        action("Разослать изменения", [](lv_event_t *event) {
            auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
            if (!self->view->radioConnected()) self->toast("Нет связи");
            else self->toast(self->view->mapPublishChanges() ? "Начата сверка точек" : "Повторите запрос позже");
        });
    }

    m->filterPanel = panel;
    m->filterOpen = true;
}

void HorizonUI::cbMapFilter(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->mapToggleFilter();
}

void HorizonUI::cbMapFilterRow(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (!self->mapUi)
        return;
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    GmMapUi *m = self->mapUi;
    if (id >= 0 && id < 5)
        m->fType[id] = !m->fType[id];
    else if (id == 5)
        m->fShared = !m->fShared;
    else if (id == 6)
        m->fPriv = !m->fPriv;
    else
        return;
    // Не удалять панель вместе с нажатой кнопкой внутри её callback:
    // LVGL всё ещё обрабатывает событие на этом объекте.
    lv_obj_t *btn = (lv_obj_t *)lv_event_get_current_target(e);
    lv_obj_t *label = lv_obj_get_child(btn, 0);
    if (label) {
        bool on = id < 5 ? m->fType[id] : (id == 5 ? m->fShared : m->fPriv);
        styleMapFilter(btn, on);
    }
    self->mapRefreshMarkers();
    self->mapPlaceTag();
}

// Строки формы следуют за списками (дёргается из tick раз в 200 мс).
void HorizonUI::mapSyncFormRows(void)
{
    GmMapUi *m = mapUi;
    if (!m || current != Screen::MAP_FORM)
        return;
    if (!m->formVis || !lv_obj_is_valid(m->formVis))
        return;
    uint8_t vis = (uint8_t)lv_dropdown_get_selected(m->formVis);
    bool wantDest = (vis == 0);
    bool wantPeer = (vis == 2);
    if (wantDest != m->destRowShown && m->formDestRow && lv_obj_is_valid(m->formDestRow)) {
        m->destRowShown = wantDest;
        if (wantDest)
            lv_obj_remove_flag(m->formDestRow, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(m->formDestRow, LV_OBJ_FLAG_HIDDEN);
    }
    if (wantPeer != m->peerRowShown && m->formPeerRow && lv_obj_is_valid(m->formPeerRow)) {
        m->peerRowShown = wantPeer;
        if (wantPeer)
            lv_obj_remove_flag(m->formPeerRow, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(m->formPeerRow, LV_OBJ_FLAG_HIDDEN);
    }
    if (mapPickPeer != m->formPeerShown && m->formPeerLabel && lv_obj_is_valid(m->formPeerLabel)) {
        m->formPeerShown = mapPickPeer;
        char cap[80];
        if (mapPickPeer)
            gsnprintf(cap, sizeof(cap), "Контакт: %s", view->displayName(mapPickPeer));
        else
            gsnprintf(cap, sizeof(cap), "Выбрать контакт...");
        lv_label_set_text(m->formPeerLabel, cap);
    }
}

static void captureMapDraft(GmMapUi *m)
{
    m->areaKind = m->kind && lv_dropdown_get_selected(m->kind) == 1;
    const char *nm = m->formName ? lv_textarea_get_text(m->formName) : "";
    const char *cm = m->formComment ? lv_textarea_get_text(m->formComment) : "";
    gmUtf8Trunc(m->draftName, sizeof(m->draftName), nm ? nm : "", GmMapStore::kMaxNameChars);
    gmUtf8Trunc(m->draftComment, sizeof(m->draftComment), cm ? cm : "", GmMapStore::kMaxCommentChars);
    m->draftType = m->formType ? (uint8_t)lv_dropdown_get_selected(m->formType) : 0;
    m->draftVis = m->formVis ? (uint8_t)lv_dropdown_get_selected(m->formVis) : 0;
    m->draftDest = mapFormDestination(m, m->formDest);
    if (m->draftType >= HZ_POI_COUNT)
        m->draftType = 0;
    m->draftType = m->formTypeIds[m->draftType];
    if (m->draftVis > 2)
        m->draftVis = 0;
    if (m->draftDest > 1)
        m->draftDest = 0;
    m->formDraft = true;
}

void HorizonUI::cbAreaEdit(lv_event_t *e)
{
    auto *self = (HorizonUI *)lv_event_get_user_data(e);
    auto *m = self->mapUi;
    if (!m || !m->kind) return;
    captureMapDraft(m);
    if (!m->areaKind) {
        self->buildMapForm();
        return;
    }
    m->drawingShape = m->shape;
    if (!m->drawingShape.count)
        m->drawingShape.v[m->drawingShape.count++] = {(uint16_t)m->formX,(uint16_t)m->formY};
    m->draftColor = kPoiColors[m->draftType];
    m->drawing = true;
    self->buildMap();
}

void HorizonUI::cbAreaTool(lv_event_t *e)
{
    auto *self = (HorizonUI *)lv_event_get_user_data(e);
    auto *m = self->mapUi;
    if (!m || !m->drawing) return;
    const int tool = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    auto &area = m->drawingShape;
    if (tool == 1) {
        if (area.count) --area.count;
        lv_label_set_text_fmt(m->areaCount, "%u / 6", (unsigned)area.count);
        if (!renderView(m)) self->toast("Карта: ошибка чтения данных");
        return;
    }
    if (tool == 3) {
        if (!area.valid(area.v[0].x,area.v[0].y)) {
            self->toast("Нужны 3–6 вершин без пересечений");
            return;
        }
        m->shape = area;
        m->formX = area.v[0].x;
        m->formY = area.v[0].y;
    }
    m->drawing = false;
    m->areaKind = m->shape.count != 0;
    m->frameReady = false;
    self->buildMapForm();
}

// Строка контакта: сохранить черновик и открыть выбор.
void HorizonUI::cbMapPeerPick(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    GmMapUi *m = self->mapUi;
    if (!m)
        return;
    captureMapDraft(m);
    self->mapPickMode = true;
    self->buildContacts();
}

void HorizonUI::cbMapFilterReset(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (!self->mapUi)
        return;
    GmMapUi *m = self->mapUi;
    for (int i = 0; i < 5; i++)
        m->fType[i] = true;
    m->fShared = true;
    m->fPriv = true;
    // Не удалять панель во время обработки нажатия на кнопку сброса.
    if (m->filterPanel && lv_obj_is_valid(m->filterPanel)) {
        for (int i = 0; i < 7; i++) {
            lv_obj_t *btn = m->filterRows[i]; // заголовки разделов не являются строками
            if (!btn || !lv_obj_is_valid(btn))
                continue;
            styleMapFilter(btn, true);
        }
    }
    self->mapRefreshMarkers();
    self->mapPlaceTag();
}

#endif // HORIZON_UI
