#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - ядро интерфейса: каркас, заставка, меню, тосты, PIN, клавиатура.
#ifdef GERMES_UI

#include "germes/GermesUI.h"
#include "germes/GermesSecurity.h"
#include "germes/GermesBoard.h"
#include "germes/GermesPanelCtrl.h"
#include "germes/GermesConfig.h"
#include "germes/GermesDisplay.h"
#include "germes/GermesBrand.h"
#include "germes/GermesStrings.h"
#include "germes/HzDossierProfileMap.h"
#include "germes/HzDossierProfileRuntime.h"
#include "germes/GermesTheme.h"
#include "germes/GermesView.h"
#include "util/ILog.h"
#include "germes/GermesLangWrap.h" // перевод строк: после lvgl.h
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include "Arduino.h"
#endif

namespace {
// Геометрия экрана - из GermesBoard::ui() (см. GermesBoard.h): на 5"/7"
// (800x480) статусбар/шапка/строка ввода крупнее, на 3.5" - прежние числа.
inline int16_t gStatusH() { return GermesBoard::ui().statusH; }
inline int16_t gHeaderH() { return GermesBoard::ui().headerH; }
inline int16_t gInputH() { return GermesBoard::ui().inputH; }
inline int16_t gRowH() { return GermesBoard::ui().rowH; }
inline int16_t gPad() { return GermesBoard::ui().pad; }
} // namespace

using namespace GermesStrings;

namespace {
} // namespace

uint32_t GermesUI::nowMs(void)
{
    return lv_tick_get();
}

GermesUI::GermesUI(GermesView *v) : view(v)
{
}

int16_t GermesUI::W(void)
{
    lv_display_t *d = lv_display_get_default();
    return d ? (int16_t)lv_display_get_horizontal_resolution(d) : 480;
}

int16_t GermesUI::H(void)
{
    lv_display_t *d = lv_display_get_default();
    return d ? (int16_t)lv_display_get_vertical_resolution(d) : 320;
}

bool GermesUI::isPortrait(void)
{
    return H() > W();
}

// ---------------- каркас ----------------

void GermesUI::init(void)
{
    lastTickMs = nowMs();
    lastSlowMs = lastTickMs;
    showBoot();
}

void GermesUI::clearScreen(Screen s)
{
    // Закрыть всё временное
    closeModal();
    if (toastBtn) {
        lv_obj_delete(toastBtn);
        toastBtn = nullptr;
        toastLabel = nullptr;
    }
    toastHasTarget = false;
    toastMapId[0] = '\0';
    toastMapDirect = false;
    kbd = nullptr;
    kbdMatrix = nullptr;
    kbdTarget = nullptr;
    stTime = stOnline = stUnread = stBatt = stLink = nullptr;
    bootBar = nullptr;
    bootStatus = nullptr;
    chatList = nullptr;
    chatInput = nullptr;
    chatSub = nullptr;
    chatSendBtn = nullptr;
    contactsList = nullptr;
    contactsFavLabel = nullptr;
    contactPane = nullptr;
    editName = editCall = editRank = editGroup = nullptr;
    setDetailCh = setDetailName = setDetailKey = nullptr;
    setRegion = setPreset = setHops = setRole = setTx = nullptr;
    setBrightness = setBrightnessVal = setTimeout = setOrientation = setTheme = setThemeFamily = nullptr;
    setVbatScale = setVbatInfo = nullptr;
    pinOld = pinNew1 = pinNew2 = nullptr;
    // Двухпанельные настройки: виджеты умерли вместе со старым экраном.
    setNav = setPane = setContent = setBackRow = setApplyBtn = nullptr;
    setSel = SetSel::NONE;
    timeHVal = timeMVal = timeDVal = timeMoVal = timeYVal = timeCur = nullptr;
    detList = detSub = nullptr;
    toolNav = toolPane = nullptr; // панели инструментов умирают вместе с экраном
    scanBig = scanPct = scanProg = nullptr;
    routeStatus = routeBox = nullptr;
    statsList = statsSub = nullptr;
    logList = nullptr;
    for (int i = 0; i < 32; i++)
        menuBadges[i] = nullptr;
    kbdShift = false;
    // Смена экрана (например, автоматический PIN-замок) не будит панель.
    kbdSuppressClick = false;
    // Указатели на виджеты больше не используем, но старый LVGL-экран ещё
    // жив до lv_obj_delete ниже и всё ещё ссылается на дескриптор и viewBuf.
    mapDropWidgets();
    // При выборе получателя черновик и буферы переживают экран контактов.
    const bool cleanupMap = s != Screen::MAP && s != Screen::MAP_FORM &&
                            !(s == Screen::CONTACTS && mapPickMode);
    if (s != Screen::MAP) {
        pendingMapId[0] = '\0'; // не выдёргивать из другого экрана или запора
        pendingMapDirect = false;
    }
    // После карты экран формы/контактов/меню возвращается к настройке прибора.
    // Это же срабатывает при ошибке чтения файла карты до создания экрана MAP.
    if (s != Screen::MAP)
        germesSetMapLandscape(view->getDisplayDriver(), false);

    current = s;
    lv_obj_t *old = scr;
    scr = lv_obj_create(nullptr);
    GermesTheme::styleScreen(scr);
    lv_obj_set_size(scr, lv_pct(100), lv_pct(100));
    lv_scr_load(scr);
    if (old)
        lv_obj_delete(old);
    // Только теперь LVGL больше не может обратиться к изображению карты.
    if (cleanupMap)
        mapCleanup();
}

lv_obj_t *GermesUI::addStatusBar(lv_obj_t *parent)
{
    lv_obj_t *bar = lv_obj_create(parent);
    GermesTheme::styleHeader(bar);
    lv_obj_set_size(bar, lv_pct(100), gStatusH());
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(bar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(bar, gPad(), LV_PART_MAIN);
    lv_obj_set_style_border_width(bar, 1, LV_PART_MAIN);

    const lv_font_t *f = GermesTheme::fontSmall();
    const GermesBoard::Metrics &sm = GermesBoard::ui();
    const GermesPalette &sp = GermesTheme::current();
    stBattIcon = nullptr;
    stLinkIcon = nullptr;

    // Порядок слева направо: время | в сети | непрочитанные | батарея | эфир.
    // На планшете батарея и эфир - пара «значок + подпись» в контейнере: без
    // него SPACE_BETWEEN разнёс бы значок и цифру по разным краям.
    stTime = lv_label_create(bar);
    lv_label_set_text(stTime, "--:--");
    lv_obj_set_style_text_font(stTime, f, LV_PART_MAIN);
    stOnline = lv_label_create(bar);
    lv_label_set_text(stOnline, "");
    lv_obj_set_style_text_font(stOnline, f, LV_PART_MAIN);
    stUnread = lv_label_create(bar);
    lv_obj_set_style_text_font(stUnread, f, LV_PART_MAIN);

    // Общий стиль «пары»: прозрачный контейнер в строку.
    auto pairBox = [&]() {
        lv_obj_t *g = lv_obj_create(bar);
        lv_obj_set_style_bg_opa(g, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(g, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(g, 0, LV_PART_MAIN);
        lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(g, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(g, sm.gap / 2, LV_PART_MAIN);
        lv_obj_set_size(g, LV_SIZE_CONTENT, LV_PART_MAIN);
        return g;
    };

    if (!sm.compact) {
        // Планшет: пиктограммы (эмодзи-шрифта нет).
        const int16_t isz = sm.statusH - 10;
        lv_obj_t *gb = pairBox();
        stBattIcon = GermesTheme::icon(gb, GermesIcon::Battery, isz, sp.ok);
        stBatt = lv_label_create(gb);
        lv_obj_set_style_text_font(stBatt, f, LV_PART_MAIN);
        lv_obj_t *gl = pairBox();
        stLinkIcon = GermesTheme::icon(gl, GermesIcon::Radio, isz, sp.ok);
        stLink = lv_label_create(gl);
        lv_obj_set_style_text_font(stLink, f, LV_PART_MAIN);
    } else {
        // 3.5": как было - только текст.
        stBatt = lv_label_create(bar);
        lv_obj_set_style_text_font(stBatt, f, LV_PART_MAIN);
        stLink = lv_label_create(bar);
        lv_obj_set_style_text_font(stLink, f, LV_PART_MAIN);
    }
    refreshStatus();
    return bar;
}

namespace {
void setStatusText(lv_obj_t *label, const char *format, ...)
{
    char text[128];
    va_list args;
    va_start(args, format);
    gvsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (strcmp(lv_label_get_text(label), text))
        (lv_label_set_text)(label, text);
}
void setStatusColor(lv_obj_t *object, lv_color_t color)
{
    if (!lv_color_eq(lv_obj_get_style_text_color(object, LV_PART_MAIN), color))
        lv_obj_set_style_text_color(object, color, LV_PART_MAIN);
}
void setStatusIconColor(lv_obj_t *object, lv_color_t color)
{
    if (!lv_color_eq(lv_obj_get_style_image_recolor(object, LV_PART_MAIN), color))
        lv_obj_set_style_image_recolor(object, color, LV_PART_MAIN);
}
} // namespace

void GermesUI::refreshStatus(void)
{
    if (!stTime)
        return;
    char buf[48];
    const GermesPalette &p = GermesTheme::current();
    // время
    fmtTime(view->getActTime(), buf, sizeof(buf));
    // Тильда: время восстановлено из файла и ещё не уточнено по сети.
    // На планшете вместо эмодзи-часов - текстовое время (пиктограмма часов
    // стоит слева отдельным значком, эмодзи-шрифта там нет).
    setStatusText(stTime, view->timeUncertain() ? "~%s" : "%s", buf);
    // «!» остаётся до перезагрузки: пропущенные nodeinfo могли не повториться.
    const bool nodeIncomplete = view->nodeAdmissionBlocked() || view->radioAdmissionBlocked();
    setStatusText(stOnline, nodeIncomplete ? "В сети: %u !" : "В сети: %u", (unsigned)view->onlineCount());
    setStatusColor(stOnline, gmColor(nodeIncomplete ? p.dangerFg : p.text));
    // непрочитанные (только привязанные чаты + лички)
    uint32_t u = visibleUnread();
    if (view->getStore().dmUnreadIncomplete())
        setStatusText(stUnread, "ПОЧТА %u+", (unsigned)u);
    else if (u > 0)
        setStatusText(stUnread, "ПОЧТА %u", (unsigned)u);
    else
        setStatusText(stUnread, "%s", "");
    // батарея
    int b = view->myBattery();
    if (stBattIcon && lv_obj_is_valid(stBattIcon))
        setStatusIconColor(stBattIcon, gmColor(b >= 0 && b <= 20 ? p.dangerFg : p.ok));
    if (b >= 0)
        setStatusText(stBatt, "%d%%", b);
    else
        setStatusText(stBatt, "%s", "--%");
    // связь
    if (stLinkIcon && lv_obj_is_valid(stLinkIcon))
        setStatusIconColor(stLinkIcon, gmColor(view->radioConnected() ? p.ok : p.dangerFg));
    if (view->radioSaveFailed()) {
        // Пока не перезагрузились, показываем проблему загрузки/записи
        // вместо текста связи. Значок связи остаётся независимым.
        setStatusText(stLink, "%s", "FS!");
        setStatusColor(stLink, gmColor(p.dangerFg));
    } else if (view->getStore().messageSaveFailed() || GermesConfig::instance().saveFailed()) {
        setStatusText(stLink, "%s", "FS!");
        setStatusColor(stLink, gmColor(p.dangerFg));
    } else if (view->radioConnected()) {
        setStatusText(stLink, "%s", "MESH");
        setStatusColor(stLink, gmColor(p.ok));
    } else {
        setStatusText(stLink, "%s", "OFFLINE");
        setStatusColor(stLink, gmColor(p.dangerFg));
    }
}

void GermesUI::addNodeStorageNotices(lv_obj_t *parent)
{
    if (view->nodeAdmissionBlocked()) {
        lv_obj_t *warning = lv_label_create(parent);
        lv_label_set_text(warning, "Список узлов экрана был заполнен. Некоторые узлы могли не добавиться.");
        lv_label_set_long_mode(warning, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(warning, lv_pct(100));
        lv_obj_set_style_text_font(warning, GermesTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(warning, gmColor(GermesTheme::current().dangerFg), LV_PART_MAIN);
    }
    if (view->radioAdmissionBlocked()) {
        lv_obj_t *warning = lv_label_create(parent);
        lv_label_set_text(warning, "Радио не добавило узел: база полна или мало памяти.");
        lv_label_set_long_mode(warning, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(warning, lv_pct(100));
        lv_obj_set_style_text_font(warning, GermesTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(warning, gmColor(GermesTheme::current().dangerFg), LV_PART_MAIN);
    }

}

void GermesUI::maybeShowNodeCapacityNotice(void)
{
    // Первое переполнение могло произойти на заставке, экране блокировки или
    // во сне. Сообщить один раз после пробуждения/разблокировки; постоянные
    // предупреждения остаются в строке состояния, контактах и детекторе.
    const bool radioPending = view->radioAdmissionBlocked() && !radioCapacityNoticeShown;
    const bool screenPending = view->nodeAdmissionBlocked() && !nodeCapacityNoticeShown;
    if ((!radioPending && !screenPending) || current == Screen::BOOT || current == Screen::LOCK || germesPanelAsleep())
        return;
    // Не затирать другое уведомление, особенно об ошибке сохранения радио.
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN))
        return;
    // Два независимых отказа получают отдельные тосты. У радио может не быть
    // callback узла, поэтому дополнительно обновляем открытые списки.
    if (radioPending) {
        radioCapacityNoticeShown = true;
        view->pokeNodesDirty();
        toast("Радио не добавило узел: база полна или мало памяти.");
    } else {
        nodeCapacityNoticeShown = true;
        toast("Список узлов экрана был заполнен. Некоторые узлы могли не добавиться.");
    }
}

void GermesUI::maybeShowConfigSaveNotice(void)
{
    if (configSaveNoticeShown || !GermesConfig::instance().saveFailed() ||
        current == Screen::BOOT || current == Screen::LOCK || germesPanelAsleep()) return;
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN)) return;
    configSaveNoticeShown = true;
    toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
}

void GermesUI::maybeShowDmCacheNotice(void)
{
    if (dmCacheNoticeShown || !view->getStore().dmUnreadIncomplete() ||
        current == Screen::BOOT || current == Screen::LOCK || germesPanelAsleep()) return;
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN)) return;
    dmCacheNoticeShown = true;
    toast("Часть непрочитанных диалогов в архиве. Счётчик неполный; откройте контакт.");
}

void GermesUI::maybeShowHistorySaveNotice(void)
{
    if (historySaveNoticeShown || !view->getStore().messageSaveFailed() ||
        current == Screen::BOOT || current == Screen::LOCK || germesPanelAsleep())
        return;
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN))
        return;
    historySaveNoticeShown = true;
    toast("Ошибка истории. Новые сообщения могут не сохраниться.");
}

void GermesUI::maybeShowRadioSaveNotice(void)
{
    // Сбой мог случиться ещё при запуске или под запором. Подождать пока
    // экран виден; постоянная расшифровка остаётся в разделе «О приборе».
    if (radioSaveNoticeShown || !view->radioSaveFailed() || current == Screen::BOOT ||
        current == Screen::LOCK || germesPanelAsleep())
        return;
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN))
        return;
    radioSaveNoticeShown = true;
    toast("Ошибка базы или записи радио. Данные могут не сохраняться.");
}

lv_obj_t *GermesUI::addNavHeader(lv_obj_t *parent, const char *title, const char *sub)
{
    lv_obj_t *hdr = lv_obj_create(parent);
    GermesTheme::styleHeader(hdr);
    lv_obj_set_size(hdr, lv_pct(100), gHeaderH());
    lv_obj_set_pos(hdr, 0, gStatusH());
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    const GermesBoard::Metrics &m = GermesBoard::ui();
    lv_obj_t *back = lv_btn_create(hdr);
    GermesTheme::styleButton(back, true);
    // Кнопка «назад» - во всю высоту шапки минус отступы: на планшете
    // палец в перчатке должен попадать без прицеливания.
    lv_obj_set_size(back, m.backW, m.headerH - 2 * m.gap);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, m.pad / 2, 0);
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, "<");
    lv_obj_set_style_text_font(bl, GermesTheme::fontBig(), LV_PART_MAIN);
    lv_obj_center(bl);
    lv_obj_add_event_cb(back, cbBack, LV_EVENT_CLICKED, this);

    const int16_t textX = m.backW + m.pad;
    lv_obj_t *t = lv_label_create(hdr);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, GermesTheme::fontMedium(), LV_PART_MAIN);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_width(t, W() - textX - 3 * m.pad);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, textX, sub ? -(m.headerH / 5) : 0);

    if (sub) {
        chatSub = lv_label_create(hdr);
        lv_label_set_text(chatSub, sub);
        lv_obj_set_style_text_font(chatSub, GermesTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(chatSub, gmColor(GermesTheme::current().textDim), LV_PART_MAIN);
        lv_obj_set_width(chatSub, W() - textX - 3 * m.pad);
        lv_label_set_long_mode(chatSub, LV_LABEL_LONG_DOT);
        lv_obj_align(chatSub, LV_ALIGN_LEFT_MID, textX, m.headerH / 5);
    } else {
        chatSub = nullptr;
    }
    return hdr;
}

lv_obj_t *GermesUI::addFooterHint(lv_obj_t *parent, const char *text)
{
    lv_obj_t *f = lv_label_create(parent);
    lv_label_set_text(f, text);
    lv_obj_set_style_text_font(f, GermesTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(f, gmColor(GermesTheme::current().textDim), LV_PART_MAIN);
    lv_obj_set_width(f, lv_pct(100));
    lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(f, LV_ALIGN_BOTTOM_MID, 0, -4);
    return f;
}

// ---------------- тосты ----------------

void GermesUI::toast(const char *fmt, ...)
{
    if (current == Screen::LOCK)
        return; // никакое асинхронное уведомление не раскрывает данные за PIN
    char buf[220];
    va_list ap;
    va_start(ap, fmt);
    gvsnprintf(buf, sizeof(buf), fmt, ap); // перевести формат до подстановки данных
    va_end(ap);

    if (!toastBtn || !lv_obj_is_valid(toastBtn)) {
        toastBtn = lv_btn_create(lv_layer_top());
        GermesTheme::styleButton(toastBtn, true);
        lv_obj_set_width(toastBtn, lv_pct(92));
        lv_obj_set_height(toastBtn, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(toastBtn, 34, LV_PART_MAIN);
        lv_obj_remove_flag(toastBtn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(toastBtn, LV_ALIGN_BOTTOM_MID, 0, -8);
        toastLabel = lv_label_create(toastBtn);
        lv_label_set_long_mode(toastLabel, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(toastLabel, lv_pct(100));
        lv_obj_set_style_text_align(toastLabel, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_add_event_cb(toastBtn, cbToast, LV_EVENT_CLICKED, this);
        lv_obj_move_foreground(toastBtn);
    }
    toastHasTarget = false;
    toastMapId[0] = '\0';
    toastMapDirect = false;
    if (toastBtn && lv_obj_is_valid(toastBtn))
        lv_obj_remove_flag(toastBtn, LV_OBJ_FLAG_CLICKABLE); // инфо-тост: tap'ы проваливаются в список под ним
    (lv_label_set_text)(toastLabel, buf); // не переводить подставленный текст повторно
    lv_obj_remove_flag(toastBtn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(toastBtn);
    toastUntil = nowMs() + 2300;
}

bool GermesUI::fingerDown(void)
{
    // lv_indev_get_act() годен только внутри обработчика событий (в тике -
    // NULL), поэтому опрашиваем устройства ввода напрямую.
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED)
            return true;
    }
    return false;
}

void GermesUI::cbToast(lv_event_t *e)
{
    GermesUI *self = (GermesUI *)lv_event_get_user_data(e);
    if (!self || self->current == Screen::LOCK)
        return;
    if (self->toastHasTarget) {
        bool isCh = self->toastIsChannel;
        uint8_t ch = self->toastCh;
        uint32_t peer = self->toastPeer;
        char mapId[28];
        memcpy(mapId, self->toastMapId, sizeof(mapId));
        bool mapDirect = self->toastMapDirect;
        self->toastHasTarget = false;
        self->toastMapId[0] = '\0';
        self->toastMapDirect = false;
        if (self->toastBtn)
            lv_obj_add_flag(self->toastBtn, LV_OBJ_FLAG_HIDDEN);
        if (mapId[0])
            self->mapOpenPoint(mapId, mapDirect);
        else if (isCh)
            self->showChatChannel(ch);
        else
            self->showChatDm(peer);
    } else if (self->toastBtn) {
        lv_obj_add_flag(self->toastBtn, LV_OBJ_FLAG_HIDDEN);
    }
}



// ---------------- модальные окна ----------------

void GermesUI::closeModal(void)
{
    if (modal) {
        if (lv_obj_is_valid(modal))
            lv_obj_delete(modal);
        modal = nullptr;
    }
    pinDots = nullptr;
    pinOk = nullptr;
    confirmOk = nullptr;
}

void GermesUI::askPin(const char *prompt, std::function<void(void)> onOk, bool allowUser)
{
    closeModal();
    pinEntry.clear();
    pinOk = onOk;
    pinAllowUser = allowUser;
    pinSubmitMode = false;
    pinSubmit = nullptr;
    // Сохранённый ранее мастер-PIN длиннее 4 цифр: даём ввести его целиком,
    // иначе после обновления владелец не войдёт в Мастер до смены PIN.
    size_t legacy = strlen(GermesConfig::instance().masterPin);
    pinMaxLength = (uint8_t)((legacy > 4 && legacy <= 8) ? legacy : 4);
    const GermesPalette &p = GermesTheme::current();

    modal = lv_obj_create(lv_layer_top());
    lv_obj_set_size(modal, lv_pct(100), lv_pct(100));
    // На экране запора под ним нет ничего, что стоило бы показывать: фон
    // закрываем полностью, чтобы за спиной не читались чаты и карта.
    const bool onLock = (current == Screen::LOCK);
    lv_obj_set_style_bg_color(modal, onLock ? gmColor(p.bg) : lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(modal, onLock ? LV_OPA_COVER : LV_OPA_70, LV_PART_MAIN);
    lv_obj_set_style_border_width(modal, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(modal, 0, LV_PART_MAIN);

    int32_t pw = isPortrait() ? lv_pct(86) : 300;
    lv_obj_t *panel = lv_obj_create(modal);
    GermesTheme::stylePanel(panel);
    lv_obj_set_size(panel, pw, LV_SIZE_CONTENT);
    lv_obj_center(panel);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(panel, 10, LV_PART_MAIN);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(panel);
    lv_label_set_text(t, prompt);
    lv_obj_set_style_text_font(t, GermesTheme::fontMedium(), LV_PART_MAIN);

    pinDots = lv_label_create(panel);
    lv_label_set_text(pinDots, "----");
    lv_obj_set_style_text_font(pinDots, GermesTheme::fontBig(), LV_PART_MAIN);
    lv_obj_set_style_text_color(pinDots, gmColor(p.accent), LV_PART_MAIN);

    static const char *keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "C", "0", "<"};
    lv_obj_t *grid = lv_obj_create(panel);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(grid, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(grid, 0, LV_PART_MAIN);
    static lv_coord_t col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static lv_coord_t row_dsc[] = {44, 44, 44, 44, LV_GRID_TEMPLATE_LAST};
    lv_obj_set_layout(grid, LV_LAYOUT_GRID);
    lv_obj_set_style_grid_column_dsc_array(grid, col_dsc, LV_PART_MAIN);
    lv_obj_set_style_grid_row_dsc_array(grid, row_dsc, LV_PART_MAIN);
    lv_obj_set_style_pad_column(grid, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_row(grid, 6, LV_PART_MAIN);
    for (int i = 0; i < 12; i++) {
        lv_obj_t *b = lv_btn_create(grid);
        GermesTheme::styleButton(b, false);
        lv_obj_set_grid_cell(b, LV_GRID_ALIGN_STRETCH, i % 3, 1, LV_GRID_ALIGN_STRETCH, i / 3, 1);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, keys[i]);
        lv_obj_set_style_text_font(l, GermesTheme::fontMedium(), LV_PART_MAIN);
        lv_obj_center(l);
        lv_obj_set_user_data(b, (void *)keys[i]);
        lv_obj_add_event_cb(b, cbPinBtn, LV_EVENT_CLICKED, this);
    }

    lv_obj_t *row = lv_obj_create(panel);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE); // кнопки всегда помещаются
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // С экрана запора «Отмены» нет: отменить запор значило бы снять защиту
    // одним нажатием. Уйти можно только верным PIN.
    if (!onLock) {
        lv_obj_t *cancel = lv_btn_create(row);
        GermesTheme::styleButton(cancel, false);
        lv_obj_set_size(cancel, 110, 40);
        lv_obj_t *cl = lv_label_create(cancel);
        lv_label_set_text(cl, "Отмена");
        lv_obj_center(cl);
        lv_obj_add_event_cb(cancel, cbConfirmCancel, LV_EVENT_CLICKED, this);
    }

    lv_obj_t *ok = lv_btn_create(row);
    GermesTheme::styleButton(ok, true);
    lv_obj_set_size(ok, 110, 40);
    lv_obj_t *ol = lv_label_create(ok);
    lv_label_set_text(ol, "OK");
    lv_obj_center(ol);
    lv_obj_set_user_data(ok, (void *)"OK");
    lv_obj_add_event_cb(ok, cbPinBtn, LV_EVENT_CLICKED, this);
}

void GermesUI::pinMaskRefresh(void)
{
    if (!pinDots || !lv_obj_is_valid(pinDots))
        return;
    char dots[12];
    size_t n = pinEntry.size();
    size_t slots = n > 4 ? n : 4;
    if (slots > pinMaxLength && pinMaxLength >= 4)
        slots = pinMaxLength;
    if (slots > 8)
        slots = 8;
    for (size_t i = 0; i < slots; i++)
        dots[i] = (i < n) ? '*' : '-';
    dots[slots] = '\0';
    lv_label_set_text(pinDots, dots);
}

void GermesUI::pinPress(const char *key)
{
    if (!key)
        return;
    if (!strcmp(key, "C")) {
        pinEntry.clear();
    } else if (!strcmp(key, "<")) {
        if (!pinEntry.empty())
            pinEntry.pop_back();
    } else if (!strcmp(key, "OK")) {
        // Ввод НОВОГО PIN: длина проверяется здесь, сверку делает вызывающий.
        if (pinSubmitMode) {
            if (!GermesSecurity::validFourDigitPin(pinEntry.c_str())) {
                toast("Нужно 4 цифры");
                return;
            }
            auto cb = pinSubmit;
            std::string value = pinEntry;
            pinEntry.clear();
            closeModal();
            if (cb)
                cb(value);
            return;
        }
        // Пауза после серии промахов: иначе четыре цифры перебираются
        // за минуту, и запор перестаёт что-либо значить.
        if (pinBlockedUntil && (int32_t)(nowMs() - pinBlockedUntil) < 0) {
            pinEntry.clear();
            pinMaskRefresh();
            if (current == Screen::LOCK && pinDots && lv_obj_is_valid(pinDots))
                lv_label_set_text(pinDots, "Подождите 30 с");
            else
                toast("Подождите 30 с");
            return;
        }
        pinBlockedUntil = 0;
        GermesConfig &cfg = GermesConfig::instance();
        bool valid = pinAllowUser ? cfg.checkUnlockPin(pinEntry.c_str()) : cfg.checkPin(pinEntry.c_str());
        if (valid) {
            pinFailures = 0;
            lastTouchMs = nowMs(); // успешный ввод PIN - это действие, а не простой
            auto cb = pinOk;
            pinEntry.clear();
            closeModal();
            if (cb)
                cb();
            return;
        }
        pinEntry.clear();
        bool cooldown = ++pinFailures >= 5;
        if (cooldown) {
            pinFailures = 0;
            pinBlockedUntil = nowMs() + 30000;
        }
        if (current == Screen::LOCK && pinDots && lv_obj_is_valid(pinDots))
            lv_label_set_text(pinDots, cooldown ? "Подождите 30 с" : "Неверный PIN");
        else
            toast(cooldown ? "Подождите 30 с" : "Неверный PIN");
        return;
    } else if (key[0] >= '0' && key[0] <= '9' && key[1] == '\0' && pinEntry.size() < pinMaxLength) {
        pinEntry += key;
    }
    pinMaskRefresh();
}

void GermesUI::askPinEntry(const char *prompt, std::function<void(std::string)> onSubmit)
{
    askPin(prompt, nullptr);
    pinSubmitMode = true;
    pinSubmit = std::move(onSubmit);
    pinMaxLength = 4; // новые PIN - всегда ровно четыре цифры
}

void GermesUI::cbPinBtn(lv_event_t *e)
{
    GermesUI *self = (GermesUI *)lv_event_get_user_data(e);
    const char *key = (const char *)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->pinPress(key);
}

void GermesUI::askConfirm(const char *text, const char *okLabel, std::function<void(void)> onOk,
                    std::function<void(void)> onCancel)
{
    closeModal();
    confirmOk = onOk;
    confirmCancel = onCancel;

    modal = lv_obj_create(lv_layer_top());
    lv_obj_set_size(modal, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(modal, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(modal, LV_OPA_70, LV_PART_MAIN);
    lv_obj_set_style_border_width(modal, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(modal, 0, LV_PART_MAIN);

    int32_t pw = isPortrait() ? lv_pct(90) : 360;
    lv_obj_t *panel = lv_obj_create(modal);
    GermesTheme::stylePanel(panel);
    lv_obj_set_size(panel, pw, LV_SIZE_CONTENT);
    lv_obj_center(panel);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(panel, 12, LV_PART_MAIN);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE); // диалог компактный - скролл не нужен

    lv_obj_t *t = lv_label_create(panel);
    lv_label_set_text(t, text);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(t, lv_pct(100));
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    lv_obj_t *row = lv_obj_create(panel);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE); // кнопки всегда помещаются
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *cancel = lv_btn_create(row);
    GermesTheme::styleButton(cancel, false);
    lv_obj_set_size(cancel, 110, 40);
    lv_obj_t *cl = lv_label_create(cancel);
    lv_label_set_text(cl, "Отмена");
    lv_obj_center(cl);
    lv_obj_add_event_cb(cancel, cbConfirmCancel, LV_EVENT_CLICKED, this);

    lv_obj_t *ok = lv_btn_create(row);
    GermesTheme::styleAttentionButton(ok);
    lv_obj_set_size(ok, 110, 40);
    lv_obj_t *ol = lv_label_create(ok);
    lv_label_set_text(ol, okLabel);
    lv_obj_center(ol);
    lv_obj_add_event_cb(ok, cbConfirmOk, LV_EVENT_CLICKED, this);
}

void GermesUI::cbConfirmOk(lv_event_t *e)
{
    GermesUI *self = (GermesUI *)lv_event_get_user_data(e);
    auto cb = self->confirmOk;
    self->closeModal();
    if (cb)
        cb();
}

void GermesUI::cbConfirmCancel(lv_event_t *e)
{
    GermesUI *self = (GermesUI *)lv_event_get_user_data(e);
    auto cb = self->confirmCancel;
    self->confirmCancel = nullptr;
    self->closeModal();
    if (cb)
        cb();
}

void GermesUI::cbModalBlock(lv_event_t *e)
{
    (void)e;
}

// ---------------- клавиатура ----------------

namespace {
// Раскладки: ровно kKbdCols*kKbdRows ключей, пустых клеток нет.
// Широкая клавиша пишется дубликатами подряд и склеивается (см. kbdSetLayout).
// Служебные клавиши - все в нижнем ряду: переключатель раскладки, "Aa",
// "123"/"АБВ", пробел, знаки. В чатах справа "<<" (отправка отдельно);
// в остальных редакторах справа OK, слева от неё "<<". "Aa" - Shift
// разового действия, двойной тап - CapsLock.
// RU - ЙЦУКЕН; "х", "ю" - в третьем ряду, десяток добирает "э";
// в обычных экранах запятая - в нижнем ряду рядом с "<<".
const char *const kKbdEn[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", //
                              "a", "s", "d", "f", "g", "h", "j", "k", "l", "m", //
                              "'", "z", "x", "c", "v", "b", "n", "-", "?", "!", //
                              "RU", "Aa", "123", " ", " ", " ", " ", ",", ".", "<<"};
const char *const kKbdEnShift[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", //
                                   "A", "S", "D", "F", "G", "H", "J", "K", "L", "M", //
                                   "'", "Z", "X", "C", "V", "B", "N", "-", "?", "!", //
                                   "RU", "Aa", "123", " ", " ", " ", " ", ",", ".", "<<"};
const char *const kKbdRu[] = {"й", "ц", "у", "к", "е", "н", "г", "ш", "щ", "з", //
                              "ф", "ы", "в", "а", "п", "р", "о", "л", "д", "ж", //
                              "я", "ч", "с", "м", "и", "т", "б", "ю", "х", "э", //
                              "EN", "Aa", "123", " ", " ", " ", " ", "ь", ",", "<<"};
const char *const kKbdRuShift[] = {"Й", "Ц", "У", "К", "Е", "Н", "Г", "Ш", "Щ", "З", //
                                   "Ф", "Ы", "В", "А", "П", "Р", "О", "Л", "Д", "Ж", //
                                   "Я", "Ч", "С", "М", "И", "Т", "Б", "Ю", "Х", "Э", //
                                   "EN", "Aa", "123", " ", " ", " ", " ", "Ь", ",", "<<"};
const char *const kKbdNum[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", //
                               "-", "/", ":", ";", "(", ")", "+", "=", "*", "_", //
                               ",", "?", "!", ".", "@", "#", "%", "'", "\"", "\\", //
                               "АБВ", "$", "&", " ", " ", " ", " ", " ", "^", "<<"};
// Карта (MAP_FORM): в русской раскладке запятой нет; OK справа.
const char *const kKbdRuMap[] = {"й", "ц", "у", "к", "е", "н", "г", "ш", "щ", "з", //
                                 "ф", "ы", "в", "а", "п", "р", "о", "л", "д", "ж", //
                                 "я", "ч", "с", "м", "и", "т", "б", "ю", "х", "э", //
                                 "EN", "Aa", "123", " ", " ", " ", " ", "ь", "OK", "<<"};
const char *const kKbdRuShiftMap[] = {"Й", "Ц", "У", "К", "Е", "Н", "Г", "Ш", "Щ", "З", //
                                      "Ф", "Ы", "В", "А", "П", "Р", "О", "Л", "Д", "Ж", //
                                      "Я", "Ч", "С", "М", "И", "Т", "Б", "Ю", "Х", "Э", //
                                      "EN", "Aa", "123", " ", " ", " ", " ", "Ь", "OK", "<<"};
constexpr int kKbdCols = 10;
constexpr int kKbdRows = 4;
static_assert(sizeof(kKbdEn) / sizeof(kKbdEn[0]) == (size_t)(kKbdCols * kKbdRows), "EN map size");
static_assert(sizeof(kKbdEnShift) / sizeof(kKbdEnShift[0]) == (size_t)(kKbdCols * kKbdRows),
              "EN-shift map size");
static_assert(sizeof(kKbdRu) / sizeof(kKbdRu[0]) == (size_t)(kKbdCols * kKbdRows), "RU map size");
static_assert(sizeof(kKbdRuShift) / sizeof(kKbdRuShift[0]) == (size_t)(kKbdCols * kKbdRows),
              "RU-shift map size");
static_assert(sizeof(kKbdNum) / sizeof(kKbdNum[0]) == (size_t)(kKbdCols * kKbdRows), "NUM map size");
static_assert(sizeof(kKbdRuMap) / sizeof(kKbdRuMap[0]) == (size_t)(kKbdCols * kKbdRows),
              "RU map size");
static_assert(sizeof(kKbdRuShiftMap) / sizeof(kKbdRuShiftMap[0]) == (size_t)(kKbdCols * kKbdRows),
              "RU shift map size");
// Долгое нажатие: альтернативная буква (ё/ъ не влезли в сетку 10x4).
const char *kbdLongAlt(const char *key)
{
    if (!strcmp(key, "е"))
        return "ё";
    if (!strcmp(key, "Е"))
        return "Ё";
    if (!strcmp(key, "ь"))
        return "ъ";
    if (!strcmp(key, "Ь"))
        return "Ъ";
    return nullptr;
}
} // namespace

void GermesUI::kbdShow(lv_obj_t *ta)
{
    kbdTarget = ta;
    if (kbd && lv_obj_is_valid(kbd)) {
        lv_obj_remove_flag(kbd, LV_OBJ_FLAG_HIDDEN);
    } else {
        kbd = lv_obj_create(scr);
        GermesTheme::styleKeyboard(kbd);
        // Тапы по клавиатуре не должны снимать фокус с поля ввода: иначе
        // DEFOCUSED закроет клавиатуру раньше, чем обработается нажатие.
        lv_obj_remove_flag(kbd, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        // Высота панели - из метрик: 200 px на планшете, 150 на 3.5".
        // В книжной ориентации 3.5" клавиатура была выше - сохраняем это.
        const GermesBoard::Metrics &km = GermesBoard::ui();
        int16_t kh = km.kbdH;
        if (km.compact && isPortrait())
            kh = 190;
        lv_obj_set_size(kbd, lv_pct(100), kh);
        // В чате - над строкой ввода, иначе - у нижнего края. В двухпанельном
        // режиме клавиатура идёт только под панелью переписки: список слева
        // остаётся виден и по нему можно переключать диалог.
        const int16_t paneX = current == Screen::CHAT ? chatPaneX() : 0;
        lv_obj_set_width(kbd, W() - paneX);
        lv_obj_align(kbd, LV_ALIGN_BOTTOM_LEFT, paneX, current == Screen::CHAT ? -gInputH() : 0);
        kbdSetLayout(kbdLayout);
    }
    // В чате сжать список сообщений
    if (current == Screen::CHAT && chatList && lv_obj_is_valid(chatList)) {
        int16_t kh = (int16_t)lv_obj_get_height(kbd);
        int16_t top = gStatusH() + gHeaderH() + 2;
        lv_obj_set_pos(chatList, chatPaneX(), top);
        lv_obj_set_size(chatList, W() - chatPaneX(), H() - top - gInputH() - kh - 4);
    }
}

void GermesUI::kbdHide(void)
{
    if (kbd && lv_obj_is_valid(kbd))
        lv_obj_add_flag(kbd, LV_OBJ_FLAG_HIDDEN);
    kbdTarget = nullptr;
    kbdCaps = false; // скрыли - CapsLock забыт
    if (current == Screen::CHAT && chatList && lv_obj_is_valid(chatList)) {
        int16_t top = gStatusH() + gHeaderH() + 2;
        lv_obj_set_pos(chatList, chatPaneX(), top);
        lv_obj_set_size(chatList, W() - chatPaneX(), H() - top - gInputH() - 4);
    }
}

bool GermesUI::kbdVisible(void) const
{
    return kbd && lv_obj_is_valid(kbd) && !lv_obj_has_flag(kbd, LV_OBJ_FLAG_HIDDEN);
}

void GermesUI::kbdSetLayout(uint8_t layout)
{
    kbdLayout = layout % 3;
    if (!kbd || !lv_obj_is_valid(kbd))
        return;
    lv_obj_clean(kbd);
    // В форме точки - своя кириллица без запятой. Чат сохраняет кнопку
    // отправки и прежнюю клавиатуру без OK.
    bool mapMode = (current == Screen::MAP_FORM);
    bool hasOk = (current != Screen::CHAT);
    const char *const *map = kKbdEn;
    if (kbdLayout == 1)
        map = mapMode ? (kbdShift ? kKbdRuShiftMap : kKbdRuMap) : (kbdShift ? kKbdRuShift : kKbdRu);
    else if (kbdLayout == 2)
        map = kKbdNum; // у цифр Shift нет
    else if (kbdShift)
        map = kKbdEnShift;

    static lv_coord_t col_dsc[kKbdCols + 1];
    static lv_coord_t row_dsc[kKbdRows + 1];
    for (int i = 0; i < kKbdCols; i++)
        col_dsc[i] = LV_GRID_FR(1);
    col_dsc[kKbdCols] = LV_GRID_TEMPLATE_LAST;
    for (int i = 0; i < kKbdRows; i++)
        row_dsc[i] = LV_GRID_FR(1);
    row_dsc[kKbdRows] = LV_GRID_TEMPLATE_LAST;

    lv_obj_set_layout(kbd, LV_LAYOUT_GRID);
    lv_obj_set_style_grid_column_dsc_array(kbd, col_dsc, LV_PART_MAIN);
    lv_obj_set_style_grid_row_dsc_array(kbd, row_dsc, LV_PART_MAIN);

    // Эффективная раскладка: сокращаем пробел на одну ячейку, но сохраняем
    // знаки препинания; при склейке пробела сравнивать именно итоговые клавиши.
    const char *keys[kKbdCols * kKbdRows];
    for (int i = 0; i < kKbdCols * kKbdRows; i++) {
        keys[i] = map[i];
        if (!hasOk)
            continue;
        if (i == 39)
            keys[i] = "OK";
        else if (i == 38)
            keys[i] = "<<";
        else if (kbdLayout == 0 && i == 36)
            keys[i] = ".";
        else if (kbdLayout == 1 && !mapMode && i == 36)
            keys[i] = ",";
        else if (kbdLayout == 2 && i == 37)
            keys[i] = "^";
    }
    int cells = kKbdCols * kKbdRows;
    for (int i = 0; i < cells; i++) {
        const char *key = keys[i];
        if (!key || !*key)
            continue;
        bool wide = !strcmp(key, " ");
        int col = i % kKbdCols;
        int row = i / kKbdCols;
        if (col > 0 && keys[i - 1] && !strcmp(keys[i - 1], key))
            continue; // хвост широкой кнопки
        int span = 1;
        for (int j = i + 1; j < (row + 1) * kKbdCols && keys[j] && !strcmp(keys[j], key); j++)
            span++;
        lv_obj_t *b = lv_btn_create(kbd);
        // Служебные клавиши - акцентным цветом, как раньше OK. Взведённый
        // Shift виден сам по себе: вся сетка показывает заглавные.
        bool service = wide || !strcmp(key, "123") || !strcmp(key, "АБВ") || !strcmp(key, "EN") ||
                       !strcmp(key, "RU") || !strcmp(key, "Aa") || !strcmp(key, "<<") ||
                       !strcmp(key, "OK");
        GermesTheme::styleButton(b, service);
        // Клавиши не отбирают фокус у поля ввода (см. kbdShow).
        lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_grid_cell(b, LV_GRID_ALIGN_STRETCH, col, span, LV_GRID_ALIGN_STRETCH, row, 1);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, !strcmp(key, " ") ? "ПРОБЕЛ" : key);
        // Служебные клавиши - мелким шрифтом (длинные подписи), буквы - основным.
        // На планшете буква должна быть крупной: по ней палец и попадает.
        if (service)
            lv_obj_set_style_text_font(l, GermesTheme::fontSmall(), LV_PART_MAIN);
        else if (!GermesBoard::ui().compact)
            lv_obj_set_style_text_font(l, GermesTheme::fontNormal(), LV_PART_MAIN);
        lv_obj_center(l);
        lv_obj_set_user_data(b, (void *)key);
        lv_obj_add_event_cb(b, cbKbd, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(b, cbKbdLong, LV_EVENT_LONG_PRESSED, this);
    }
}

void GermesUI::kbdPress(const char *txt)
{
    if (!txt)
        return;
    if (!strcmp(txt, "RU")) {
        kbdShift = false;
        kbdCaps = false;
        kbdSetLayout(1);
        return;
    }
    if (!strcmp(txt, "EN")) {
        kbdShift = false;
        kbdCaps = false;
        kbdSetLayout(0);
        return;
    }
    if (!strcmp(txt, "АБВ")) {
        kbdShift = false;
        kbdCaps = false;
        kbdSetLayout(kbdPrevAlpha); // назад к буквам, где были
        return;
    }
    if (!strcmp(txt, "123")) {
        kbdShift = false;
        kbdCaps = false;
        if (kbdLayout != 2)
            kbdPrevAlpha = kbdLayout; // запомнить, куда возвращаться
        kbdSetLayout(2);
        return;
    }
    if (!strcmp(txt, "Aa")) {
        // Одиночный тап - Shift разового действия (в 123 не работает -
        // там его нет); двойной тап - CapsLock до следующего тапа.
        if (kbdLayout != 2) {
            uint32_t now = nowMs();
            if (kbdCaps) {
                kbdCaps = false;
                kbdShift = false;
            } else if (kbdShift && (now - kbdAaLastMs) < kKbdDoubleTapMs) {
                kbdCaps = true;
            } else {
                kbdShift = !kbdShift;
            }
            kbdAaLastMs = now;
            kbdSetLayout(kbdLayout);
        }
        return;
    }
    if (!strcmp(txt, "OK")) {
        kbdHide(); // все редакторы, кроме чатов с кнопкой отправки
        return;
    }
    if (!kbdTarget || !lv_obj_is_valid(kbdTarget))
        return;
    if (!strcmp(txt, "<<")) {
        lv_textarea_delete_char(kbdTarget);
        return;
    }
    lv_textarea_add_text(kbdTarget, txt);
    if (kbdShift && !kbdCaps) {
        // Shift разовый: после вставленного символа - назад к строчным.
        // CapsLock (двойной тап по Аа) держится до тапа по Аа.
        kbdShift = false;
        kbdSetLayout(kbdLayout);
    }
}

void GermesUI::cbKbd(lv_event_t *e)
{
    GermesUI *self = (GermesUI *)lv_event_get_user_data(e);
    if (self->kbdSuppressClick) {
        // Долгое нажатие уже вставило альтернативный символ.
        self->kbdSuppressClick = false;
        return;
    }
    const char *key = (const char *)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->kbdPress(key);
}

void GermesUI::cbKbdLong(lv_event_t *e)
{
    GermesUI *self = (GermesUI *)lv_event_get_user_data(e);
    const char *key = (const char *)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    const char *alt = key ? kbdLongAlt(key) : nullptr;
    if (alt && self->kbdTarget && lv_obj_is_valid(self->kbdTarget)) {
        lv_textarea_add_text(self->kbdTarget, alt);
        self->kbdSuppressClick = true; // грядущий CLICKED пропустить
    }
}

// ---------------- охранник сна ----------------
//
// Гасим только подсветку: LVGL продолжает считать себя бодрым, а выдачу тача
// во сне перекрывает драйвер панели (GermesWakeGate в GermesDisplay.cpp).
// Так первое касание не нажимает кнопку под погашенным экраном - его просто
// не видит ни один виджет. Пробуждение - одиночный короткий тап.

void GermesUI::showSleepGuard(void)
{
    if (germesPanelAsleep())
        return;
    // Экран гасим физически (подсветка через STC на 5"/7", Light_PWM на 3.5"),
    // а не только перехватываем нажатие: в поле важно не жечь батарею и не
    // светить позицию.
    GermesPanelCtrl::backlight(false);
}

void GermesUI::hideSleepGuard(void)
{
    if (germesPanelAsleep())
        GermesPanelCtrl::backlight(true);
}

// ---------------- заставка ----------------

void GermesUI::showBoot(void)
{
    clearScreen(Screen::BOOT);
    bootMs = nowMs();
    const GermesPalette &p = GermesTheme::current();

    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_set_size(box, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(box, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(box, 6, LV_PART_MAIN);

    // Логотипа нет намеренно: титульный экран - только название бренда
    // крупным жирным шрифтом. Эмблема на 132 px всё равно читалась хуже
    // подписи, а A8-маска тянула за собой генератор и 15 КБ в прошивке.

    // Название - от выбранного бренда (пункт «Лого»): у тёмной стороны
    // CFT "Hermes", у светлой - ПТК «Гермес». Титульный экран - одно из
    // трёх мест, где бренд вообще виден (ещё подпись в меню и «О приборе»).
    const GermesBrand::Id brand = (GermesBrand::Id)GermesConfig::instance().brand;
    // Титул: «ПТК «Гермес»» / «CFT "Hermes"» - самым крупным шрифтом темы
    // (40 px на планшете, 20 px на 3.5") в акценте, с разрядкой. Всё
    // остальное на заставке мельче и вторично: расшифровка, полоса,
    // статус, версия. Шрифты обоих брендов - латиница + кириллица, поэтому
    // «Hermes» и «Гермес» набираются одним и тем же начертанием.
    lv_obj_t *name = lv_label_create(box);
    lv_label_set_text(name, GermesBrand::title(brand));
    lv_obj_set_style_text_font(name, GermesTheme::fontHuge(), LV_PART_MAIN);
    lv_obj_set_style_text_color(name, gmColor(p.accent), LV_PART_MAIN);
    lv_obj_set_style_text_letter_space(name, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(name, 4, LV_PART_MAIN);

    // Расшифровка аббревиатуры вместо общего слогана: у каждой стороны она
    // своя, и это ровно та строка, по которой на игре видно, чей планшет.
    lv_obj_t *sub = lv_label_create(box);
    lv_label_set_text(sub, GermesBrand::meaning(brand));
    lv_obj_set_style_text_font(sub, GermesTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(sub, gmColor(p.textDim), LV_PART_MAIN);

    bootBar = lv_bar_create(box);
    lv_obj_set_size(bootBar, isPortrait() ? 220 : 300, 10);
    lv_bar_set_range(bootBar, 0, 100);
    lv_bar_set_value(bootBar, 5, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bootBar, gmColor(p.panel), LV_PART_MAIN);
    lv_obj_set_style_bg_color(bootBar, gmColor(p.accent), LV_PART_INDICATOR);

    bootStatus = lv_label_create(box);
#ifdef GERMES_PACKET_LINK
    lv_label_set_text(bootStatus, "Запуск...");
#else
    lv_label_set_text(bootStatus, "Подключение к радиомодулю...");
#endif
    lv_obj_set_style_text_font(bootStatus, GermesTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(bootStatus, gmColor(p.textDim), LV_PART_MAIN);

    lv_obj_t *ver = lv_label_create(box);
    lv_label_set_text_fmt(ver, "прошивка %s", kFirmwareVersion);
    lv_obj_set_style_text_font(ver, GermesTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(ver, gmColor(p.textDim), LV_PART_MAIN);
}

// ---------------- меню ----------------

// ---------------- запор экрана ----------------

// Запереть прибор. Вызывается из tick() по простою и сразу после заставки,
// если владелец включил запор. LVGL-дерево пересобирается целиком: под
// экраном запора не должно остаться ни чата, ни карты - их видно на просвет
// при неполном перекрытии и они «утекают» через скриншот.
void GermesUI::showLock(void)
{
    if (current == Screen::LOCK)
        return;
    buildLock();
}

void GermesUI::buildLock(void)
{
    clearScreen(Screen::LOCK);
    const GermesPalette &p = GermesTheme::current();
    GermesConfig &cfg = GermesConfig::instance();
    // Статусбара нет намеренно: заряд, сеть и непрочитанные - это тоже
    // сведения, которые чужому глазу видеть не нужно.
    lv_obj_set_style_bg_color(scr, gmColor(p.bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);

    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_set_size(box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(box, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(box, 0, LV_PART_MAIN);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *brand = lv_label_create(box);
    lv_label_set_text(brand, GermesBrand::title((GermesBrand::Id)cfg.brand));
    lv_obj_set_style_text_font(brand, GermesTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_style_text_color(brand, gmColor(p.accent), LV_PART_MAIN);

    lv_obj_t *who = lv_label_create(box);
    lv_label_set_text_fmt(who, "\"%s\"", cfg.callsign);
    lv_obj_set_style_text_font(who, GermesTheme::fontBig(), LV_PART_MAIN);
    lv_obj_set_style_text_color(who, gmColor(p.text), LV_PART_MAIN);

    lv_obj_t *hint = lv_label_create(box);
    lv_label_set_text(hint, "Прибор заперт. Введите PIN.");
    lv_obj_set_style_text_font(hint, GermesTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(p.textDim), LV_PART_MAIN);

    // Ввод PIN показываем сразу, без отдельного нажатия «разблокировать»:
    // лишний шаг на морозе и в перчатках - лишняя ошибка.
    askPin("PIN:", [this]() { showMenu(); }, true);
    lastTouchMs = nowMs();
}

void GermesUI::showMenu(void)
{
    buildMenu();
}

namespace {
struct HomeTile {
    const char *id;
    const char *label;
    const char *icon;
    uint8_t position;
};
uint8_t homeAction(const char *id)
{
    if (!strcmp(id, "chat.general")) return 0;
    if (!strcmp(id, "chat.group")) return 1;
    if (!strcmp(id, "chat.announcements")) return 2;
    if (!strcmp(id, "contacts")) return 3;
    if (!strcmp(id, "chats.open")) return 4;
    if (!strcmp(id, "dossier")) return 5;
    if (!strcmp(id, "os.settings")) return 6;
    if (!strcmp(id, "maps")) return 7;
    return 0xFF;
}
uint8_t homeIcon(const char *icon)
{
    if (!strcmp(icon, "chat")) return 0;
    if (!strcmp(icon, "users")) return 1;
    if (!strcmp(icon, "megaphone")) return 2;
    if (!strcmp(icon, "contacts")) return 3;
    if (!strcmp(icon, "messages")) return 4;
    if (!strcmp(icon, "dossier")) return 5;
    if (!strcmp(icon, "settings")) return 6;
    if (!strcmp(icon, "map")) return 7;
    return 0xFF;
}
} // namespace

void GermesUI::buildMenu(void)
{
    clearScreen(Screen::MENU);
    const GermesPalette &p = GermesTheme::current();
    GermesConfig &cfg = GermesConfig::instance();
    addStatusBar(scr);

    const GermesBoard::Metrics &m = GermesBoard::ui();
    const int16_t titleH = m.compact ? 30 : 44;
    lv_obj_t *title = lv_obj_create(scr);
    GermesTheme::styleHeader(title);
    lv_obj_set_size(title, lv_pct(100), titleH);
    lv_obj_set_pos(title, 0, gStatusH());
    lv_obj_remove_flag(title, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *tl = lv_label_create(title);
    const char *profileGroup = HzDossierProfileRuntime::groupLabel(cfg.group);
    const char *profileRank = HzDossierProfileRuntime::rankLabel(cfg.rank);
    lv_label_set_text_fmt(tl, "\"%s\" // %s // %s", cfg.callsign,
                          profileGroup ? profileGroup : kGroups[cfg.group < kGroupCount ? cfg.group : 0],
                          profileRank ? profileRank : kRanks[cfg.rank < kRankCount ? cfg.rank : 0]);
    lv_obj_set_width(tl, W() - 2 * m.pad);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(tl, m.compact ? GermesTheme::fontNormal() : GermesTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_style_text_color(tl, gmColor(p.accent), LV_PART_MAIN);
    lv_obj_align(tl, LV_ALIGN_LEFT_MID, m.pad, 0);

    static const HomeTile defaults[] = {
        {"chat.general", "Общий чат", "chat", 0},
        {"chat.group", "Подразделение", "users", 1},
        {"chat.announcements", "Объявления", "megaphone", 2},
        {"contacts", "Контакты", "contacts", 3},
        {"chats.open", "Открытые чаты", "messages", 4},
        {"dossier", "Досье", "dossier", 5},
        {"os.settings", "Настройки", "settings", 6},
        {"maps", "Карта", "map", 7},
    };

    const int cols = m.menuCols;
    const int16_t top = gStatusH() + titleH + m.gap;
    const int16_t bottom = m.footerH + m.gap;
    lv_obj_t *grid = lv_obj_create(scr);
    lv_obj_set_pos(grid, 0, top);
    lv_obj_set_size(grid, lv_pct(100), H() - top - bottom);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(grid, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(grid, m.pad, LV_PART_MAIN);
    lv_obj_set_style_pad_column(grid, m.gap, LV_PART_MAIN);
    lv_obj_set_style_pad_row(grid, m.gap, LV_PART_MAIN);
    lv_obj_add_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

    static lv_coord_t col4[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static lv_coord_t col2[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static lv_coord_t row2[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static lv_coord_t row4[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    lv_obj_set_layout(grid, LV_LAYOUT_GRID);
    if (cols == 2) {
        lv_obj_set_style_grid_column_dsc_array(grid, col2, LV_PART_MAIN);
        lv_obj_set_style_grid_row_dsc_array(grid, row4, LV_PART_MAIN);
    } else {
        lv_obj_set_style_grid_column_dsc_array(grid, col4, LV_PART_MAIN);
        lv_obj_set_style_grid_row_dsc_array(grid, row2, LV_PART_MAIN);
    }

    for (uint8_t position = 0; position < 32; ++position) {
        HomeTile tile{};
        const auto *profileTile = HzDossierProfileRuntime::menuAt(position);
        if (profileTile) {
            tile = {profileTile->id, profileTile->label, profileTile->icon, profileTile->position};
        } else if (position == 6) {
            tile = defaults[6];
        } else if (!HzDossierProfileRuntime::loaded() && position < 8) {
            tile = defaults[position];
        } else {
            continue;
        }
        const uint8_t action = homeAction(tile.id);
        const uint8_t iconIndex = homeIcon(tile.icon);
        if (action == 0xFF || iconIndex == 0xFF) continue;
        lv_obj_t *t = lv_btn_create(grid);
        GermesTheme::styleTile(t);
        lv_obj_set_grid_cell(t, LV_GRID_ALIGN_STRETCH, position % cols, 1,
                             LV_GRID_ALIGN_STRETCH, position / cols, 1);
        lv_obj_set_style_border_color(t, gmColor(p.accent), LV_PART_MAIN);
        lv_obj_set_style_border_width(t, 1, LV_PART_MAIN);
        lv_obj_set_style_border_side(t, LV_BORDER_SIDE_TOP, LV_PART_MAIN);
        const int16_t glyphDy = m.compact ? (isPortrait() ? -16 : -12) : -26;
        lv_obj_t *g = GermesTheme::icon(t, (GermesIcon::Id)(GermesIcon::GeneralChat + iconIndex),
                                      m.compact ? 22 : 34, p.accent);
        lv_obj_align(g, LV_ALIGN_CENTER, 0, glyphDy);
        lv_obj_t *l = lv_label_create(t);
        lv_label_set_text(l, tile.label);
        lv_obj_set_style_text_font(l, m.compact ? GermesTheme::fontSmall() : GermesTheme::fontNormal(), LV_PART_MAIN);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_style_pad_hor(t, 4, LV_PART_MAIN);
        lv_obj_set_width(l, lv_pct(100));
        const lv_font_t *tileFont = m.compact ? GermesTheme::fontSmall() : GermesTheme::fontNormal();
        lv_obj_set_style_text_font(l, tileFont, LV_PART_MAIN);
        lv_obj_set_height(l, lv_font_get_line_height(tileFont));
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, m.compact ? (isPortrait() ? 18 : 14) : 26);

        if (action <= 4 && action != 3) {
            lv_obj_t *b = lv_label_create(t);
            lv_obj_set_style_bg_color(b, gmColor(p.accent), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_text_color(b, gmColor(p.accentText), LV_PART_MAIN);
            lv_obj_set_style_text_font(b, GermesTheme::fontSmall(), LV_PART_MAIN);
            lv_obj_set_style_radius(b, 9, LV_PART_MAIN);
            lv_obj_set_style_pad_hor(b, 6, LV_PART_MAIN);
            lv_obj_align(b, LV_ALIGN_TOP_RIGHT, -4, 4);
            lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
            menuBadges[position] = b;
        }
        lv_obj_set_user_data(t, (void *)(intptr_t)action);
        lv_obj_add_event_cb(t, cbTile, LV_EVENT_CLICKED, this);
    }

    char footer[80];
    GermesBrand::footer((GermesBrand::Id)cfg.brand, kFirmwareVersion, footer, sizeof(footer));
    addFooterHint(scr, footer);
    refreshMenuBadges();
    refreshStatus();
}

void GermesUI::refreshMenuBadges(void)
{
    if (current != Screen::MENU) return;
    GermesConfig &cfg = GermesConfig::instance();
    GermesStore &st = view->getStore();
    const uint32_t general = st.findChannelConvo(cfg.generalCh) ? st.findChannelConvo(cfg.generalCh)->unread : 0;
    const uint32_t group = (cfg.groupCh != cfg.generalCh && st.findChannelConvo(cfg.groupCh)) ? st.findChannelConvo(cfg.groupCh)->unread : 0;
    const uint32_t announcements = (cfg.announceCh != cfg.generalCh && cfg.announceCh != cfg.groupCh && st.findChannelConvo(cfg.announceCh)) ? st.findChannelConvo(cfg.announceCh)->unread : 0;
    const uint32_t dm = st.unreadDms();
    for (uint8_t position = 0; position < 32; ++position) {
        lv_obj_t *badge = menuBadges[position];
        if (!badge || !lv_obj_is_valid(badge)) continue;
        const auto *section = HzDossierProfileRuntime::menuAt(position);
        static const char *defaultIds[8] = {"chat.general", "chat.group", "chat.announcements",
                                            "contacts", "chats.open", "dossier", "os.settings", "maps"};
        const char *id = section ? section->id :
                         (!HzDossierProfileRuntime::loaded() && position < 8 ? defaultIds[position] : nullptr);
        uint32_t count = 0;
        if (id && !strcmp(id, "chat.general")) count = general;
        else if (id && !strcmp(id, "chat.group")) count = group;
        else if (id && !strcmp(id, "chat.announcements")) count = announcements;
        else if (id && !strcmp(id, "chats.open")) count = dm;
        if (count) {
            char text[16];
            gsnprintf(text, sizeof(text), "%u", (unsigned)(count > 99 ? 99 : count));
            lv_label_set_text(badge, text);
            lv_obj_remove_flag(badge, LV_OBJ_FLAG_HIDDEN);
        } else lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN);
    }
}

void GermesUI::cbTile(lv_event_t *e)
{
    GermesUI *self = (GermesUI *)lv_event_get_user_data(e);
    const int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    GermesConfig &cfg = GermesConfig::instance();
    switch (id) {
    case 0: self->showChatChannel(cfg.generalCh); break;
    case 1: self->showChatChannel(cfg.groupCh); break;
    case 2: self->showChatChannel(cfg.announceCh); break;
    case 3: self->showContacts(); break;
    case 4: self->showOpenChats(); break;
    case 5: self->showDossier(); break;
    case 6: self->showSettings(); break;
    case 7: self->showMap(); break;
    default: break;
    }
}

void GermesUI::cbBack(lv_event_t *e)
{
    GermesUI *self = (GermesUI *)lv_event_get_user_data(e);
    // Сначала сохранить живую яркость — в том числе перед ранним выходом
    // из двухпанельных настроек. При ошибке не скрывать несохранённый экран.
    if (self->displayDirty) {
        if (!GermesConfig::instance().save()) {
            self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
            return;
        }
        self->displayDirty = false;
    }
    if (self->current == Screen::SETTINGS && self->setTwoPane()) {
        self->setNavPrev();
        return;
    }
    // В двухпанельных инструментах «Назад» всегда выходит к Мастеру,
    // без промежуточного пустого экрана инструментов.
    if (self->setTwoPane() && self->toolNav && self->toolPane) {
        self->view->stopScan();
        self->view->stopTrace();
        self->showMaster();
        return;
    }
    switch (self->current) {
    case Screen::SET_CHANNEL_DETAIL:
        self->buildSetChannels();
        break;
    case Screen::CONTACT_CARD:
        self->buildContacts();
        break;
    case Screen::CONTACTS:
        if (self->mapPickMode) {
            self->mapPickMode = false; // выбор отменён - назад в форму
            self->buildMapForm();
        } else {
            self->showMenu();
        }
        break;
    case Screen::SET_CHANNELS:
        // Выход из «Каналы чатов»: перезагрузку спрашивать только если были
        // реальные изменения имени/ключа на радио. Один раз - дальше молча.
        if (self->channelsDirty) {
            self->channelsDirty = false;
#ifdef GERMES_PACKET_LINK
            self->askConfirm(
                "Перезагрузить прибор, чтобы ключи вступили в силу?", "Да",
                [self]() {
                    self->view->rebootNode();
                    self->toast("Прибор перезагружается...");
                },
                [self]() { self->showMaster(); });
#else
            self->askConfirm(
                "Перезагрузить радиомодуль, чтобы ключи вступили в силу?", "Да",
                [self]() {
                    self->view->rebootNode();
                    self->toast("Узел перезагружается...");
                },
                [self]() { self->showMaster(); });
#endif
            break;
        }
        self->showMaster();
        break;
    case Screen::SET_DEVICE:
    case Screen::SET_PIN:
    case Screen::SET_RESET:
    case Screen::SET_TOOLS:
        self->showMaster();
        break;
    case Screen::SET_BATTERY:
        self->showMaster();
        break;
    case Screen::SET_MASTER:
    case Screen::SET_DISPLAY:
    case Screen::SET_LANGUAGE:
    case Screen::SET_ABOUT:
    case Screen::SET_TIME:
    case Screen::SET_SOUND:
        self->showSettings();
        break;
    case Screen::TOOL_SCAN:
        self->view->stopScan();
        self->buildToolPick();
        break;
    case Screen::TOOL_ROUTE:
        self->view->stopTrace();
        self->buildToolPick();
        break;
    case Screen::TOOL_DETECTOR:
    case Screen::TOOL_PICK:
    case Screen::TOOL_STATS:
    case Screen::TOOL_LOG:
        self->buildSetTools();
        break;
    case Screen::DOSSIER_EDIT:
        self->showDossier();
        break;
    case Screen::MAP_FORM:
        self->showMap();
        break;
    default:
        self->showMenu();
        break;
    }
}

// ---------------- входящие сообщения ----------------

uint32_t GermesUI::visibleUnread(void)
{
    GermesConfig &cfg = GermesConfig::instance();
    GermesStore &st = view->getStore();
    uint32_t u = st.unreadDms();
    const GermesConvo *c0 = st.findChannelConvo(cfg.generalCh);
    const GermesConvo *c1 = st.findChannelConvo(cfg.groupCh);
    const GermesConvo *c2 = st.findChannelConvo(cfg.announceCh);
    if (c0)
        u += c0->unread;
    if (c1 && cfg.groupCh != cfg.generalCh)
        u += c1->unread;
    if (c2 && cfg.announceCh != cfg.generalCh && cfg.announceCh != cfg.groupCh)
        u += c2->unread;
    return u;
}

static bool isMappedChannel(uint8_t ch)
{
    GermesConfig &cfg = GermesConfig::instance();
    return ch == cfg.generalCh || ch == cfg.groupCh || ch == cfg.announceCh;
}

void GermesUI::onMessage(uint32_t from, uint32_t to, uint8_t ch, const char *text, uint32_t msgtime)
{
    if (current == Screen::LOCK)
        return; // сообщение сохранено, содержимое и переходы за PIN не выводим
    bool isBroadcast = (to == 0xFFFFFFFFu);
    // Шум с непривязанных каналов - тихо в хранилище, без тостов
    if (isBroadcast && !isMappedChannel(ch))
        return;
    bool isOpen = false;
    if (current == Screen::CHAT) {
        if (chatIsChannel && isBroadcast && ch == chatCh)
            isOpen = true;
        else if (!chatIsChannel && !isBroadcast && (from == chatPeer || to == chatPeer))
            isOpen = true;
    }
    if (isOpen) {
        appendChatBubble(from, text, msgtime, from == view->getMyNodeNum());
        GermesStore &st = view->getStore();
        if (chatIsChannel)
            st.markRead(st.channelConvo(chatCh));
        else
            st.markRead(st.dmConvo(chatPeer));
        refreshStatus();
        return;
    }
    // Ссылка в личке: отдельный тост ведёт на точку, не показывает сырой
    // протокол. Входящее сообщение ждёт личную копию, даже если рядом уже
    // есть публичная точка с тем же исходным ID.
    char linkId[28];
    if (!isBroadcast && gmPoiLinkId(text, linkId)) {
        onMapPoint(linkId, strchr(text, '|') + 1, from != view->getMyNodeNum());
        refreshStatus();
        refreshMenuBadges();
        return;
    }
    // Тост с переходом
    char preview[72];
    copyUtf8(preview, sizeof(preview), text ? text : ""); // не рвать UTF-8 на границе
    // убрать переносы строк
    for (char *p = preview; *p; p++) {
        if (*p == '\n' || *p == '\r')
            *p = ' ';
    }
    const char *who = view->displayName(from);
    if (isBroadcast)
        toast("%s %s [%s]: %s", ">", who, view->channelLabel(ch), preview);
    else
        toast("%s %s (лично): %s", ">", who, preview);
    toastHasTarget = true;
    if (toastBtn && lv_obj_is_valid(toastBtn))
        lv_obj_add_flag(toastBtn, LV_OBJ_FLAG_CLICKABLE); // тост-навигация: ловить tap
    toastIsChannel = isBroadcast;
    toastCh = ch;
    toastPeer = (from == view->getMyNodeNum()) ? to : from;
    refreshStatus();
    refreshMenuBadges();
}

// ---------------- tick ----------------

void GermesUI::tick(void)
{
    uint32_t now = nowMs();
    if (now - lastTickMs < 200)
        return;
    lastTickMs = now;

    // скрыть тост
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN)) {
        if ((int32_t)(now - toastUntil) >= 0)
            lv_obj_add_flag(toastBtn, LV_OBJ_FLAG_HIDDEN);
    }

    // Форма точки: строки назначения/контакта следуют за списками (без событий LVGL).
    if (current == Screen::MAP_FORM)
        mapSyncFormRows();
    if (current == Screen::MAP)
        mapPulseTick(now);

    if (current == Screen::BOOT) {
        if (bootBar && lv_obj_is_valid(bootBar)) {
            int v = (int)((now - bootMs) / 40) % 100;
            lv_bar_set_value(bootBar, v, LV_ANIM_OFF);
        }
        if (bootStatus && lv_obj_is_valid(bootStatus)) {
            if (view->radioConnected())
                lv_label_set_text(bootStatus, "Загрузка данных...");
            else if (now - bootMs > 6000)
#ifdef GERMES_PACKET_LINK
                lv_label_set_text(bootStatus, "Ожидание mesh...");
#else
                lv_label_set_text(bootStatus, "Ожидание радиомодуля...");
#endif
        }
        if (now - bootMs > 1500 && view->bootReady()) {
            // Владелец включил запор - после заставки сразу PIN, без меню.
            if (GermesConfig::instance().lockEnabled)
                showLock();
            else
                showMenu();
        }
        return;
    }

    // Запор по простою. Считаем не «время с открытия экрана», а реальную
    // неактивность ввода, и не запираем, пока палец на стекле: иначе запор
    // срабатывает ровно в момент отпускания и съедает нажатие.
    {
        bool pressed = fingerDown();
        if (pressed)
            lastTouchMs = now;
        uint32_t displayInact = lv_display_get_inactive_time(lv_display_get_default());
        uint32_t inact = displayInact;
        uint32_t sinceHeld = now - lastTouchMs;
        if (sinceHeld < inact)
            inact = sinceHeld;
        const GermesConfig &lcfg = GermesConfig::instance();
        if (current != Screen::LOCK && GermesSecurity::shouldLock(lcfg.lockEnabled, lcfg.lockTimeoutSec, inact, pressed)) {
            showLock();
            return;
        }
    }

    // Охранник сна: гасим подсветку по простою. Касания во сне отсекает
    // драйвер панели (до LVGL), а не прозрачный слой: слой появлялся на
    // кадр позже нажатия и пропускал его в меню.
    {
        uint16_t t = GermesConfig::instance().timeoutSec;
        if (t > 0) {
            uint32_t inact = lv_display_get_inactive_time(lv_display_get_default());
            if (inact >= (uint32_t)t * 1000)
                showSleepGuard();
            // Если панель уже погашена, случайная активность LVGL не будит
            // её: включение делает только драйвер после корректного тапа.
        } else if (germesPanelAsleep()) {
            hideSleepGuard();
        }
    }

    // Ошибка сохранения важнее заполнения экранного списка. Второй тост
    // появится после первого, а не затрёт его в том же тике.
    maybeShowConfigSaveNotice();
    maybeShowHistorySaveNotice();
    maybeShowRadioSaveNotice();
    maybeShowNodeCapacityNotice();
    maybeShowDmCacheNotice();

    // медленные обновления раз в секунду
    if (now - lastSlowMs >= 1000) {
        lastSlowMs = now;
        refreshStatus();
        refreshMenuBadges();
        if (current == Screen::SET_BATTERY)
            refreshVbatInfo(GermesConfig::instance().vbatScale);
        view->pollTools(now);
        refreshTools();
        if (now - lastTimeSaveMs >= 15000) {
            lastTimeSaveMs = now;
            view->persistTime(); // часы переживут перезагрузку (давность не хуже 15 с)
        }
        if (current == Screen::SET_TIME && timeCur && lv_obj_is_valid(timeCur)) {
            char tb[16];
            fmtTime(view->getActTime(), tb, sizeof(tb));
            lv_label_set_text_fmt(timeCur, "Сейчас: %s", tb);
        }
        if (view->takeMsgsDirty()) {
            if (current == Screen::OPENCHATS) {
                // Не пересобирать список под пальцем, иначе tap теряется
                // (та же гонка, что была в контактах).
                if (!fingerDown()) {
                    // Пересборка только при реальных изменениях личек,
                    // иначе дёргаем весь экран на каждое сообщение в канале.
                    if (view->getStore().dmRev != openRevShown)
                        buildOpenChats();
                } else
                    view->pokeMsgsDirty(); // флаг съеден выше - вернуть, попробуем позже
            } else if (current == Screen::CHAT) {
                // Пересборка только при изменениях открытого диалога: новые
                // пузыри уже добавлены инкрементально (onMessage/sendChatInput),
                // чужие диалоги и ACK по ним этот экран не трогают.
                GermesStore &st = view->getStore();
                const GermesConvo *c =
                    chatIsChannel ? st.findChannelConvo(chatCh) : st.findDmConvo(chatPeer);
                if (!c || c->rev != chatRevShown)
                    rebuildChatList();
            }
            refreshMenuBadges();
        }
        // На детекторе флаг принадлежит refreshTools: иначе отложенное
        // троттлингом обновление тут же съедалось бы общим тиком.
        const bool nodesChanged = current != Screen::TOOL_DETECTOR && view->takeNodesDirty();
        const bool channelsChanged = view->takeChannelsDirty();
        if (nodesChanged || channelsChanged) {
            if (current == Screen::CONTACTS) {
                // Если лимит перерисовки ещё не прошёл или палец на строке,
                // не теряем изменение: повторим в следующем медленном тике.
                // Иначе новый подтверждённый контакт может не появиться вовсе.
                if (now - lastContactsMs >= 3000 && !fingerDown()) {
                    lastContactsMs = now;
                    rebuildContactsList();
                } else {
                    view->pokeNodesDirty();
                }
            }
            // В личном чате постоянное предупреждение о непроверенной защите
            // не заменяется подписью контакта при обновлениях базы узлов.
        }
    }
}

// ---------------- утилиты ----------------

void GermesUI::formatSender(uint32_t node, char *out, size_t cap)
{
    const GermesDossierInfo *d = view->getStore().findDossier(node);
    if (d && d->callsign[0]) {
        uint8_t rank = 0;
        const bool knownRank = !d->hasStableKeys || HzDossierProfileMap::rankKnown(d->rankId, rank);
        const uint8_t rankIndex = d->hasStableKeys ? rank : d->rank;
        const char *profileRank = HzDossierProfileRuntime::rankLabel(rankIndex);
        const char *r = knownRank
            ? (profileRank ? profileRank : kRanks[rankIndex < kRankCount ? rankIndex : 0])
            : "Звание другого профиля";
        gsnprintf(out, cap, "%s, %s", d->callsign, r);
    } else {
        gsnprintf(out, cap, "%s", view->displayName(node));
    }
}

void GermesUI::fmtTime(uint32_t t, char *out, size_t cap)
{
    if (t < 1000000) {
        gsnprintf(out, cap, "--:--");
        return;
    }
    time_t tt = (time_t)t;
    struct tm tmv;
    gmtime_r(&tt, &tmv);
    gsnprintf(out, cap, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
}

void GermesUI::fmtDate(uint32_t t, char *out, size_t cap)
{
    if (t < 1000000) {
        gsnprintf(out, cap, "--.--.----");
        return;
    }
    time_t tt = (time_t)t;
    struct tm tmv;
    gmtime_r(&tt, &tmv);
    gsnprintf(out, cap, "%02d.%02d.%04d", tmv.tm_mday, tmv.tm_mon + 1, tmv.tm_year + 1900);
}

void GermesUI::fmtLastHeard(GermesView *v, uint32_t lh, char *out, size_t cap)
{
    if (lh == 0) {
        gsnprintf(out, cap, "не слышно");
        return;
    }
    time_t now;
    time(&now);
    uint32_t ref = now > 1000000 ? (uint32_t)now : v->getActTime();
    if (ref < lh || ref - lh < 90) {
        gsnprintf(out, cap, "сейчас");
    } else if (ref - lh < 3600) {
        gsnprintf(out, cap, "%u мин назад", (unsigned)((ref - lh) / 60));
    } else if (ref - lh < 86400) {
        gsnprintf(out, cap, "%u ч назад", (unsigned)((ref - lh) / 3600));
    } else {
        gsnprintf(out, cap, "%u д назад", (unsigned)((ref - lh) / 86400));
    }
}

#endif // GERMES_UI
