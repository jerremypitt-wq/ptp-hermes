#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - ядро интерфейса: каркас, заставка, меню, тосты, PIN, клавиатура.
#ifdef HORIZON_UI

#include "horizon/HorizonProfileRuntime.h"
#include "horizon/HorizonUI.h"
#include "horizon/HorizonGnss.h"
#include "horizon/HzWalletRuntime.h"
#include "horizon/HorizonSecurity.h"
#include "horizon/HorizonBoard.h"
#include "horizon/HorizonPanelCtrl.h"
#include "horizon/HorizonLogo.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonDisplay.h"
#include "horizon/HorizonBrand.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HzDossierProfileMap.h"
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonView.h"
#include "util/ILog.h"
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
#include "horizon/HzDisplay35.h"
#include "horizon/HzKeepStatus.h"
#include "horizon/HzPageBody.h"
#endif
#include "horizon/HorizonLangWrap.h" // перевод строк: после lvgl.h
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include "Arduino.h"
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
} // namespace

uint32_t HorizonUI::nowMs(void)
{
    return lv_tick_get();
}

HorizonUI::HorizonUI(HorizonView *v) : view(v)
{
}

int16_t HorizonUI::W(void)
{
    lv_display_t *d = lv_display_get_default();
    return d ? (int16_t)lv_display_get_horizontal_resolution(d) : 480;
}

int16_t HorizonUI::H(void)
{
    lv_display_t *d = lv_display_get_default();
    return d ? (int16_t)lv_display_get_vertical_resolution(d) : 320;
}

bool HorizonUI::isPortrait(void)
{
    return H() > W();
}

// ---------------- каркас ----------------

void HorizonUI::init(void)
{
    lastTickMs = nowMs();
    lastSlowMs = lastTickMs;
    showBoot();
}

void HorizonUI::clearScreen(Screen s)
{
    if (current == Screen::GNSS) HorizonGnss::stop();
    transitionStart = nowMs();
    transitionPending = true;
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    auto compatible = [](Screen page) {
        return page == Screen::MENU || page == Screen::CHAT || page == Screen::CONTACTS ||
               page == Screen::CONTACT_CARD || page == Screen::OPENCHATS || page == Screen::DM_ARCHIVE;
    };
    if (!compatible(s) && hzDisplay35().boosted()) horizonDisplayTrial(HzDisplay35::Fast);
    if (!horizonPanelAsleep()) {
        hzDisplay35().open(lv_indev_active(), uint8_t(current), uint8_t(s), millis());
        if (hzDisplay35().mode != HzDisplay35::Base) {
            // Schedule the next pass, never render a half-built widget tree.
            if (auto *timer = lv_display_get_refr_timer(lv_display_get_default())) lv_timer_ready(timer);
        }
    }
#endif
    ILOG_INFO("HZUI open t=%u from=%u to=%u", (unsigned)transitionStart, (unsigned)current, (unsigned)s);
    // Toast navigation can bypass the back button and Mesh tool menu.
    if (current == Screen::TOOL_SCAN && s != current) view->stopScan();
    if (current == Screen::TOOL_ROUTE && s != current) view->stopTrace();
    archiveList = nullptr;
    if (current == Screen::DM_ARCHIVE && s != Screen::DM_ARCHIVE)
        archive = {};
    // Закрыть всё временное
    closeModal();
    if (toastBtn) {
        lv_obj_delete(toastBtn);
        toastBtn = nullptr;
        toastLabel = nullptr;
    }
    sleepToast[0] = '\0';
    toastHasTarget = false;
    toastMapId[0] = '\0';
    toastMapDirect = false;
    kbd = nullptr;
    kbdMatrix = nullptr;
    kbdTarget = nullptr;
    lockTimeoutControls = nullptr;
    walletBody = walletAvailableLabel = walletReservedLabel = nullptr;
    walletHistoryRows = walletHistoryPage = nullptr;
    walletRecipient = walletAmount = walletComment = nullptr;

    bootBar = nullptr;
    bootStatus = nullptr;
    chatList = nullptr;
    chatInput = nullptr;
    chatSub = nullptr;
    chatSendBtn = nullptr;
    contactsList = nullptr;
    std::vector<ContactRow>().swap(contactRows);
    cardHeard = cardSnr = nullptr;
    contactsFavLabel = nullptr;
    contactPane = nullptr;
    editName = editCall = editRank = editGroup = nullptr;
    setDetailCh = setDetailName = setDetailKey = nullptr;
    setRegion = setPreset = setHops = setRole = setTx = nullptr;
    setBrightness = setBrightnessVal = setTimeout = setOrientation = setTheme = nullptr;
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
    for (int i = 0; i < 7; i++)
        menuBadges[i] = nullptr;
    kbdShift = false;
    // Смена экрана (например, автоматический PIN-замок) не будит панель.
    kbdSuppressClick = false;
    // Указатели на виджеты больше не используем, но старый LVGL-экран ещё
    // жив до lv_obj_delete ниже и всё ещё ссылается на дескриптор и viewBuf.
    mapDropWidgets();
    mapNetDirty = false;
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
        horizonSetMapLandscape(view->getDisplayDriver(), false);

    bool keep = false;
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    keep = hzDisplay35().mode != HzDisplay35::Base && !horizonPanelAsleep() &&
           compatible(current) && compatible(s) && hzKeepStatus(scr, stTime, pageBody);
    if (keep) ++hzDisplay35().reused;
    else pageBody = nullptr;
#endif
    current = s;
    if (!keep) {
        stTime = stOnline = stUnread = stBatt = stLink = nullptr;
        stLinkIcon = stBattIcon = nullptr;
        lv_obj_t *old = scr;
        scr = lv_obj_create(nullptr);
        HorizonTheme::styleScreen(scr);
        lv_obj_set_size(scr, lv_pct(100), lv_pct(100));
        lv_scr_load(scr);
        if (old)
            lv_obj_delete(old);
    }
    if (!bootLogoPixels.empty()) {
        lv_image_cache_drop(&bootLogoImage);
        std::vector<uint8_t>().swap(bootLogoPixels);
    }
    // Только теперь LVGL больше не может обратиться к изображению карты.
    if (cleanupMap)
        mapCleanup();
}

lv_obj_t *HorizonUI::pageRoot()
{
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    if (pageBody) return pageBody;
    if (stTime && hzDisplay35().mode != HzDisplay35::Base && !horizonPanelAsleep()) {
        pageBody = hzMakePageBody(scr, gStatusH(), H());
        return pageBody;
    }
#endif
    return scr;
}

lv_obj_t *HorizonUI::addStatusBar(lv_obj_t *parent)
{
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    if (parent == scr && stTime) {
        refreshStatus();
        return lv_obj_get_parent(stTime);
    }
#endif
    lv_obj_t *bar = lv_obj_create(parent);
    HorizonTheme::styleHeader(bar);
    lv_obj_set_size(bar, lv_pct(100), gStatusH());
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(bar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(bar, gPad(), LV_PART_MAIN);
    lv_obj_set_style_border_width(bar, 1, LV_PART_MAIN);

    const lv_font_t *f = HorizonTheme::fontSmall();
    const HorizonBoard::Metrics &sm = HorizonBoard::ui();
    const HorizonPalette &sp = HorizonTheme::current();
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
        lv_obj_set_size(g, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        return g;
    };

    if (!sm.compact) {
        // Планшет: пиктограммы (эмодзи-шрифта нет).
        const int16_t isz = sm.statusH - 10;
        lv_obj_t *gb = pairBox();
        stBattIcon = HorizonTheme::icon(gb, HorizonIcon::Battery, isz, sp.ok);
        stBatt = lv_label_create(gb);
        lv_obj_set_style_text_font(stBatt, f, LV_PART_MAIN);
        lv_obj_t *gl = pairBox();
        stLinkIcon = HorizonTheme::icon(gl, HorizonIcon::Radio, isz, sp.ok);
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

void HorizonUI::refreshStatus(void)
{
    if (!stTime || horizonPanelAsleep())
        return;
    char buf[48];
    const HorizonPalette &p = HorizonTheme::current();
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
    } else if (view->getStore().messageSaveFailed() || HorizonConfig::instance().saveFailed()) {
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

void HorizonUI::addNodeStorageNotices(lv_obj_t *parent)
{
    if (view->nodeAdmissionBlocked()) {
        lv_obj_t *warning = lv_label_create(parent);
        lv_label_set_text(warning, "Список узлов экрана был заполнен. Некоторые узлы могли не добавиться.");
        lv_label_set_long_mode(warning, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(warning, lv_pct(100));
        lv_obj_set_style_text_font(warning, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(warning, gmColor(HorizonTheme::current().dangerFg), LV_PART_MAIN);
    }
    if (view->radioAdmissionBlocked()) {
        lv_obj_t *warning = lv_label_create(parent);
        lv_label_set_text(warning, "Радио не добавило узел: база полна или мало памяти.");
        lv_label_set_long_mode(warning, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(warning, lv_pct(100));
        lv_obj_set_style_text_font(warning, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(warning, gmColor(HorizonTheme::current().dangerFg), LV_PART_MAIN);
    }

}

void HorizonUI::maybeShowNodeCapacityNotice(void)
{
    // Первое переполнение могло произойти на заставке, экране блокировки или
    // во сне. Сообщить один раз после пробуждения/разблокировки; постоянные
    // предупреждения остаются в строке состояния, контактах и детекторе.
    const bool radioPending = view->radioAdmissionBlocked() && !radioCapacityNoticeShown;
    const bool screenPending = view->nodeAdmissionBlocked() && !nodeCapacityNoticeShown;
    if ((!radioPending && !screenPending) || current == Screen::BOOT || current == Screen::LOCK || horizonPanelAsleep())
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

void HorizonUI::maybeShowConfigSaveNotice(void)
{
    if (configSaveNoticeShown || !HorizonConfig::instance().saveFailed() ||
        current == Screen::BOOT || current == Screen::LOCK || horizonPanelAsleep()) return;
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN)) return;
    configSaveNoticeShown = true;
    toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
}

void HorizonUI::maybeShowDmCacheNotice(void)
{
    if (dmCacheNoticeShown || !view->getStore().dmUnreadIncomplete() ||
        current == Screen::BOOT || current == Screen::LOCK || horizonPanelAsleep()) return;
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN)) return;
    dmCacheNoticeShown = true;
    toast("Часть непрочитанных диалогов в архиве. Счётчик неполный; откройте контакт.");
}

void HorizonUI::maybeShowHistorySaveNotice(void)
{
    if (historySaveNoticeShown || !view->getStore().messageSaveFailed() ||
        current == Screen::BOOT || current == Screen::LOCK || horizonPanelAsleep())
        return;
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN))
        return;
    historySaveNoticeShown = true;
    toast("Ошибка истории. Новые сообщения могут не сохраниться.");
}

void HorizonUI::maybeShowRadioSaveNotice(void)
{
    // Сбой мог случиться ещё при запуске или под запором. Подождать пока
    // экран виден; постоянная расшифровка остаётся в разделе «О приборе».
    if (radioSaveNoticeShown || !view->radioSaveFailed() || current == Screen::BOOT ||
        current == Screen::LOCK || horizonPanelAsleep())
        return;
    if (toastBtn && lv_obj_is_valid(toastBtn) && !lv_obj_has_flag(toastBtn, LV_OBJ_FLAG_HIDDEN))
        return;
    radioSaveNoticeShown = true;
    toast("Ошибка базы или записи радио. Данные могут не сохраняться.");
}

lv_obj_t *HorizonUI::addHomeButton(lv_obj_t *parent, int16_t width, int16_t height)
{
    auto *home = lv_btn_create(parent);
    HorizonTheme::styleButton(home, true);
    lv_obj_set_size(home, width, height);
    lv_obj_set_style_pad_all(home, 0, LV_PART_MAIN);
    auto *glyph = HorizonTheme::icon(home, HorizonIcon::Home, height >= 36 ? 28 : 24,
                                     HorizonTheme::current().accentText);
    lv_obj_center(glyph);
    lv_obj_add_event_cb(home, [](lv_event_t *event) {
        static_cast<HorizonUI *>(lv_event_get_user_data(event))->returnHome();
    }, LV_EVENT_CLICKED, this);
    return home;
}

void HorizonUI::returnHome()
{
    if (!view || modal || current == Screen::LOCK || current == Screen::BOOT ||
        current == Screen::PROFILE_RESTART || horizonPanelAsleep()) return;
    if (displayDirty) {
        if (!HorizonConfig::instance().save()) {
            toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
            return;
        }
        displayDirty = false;
    }
    if (current == Screen::TOOL_SCAN || toolPane) view->stopScan();
    if (current == Screen::TOOL_ROUTE || toolPane) view->stopTrace();
    mapPickMode = false;
    dossierReturnToSettings = false;
    if (channelsDirty) {
        channelsDirty = false;
        confirmChannelRestart(true);
        return;
    }
    showMenu();
}

void HorizonUI::confirmChannelRestart(bool home)
{
#ifdef HORIZON_PACKET_LINK
    const char *prompt = "Перезагрузить прибор, чтобы ключи вступили в силу?";
#else
    const char *prompt = "Перезагрузить радиомодуль, чтобы ключи вступили в силу?";
#endif
    askConfirm(prompt, "Да", [this]() {
        view->rebootNode();
#ifdef HORIZON_PACKET_LINK
        toast("Прибор перезагружается...");
#else
        toast("Узел перезагружается...");
#endif
    }, [this, home]() {
        if (home) showMenu();
        else showMaster();
    });
}

lv_obj_t *HorizonUI::addNavHeader(lv_obj_t *parent, const char *title, const char *sub)
{
    lv_obj_t *hdr = lv_obj_create(parent);
    HorizonTheme::styleHeader(hdr);
    lv_obj_set_size(hdr, lv_pct(100), gHeaderH());
    lv_obj_set_pos(hdr, 0, gStatusH());
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    lv_obj_t *back = lv_btn_create(hdr);
    HorizonTheme::styleButton(back, true);
    // Кнопка «назад» - во всю высоту шапки минус отступы: на планшете
    // палец в перчатке должен попадать без прицеливания.
    lv_obj_set_size(back, m.backW, m.headerH - 2 * m.gap);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, m.pad / 2, 0);
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, "<");
    lv_obj_set_style_text_font(bl, HorizonTheme::fontBig(), LV_PART_MAIN);
    lv_obj_center(bl);
    lv_obj_add_event_cb(back, cbBack, LV_EVENT_CLICKED, this);

    if (current != Screen::MAP) { // empty map uses the shared header
        auto *home = addHomeButton(hdr, m.backW, m.headerH - 2 * m.gap);
        lv_obj_align(home, LV_ALIGN_RIGHT_MID, -m.pad / 2, 0);
    }
    const int16_t textX = m.backW + m.pad;
    const int16_t textWidth = W() - 2 * textX - 8; // styleHeader pads both sides by 4 px
    lv_obj_t *t = lv_label_create(hdr);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_width(t, textWidth);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, textX, sub ? -(m.headerH / 5) : 0);

    if (sub) {
        chatSub = lv_label_create(hdr);
        lv_label_set_text(chatSub, sub);
        lv_obj_set_style_text_font(chatSub, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(chatSub, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
        lv_obj_set_width(chatSub, textWidth);
        lv_label_set_long_mode(chatSub, LV_LABEL_LONG_DOT);
        lv_obj_align(chatSub, LV_ALIGN_LEFT_MID, textX, m.headerH / 5);
    } else {
        chatSub = nullptr;
    }
    return hdr;
}

lv_obj_t *HorizonUI::addFooterHint(lv_obj_t *parent, const char *text)
{
    lv_obj_t *f = lv_label_create(parent);
    lv_label_set_text(f, text);
    lv_obj_set_style_text_font(f, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(f, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
    lv_obj_set_width(f, lv_pct(100));
    lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(f, LV_ALIGN_BOTTOM_MID, 0, -4);
    return f;
}

// ---------------- тосты ----------------

void HorizonUI::toast(const char *fmt, ...)
{
    if (current == Screen::LOCK)
        return; // никакое асинхронное уведомление не раскрывает данные за PIN
    // Service callbacks can arrive while LVGL refresh is suspended. Keep
    // only the latest formatted message and its original expiry.
    const bool asleep = horizonPanelAsleep();
    char visible[sizeof(sleepToast)];
    auto &buf = asleep ? sleepToast : visible;
    va_list ap;
    va_start(ap, fmt);
    gvsnprintf(buf, sizeof(buf), fmt, ap); // перевести формат до подстановки данных
    va_end(ap);
    toastUntil = nowMs() + 2300;
    if (!asleep) showToastText(buf);
}

void HorizonUI::showToastText(const char *buf)
{
    if (!toastBtn || !lv_obj_is_valid(toastBtn)) {
        toastBtn = lv_btn_create(lv_layer_top());
        HorizonTheme::styleButton(toastBtn, true);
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
}

bool HorizonUI::fingerDown(void)
{
    // lv_indev_get_act() годен только внутри обработчика событий (в тике -
    // NULL), поэтому опрашиваем устройства ввода напрямую.
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED)
            return true;
    }
    return false;
}

void HorizonUI::cbToast(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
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

void HorizonUI::closeModal(void)
{
    if (modal) {
        if (lv_obj_is_valid(modal))
            lv_obj_delete(modal);
        modal = nullptr;
    }
    pinDots = nullptr;
    pinOk = nullptr;
    pinVerified = nullptr;
    pinEntry.clear();
    pinSubmit = nullptr;
    pinSubmitMode = false;
    confirmOk = nullptr;
    confirmCancel = nullptr;
}

void HorizonUI::askPin(const char *prompt, std::function<void(void)> onOk, bool allowUser,
                       std::function<void(const std::string &)> onVerified)
{
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    if (hzDisplay35().boosted()) horizonDisplayTrial(HzDisplay35::Fast);
#endif
    closeModal();
    pinEntry.clear();
    pinOk = std::move(onOk);
    pinVerified = std::move(onVerified);
    pinAllowUser = allowUser;
    pinSubmitMode = false;
    pinSubmit = nullptr;
    // Сохранённый ранее мастер-PIN длиннее 4 цифр: даём ввести его целиком,
    // иначе после обновления владелец не войдёт в Мастер до смены PIN.
    size_t legacy = strlen(HorizonConfig::instance().masterPin);
    pinMaxLength = (uint8_t)((legacy > 4 && legacy <= 8) ? legacy : 4);
    const HorizonPalette &p = HorizonTheme::current();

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
    HorizonTheme::stylePanel(panel);
    lv_obj_set_size(panel, pw, LV_SIZE_CONTENT);
    lv_obj_center(panel);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(panel, 10, LV_PART_MAIN);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(panel);
    lv_label_set_text(t, prompt);
    lv_obj_set_style_text_font(t, HorizonTheme::fontMedium(), LV_PART_MAIN);

    pinDots = lv_label_create(panel);
    lv_label_set_text(pinDots, "----");
    lv_obj_set_style_text_font(pinDots, HorizonTheme::fontBig(), LV_PART_MAIN);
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
        HorizonTheme::styleButton(b, false);
        lv_obj_set_grid_cell(b, LV_GRID_ALIGN_STRETCH, i % 3, 1, LV_GRID_ALIGN_STRETCH, i / 3, 1);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, keys[i]);
        lv_obj_set_style_text_font(l, HorizonTheme::fontMedium(), LV_PART_MAIN);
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
        HorizonTheme::styleButton(cancel, false);
        lv_obj_set_size(cancel, 110, 40);
        lv_obj_t *cl = lv_label_create(cancel);
        lv_label_set_text(cl, "Отмена");
        lv_obj_center(cl);
        lv_obj_add_event_cb(cancel, cbConfirmCancel, LV_EVENT_CLICKED, this);
    }

    lv_obj_t *ok = lv_btn_create(row);
    HorizonTheme::styleButton(ok, true);
    lv_obj_set_size(ok, 110, 40);
    lv_obj_t *ol = lv_label_create(ok);
    lv_label_set_text(ol, "OK");
    lv_obj_center(ol);
    lv_obj_set_user_data(ok, (void *)"OK");
    lv_obj_add_event_cb(ok, cbPinBtn, LV_EVENT_CLICKED, this);
}

void HorizonUI::pinMaskRefresh(void)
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

void HorizonUI::pinPress(const char *key)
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
            if (!HorizonSecurity::validFourDigitPin(pinEntry.c_str())) {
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
        HorizonConfig &cfg = HorizonConfig::instance();
        bool valid = pinAllowUser ? cfg.checkUnlockPin(pinEntry.c_str()) : cfg.checkPin(pinEntry.c_str());
        if (valid) {
            pinFailures = 0;
            lastTouchMs = nowMs(); // успешный ввод PIN - это действие, а не простой
            auto cb = pinOk;
            auto verified = pinVerified;
            std::string value = verified ? pinEntry : std::string{};
            pinEntry.clear();
            closeModal();
            if (verified) verified(value);
            if (cb) cb();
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

void HorizonUI::askPinEntry(const char *prompt, std::function<void(std::string)> onSubmit)
{
    askPin(prompt, nullptr);
    pinSubmitMode = true;
    pinSubmit = std::move(onSubmit);
    pinMaxLength = 4; // новые PIN - всегда ровно четыре цифры
}

void HorizonUI::cbPinBtn(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    const char *key = (const char *)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->pinPress(key);
}

void HorizonUI::askConfirm(const char *text, const char *okLabel, std::function<void(void)> onOk,
                    std::function<void(void)> onCancel, const char *cancelLabel)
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
    HorizonTheme::stylePanel(panel);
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
    HorizonTheme::styleButton(cancel, false);
    lv_obj_set_size(cancel, 110, 40);
    lv_obj_t *cl = lv_label_create(cancel);
    lv_label_set_text(cl, cancelLabel);
    lv_obj_center(cl);
    lv_obj_add_event_cb(cancel, cbConfirmCancel, LV_EVENT_CLICKED, this);

    lv_obj_t *ok = lv_btn_create(row);
    HorizonTheme::styleAttentionButton(ok);
    lv_obj_set_size(ok, 110, 40);
    lv_obj_t *ol = lv_label_create(ok);
    lv_label_set_text(ol, okLabel);
    lv_obj_center(ol);
    lv_obj_add_event_cb(ok, cbConfirmOk, LV_EVENT_CLICKED, this);
}

void HorizonUI::cbConfirmOk(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    auto cb = self->confirmOk;
    self->closeModal();
    if (cb)
        cb();
}

void HorizonUI::cbConfirmCancel(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    auto cb = self->confirmCancel;
    self->confirmCancel = nullptr;
    self->closeModal();
    if (cb)
        cb();
}

void HorizonUI::cbModalBlock(lv_event_t *e)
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

void HorizonUI::kbdShow(lv_obj_t *ta)
{
    if (ta && kbdTarget != ta) {
        kbdCaps = false;
        kbdShift = (ta == editName || ta == editCall || ta == chatInput) && !lv_textarea_get_text(ta)[0];
        if (kbdShift && kbdLayout == 2)
            kbdLayout = kbdPrevAlpha;
    }
    kbdTarget = ta;
    if (kbd && lv_obj_is_valid(kbd)) {
        lv_obj_remove_flag(kbd, LV_OBJ_FLAG_HIDDEN);
    } else {
        kbd = lv_obj_create(scr);
        HorizonTheme::styleKeyboard(kbd);
        // Тапы по клавиатуре не должны снимать фокус с поля ввода: иначе
        // DEFOCUSED закроет клавиатуру раньше, чем обработается нажатие.
        lv_obj_remove_flag(kbd, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        // Высота панели - из метрик: 200 px на планшете, 150 на 3.5".
        // В книжной ориентации 3.5" клавиатура была выше - сохраняем это.
        const HorizonBoard::Metrics &km = HorizonBoard::ui();
        int16_t kh = km.kbdH;
        if (km.compact && isPortrait())
            kh = 190;
        lv_obj_set_size(kbd, lv_pct(100), kh);
        // Клавиатура занимает всю ширину. В чате строка ввода остаётся под ней.
        lv_obj_align(kbd, LV_ALIGN_BOTTOM_LEFT, 0, current == Screen::CHAT ? -gInputH() : 0);
    }
    kbdSetLayout(kbdLayout);
    // В чате сжать список сообщений
    if (current == Screen::CHAT && chatList && lv_obj_is_valid(chatList)) {
        int16_t kh = (int16_t)lv_obj_get_height(kbd);
        int16_t top = gStatusH() + gHeaderH() + 2;
        lv_obj_set_pos(chatList, chatPaneX(), top);
        lv_obj_set_size(chatList, W() - chatPaneX(), H() - top - gInputH() - kh - 4);
    }
    if (current == Screen::WALLET_SEND && walletBody && lv_obj_is_valid(walletBody)) {
        lv_obj_update_layout(kbd);
        const int16_t top = gStatusH() + gHeaderH() + 2;
        lv_obj_set_height(walletBody, H() - top - lv_obj_get_height(kbd) - 2);
        if (ta) lv_obj_scroll_to_view(ta, LV_ANIM_OFF);
    }
}

void HorizonUI::kbdHide(void)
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
    if (current == Screen::WALLET_SEND && walletBody && lv_obj_is_valid(walletBody))
        lv_obj_set_height(walletBody, H() - gStatusH() - gHeaderH() - 4);
}

bool HorizonUI::kbdVisible(void) const
{
    return kbd && lv_obj_is_valid(kbd) && !lv_obj_has_flag(kbd, LV_OBJ_FLAG_HIDDEN);
}

void HorizonUI::kbdSetLayout(uint8_t layout)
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

    const bool walletDigits = current == Screen::WALLET_SEND && kbdTarget && kbdTarget == walletAmount;
    static const char *const amountKeys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "<<", "0", "OK"};
    const int columns = walletDigits ? 3 : kKbdCols;
    const int cells = columns * kKbdRows;
    static lv_coord_t col_dsc[kKbdCols + 1];
    static lv_coord_t row_dsc[kKbdRows + 1];
    for (int i = 0; i < columns; i++)
        col_dsc[i] = LV_GRID_FR(1);
    col_dsc[columns] = LV_GRID_TEMPLATE_LAST;
    for (int i = 0; i < kKbdRows; i++)
        row_dsc[i] = LV_GRID_FR(1);
    row_dsc[kKbdRows] = LV_GRID_TEMPLATE_LAST;

    lv_obj_set_layout(kbd, LV_LAYOUT_GRID);
    lv_obj_set_style_grid_column_dsc_array(kbd, col_dsc, LV_PART_MAIN);
    lv_obj_set_style_grid_row_dsc_array(kbd, row_dsc, LV_PART_MAIN);

    const char *keys[kKbdCols * kKbdRows];
    for (int i = 0; i < cells; i++) {
        if (walletDigits) {
            keys[i] = amountKeys[i];
            continue;
        }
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
    for (int i = 0; i < cells; i++) {
        const char *key = keys[i];
        if (!key || !*key)
            continue;
        bool wide = !strcmp(key, " ");
        int col = i % columns;
        int row = i / columns;
        if (col > 0 && keys[i - 1] && !strcmp(keys[i - 1], key))
            continue; // хвост широкой кнопки
        int span = 1;
        for (int j = i + 1; j < (row + 1) * columns && keys[j] && !strcmp(keys[j], key); j++)
            span++;
        lv_obj_t *b = lv_btn_create(kbd);
        // Служебные клавиши - акцентным цветом, как раньше OK. Взведённый
        // Shift виден сам по себе: вся сетка показывает заглавные.
        bool service = wide || !strcmp(key, "123") || !strcmp(key, "АБВ") || !strcmp(key, "EN") ||
                       !strcmp(key, "RU") || !strcmp(key, "Aa") || !strcmp(key, "<<") ||
                       !strcmp(key, "OK");
        HorizonTheme::styleButton(b, service);
        // Клавиши не отбирают фокус у поля ввода (см. kbdShow).
        lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_grid_cell(b, LV_GRID_ALIGN_STRETCH, col, span, LV_GRID_ALIGN_STRETCH, row, 1);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, walletDigits && !strcmp(key, "<<") ? "<" : !strcmp(key, " ") ? "ПРОБЕЛ" : key);
        // Служебные клавиши - мелким шрифтом (длинные подписи), буквы - основным.
        // На планшете буква должна быть крупной: по ней палец и попадает.
        if (service)
            lv_obj_set_style_text_font(l, HorizonTheme::fontSmall(), LV_PART_MAIN);
        else if (!HorizonBoard::ui().compact)
            lv_obj_set_style_text_font(l, HorizonTheme::fontNormal(), LV_PART_MAIN);
        lv_obj_center(l);
        lv_obj_set_user_data(b, (void *)key);
        lv_obj_add_event_cb(b, cbKbd, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(b, cbKbdLong, LV_EVENT_LONG_PRESSED, this);
    }
}

void HorizonUI::kbdPress(const char *txt)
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

void HorizonUI::cbKbd(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (self->kbdSuppressClick) {
        // Долгое нажатие уже вставило альтернативный символ.
        self->kbdSuppressClick = false;
        return;
    }
    const char *key = (const char *)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->kbdPress(key);
}

void HorizonUI::cbKbdLong(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    const char *key = (const char *)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    const char *alt = key ? kbdLongAlt(key) : nullptr;
    if (alt && self->kbdTarget && lv_obj_is_valid(self->kbdTarget)) {
        lv_textarea_add_text(self->kbdTarget, alt);
        self->kbdSuppressClick = true; // грядущий CLICKED пропустить
    }
}

// ---------------- охранник сна ----------------
//
// После подтверждённого гашения драйвер приостанавливает отрисовку LVGL.
// Опрос касаний остаётся активным через HorizonWakeGate в HorizonDisplay.cpp.
// Так первое касание не нажимает кнопку под погашенным экраном - его просто
// не видит ни один виджет. Пробуждение - одиночный короткий тап.

void HorizonUI::showSleepGuard(void)
{
    if (horizonPanelAsleep())
        return;
    // Экран гасим физически (подсветка через STC на 5"/7", Light_PWM на 3.5"),
    // а не только перехватываем нажатие: в поле важно не жечь батарею и не
    // светить позицию.
    if (toastBtn && lv_obj_is_valid(toastBtn))
        lv_obj_add_flag(toastBtn, LV_OBJ_FLAG_HIDDEN);
    HorizonPanelCtrl::backlight(false);
    walletWasAsleep = horizonPanelAsleep();
    refreshAfterSleep = walletWasAsleep;
}

void HorizonUI::hideSleepGuard(void)
{
    if (horizonPanelAsleep())
        HorizonPanelCtrl::backlight(true);
    if (!horizonPanelAsleep() && sleepToast[0]) {
        const uint32_t remaining = toastUntil - nowMs();
        if (current != Screen::LOCK && remaining && remaining <= 2300u)
            showToastText(sleepToast);
        sleepToast[0] = '\0';
    }
}

// ---------------- заставка ----------------

void HorizonUI::showBoot(void)
{
    clearScreen(Screen::BOOT);
    bootMs = nowMs();
    const HorizonPalette &p = HorizonTheme::current();

    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_set_size(box, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(box, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(box, 6, LV_PART_MAIN);

    const auto brand = static_cast<HorizonBrand::Id>(HorizonConfig::instance().brand);
    const auto *installedProfile = HorizonProfileRuntime::active();
    using HzDossierProfileBundle::LogoMode;
    const auto logoMode = installedProfile ? installedProfile->logoMode : LogoMode::Legacy;
    if (logoMode == LogoMode::Horizon || (logoMode == LogoMode::Legacy &&
        (installedProfile ? strcmp(installedProfile->profileId, "builtin.hermes") != 0 &&
                           strncmp(installedProfile->profileId, "custom.hermes", 13) != 0 :
                            brand == HorizonBrand::Id::PTK))) {
        auto *logo = lv_image_create(box);
        lv_image_set_src(logo, &hzLogo);
        lv_obj_set_style_image_recolor(logo, gmColor(p.accent), LV_PART_MAIN);
        lv_obj_set_style_image_recolor_opa(logo, LV_OPA_COVER, LV_PART_MAIN);
    } else if (logoMode == LogoMode::Custom) {
        using namespace HzDossierProfileBundle;
        bootLogoPixels.resize(LogoBytes);
        if (HorizonProfileRuntime::readLogo(bootLogoPixels.data())) {
            bootLogoImage.header.magic = LV_IMAGE_HEADER_MAGIC;
            bootLogoImage.header.cf = LV_COLOR_FORMAT_I8;
            bootLogoImage.header.w = LogoWidth;
            bootLogoImage.header.h = LogoHeight;
            bootLogoImage.header.stride = LogoWidth;
            bootLogoImage.data = bootLogoPixels.data();
            bootLogoImage.data_size = bootLogoPixels.size();
            lv_image_set_src(lv_image_create(box), &bootLogoImage);
        }
    }

    auto *name = lv_label_create(box);
    lv_label_set_text(name, installedProfile ? installedProfile->appTitle : HorizonBrand::title(brand));
    lv_obj_set_style_text_font(name, HorizonTheme::fontHuge(), LV_PART_MAIN);
    lv_obj_set_style_text_color(name, gmColor(p.accent), LV_PART_MAIN);
    lv_obj_set_style_text_letter_space(name, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(name, 4, LV_PART_MAIN);

    // Расшифровка аббревиатуры вместо общего слогана: у каждой стороны она
    // своя, и это ровно та строка, по которой на игре видно, чей планшет.
    lv_obj_t *sub = lv_label_create(box);
    lv_label_set_text(sub, installedProfile && installedProfile->subtitle[0]
                               ? installedProfile->subtitle : HorizonBrand::meaning(brand));
    lv_obj_set_style_text_font(sub, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(sub, gmColor(p.textDim), LV_PART_MAIN);

    bootBar = lv_bar_create(box);
    lv_obj_set_size(bootBar, isPortrait() ? 220 : 300, 10);
    lv_bar_set_range(bootBar, 0, 100);
    lv_bar_set_value(bootBar, 5, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bootBar, gmColor(p.panel), LV_PART_MAIN);
    lv_obj_set_style_bg_color(bootBar, gmColor(p.accent), LV_PART_INDICATOR);

    bootStatus = lv_label_create(box);
#ifdef HORIZON_PACKET_LINK
    lv_label_set_text(bootStatus, "Запуск...");
#else
    lv_label_set_text(bootStatus, "Подключение к радиомодулю...");
#endif
    lv_obj_set_style_text_font(bootStatus, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(bootStatus, gmColor(p.textDim), LV_PART_MAIN);

    lv_obj_t *ver = lv_label_create(box);
    lv_label_set_text_fmt(ver, "прошивка %s", kFirmwareVersion);
    lv_obj_set_style_text_font(ver, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(ver, gmColor(p.textDim), LV_PART_MAIN);
}

// ---------------- меню ----------------

// ---------------- запор экрана ----------------

// Запереть прибор. Вызывается из tick() по простою и сразу после заставки,
// если владелец включил запор. LVGL-дерево пересобирается целиком: под
// экраном запора не должно остаться ни чата, ни карты - их видно на просвет
// при неполном перекрытии и они «утекают» через скриншот.
void HorizonUI::showLock(void)
{
    if (current == Screen::LOCK)
        return;
    buildLock();
}

void HorizonUI::buildLock(void)
{
    clearScreen(Screen::LOCK);
    const HorizonPalette &p = HorizonTheme::current();
    HorizonConfig &cfg = HorizonConfig::instance();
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
    const auto *installedProfile = HorizonProfileRuntime::active();
    lv_label_set_text(brand, installedProfile ? installedProfile->appTitle
                                              : HorizonBrand::title((HorizonBrand::Id)cfg.brand));
    lv_obj_set_style_text_font(brand, HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_style_text_color(brand, gmColor(p.accent), LV_PART_MAIN);

    lv_obj_t *who = lv_label_create(box);
    lv_label_set_text_fmt(who, "\"%s\"", cfg.callsign);
    lv_obj_set_style_text_font(who, HorizonTheme::fontBig(), LV_PART_MAIN);
    lv_obj_set_style_text_color(who, gmColor(p.text), LV_PART_MAIN);

    lv_obj_t *hint = lv_label_create(box);
    lv_label_set_text(hint, "Прибор заперт. Введите PIN.");
    lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(p.textDim), LV_PART_MAIN);

    // Ввод PIN показываем сразу, без отдельного нажатия «разблокировать»:
    // лишний шаг на морозе и в перчатках - лишняя ошибка.
    askPin("Введите PIN", [this]() { showMenu(); }, true);
    lastTouchMs = nowMs();
}

void HorizonUI::showMenu(void)
{
    buildMenu();
}

const char *HorizonUI::profileSectionTitle(const char *id, const char *fallback)
{
    if (const auto *profile = HorizonProfileRuntime::active())
        for (size_t i = 0; i < profile->menuCount; ++i)
            if (strcmp(profile->menu[i].id, id) == 0) return profile->menu[i].label;
    return fallback;
}

const char *HorizonUI::chatSectionTitle(int role)
{
    switch (role) {
    case 0: return profileSectionTitle("chat.general", "Общий чат");
    case 1: return profileSectionTitle("chat.group", "Подразделение");
    case 2: return profileSectionTitle("chat.announcements", "Объявления");
    default: return "Канал";
    }
}

void HorizonUI::buildMenu(void)
{
    clearScreen(Screen::MENU);
    const HorizonPalette &p = HorizonTheme::current();
    HorizonConfig &cfg = HorizonConfig::instance();

    addStatusBar(scr);

    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    // Заголовок с позывным. На планшете он выше: там три уровня
    // («позывной» // подразделение // звание) читаются глазом с метра.
    const int16_t titleH = m.compact ? 30 : 44;
    lv_obj_t *title = lv_obj_create(pageRoot());
    HorizonTheme::styleHeader(title);
    lv_obj_set_size(title, lv_pct(100), titleH);
    lv_obj_set_pos(title, 0, gStatusH());
    lv_obj_remove_flag(title, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *tl = lv_label_create(title);
    // Титул: «позывной» // подразделение // звание. Ширина фиксирована,
    // длинный позывной уходит в точки, а не под край экрана.
    lv_label_set_text_fmt(tl, "\"%s\" // %s // %s", cfg.callsign,
                          HorizonProfileRuntime::characterGroupLabel(), HorizonProfileRuntime::characterRankLabel());
    int gpsSpace = 0;
#if defined(HORIZON_PACKET_LINK) && (defined(HORIZON_PANEL_35) || defined(HORIZON_PANEL_50))
    // Keep the eight profile slots and wallet substitution untouched.
    gpsSpace = m.compact ? 64 : 88;
    auto *gps = lv_btn_create(title);
    HorizonTheme::styleButton(gps, true);
    lv_obj_set_style_pad_all(gps, 0, LV_PART_MAIN);
    lv_obj_set_size(gps, gpsSpace - 4, titleH - 4);
    lv_obj_align(gps, LV_ALIGN_RIGHT_MID, 0, 0);
    auto *gpsLabel = lv_label_create(gps);
    lv_label_set_text(gpsLabel, "GPS");
    lv_obj_center(gpsLabel);
    lv_obj_set_user_data(gps, (void *)(intptr_t)8);
    lv_obj_add_event_cb(gps, cbTile, LV_EVENT_CLICKED, this);
#endif
    lv_obj_set_width(tl, W() - 2 * m.pad - gpsSpace - 8);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(tl, m.compact ? HorizonTheme::fontNormal() : HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_style_text_color(tl, gmColor(p.accent), LV_PART_MAIN);
    lv_obj_align(tl, LV_ALIGN_LEFT_MID, m.pad, 0);

    static const char *const labels[] = {
        "Общий чат", "Подразделение", "Объявления", "Контакты",
        "Открытые чаты", "Досье", "Настройки", "Карта",
    };
    static const char *const sectionIds[] = {
        "chat.general", "chat.group", "chat.announcements", "contacts",
        "chats.open", "dossier", "", "maps",
    };
    struct TileDef {
        int action;
        const char *label;
    };
    TileDef tiles[8];
    const auto *installedProfile = HorizonProfileRuntime::active();
    for (int i = 0; i < 8; ++i)
        tiles[i] = {installedProfile && i != 6 ? -1 : i, labels[i]};
    if (installedProfile) {
        size_t slot = 0;
        for (unsigned position = 0; position < 32; ++position) {
            for (size_t section = 0; section < installedProfile->menuCount; ++section) {
                const auto &entry = installedProfile->menu[section];
                if (entry.position != position) continue;
                for (int action = 0; action < 8; ++action) {
                    if (strcmp(entry.id, sectionIds[action]) != 0) continue;
                    if (slot == 6) ++slot;
                    if (slot < 8) tiles[slot++] = {action, entry.label};
                    break;
                }
            }
        }
        bool dossierVisible = false;
        for (const auto &tile : tiles) dossierVisible |= tile.action == 5;
        if (cfg.walletEnabled && !dossierVisible)
            for (auto &tile : tiles)
                if (tile.action == -1) {
                    tile = {5, "Кошелёк"};
                    break;
                }
    }
    for (auto &badge : menuBadges) badge = nullptr;

    // Метрики уже рассчитаны для фактической ориентации:
    // 480x320 -> 4x2, 320x480 -> 2x4. Не транспонировать их повторно:
    // двойная перестановка давала 4 индекса колонок при шаблоне на 2,
    // из-за чего LVGL создавал неявные колонки и растягивал плитки.
    const int cols = m.menuCols;
    int16_t top = gStatusH() + titleH + m.gap;
    int16_t bottom = m.footerH + m.gap;
    lv_obj_t *grid = lv_obj_create(pageRoot());
    lv_obj_set_pos(grid, 0, top);
    lv_obj_set_size(grid, lv_pct(100), H() - top - bottom);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(grid, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(grid, m.pad, LV_PART_MAIN);
    lv_obj_set_style_pad_column(grid, m.gap, LV_PART_MAIN);
    lv_obj_set_style_pad_row(grid, m.gap, LV_PART_MAIN);

    static lv_coord_t col4[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static lv_coord_t col2[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static lv_coord_t row2[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static lv_coord_t row4[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    lv_obj_set_layout(grid, LV_LAYOUT_GRID);
    if (m.menuCols == 2) {
        lv_obj_set_style_grid_column_dsc_array(grid, col2, LV_PART_MAIN);
        lv_obj_set_style_grid_row_dsc_array(grid, row4, LV_PART_MAIN);
    } else {
        lv_obj_set_style_grid_column_dsc_array(grid, col4, LV_PART_MAIN);
        lv_obj_set_style_grid_row_dsc_array(grid, row2, LV_PART_MAIN);
    }

    for (int i = 0; i < 8; i++) {
        const int action = tiles[i].action;
        if (action < 0) continue;
        int col = i % cols;
        int row = i / cols;
        lv_obj_t *t = lv_btn_create(grid);
        HorizonTheme::styleTile(t);
        lv_obj_set_grid_cell(t, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);
        // акцентная верхняя кромка
        lv_obj_set_style_border_color(t, gmColor(p.accent), LV_PART_MAIN);
        lv_obj_set_style_border_width(t, 1, LV_PART_MAIN);
        lv_obj_set_style_border_side(t, LV_BORDER_SIDE_TOP, LV_PART_MAIN);

        // Все темы: векторные значки не зависят от набора глифов.
        const int16_t glyphDy = m.compact ? (isPortrait() ? -16 : -12) : -26;
        lv_obj_t *g = HorizonTheme::icon(t, (action == 5 && cfg.walletEnabled) ? HorizonIcon::Wallet :
            (action == 6 ? HorizonIcon::Settings : (action == 7 ? HorizonIcon::Maps :
             (HorizonIcon::Id)(HorizonIcon::GeneralChat + action))),
                                      m.compact ? 22 : 34, p.accent,
                                      installedProfile ? installedProfile->menuIconSet : 0);
        lv_obj_align(g, LV_ALIGN_CENTER, 0, glyphDy);

        lv_obj_t *l = lv_label_create(t);
        lv_label_set_text(l, action == 5 && cfg.walletEnabled ? "Кошелёк" : tiles[i].label);
        lv_obj_set_style_text_font(l, m.compact ? HorizonTheme::fontNormal() : HorizonTheme::fontMedium(),
                                   LV_PART_MAIN);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        // Полная ширина плитки без стандартного внутреннего отступа кнопки.
        lv_obj_set_style_pad_hor(t, 4, LV_PART_MAIN);
        lv_obj_set_width(l, lv_pct(100));
        const lv_font_t *tileFont = m.compact
                                        ? HorizonTheme::fontSmall() : HorizonTheme::fontNormal();
        lv_obj_set_style_text_font(l, tileFont, LV_PART_MAIN);
        lv_obj_set_height(l, lv_font_get_line_height(tileFont));
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, m.compact ? (isPortrait() ? 18 : 14) : 26);

        // бейдж непрочитанных (только у чатов)
        if (action <= 4) {
            lv_obj_t *b = lv_label_create(t);
            lv_obj_set_style_bg_color(b, gmColor(p.accent), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_text_color(b, gmColor(p.accentText), LV_PART_MAIN);
            lv_obj_set_style_text_font(b, HorizonTheme::fontSmall(), LV_PART_MAIN);
            lv_obj_set_style_radius(b, 9, LV_PART_MAIN);
            lv_obj_set_style_pad_hor(b, 6, LV_PART_MAIN);
            lv_obj_align(b, LV_ALIGN_TOP_RIGHT, -4, 4);
            lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
            menuBadges[action] = b;
        }
        lv_obj_set_user_data(t, (void *)(intptr_t)action);
        lv_obj_add_event_cb(t, cbTile, LV_EVENT_CLICKED, this);
    }

    // Подпись в меню: «ПТК «Горизонт» v.2.1.0.ZI» / «CFT "Hermes" v.2.1.0.ZI».
    char footer[80];
    HorizonBrand::footer((HorizonBrand::Id)cfg.brand, kFirmwareVersion, footer, sizeof(footer));
    if (installedProfile)
        gsnprintf(footer, sizeof(footer), "%s v.%s", installedProfile->appTitle, kFirmwareVersion);
    addFooterHint(pageRoot(), footer);
    refreshMenuBadges(); // addStatusBar already refreshed the labels
}

void HorizonUI::refreshMenuBadges(void)
{
    if (current != Screen::MENU || horizonPanelAsleep())
        return;
    HorizonConfig &cfg = HorizonConfig::instance();
    HorizonStore &st = view->getStore();
    uint32_t counts[5] = {0};
    const HorizonConvo *c0 = st.findChannelConvo(cfg.generalCh);
    const HorizonConvo *c1 = st.findChannelConvo(cfg.groupCh);
    const HorizonConvo *c2 = st.findChannelConvo(cfg.announceCh);
    // Если два раздела смотрят в один канал - показать счётчик один раз
    counts[0] = c0 ? c0->unread : 0;
    counts[1] = (c1 && cfg.groupCh != cfg.generalCh) ? c1->unread : 0;
    counts[2] = (c2 && cfg.announceCh != cfg.generalCh && cfg.announceCh != cfg.groupCh) ? c2->unread : 0;
    counts[4] = st.unreadDms();
    for (int i = 0; i < 5; i++) {
        if (i == 3)
            continue; // у контактов бейджа нет
        lv_obj_t *b = menuBadges[i];
        if (!b || !lv_obj_is_valid(b))
            continue;
        if (counts[i] > 0) {
            char buf[16];
            gsnprintf(buf, sizeof(buf), "%u", (unsigned)(counts[i] > 99 ? 99 : counts[i]));
            if (strcmp(lv_label_get_text(b), buf)) lv_label_set_text(b, buf);
            if (lv_obj_has_flag(b, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(b, LV_OBJ_FLAG_HIDDEN);
        } else if (!lv_obj_has_flag(b, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void HorizonUI::cbTile(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    HorizonConfig &cfg = HorizonConfig::instance();
    switch (id) {
    case 0:
        self->showChatChannel(cfg.generalCh, 0);
        break;
    case 1:
        self->showChatChannel(cfg.groupCh, 1);
        break;
    case 2:
        self->showChatChannel(cfg.announceCh, 2);
        break;
    case 3:
        self->showContacts();
        break;
    case 4:
        self->showOpenChats();
        break;
    case 5:
        if (cfg.walletEnabled) self->showWallet();
        else self->showDossier();
        break;
    case 6:
        self->showSettings(); // вход свободный, под PIN только раздел «Мастер»
        break;
    case 7:
        self->showMap();
        break;
    case 8:
        self->showGnss();
        break;
    default:
        break;
    }
}

void HorizonUI::showProfileRestart(uint32_t seconds)
{
    if (current != Screen::PROFILE_RESTART) {
        clearScreen(Screen::PROFILE_RESTART);
        profileRestartLabel = lv_label_create(scr);
        lv_obj_set_width(profileRestartLabel, lv_pct(90));
        lv_obj_set_style_text_align(profileRestartLabel, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_label_set_long_mode(profileRestartLabel, LV_LABEL_LONG_WRAP);
        lv_obj_center(profileRestartLabel);
    }
    lv_label_set_text_fmt(profileRestartLabel, "Данные записаны.\nПерезапуск через %u с", (unsigned)seconds);
}

void HorizonUI::cbBack(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    // Сначала сохранить живую яркость — в том числе перед ранним выходом
    // из двухпанельных настроек. При ошибке не скрывать несохранённый экран.
    if (self->displayDirty) {
        if (!HorizonConfig::instance().save()) {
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
    case Screen::GNSS:
        if (self->gpsPage == GnssPage::Main || HorizonGnss::session().state != HorizonGnss::State::Online) self->showMenu();
        else {
            self->gpsPage = GnssPage::Main;
            self->refreshGnss();
        }
        break;
    case Screen::DM_ARCHIVE:
        if (self->archive.peer)
            self->openArchive(0, self->archiveDirectoryCursor, self->archiveDirectoryReverse);
        else
            self->buildOpenChats();
        break;
    case Screen::WALLET_SEND:
        if (self->walletContact) self->showContactCard(self->walletContact);
        else self->showWallet();
        break;
    case Screen::WALLET_SETTINGS:
    case Screen::WALLET_DETAIL:
        self->showWallet();
        break;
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
            self->confirmChannelRestart(false);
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
    case Screen::SET_LOCK:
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
    case Screen::DOSSIER:
        if (self->dossierReturnToSettings) {
            self->dossierReturnToSettings = false;
            self->showSettings();
        } else {
            self->showMenu();
        }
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

uint32_t HorizonUI::visibleUnread(void)
{
    HorizonConfig &cfg = HorizonConfig::instance();
    HorizonStore &st = view->getStore();
    uint32_t u = st.unreadDms();
    const HorizonConvo *c0 = st.findChannelConvo(cfg.generalCh);
    const HorizonConvo *c1 = st.findChannelConvo(cfg.groupCh);
    const HorizonConvo *c2 = st.findChannelConvo(cfg.announceCh);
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
    HorizonConfig &cfg = HorizonConfig::instance();
    return ch == cfg.generalCh || ch == cfg.groupCh || ch == cfg.announceCh;
}

void HorizonUI::onMessage(uint32_t from, uint32_t to, uint8_t ch, const char *text, uint32_t msgtime)
{
    // The store already has this message. The visible tick will rebuild the
    // chat by revision, including packets arriving between wake and that tick.
    if (current == Screen::LOCK || refreshAfterSleep || horizonPanelAsleep())
        return;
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
        HorizonStore &st = view->getStore();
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

void HorizonUI::pollWalletDiscovery(uint32_t now)
{
    // Observe the completed wake outside the input callback, including an open form.
    if (horizonPanelAsleep()) {
        walletWasAsleep = true;
        return;
    }
    if (!view || current == Screen::LOCK || current == Screen::BOOT) return;
    const bool woke = walletWasAsleep;
    walletWasAsleep = false;
    if (current != Screen::WALLET_SEND || !HorizonConfig::instance().walletEnabled) return;
    if (woke) {
        walletSearchTries = 0;
        walletSearchAt = now;
        if (walletRecipient && lv_dropdown_is_open(walletRecipient))
            lv_dropdown_close(walletRecipient);
    }
    // Formatting and disambiguating callsigns allocates strings. Rebuild at
    // most once a second in a steady form. Always refresh before discovery.
    const bool due = walletSearchTries < 3 && int32_t(now - walletSearchAt) >= 0;
    if (woke || now - walletListMs >= 1000u || (walletPeers.empty() && due)) {
        walletListMs = now;
        updateWalletRecipients();
    }
    if (!walletPeers.empty() && !walletMissingPeer) {
        walletSearchTries = 0;
        walletSearchAt = now;
        return;
    }
    // Only search while the form is visible and the list is empty or
    // the previously selected peer is missing. Both share the retry cap.
    if (due) {
        view->announceWalletPresence(true);
        ++walletSearchTries;
        walletSearchAt = now + 30000;
    }
}

void HorizonUI::tick(void)
{
    // First UI pass after screen construction. Not a VSYNC or first-pixel measurement.
    if (transitionPending) {
        transitionPending = false;
        const uint32_t first = nowMs();
        ILOG_INFO("HZUI tick t=%u screen=%u elapsed=%u", (unsigned)first,
                  (unsigned)current, (unsigned)(first - transitionStart));
        (void)first;
    }
    if (current == Screen::PROFILE_RESTART) return;
    const bool waking = horizonPanelWakePending() || (refreshAfterSleep && !horizonPanelAsleep());
    if (current == Screen::DM_ARCHIVE && archiveList && !horizonPanelAsleep()) pollArchive();
    uint32_t now = nowMs();
    if (current == Screen::GNSS) pollGnss(now);
    const uint32_t gap = now - lastTickMs;
    if (gap < 200 && !waking) return;
    if (gap > maxTickGap) maxTickGap = gap;
    if (gap >= 1000)
        ILOG_WARN("HZUI gap t=%u screen=%u ms=%u", (unsigned)now, (unsigned)current, (unsigned)gap);
    lastTickMs = now;

    pollWalletDiscovery(now);

    if (current == Screen::BOOT) {
        if (HorizonConfig::instance().loadFailed()) {
            if (bootStatus && lv_obj_is_valid(bootStatus))
                lv_label_set_text(bootStatus, "Ошибка настроек. Нужна копия.");
            return;
        }
        if (bootBar && lv_obj_is_valid(bootBar)) {
            int v = (int)((now - bootMs) / 40) % 100;
            lv_bar_set_value(bootBar, v, LV_ANIM_OFF);
        }
        if (bootStatus && lv_obj_is_valid(bootStatus)) {
            if (view->radioConnected())
                lv_label_set_text(bootStatus, "Загрузка данных...");
            else if (now - bootMs > 6000)
#ifdef HORIZON_PACKET_LINK
                lv_label_set_text(bootStatus, "Ожидание mesh...");
#else
                lv_label_set_text(bootStatus, "Ожидание радиомодуля...");
#endif
        }
        // Elapsed time stays monotonic across RTC and mesh clock adjustments.
        const uint32_t elapsed = now - bootMs;
        if (elapsed > 1500 && (view->bootReady() || elapsed >= 14000)) {
            // Владелец включил запор - после заставки сразу PIN, без меню.
            if (HorizonConfig::instance().lockEnabled)
                showLock();
            else
                showMenu();
            if (current != Screen::BOOT)
                ILOG_INFO("HZSTART ui ms=%u", (unsigned)millis());
        }
        return;
    }

    // Запор по простою. Считаем не «время с открытия экрана», а реальную
    // неактивность ввода, и не запираем, пока палец на стекле: иначе запор
    // срабатывает ровно в момент отпускания и съедает нажатие.
    const auto &idleConfig = HorizonConfig::instance();
    const bool checkLock = current != Screen::LOCK && idleConfig.lockEnabled && idleConfig.lockTimeoutSec;
    const bool asleep = horizonPanelAsleep();
    const bool checkSleep = !asleep && idleConfig.timeoutSec;
    if (checkLock || checkSleep) {
        const uint32_t inactive = lv_display_get_inactive_time(lv_display_get_default());
        if (checkLock) {
            const bool pressed = fingerDown();
            if (pressed)
                lastTouchMs = now;
            const uint32_t sinceHeld = now - lastTouchMs;
            if (HorizonSecurity::shouldLock(idleConfig.lockEnabled, idleConfig.lockTimeoutSec,
                                            sinceHeld < inactive ? sinceHeld : inactive, pressed)) {
                showLock();
                if (!asleep) return;
            }
        }
        if (checkSleep && inactive >= uint32_t(idleConfig.timeoutSec) * 1000u)
            showSleepGuard();
    }
    // Check the deadline before rendering a wake frame and resetting inactivity.
    if (asleep && horizonPanelService(now, !idleConfig.timeoutSec))
        hideSleepGuard();

    // Keep ACK persistence, tool deadlines and clock saves independent of
    // drawing. Leave dirty flags pending until the first visible tick.
    const bool slow = now - lastSlowMs >= 1000;
    if (slow) {
        lastSlowMs = now;
        view->pollTools();
        if (now - lastTimeSaveMs >= 15000) {
            lastTimeSaveMs = now;
            view->persistTime(true); // проверка RTC и резервное сохранение при необходимости
        }
    }
    if (horizonPanelAsleep()) {
        refreshAfterSleep = true;
        return;
    }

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
    if (current == Screen::WALLET && walletAvailableLabel && walletReservedLabel &&
        HzWallet::runtime().ledger().ready()) {
        const bool changed = walletDisplaySequence != HzWallet::runtime().ledger().state().sequence;
        if (changed || (view && walletDisplayStatus != view->walletProbeStatus())) updateWalletBalance();
        if (changed) updateWalletHistory();
    }

    // Ошибка сохранения важнее заполнения экранного списка. Второй тост
    // появится после первого, а не затрёт его в том же тике.
    maybeShowConfigSaveNotice();
    maybeShowHistorySaveNotice();
    maybeShowRadioSaveNotice();
    maybeShowNodeCapacityNotice();
    maybeShowDmCacheNotice();

    // медленные обновления раз в секунду
    if (slow || refreshAfterSleep) {
        refreshAfterSleep = false;
        if (mapNetDirty) mapOnNetUpdate();
        refreshStatus();
        refreshMenuBadges();
        if (current == Screen::SET_BATTERY ||
            (current == Screen::SETTINGS && setTwoPane() && setSel == SetSel::BATTERY))
            refreshVbatInfo(setVbatScale ? lv_slider_get_value(setVbatScale) : HorizonConfig::instance().vbatScale);
        refreshTools();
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
                HorizonStore &st = view->getStore();
                const HorizonConvo *c =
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
        if (current == Screen::CONTACTS || current == Screen::CONTACT_CARD) {
            const auto activity = view->nodeActivity();
            const bool changed = nodesChanged || channelsChanged;
            const bool aged = contactsRefresh.due(activity.now);
            if (current == Screen::CONTACTS && (changed || aged)) {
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
            refreshContactTimes(activity, changed);
        }
    }
}

// ---------------- утилиты ----------------

void HorizonUI::formatSender(uint32_t node, char *out, size_t cap)
{
    const HorizonDossierInfo *d = view->getStore().findDossier(node);
    if (d && d->callsign[0]) {
        uint8_t rank = 0;
        const bool knownRank = !d->hasStableKeys || HzDossierProfileMap::rankKnown(d->rankId, rank);
        const char *r = knownRank ? kRanks[d->hasStableKeys ? rank : (d->rank < kRankCount ? d->rank : 0)]
                                  : "Звание другого профиля";
        if (d->hasStableKeys)
            if (const char *label = HorizonProfileRuntime::rankLabel(d->rankId)) r = label;
        gsnprintf(out, cap, "%s, %s", d->callsign, r);
    } else {
        gsnprintf(out, cap, "%s", view->displayName(node));
    }
}

void HorizonUI::fmtTime(uint32_t t, char *out, size_t cap)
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

void HorizonUI::fmtDate(uint32_t t, char *out, size_t cap)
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

void HorizonUI::refreshContactTimes(const HzNodeActivity &activity, bool changed)
{
    char age[32];
    if (current == Screen::CONTACTS && rowTextRefresh.due(activity.now)) {
        const auto previous = rowTextRefresh.listedAt;
        rowTextRefresh.reset(activity.now);
        for (const auto &row : contactRows) {
            rowTextRefresh.watchText(row.lh);
            HzContactRefresh text;
            text.reset(previous);
            text.watchText(row.lh);
            if (!text.due(activity.now)) continue;
            fmtLastHeard(activity.now, row.lh, age, sizeof(age));
            setStatusText(row.timeLabel, row.signal ? "%s · SNR %.1f" : "%s", age, row.snr);
        }
    }
    if (!cardHeard || (!changed && !cardRefresh.due(activity.now))) return;
    HzNodeInfo info;
    const bool present = view->findNode(cardNode, info);
    const uint32_t heard = present ? info.lastHeard : 0;
    cardRefresh.reset(activity.now);
    cardRefresh.watchText(heard);
    fmtLastHeard(activity.now, heard, age, sizeof(age));
    setStatusText(cardHeard, "%s", age);
    if (present && info.hasSignal) setStatusText(cardSnr, "%.1f", info.snr);
    else setStatusText(cardSnr, "—");
    if (current == Screen::CONTACT_CARD && chatSub) {
        cardRefresh.watch(heard, activity.onlineWindow);
        setStatusText(chatSub, "0x%08X · %s", unsigned(cardNode), activity.online(heard) ? gmTr("в сети") : age);
    }
}

void HorizonUI::fmtLastHeard(uint32_t ref, uint32_t lh, char *out, size_t cap)
{
    if (lh == 0) {
        gsnprintf(out, cap, "не слышно");
        return;
    }
    if (ref < lh) {
        gsnprintf(out, cap, "нет даты");
    } else if (ref - lh < 90) {
        gsnprintf(out, cap, "сейчас");
    } else if (ref - lh < 3600) {
        gsnprintf(out, cap, "%u мин назад", (unsigned)((ref - lh) / 60));
    } else if (ref - lh < 86400) {
        gsnprintf(out, cap, "%u ч назад", (unsigned)((ref - lh) / 3600));
    } else {
        gsnprintf(out, cap, "%u д назад", (unsigned)((ref - lh) / 86400));
    }
}

#endif // HORIZON_UI
