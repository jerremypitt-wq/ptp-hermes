#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» — инструменты Mesh: детектор эфира, сканер сигналов,
// трассировка маршрута, статистика и лог пакетов.
#ifdef HORIZON_UI

#include "horizon/HorizonStrings.h"
#include "horizon/HorizonBoard.h"
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonUI.h"
#include "horizon/HorizonView.h"
#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <vector>
#include "horizon/HorizonLangWrap.h" // перевод строк: после lvgl.h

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
// Русское имя типа пакета по номеру порта (номера - из штатной таблицы
// имён device-ui, deviceonly порт 10 - «сенсор»).
void gmPortName(uint16_t port, char *out, size_t cap)
{
    const char *n = nullptr;
    switch (port) {
    case 1:
    case 7:
        n = "текст";
        break;
    case 2:
        n = "железо";
        break;
    case 3:
        n = "позиция";
        break;
    case 4:
        n = "инфо";
        break;
    case 5:
        n = "маршрут";
        break;
    case 6:
        n = "админ";
        break;
    case 8:
        n = "точка";
        break;
    case 9:
        n = "аудио";
        break;
    case 10:
        n = "сенсор";
        break;
    case 32:
        n = "ответ";
        break;
    case 33:
        n = "ip";
        break;
    case 34:
        n = "pax";
        break;
    case 64:
        n = "serial";
        break;
    case 65:
        n = "SF";
        break;
    case 66:
        n = "range";
        break;
    case 67:
        n = "телеметрия";
        break;
    case 68:
        n = "ZPS";
        break;
    case 69:
        n = "сим";
        break;
    case 70:
        n = "trace";
        break;
    case 71:
        n = "соседи";
        break;
    case 72:
        n = "atak";
        break;
    case 73:
        n = "карта";
        break;
    case 74:
        n = "нагрузка";
        break;
    case 256:
        n = "приват";
        break;
    case 257:
        n = "atak-fwd";
        break;
    default:
        break;
    }
    if (n)
        gsnprintf(out, cap, "%s", n);
    else
        gsnprintf(out, cap, "порт %u", port);
}

// Качество связи 0..100 из RSSI/SNR (формула штатного сканера device-ui,
// ветка не-SX127x: SNR -18..8, RSSI -125..-25).
int signalPercent(int32_t rssi, float snr)
{
    float s = snr < -18.0f ? -18.0f : snr;
    int32_t r = rssi < -125 ? -125 : rssi;
    int pSnr = (int)((s + 18.0f) / 26.0f * 100.0f);
    int pRssi = (int)(r + 125);
    int q = (pSnr + pRssi * 2) / 3;
    if (q < 0)
        q = 0;
    if (q > 100)
        q = 100;
    return q;
}
} // namespace

void HorizonUI::beginToolScreen(Screen screen, const char *title, const char *subtitle)
{
    // Все инструменты имеют одного владельца панелей. Останавливать
    // измерения до удаления их виджетов, в том числе при выборе другого слева.
    if (screen != Screen::TOOL_SCAN) view->stopScan();
    if (screen != Screen::TOOL_ROUTE) view->stopTrace();
    if (HorizonBoard::ui().twoPane && toolNav && toolPane &&
        lv_obj_is_valid(toolNav) && lv_obj_is_valid(toolPane)) {
        detList = detSub = nullptr;
        scanBig = scanPct = scanProg = nullptr;
        routeStatus = routeBox = nullptr;
        statsList = statsSub = logList = nullptr;
        current = screen;
        return; // общий экран и шапка остаются живы
    }
    clearScreen(screen);
    addStatusBar(scr);
    addNavHeader(scr, HorizonBoard::ui().twoPane ? "Инструменты Mesh" : title,
                 HorizonBoard::ui().twoPane ? "" : subtitle);
}

lv_obj_t *HorizonUI::toolBody(void)
{
    // На планшете содержимое инструмента живёт в правой панели (toolPane),
    // слева - меню инструментов. На 3.5" панели нет - тело на весь экран.
    lv_obj_t *host = scr;
    if (HorizonBoard::ui().twoPane)
        host = ensureToolNav(); // создаёт левое меню и правую панель, если их нет
    lv_obj_t *body = lv_obj_create(host);
    const int16_t y0 = host == scr ? (int16_t)(gStatusH() + gHeaderH() + 2) : 0;
    lv_obj_set_pos(body, 0, y0);
    if (host == scr)
        lv_obj_set_size(body, lv_pct(100), H() - y0 - 2);
    else
        lv_obj_set_size(body, lv_pct(100), lv_pct(100)); // вся правая панель
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(body, 6, LV_PART_MAIN);
    return body;
}

// ---------------- список инструментов ----------------

// Левая панель инструментов (только планшет): те же пять пунктов, что в
// однопанельном меню, но как постоянный список - чтобы переключаться между
// инструментами без возврата в меню «Инструменты».
lv_obj_t *HorizonUI::ensureToolNav(void)
{
    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    const int16_t top = gStatusH() + gHeaderH() + 2;
    const int16_t h = H() - top - 2;

    // Меню строим один раз на экран; сам экран пересоздаётся в clearScreen.
    if (!toolNav || !lv_obj_is_valid(toolNav) || !toolPane || !lv_obj_is_valid(toolPane)) {
        toolNav = lv_obj_create(scr);
        HorizonTheme::styleList(toolNav);
        lv_obj_set_pos(toolNav, 0, top);
        lv_obj_set_size(toolNav, m.paneSplit, h);
        lv_obj_set_flex_flow(toolNav, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(toolNav, 2, LV_PART_MAIN);
        lv_obj_set_style_pad_all(toolNav, m.pad / 2, LV_PART_MAIN);
        lv_obj_set_style_bg_color(toolNav, gmColor(HorizonTheme::current().panel2), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(toolNav, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(toolNav, 1, LV_PART_MAIN);
        lv_obj_set_style_border_color(toolNav, gmColor(HorizonTheme::current().border), LV_PART_MAIN);
        lv_obj_set_style_radius(toolNav, 0, LV_PART_MAIN);
        lv_obj_set_style_border_side(toolNav, LV_BORDER_SIDE_RIGHT, LV_PART_MAIN); // шов панелей

        static const char *const kNames[5] = {"Детектор", "Сканер", "Маршрут", "Статистика", "Лог"};
        for (int i = 0; i < 5; i++) {
            lv_obj_t *b = lv_btn_create(toolNav);
            HorizonTheme::styleButton(b, toolSel == i);
            lv_obj_set_width(b, lv_pct(100));
            lv_obj_set_height(b, m.rowH);
            lv_obj_t *l = lv_label_create(b);
            lv_label_set_text(l, kNames[i]);
            lv_obj_set_style_text_font(l, HorizonTheme::fontNormal(), LV_PART_MAIN);
            lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
            lv_obj_set_user_data(b, (void *)(intptr_t)i);
            lv_obj_add_event_cb(b, cbToolRow, LV_EVENT_CLICKED, this);
        }

        toolPane = lv_obj_create(scr);
        lv_obj_set_pos(toolPane, m.paneSplit, top);
        lv_obj_set_size(toolPane, W() - m.paneSplit, h);
        lv_obj_set_style_bg_opa(toolPane, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(toolPane, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(toolPane, 0, LV_PART_MAIN);
        lv_obj_set_flex_flow(toolPane, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(toolPane, 6, LV_PART_MAIN);
    }
    // Подсветка выбранного пункта: панель меню переживает переключение
    // инструментов (экран тот же), поэтому обновляем стили вручную.
    for (uint32_t i = 0; i < lv_obj_get_child_count(toolNav); i++) {
        lv_obj_t *b = lv_obj_get_child(toolNav, (int32_t)i);
        if (b)
            HorizonTheme::styleButton(b, (int)i == (int)toolSel);
    }
    // Новый инструмент: вычистить правую панель (в ней остались виджеты
    // прошлого), затем отдать её как родителя.
    lv_obj_clean(toolPane);
    return toolPane;
}

void HorizonUI::buildSetTools(void)
{
    beginToolScreen(Screen::SET_TOOLS, "Инструменты Mesh", "Эфир и диагностика");

    if (HorizonBoard::ui().twoPane) {
        // Планшет: меню слева, подсказка справа. Выбор пункта откроет
        // инструмент в этой же правой панели - экран не «уезжает».
        ensureToolNav();
        lv_obj_t *hint = lv_label_create(toolPane);
        lv_label_set_text(hint, "Выбери инструмент слева");
        lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
        lv_obj_set_width(hint, lv_pct(100));
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 24);
        return;
    }

    lv_obj_t *body = toolBody();
    struct ToolRow {
        const char *t;
        const char *s;
    };
    ToolRow rows[5] = {
        {"Детектор Mesh", "кто сейчас в эфире"},
        {"Сканер сигналов", "замер RSSI/SNR узла"},
        {"Маршрут", "трассировка пути до узла"},
        {"Статистика", "пакеты по узлам"},
        {"Лог пакетов", "последние пакеты эфира"},
    };
    for (int i = 0; i < 5; i++) {
        lv_obj_t *b = rowButton(body, rows[i].t, rows[i].s, i);
        // rowButton вешает cbRow (работает только на экране SETTINGS) -
        // переназначить на выбор инструмента.
        lv_obj_remove_event_cb(b, cbRow);
        lv_obj_add_event_cb(b, cbToolRow, LV_EVENT_CLICKED, this);
    }
}

void HorizonUI::cbToolRow(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->toolSel = (uint8_t)(id >= 0 && id < 5 ? id : 0);
    switch (id) {
    case 0:
        self->buildToolDetector();
        break;
    case 1:
        self->toolPickMode = 0;
        self->buildToolPick();
        break;
    case 2:
        self->toolPickMode = 1;
        self->buildToolPick();
        break;
    case 3:
        self->buildToolStats();
        break;
    case 4:
        self->buildToolLog();
        break;
    default:
        break;
    }
}

// ---------------- тик-обновление ----------------

void HorizonUI::refreshTools(void)
{
    // Палец на экране: ничего не забираем и не трогаем - флаги целы,
    // обновление само повторится на следующем тике после отпускания.
    if (fingerDown())
        return;
    bool dirty = view->takeToolsDirty();
    switch (current) {
    case Screen::TOOL_DETECTOR: {
        // takeNodesDirty дёргаем только здесь: на экране контактов его
        // забирает ветка контактов тика (экраны взаимоисключающие).
        // Троттлинг 3 с: флаги прилетают на каждый пакет, а полный пересбор
        // списка узлов каждую секунду вешает скролл (паттерн контактов).
        // Забираем оба флага даже при dirty=true; при троттлинге возвращаем
        // сигнал, чтобы первое переполнение не потерялось до перерисовки.
        const bool nodeDirty = view->takeNodesDirty();
        const bool fire = dirty || nodeDirty;
        uint32_t now = nowMs();
        if (fire && now - lastDetectorMs >= 3000) {
            lastDetectorMs = now;
            refreshDetector();
        } else if (fire) {
            view->pokeNodesDirty();
        }
        break;
    }
    case Screen::TOOL_SCAN:
        refreshScan(); // каждый тик: прогресс и значения
        break;
    case Screen::TOOL_ROUTE:
        refreshRoute(); // каждый тик: обратный отсчёт
        break;
    case Screen::TOOL_STATS:
        if (dirty)
            refreshStats();
        break;
    case Screen::TOOL_LOG:
        if (dirty)
            refreshLog();
        break;
    default:
        break;
    }
}

// ---------------- детектор ----------------

void HorizonUI::buildToolDetector(void)
{
    beginToolScreen(Screen::TOOL_DETECTOR, "Детектор Mesh", "кто сейчас в эфире");

    lv_obj_t *body = toolBody();
    detSub = lv_label_create(body);
    lv_obj_set_style_text_font(detSub, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(detSub, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);

    detList = lv_obj_create(body);
    lv_obj_set_width(detList, lv_pct(100));
    lv_obj_set_height(detList, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(detList, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(detList, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(detList, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(detList, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(detList, 4, LV_PART_MAIN);
    lv_obj_remove_flag(detList, LV_OBJ_FLAG_SCROLLABLE); // мотается body
    refreshDetector();
}

void HorizonUI::refreshDetector(void)
{
    if (current != Screen::TOOL_DETECTOR || !detList || !lv_obj_is_valid(detList))
        return;
    if (fingerDown()) {
        // В том числе при первом открытии детектора: иначе отказ мог уже
        // погасить dirty-флаг, и предупреждение не появится до нового пакета.
        view->pokeNodesDirty();
        return; // не выбивать строку из-под tap'а
    }
    const HorizonPalette &p = HorizonTheme::current();
    lv_obj_clean(detList);
    addNodeStorageNotices(detList);

    struct Row {
        uint32_t id;
        uint32_t lh;
    };
    std::vector<Row> rows;
    view->forEachNode([&](const HzNodeInfo &node) {
        if (node.id == view->getMyNodeNum())
            return;
        rows.push_back({node.id, node.lastHeard});
    });
    // свежие сверху
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.lh > b.lh; });

    if (detSub && lv_obj_is_valid(detSub))
        lv_label_set_text_fmt(detSub, "Узлов в эфире: %u", (unsigned)rows.size());

    if (rows.empty()) {
        lv_obj_t *e = lv_label_create(detList);
        lv_label_set_text(e, "Эфир пуст - подожди или проверь антенну");
        lv_label_set_long_mode(e, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(e, lv_pct(100));
        lv_obj_set_style_text_color(e, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        return;
    }

    for (auto &r : rows) {
        HzNodeInfo rec;
        const bool haveRec = view->findNode(r.id, rec);
        bool online = view->isNodeOnline(r.id);

        lv_obj_t *row = lv_obj_create(detList);
        HorizonTheme::stylePanel(row);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_height(row, 56);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 8, LV_PART_MAIN);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *badge = lv_obj_create(row);
        lv_obj_set_size(badge, 52, 38);
        lv_obj_set_style_bg_color(badge, gmColor(online ? p.ok : p.border), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(badge, 4, LV_PART_MAIN);
        lv_obj_set_style_border_width(badge, 0, LV_PART_MAIN);
        lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *bt = lv_label_create(badge);
        lv_label_set_text(bt, view->nodeShortName(r.id));
        lv_obj_set_style_text_font(bt, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(bt, lv_color_black(), LV_PART_MAIN);
        lv_obj_center(bt);

        // Ширина колонки - точная (бейдж 52 + зазор 8 + пады 32),
        // иначе длинные имена режутся без точек.
        lv_obj_t *col = lv_obj_create(row);
        lv_obj_set_width(col, W() - 92);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(col, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(col, 0, LV_PART_MAIN);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *nm = lv_label_create(col);
        lv_label_set_text(nm, view->displayName(r.id));
        lv_obj_set_width(nm, lv_pct(100));
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);

        char sub[96];
        if (haveRec && rec.lastHeard != 0) {
            char lh[24];
            fmtLastHeard(view, rec.lastHeard, lh, sizeof(lh));
            gsnprintf(sub, sizeof(sub), "RSSI %d · SNR %.1f · %s", (int)rec.rssi, (double)rec.snr, lh);
        } else {
            gsnprintf(sub, sizeof(sub), "не слышно");
        }
        lv_obj_t *sl = lv_label_create(col);
        lv_label_set_text(sl, sub);
        lv_obj_set_style_text_font(sl, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(sl, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_set_width(sl, lv_pct(100));
        lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);
    }
}

// ---------------- выбор узла ----------------

void HorizonUI::buildToolPick(void)
{
    beginToolScreen(Screen::TOOL_PICK, toolPickMode == 0 ? "Сканер: узел" : "Маршрут: узел", "выбери цель");

    lv_obj_t *body = toolBody();
    const HorizonPalette &p = HorizonTheme::current();

    struct Row {
        uint32_t id;
        uint32_t lh;
    };
    std::vector<Row> rows;
    view->forEachNode([&](const HzNodeInfo &node) {
        if (node.id == view->getMyNodeNum())
            return;
        rows.push_back({node.id, node.lastHeard});
    });
    for (size_t i = 0; i < rows.size(); i++) {
        for (size_t j = i + 1; j < rows.size(); j++) {
            if (rows[j].lh > rows[i].lh) {
                Row t = rows[i];
                rows[i] = rows[j];
                rows[j] = t;
            }
        }
    }

    if (rows.empty()) {
        lv_obj_t *e = lv_label_create(body);
        lv_label_set_text(e, "Нет узлов - загляни в детектор эфира");
        lv_obj_set_style_text_color(e, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_set_width(e, lv_pct(100));
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        return;
    }

    for (auto &r : rows) {
        bool online = view->isNodeOnline(r.id);
        lv_obj_t *b = lv_btn_create(body);
        HorizonTheme::styleButton(b, false);
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_height(b, 54);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, LV_PART_MAIN);

        lv_obj_t *badge = lv_obj_create(b);
        lv_obj_set_size(badge, 52, 38);
        lv_obj_set_style_bg_color(badge, gmColor(online ? p.ok : p.border), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(badge, 4, LV_PART_MAIN);
        lv_obj_set_style_border_width(badge, 0, LV_PART_MAIN);
        lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *bt = lv_label_create(badge);
        lv_label_set_text(bt, view->nodeShortName(r.id));
        lv_obj_set_style_text_font(bt, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(bt, lv_color_black(), LV_PART_MAIN);
        lv_obj_center(bt);

        lv_obj_t *col = lv_obj_create(b);
        lv_obj_set_flex_grow(col, 1); // место под кнопку ">" справа
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(col, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(col, 0, LV_PART_MAIN);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *nm = lv_label_create(col);
        lv_label_set_text(nm, view->displayName(r.id));
        lv_obj_set_width(nm, lv_pct(100));
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);

        char lh[24];
        HzNodeInfo rec;
        const bool haveRec = view->findNode(r.id, rec);
        fmtLastHeard(view, haveRec ? rec.lastHeard : 0, lh, sizeof(lh));
        char sub[64];
        gsnprintf(sub, sizeof(sub), "!%04x · %s", (unsigned)(r.id & 0xFFFF), lh);
        lv_obj_t *sl = lv_label_create(col);
        lv_label_set_text(sl, sub);
        lv_obj_set_style_text_font(sl, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(sl, gmColor(p.textDim), LV_PART_MAIN);

        // явная кнопка выбора справа - как ">" в контактах
        lv_obj_t *go = lv_btn_create(b);
        HorizonTheme::styleButton(go, true);
        lv_obj_set_size(go, 40, 40);
        lv_obj_t *gl = lv_label_create(go);
        lv_label_set_text(gl, ">");
        lv_obj_center(gl);
        lv_obj_set_user_data(go, (void *)(intptr_t)r.id);
        lv_obj_add_event_cb(go, cbToolPickGo, LV_EVENT_CLICKED, this);

        lv_obj_set_user_data(b, (void *)(intptr_t)r.id);
        lv_obj_add_event_cb(b, cbToolPick, LV_EVENT_CLICKED, this);
    }
}

void HorizonUI::cbToolPick(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    uint32_t id = (uint32_t)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    if (id == 0 || id == 0xFFFFFFFFu)
        return;
    if (self->toolPickMode == 0) {
        self->view->startScan(id);
        self->buildToolScan();
    } else {
        self->view->startTrace(id);
        self->buildToolRoute();
    }
}

void HorizonUI::cbToolPickGo(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    lv_event_stop_bubbling(e); // строка тоже кликабельна - не стартовать дважды
    uint32_t id = (uint32_t)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    if (id == 0 || id == 0xFFFFFFFFu)
        return;
    if (self->toolPickMode == 0) {
        self->view->startScan(id);
        self->buildToolScan();
    } else {
        self->view->startTrace(id);
        self->buildToolRoute();
    }
}

// ---------------- сканер ----------------

void HorizonUI::buildToolScan(void)
{
    beginToolScreen(Screen::TOOL_SCAN, "Сканер сигналов", view->nodeShortName(view->scanNode));

    lv_obj_t *body = toolBody();
    const HorizonPalette &p = HorizonTheme::current();

    lv_obj_t *nm = lv_label_create(body);
    lv_label_set_text(nm, view->displayName(view->scanNode));
    lv_obj_set_width(nm, lv_pct(100));
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);

    scanBig = lv_label_create(body);
    lv_obj_set_style_text_font(scanBig, HorizonTheme::fontBig(), LV_PART_MAIN);

    scanPct = lv_label_create(body);
    lv_obj_set_style_text_font(scanPct, HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_style_text_color(scanPct, gmColor(p.accent), LV_PART_MAIN);

    scanProg = lv_label_create(body);
    lv_obj_set_style_text_font(scanProg, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(scanProg, gmColor(p.textDim), LV_PART_MAIN);

    lv_obj_t *stop = lv_btn_create(body);
    HorizonTheme::styleButton(stop, false);
    lv_obj_set_width(stop, lv_pct(100));
    lv_obj_set_height(stop, 44);
    lv_obj_t *sl = lv_label_create(stop);
    lv_label_set_text(sl, "Остановить");
    lv_obj_center(sl);
    lv_obj_add_event_cb(stop, cbScanStop, LV_EVENT_CLICKED, this);

    lv_obj_t *hint = lv_label_create(body);
    lv_label_set_text(hint, "Сканер шлёт запросы позиции и меряет ответы. 8 замеров - дальше итог.");
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint, lv_pct(100));
    lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(p.textDim), LV_PART_MAIN);

    refreshScan();
}

void HorizonUI::refreshScan(void)
{
    if (current != Screen::TOOL_SCAN)
        return;
    if (view->scanGot) {
        if (scanBig && lv_obj_is_valid(scanBig))
            lv_label_set_text_fmt(scanBig, "RSSI %d · SNR %.1f", (int)view->scanRssi, (double)view->scanSnr);
        if (scanPct && lv_obj_is_valid(scanPct))
            lv_label_set_text_fmt(scanPct, "%d%%", signalPercent(view->scanRssi, view->scanSnr));
    } else {
        if (scanBig && lv_obj_is_valid(scanBig))
            lv_label_set_text(scanBig, "---");
        if (scanPct && lv_obj_is_valid(scanPct))
            lv_label_set_text(scanPct, "--%");
    }
    if (scanProg && lv_obj_is_valid(scanProg)) {
        if (view->scanRunning)
            lv_label_set_text_fmt(scanProg, "Замер %u/%u%s", (unsigned)view->scanCount, (unsigned)view->scanWant,
                                  view->scanGot && view->scanDirect ? " · напрямую" : "");
        else if (view->scanGot)
            lv_label_set_text_fmt(scanProg, "Готово: %u/%u", (unsigned)view->scanCount, (unsigned)view->scanWant);
        else
            lv_label_set_text(scanProg, "Нет ответа");
    }
}

void HorizonUI::cbScanStop(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->view->stopScan();
    self->buildToolPick();
}

// ---------------- маршрут ----------------

void HorizonUI::buildToolRoute(void)
{
    beginToolScreen(Screen::TOOL_ROUTE, "Маршрут", view->nodeShortName(view->traceNode));

    lv_obj_t *body = toolBody();

    lv_obj_t *nm = lv_label_create(body);
    lv_label_set_text(nm, view->displayName(view->traceNode));
    lv_obj_set_width(nm, lv_pct(100));
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);

    routeStatus = lv_label_create(body);

    routeBox = lv_obj_create(body);
    lv_obj_set_width(routeBox, lv_pct(100));
    lv_obj_set_height(routeBox, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(routeBox, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(routeBox, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(routeBox, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(routeBox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(routeBox, 2, LV_PART_MAIN);
    lv_obj_remove_flag(routeBox, LV_OBJ_FLAG_SCROLLABLE); // мотается body

    lv_obj_t *stop = lv_btn_create(body);
    HorizonTheme::styleButton(stop, false);
    lv_obj_set_width(stop, lv_pct(100));
    lv_obj_set_height(stop, 44);
    lv_obj_t *sl = lv_label_create(stop);
    lv_label_set_text(sl, "Остановить");
    lv_obj_center(sl);
    lv_obj_add_event_cb(stop, cbTraceStop, LV_EVENT_CLICKED, this);

    refreshRoute();
}

void HorizonUI::refreshRoute(void)
{
    if (current != Screen::TOOL_ROUTE || !routeStatus || !lv_obj_is_valid(routeStatus))
        return;
    if (view->traceRunning) {
        uint32_t gone = lastTickMs >= view->traceStartMs ? (lastTickMs - view->traceStartMs) / 1000 : 0;
        uint32_t left = gone >= 20 ? 0 : 20 - gone;
        lv_label_set_text_fmt(routeStatus, "Опрос... %u с", (unsigned)left);
        return;
    }
    if (!routeBox || !lv_obj_is_valid(routeBox))
        return;
    // Результат рисуем один раз (дальше тики только обновляют статус-строку).
    if (lv_obj_get_child_cnt(routeBox) == 0) {
        const HorizonPalette &p = HorizonTheme::current();
        if (view->traceGot && view->trace.valid) {
            if (view->trace.fwdN == 0 && view->trace.backN == 0) {
                lv_obj_t *d = lv_label_create(routeBox);
                lv_label_set_text(d, "Прямой эфир, без хопов");
                lv_obj_set_style_text_color(d, gmColor(p.ok), LV_PART_MAIN);
            } else {
                lv_obj_t *fh = lv_label_create(routeBox);
                lv_label_set_text(fh, "Туда:");
                lv_obj_set_style_text_color(fh, gmColor(p.accent), LV_PART_MAIN);
                for (uint8_t i = 0; i < view->trace.fwdN; i++) {
                    uint32_t hop = view->trace.fwd[i];
                    lv_obj_t *hl = lv_label_create(routeBox);
                    lv_label_set_text_fmt(hl, "%u. %s !%04x", (unsigned)(i + 1), view->nodeShortName(hop),
                                          (unsigned)(hop & 0xFFFF));
                    lv_obj_set_width(hl, lv_pct(100));
                    lv_label_set_long_mode(hl, LV_LABEL_LONG_DOT);
                }
                if (view->trace.backN > 0) {
                    lv_obj_t *bh = lv_label_create(routeBox);
                    lv_label_set_text(bh, "Обратно:");
                    lv_obj_set_style_text_color(bh, gmColor(p.accent), LV_PART_MAIN);
                    for (uint8_t i = 0; i < view->trace.backN; i++) {
                        uint32_t hop = view->trace.back[i];
                        lv_obj_t *hl = lv_label_create(routeBox);
                        lv_label_set_text_fmt(hl, "%u. %s !%04x", (unsigned)(i + 1), view->nodeShortName(hop),
                                              (unsigned)(hop & 0xFFFF));
                        lv_obj_set_width(hl, lv_pct(100));
                        lv_label_set_long_mode(hl, LV_LABEL_LONG_DOT);
                    }
                }
            }
        } else {
            lv_obj_t *f = lv_label_create(routeBox);
            lv_label_set_text(f, "Узел не ответил за 20 с");
            lv_obj_set_style_text_color(f, gmColor(p.textDim), LV_PART_MAIN);
        }
    }
    if (view->traceGot)
        lv_label_set_text(routeStatus, "Маршрут найден");
    else
        lv_label_set_text(routeStatus, "Нет ответа");
}

void HorizonUI::cbTraceStop(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->view->stopTrace();
    self->buildToolPick();
}

// ---------------- статистика ----------------

void HorizonUI::buildToolStats(void)
{
    beginToolScreen(Screen::TOOL_STATS, "Статистика", "пакеты по узлам");

    lv_obj_t *body = toolBody();
    statsSub = lv_label_create(body);
    lv_obj_set_style_text_font(statsSub, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(statsSub, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);

    statsList = lv_obj_create(body);
    lv_obj_set_width(statsList, lv_pct(100));
    lv_obj_set_height(statsList, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(statsList, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(statsList, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(statsList, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(statsList, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(statsList, 4, LV_PART_MAIN);
    lv_obj_remove_flag(statsList, LV_OBJ_FLAG_SCROLLABLE); // мотается body

    lv_obj_t *clr = lv_btn_create(body);
    HorizonTheme::styleButton(clr, false);
    lv_obj_set_width(clr, lv_pct(100));
    lv_obj_set_height(clr, 40);
    lv_obj_t *cl = lv_label_create(clr);
    lv_label_set_text(cl, "Сбросить");
    lv_obj_center(cl);
    lv_obj_add_event_cb(clr, cbStatsClear, LV_EVENT_CLICKED, this);

    refreshStats();
}

void HorizonUI::refreshStats(void)
{
    if (current != Screen::TOOL_STATS || !statsList || !lv_obj_is_valid(statsList))
        return;
    if (fingerDown())
        return; // палец на экране - не дёргать список
    const HorizonPalette &p = HorizonTheme::current();
    if (statsSub && lv_obj_is_valid(statsSub))
        lv_label_set_text_fmt(statsSub, "Всего пакетов: %u", (unsigned)view->statsTotal());
    lv_obj_clean(statsList);

    std::vector<HorizonView::GmNodeStats> v = view->nodeStatsSorted();
    if (v.empty()) {
        lv_obj_t *e = lv_label_create(statsList);
        lv_label_set_text(e, "Пока тихо - пакеты копятся сами");
        lv_obj_set_style_text_color(e, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_set_width(e, lv_pct(100));
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        return;
    }
    // Т-текст, П-позиция, И-инфо, М-маршрут, ТЛ-телеметрия, С-соседи.
    for (auto &s : v) {
        lv_obj_t *row = lv_obj_create(statsList);
        HorizonTheme::stylePanel(row);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(row, 50, LV_PART_MAIN);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(row, 6, LV_PART_MAIN);
        lv_obj_set_style_pad_row(row, 1, LV_PART_MAIN);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *nm = lv_label_create(row);
        lv_label_set_text_fmt(nm, "%s (%u)", view->displayName(s.node), (unsigned)s.sum);
        lv_obj_set_width(nm, lv_pct(100));
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);

        char sub[64];
        gsnprintf(sub, sizeof(sub), "Т%u П%u И%u М%u ТЛ%u С%u", s.txt, s.pos, s.inf, s.trc, s.tel, s.nbr);
        lv_obj_t *sl = lv_label_create(row);
        lv_label_set_text(sl, sub);
        lv_obj_set_style_text_font(sl, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(sl, gmColor(p.textDim), LV_PART_MAIN);
    }
}

void HorizonUI::cbStatsClear(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->view->clearNodeStats();
    self->refreshStats();
}

// ---------------- лог пакетов ----------------

void HorizonUI::buildToolLog(void)
{
    beginToolScreen(Screen::TOOL_LOG, "Лог пакетов", "последние 30");

    lv_obj_t *body = toolBody();

    logList = lv_obj_create(body);
    lv_obj_set_width(logList, lv_pct(100));
    lv_obj_set_height(logList, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(logList, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(logList, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(logList, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(logList, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(logList, 2, LV_PART_MAIN);
    lv_obj_remove_flag(logList, LV_OBJ_FLAG_SCROLLABLE); // мотается body

    lv_obj_t *clr = lv_btn_create(body);
    HorizonTheme::styleButton(clr, false);
    lv_obj_set_width(clr, lv_pct(100));
    lv_obj_set_height(clr, 40);
    lv_obj_t *cl = lv_label_create(clr);
    lv_label_set_text(cl, "Очистить");
    lv_obj_center(cl);
    lv_obj_add_event_cb(clr, cbLogClear, LV_EVENT_CLICKED, this);

    refreshLog();
}

void HorizonUI::refreshLog(void)
{
    if (current != Screen::TOOL_LOG || !logList || !lv_obj_is_valid(logList))
        return;
    if (fingerDown())
        return; // палец на экране - не дёргать список
    const HorizonPalette &p = HorizonTheme::current();
    lv_obj_clean(logList);

    const std::vector<HorizonView::GmPacketEntry> &log = view->packetLog();
    if (log.empty()) {
        lv_obj_t *e = lv_label_create(logList);
        lv_label_set_text(e, "Пока тихо - эфир молчит");
        lv_obj_set_style_text_color(e, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_set_width(e, lv_pct(100));
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        return;
    }
    // Новые сверху.
    for (size_t i = log.size(); i-- > 0;) {
        const HorizonView::GmPacketEntry &e = log[i];
        char tb[16];
        fmtTime(e.time, tb, sizeof(tb));
        char pn[24];
        gmPortName(e.port, pn, sizeof(pn));
        char line[128];
        if (e.to == 0xFFFFFFFFu)
            gsnprintf(line, sizeof(line), "%s %s>all ch%u %s %uБ", tb, view->nodeShortName(e.from), e.ch, pn,
                     (unsigned)e.size);
        else
            gsnprintf(line, sizeof(line), "%s %s>%s ch%u %s %uБ", tb, view->nodeShortName(e.from),
                     view->nodeShortName(e.to), e.ch, pn, (unsigned)e.size);
        lv_obj_t *l = lv_label_create(logList);
        lv_label_set_text(l, line);
        lv_obj_set_style_text_font(l, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    }
}

void HorizonUI::cbLogClear(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->view->clearPacketLog();
    self->refreshLog();
}

#endif // HORIZON_UI
