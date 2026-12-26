#include <algorithm>
#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - досье персонажа и настройки.
#ifdef HORIZON_UI

#include "horizon/HzWalletDecimal.h"
#include "horizon/HorizonProfileRuntime.h"
#include "horizon/HorizonBoard.h"
#include "horizon/HorizonLang.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonSecurity.h"
#include "horizon/HorizonDisplay.h"
#include "horizon/HorizonStc.h"
#include "horizon/HorizonSound.h"
#include "horizon/HorizonRtc.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonUI.h"
#include "horizon/HzWalletRuntime.h"
#include "horizon/HorizonView.h"
#include "graphics/driver/DisplayDriver.h"
#include "util/ILog.h"
#include "horizon/HorizonLangWrap.h" // перевод строк: после lvgl.h
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include "Arduino.h"
#if __has_include(<esp_app_desc.h>)
#include <esp_app_desc.h>
#define HZ_HAS_APP_DESC 1
#endif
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
// Степпер [-] значение [+]: idBase+0 - минус, idBase+1 - плюс.
// Возвращает label значения (обновлять из колбэка).
lv_obj_t *makeStepper(lv_obj_t *parent, const char *title, int val, int idBase, lv_event_cb_t cb, void *self)
{
    const HorizonPalette &p = HorizonTheme::current();
    lv_obj_t *row = lv_obj_create(parent);
    HorizonTheme::stylePanel(row);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 52);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(row, 6, LV_PART_MAIN);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = lv_label_create(row);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_color(t, gmColor(p.textDim), LV_PART_MAIN);
    lv_obj_t *valLbl = nullptr;
    for (int k = 0; k < 3; k++) {
        if (k == 1) {
            valLbl = lv_label_create(row);
            char vb[8];
            gsnprintf(vb, sizeof(vb), "%02d", val);
            lv_label_set_text(valLbl, vb);
            lv_obj_set_style_text_font(valLbl, HorizonTheme::fontMedium(), LV_PART_MAIN);
            lv_obj_set_width(valLbl, 44);
            lv_obj_set_style_text_align(valLbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        } else {
            lv_obj_t *b = lv_btn_create(row);
            HorizonTheme::styleButton(b, false);
            lv_obj_set_size(b, 56, 38);
            lv_obj_t *bl = lv_label_create(b);
            lv_label_set_text(bl, k == 0 ? "-" : "+");
            lv_obj_set_style_text_font(bl, HorizonTheme::fontMedium(), LV_PART_MAIN);
            lv_obj_center(bl);
            lv_obj_set_user_data(b, (void *)(intptr_t)(idBase + (k == 0 ? 0 : 1)));
            lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, self);
        }
    }
    return valLbl;
}

// epoch полуночи даты сборки (__DATE__ вида "Mmm dd yyyy", UTC).
uint32_t buildEpoch(void)
{
    static const char *mons = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char m[4] = {0};
    int d = 1, y = 2026;
    if (sscanf(__DATE__, "%3s %d %d", m, &d, &y) != 3)
        return 1767225600UL; // 01.01.2026 - если парсер удивился
    int mi = 0;
    const char *p = strstr(mons, m);
    if (p)
        mi = (int)(p - mons) / 3 + 1;
    if (mi < 1 || mi > 12 || d < 1 || d > 31 || y < 2020 || y > 2100)
        return 1767225600UL;
    int yy = (mi <= 2) ? y - 1 : y; // days_from_civil (Hinnant)
    int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    unsigned yoe = (unsigned)(yy - era * 400);
    unsigned doy = (153 * (unsigned)(mi + (mi > 2 ? -3 : 9)) + 2) / 5 + (unsigned)d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + (int64_t)doe - 719468;
    return (uint32_t)(days * 86400);
}

constexpr int kTimeYearMin = 2024;
constexpr int kTimeYearMax = 2036;

// Дней в месяце (Григорианский календарь).
int timeDaysIn(int year, int month)
{
    static const uint8_t dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12)
        return 30;
    if (month == 2 && (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)))
        return 29;
    return dm[month - 1];
}

// Дней от 1970-01-01 до даты (UTC, алгоритм days_from_civil).
int32_t timeDaysSinceEpoch(int year, int month, int day)
{
    year -= month <= 2 ? 1 : 0;
    int era = (year >= 0 ? year : year - 399) / 400;
    int yoe = year - era * 400;
    int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + yoe / 400 + doy;
    return era * 146097 + doe - 719468;
}

// База для ручной установки времени: валидные часы прибора, иначе сохранённые,
// иначе дата сборки прошивки. Черновик степперов - из даты базы.
char gTimeSyncConfirm[96]; // текст подтверждения рассылки (живёт вечно, askConfirm может держать указатель)

uint32_t manualTimeBase(HorizonView *view)
{
    uint32_t t = view->getActTime();
    if (t > 1000000)
        return t;
    uint32_t s = HorizonConfig::instance().savedEpoch;
    if (s > 1000000)
        return s;
    return buildEpoch();
}
} // namespace

// ---------------- общие хелперы ----------------

lv_obj_t *HorizonUI::sectionLabel(lv_obj_t *parent, const char *text)
{
    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    // На планшете раздел - полноценный подзаголовок (26 px), на 3.5" - мелкий.
    lv_obj_set_style_text_font(l, m.compact ? HorizonTheme::fontSmall() : HorizonTheme::fontMedium(),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(l, gmColor(HorizonTheme::current().accent), LV_PART_MAIN);
    lv_obj_set_width(l, lv_pct(100));
    if (!m.compact)
        lv_obj_set_style_pad_top(l, m.gap, LV_PART_MAIN); // воздух между блоками
    return l;
}

lv_obj_t *HorizonUI::rowButton(lv_obj_t *parent, const char *title, const char *sub, int id)
{
    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    lv_obj_t *b = lv_btn_create(parent);
    HorizonTheme::styleButton(b, false);
    lv_obj_set_width(b, lv_pct(100));
    lv_obj_set_height(b, LV_SIZE_CONTENT);
    // Высота строки из метрик: на планшете 56+ px - палец попадает без
    // прицеливания, на 3.5" остаются прежние компактные 46/56.
    lv_obj_set_style_min_height(b, m.compact ? (sub ? 56 : 46) : m.rowH, LV_PART_MAIN);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(b, m.compact ? 8 : m.pad, LV_PART_MAIN);
    lv_obj_set_style_pad_row(b, 1, LV_PART_MAIN);

    lv_obj_t *t = lv_label_create(b);
    lv_label_set_text(t, title);
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    if (!m.compact)
        lv_obj_set_style_text_font(t, HorizonTheme::fontNormal(), LV_PART_MAIN);
    if (sub) {
        lv_obj_t *s = lv_label_create(b);
        lv_label_set_text(s, sub);
        lv_obj_set_style_text_font(s, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(s, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
        lv_obj_set_width(s, lv_pct(100));
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
    }
    lv_obj_set_user_data(b, (void *)(intptr_t)id);
    lv_obj_add_event_cb(b, cbRow, LV_EVENT_CLICKED, this);
    return b;
}

static void styleDropdownList(lv_obj_t *dd)
{
    lv_obj_t *lst = lv_dropdown_get_list(dd);
    if (lst) {
        const HorizonPalette &p = HorizonTheme::current();
        HorizonTheme::stylePanel(lst);
        lv_obj_set_style_bg_color(lst, gmColor(p.accent), LV_PART_SELECTED);
        lv_obj_set_style_text_color(lst, gmColor(p.accentText), LV_PART_SELECTED);
    }
}

lv_obj_t *HorizonUI::channelDropdown(lv_obj_t *parent, uint8_t selected)
{
    lv_obj_t *dd = lv_dropdown_create(parent);
    HorizonTheme::styleField(dd);
    lv_dropdown_set_options(dd, "Канал 0\nКанал 1\nКанал 2\nКанал 3\nКанал 4\nКанал 5\nКанал 6\nКанал 7");
    lv_dropdown_set_selected(dd, selected > 7 ? 0 : selected);
    lv_obj_set_width(dd, lv_pct(100));
    styleDropdownList(dd);
    return dd;
}

lv_obj_t *HorizonUI::simpleKeyDropdown(lv_obj_t *parent, uint8_t selected)
{
    lv_obj_t *dd = lv_dropdown_create(parent);
    HorizonTheme::styleField(dd);
    char opts[160] = "";
    for (uint8_t i = 0; i < kSimpleKeyCount; i++) {
        strcat(opts, kSimpleKeys[i]);
        strcat(opts, "\n");
    }
    // Последний пункт сохраняет неизвестный/пользовательский PSK без замены.
    strcat(opts, "Не менять (текущий)");
    lv_dropdown_set_options(dd, opts);
    lv_dropdown_set_selected(dd, selected <= kSimpleKeyCount ? selected : 1);
    lv_obj_set_width(dd, lv_pct(100));
    styleDropdownList(dd);
    return dd;
}

// индекс simple-ключа по текущему состоянию канала радиомодуля
static uint8_t currentKeyIndex(HorizonView *view, uint8_t ch)
{
    const meshtastic_Channel *c = view->radioChannel(ch);
    if (!c || !c->has_settings)
        return 1;
    if (c->settings.psk.size == 0)
        return 0;
    if (c->settings.psk.size == 1 && c->settings.psk.bytes[0] < kSimpleKeyCount)
        return c->settings.psk.bytes[0];
    return kSimpleKeyCount; // пользовательский PSK: по умолчанию не менять
}

static bool hasCustomKey(HorizonView *view, uint8_t ch)
{
    const meshtastic_Channel *c = view->radioChannel(ch);
    if (!c || !c->has_settings)
        return false;
    if (c->settings.psk.size == 0)
        return false;
    if (c->settings.psk.size == 1)
        return false;
    return true;
}

void HorizonUI::cbRow(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    // Настройки на планшете живут в одном экране (SETTINGS), на 3.5" -
    // список пунктов тоже SETTINGS, поэтому проверка одна на оба случая.
    if (self->current != Screen::SETTINGS)
        return;
    switch (id) {
    case 0:
        self->settingsOpen(SetSel::DISPLAY_SETTINGS);
        break;
    case 1:
        self->settingsOpen(SetSel::TIME);
        break;
    case 2:
        self->settingsOpen(SetSel::SOUND);
        break;
    case 3:
        self->settingsOpen(SetSel::ABOUT);
        break;
    case 5:
        self->settingsOpen(SetSel::MASTER);
        break;
    case 8:
        if (HorizonConfig::instance().walletEnabled) self->settingsOpen(SetSel::DOSSIER);
        break;
    case 9:
        self->settingsOpen(SetSel::LOCK);
        break;
    default:
        break;
    }
}

// ---------------- досье ----------------

void HorizonUI::showWallet()
{
    if (!HorizonConfig::instance().walletEnabled) {
        showMenu();
        return;
    }
    buildWallet();
}

lv_obj_t *HorizonUI::walletScreenBody(Screen screen, const char *title)
{
    clearScreen(screen);
    addStatusBar(scr);
    addNavHeader(scr, title, nullptr);
    auto *body = lv_obj_create(scr);
    const int16_t top = gStatusH() + gHeaderH() + 2;
    lv_obj_set_pos(body, 0, top);
    lv_obj_set_size(body, lv_pct(100), H() - top - 2);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(body, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(body, 6, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    refreshStatus();
    return body;
}

void HorizonUI::buildWallet()
{
    auto *body = walletScreenBody(Screen::WALLET, "Кошелёк");
    const auto status = HzWallet::runtime().open(view ? view->getMyNodeNum() : 0);
    const char *error = nullptr;
    switch (status) {
    case HzWallet::BootResult::Ready: break;
    case HzWallet::BootResult::NoOwner: error = "Ожидается идентификатор устройства"; break;
    case HzWallet::BootResult::IoError: error = "Ошибка чтения хранилища кошелька"; break;
    case HzWallet::BootResult::Corrupt: error = "Хранилище повреждено. Операции заблокированы"; break;
    case HzWallet::BootResult::Uncertain: error = "Не подтверждена запись. Кошелёк заблокирован"; break;
    case HzWallet::BootResult::OwnerMismatch: error = "Кошелёк принадлежит другому устройству"; break;
    default: error = "Хранилище кошелька недоступно"; break;
    }
    if (error) {
        auto *label = lv_label_create(body);
        lv_label_set_text(label, error);
        lv_obj_set_width(label, lv_pct(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_color(label, gmColor(HorizonTheme::current().danger), LV_PART_MAIN);
        refreshStatus();
        return;
    }

    auto *card = lv_obj_create(body);
    HorizonTheme::stylePanel(card);
    lv_obj_set_width(card, lv_pct(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(card, 14, LV_PART_MAIN);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    auto *caption = lv_label_create(card);
    lv_label_set_text(caption, "Доступный баланс");
    lv_obj_set_style_text_color(caption, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
    walletAvailableLabel = lv_label_create(card);
    lv_obj_set_width(walletAvailableLabel, lv_pct(100));
    lv_label_set_long_mode(walletAvailableLabel, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(walletAvailableLabel, HorizonTheme::fontBig(), LV_PART_MAIN);
    walletReservedLabel = lv_label_create(card);
    lv_obj_set_width(walletReservedLabel, lv_pct(100));
    lv_label_set_long_mode(walletReservedLabel, LV_LABEL_LONG_WRAP);
    updateWalletBalance();
    auto *actions = lv_obj_create(body);
    lv_obj_remove_style_all(actions);
    lv_obj_set_size(actions, lv_pct(100), 42);
    lv_obj_set_style_pad_column(actions, 6, LV_PART_MAIN);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    auto *send = lv_btn_create(actions);
    HorizonTheme::styleButton(send, true);
    lv_obj_set_height(send, lv_pct(100));
    lv_obj_set_flex_grow(send, 1);
    auto *label = lv_label_create(send);
    lv_label_set_text(label, "Отправить");
    lv_obj_center(label);
    lv_obj_add_event_cb(send, [](lv_event_t *e) {
        static_cast<HorizonUI *>(lv_event_get_user_data(e))->buildWalletTransfer();
    }, LV_EVENT_CLICKED, this);
    auto *settings = lv_btn_create(actions);
    HorizonTheme::styleButton(settings, false);
    lv_obj_set_size(settings, 42, 42);
    lv_obj_center(HorizonTheme::icon(settings, HorizonIcon::Settings, 22, HorizonTheme::current().text));
    lv_obj_add_event_cb(settings, [](lv_event_t *e) {
        static_cast<HorizonUI *>(lv_event_get_user_data(e))->buildWalletSettings();
    }, LV_EVENT_CLICKED, this);

    auto *historyTitle = lv_label_create(body);
    lv_label_set_text(historyTitle, "История операций");
    lv_obj_set_style_text_color(historyTitle, gmColor(HorizonTheme::current().accent), LV_PART_MAIN);
    walletHistoryRows = lv_obj_create(body);
    lv_obj_remove_style_all(walletHistoryRows);
    lv_obj_set_width(walletHistoryRows, lv_pct(100));
    lv_obj_set_height(walletHistoryRows, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(walletHistoryRows, LV_FLEX_FLOW_COLUMN);
    // Reserve the footer outside the scrollable body, even on an empty page.
    constexpr int16_t footer = 36;
    lv_obj_set_height(body, H() - gStatusH() - gHeaderH() - 4 - footer);
    auto *pageControls = lv_obj_create(scr);
    lv_obj_remove_style_all(pageControls);
    lv_obj_set_width(pageControls, W() - 16);
    lv_obj_align(pageControls, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_obj_remove_flag(pageControls, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_height(pageControls, 28);
    lv_obj_set_flex_flow(pageControls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pageControls, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    const auto addPageButton = [&](const char *text, lv_event_cb_t callback) {
        auto *button = lv_btn_create(pageControls);
        HorizonTheme::styleButton(button, false);
        lv_obj_set_size(button, 42, 28);
        lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN);
        auto *label = lv_label_create(button);
        lv_label_set_text(label, text);
        lv_obj_center(label);
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, this);
    };
    addPageButton("<", [](lv_event_t *event) {
        auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
        if (self->walletHistoryOffset >= 8) self->walletHistoryOffset -= 8;
        self->updateWalletHistory();
    });
    walletHistoryPage = lv_label_create(pageControls);
    addPageButton(">", [](lv_event_t *event) {
        auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
        self->walletHistoryOffset += 8;
        self->updateWalletHistory();
    });
    updateWalletHistory();
    refreshStatus();
}

void HorizonUI::buildWalletSettings()
{
    auto *body = walletScreenBody(Screen::WALLET_SETTINGS, "Настройки кошелька");
    const auto addToggle = [&](const char *name, bool enabled, lv_event_cb_t callback) {
        auto *row = lv_obj_create(body);
        HorizonTheme::stylePanel(row);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_height(row, 34);
        lv_obj_set_style_pad_all(row, 4, LV_PART_MAIN);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_label_set_text(lv_label_create(row), name);
        auto *control = lv_switch_create(row);
        lv_obj_set_size(control, 38, 22);
        if (enabled) lv_obj_add_state(control, LV_STATE_CHECKED);
        lv_obj_add_event_cb(control, callback, LV_EVENT_VALUE_CHANGED, this);
    };
    const auto &cfg = HorizonConfig::instance();
    addToggle("Принимать платежи", cfg.walletAcceptPayments, [](lv_event_t *event) {
        static_cast<HorizonUI *>(lv_event_get_user_data(event))->saveWalletToggle(event, false);
    });
    addToggle("Уведомления о переводах", cfg.walletNotifications, [](lv_event_t *event) {
        static_cast<HorizonUI *>(lv_event_get_user_data(event))->saveWalletToggle(event, true);
    });

}

void HorizonUI::saveWalletToggle(lv_event_t *event, bool notifications)
{
    auto *control = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
    auto &cfg = HorizonConfig::instance();
    bool &option = notifications ? cfg.walletNotifications : cfg.walletAcceptPayments;
    const bool previous = option;
    option = lv_obj_has_state(control, LV_STATE_CHECKED);
    if (cfg.save()) {
        if (!notifications && view) view->announceWalletPresence();
        return;
    }
    option = previous;
    if (previous) lv_obj_add_state(control, LV_STATE_CHECKED);
    else lv_obj_remove_state(control, LV_STATE_CHECKED);
    toast("Ошибка сохранения настроек кошелька");
}

void HorizonUI::updateWalletBalance()
{
    const auto &ledger = HzWallet::runtime().ledger();
    const auto &cfg = HorizonConfig::instance();
    char text[128];
    char amount[21];
    snprintf(text, sizeof(text), "%s %s", HzWallet::decimalText(ledger.available(), amount), cfg.currencyFor(ledger.available()));
    lv_label_set_text(walletAvailableLabel, text);
    gsnprintf(text, sizeof(text), "В резерве: %s %s", HzWallet::decimalText(ledger.reserved(), amount), cfg.currencyFor(ledger.reserved()));
    lv_label_set_text(walletReservedLabel, text);
    walletDisplaySequence = ledger.state().sequence;
}

static const char *walletPhase(HzWallet::Phase phase)
{
    switch (phase) {
    case HzWallet::Phase::Probing: return "Проверяем доступность получателя…";
    case HzWallet::Phase::Prepared: return "Ожидает подтверждения";
    case HzWallet::Phase::Ready: return "Восстановление подтверждения";
    case HzWallet::Phase::Committed: return "Зачислено. Ожидается ответ отправителя";
    case HzWallet::Phase::Settled: return "Завершена";
    case HzWallet::Phase::Granted: return "Начисление";
    case HzWallet::Phase::ProfileBalance: return "Стартовый баланс";
    case HzWallet::Phase::EventReset: return "Новое мероприятие с нуля";
    case HzWallet::Phase::EventCarry: return "Новое мероприятие с переносом";
    default: return "Отклонена";
    }
}

void HorizonUI::buildWalletDetail(const HzWallet::Entry &entry)
{
    auto *body = walletScreenBody(Screen::WALLET_DETAIL, "Информация о переводе");
    lv_label_set_text(lv_label_create(body), walletPhase(entry.phase));
    char amount[21];
    lv_label_set_text_fmt(lv_label_create(body), "%s %s", HzWallet::decimalText(entry.amount, amount),
                         entry.economy == HzWallet::runtime().ledger().state().economy
                             ? HorizonConfig::instance().currencyFor(entry.amount) : "");
    if (entry.phase <= HzWallet::Phase::Rejected || entry.phase == HzWallet::Phase::Granted) {
        const char *sender = view ? view->walletCallsign(entry.sender) : "";
        const char *recipient = view ? view->walletCallsign(entry.receiver) : "";
        lv_label_set_text_fmt(lv_label_create(body), "Отправитель: %s", *sender ? sender : gmTr("Неизвестно"));
        lv_label_set_text_fmt(lv_label_create(body), "Получатель: %s", *recipient ? recipient : gmTr("Неизвестно"));
    }
    if (entry.phase == HzWallet::Phase::Settled) {
        char dateTime[24];
        const time_t timestamp = static_cast<time_t>(entry.completedAt);
        struct tm calendar{};
        const bool known = entry.completedAt && gmtime_r(&timestamp, &calendar) &&
                           strftime(dateTime, sizeof(dateTime), "%d.%m.%Y %H:%M:%S", &calendar);
        lv_label_set_text_fmt(lv_label_create(body), "Завершено: %s", known ? dateTime : gmTr("Неизвестно"));
    }
    if (entry.comment[0]) {
        lv_label_set_text(lv_label_create(body), "Комментарий перевода");
        auto *comment = lv_label_create(body);
        lv_obj_set_width(comment, lv_pct(100));
        lv_label_set_long_mode(comment, LV_LABEL_LONG_WRAP);
        lv_label_set_text(comment, entry.comment.data());
    }
}

void HorizonUI::updateWalletHistory()
{
    constexpr size_t pageSize = 8;
    const auto &ledger = HzWallet::runtime().ledger();
    const auto &state = ledger.state();
    size_t hotCount = 0;
    for (const auto &entry : state.entries)
        if (entry.phase != HzWallet::Phase::Empty) ++hotCount;
    const size_t total = state.visibleArchiveCount() + hotCount;
    const size_t maxOffset = total ? (total - 1) / pageSize * pageSize : 0;
    if (walletHistoryOffset > maxOffset) walletHistoryOffset = maxOffset;
    char page[32];
    snprintf(page, sizeof(page), "%u / %u", (unsigned)(walletHistoryOffset / pageSize + 1),
             (unsigned)(maxOffset / pageSize + 1));
    lv_label_set_text(walletHistoryPage, page);
    lv_obj_clean(walletHistoryRows);
    walletVisibleHistory.clear();
    if (!total) {
        lv_label_set_text(lv_label_create(walletHistoryRows), "Операций пока нет");
        return;
    }
    const auto addEntry = [&](const HzWallet::Entry &entry) {
        const size_t rowIndex = walletVisibleHistory.size();
        walletVisibleHistory.push_back(entry);
        const uint32_t peer = entry.sender == state.owner ? entry.receiver : entry.sender;
        const bool start = entry.phase == HzWallet::Phase::ProfileBalance;
        const char *source = start ? "Стартовый баланс" : walletPhase(entry.phase);
        std::string name = gmTr(source);
        if (!start && peer != state.owner && entry.phase <= HzWallet::Phase::Rejected) {
            const char *callsign = view ? view->walletCallsign(peer) : "";
            name = *callsign ? callsign : gmTr("Неизвестно");
        }
        const auto &palette = HorizonTheme::current();
        auto *row = lv_btn_create(walletHistoryRows);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, lv_pct(100), 24);
        lv_obj_set_style_bg_color(row, gmColor(rowIndex % 2 ? palette.bg : palette.panel), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(row, gmColor(palette.textDim), LV_PART_MAIN);
        lv_obj_set_style_border_opa(row, LV_OPA_50, LV_PART_MAIN);
        lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
        const auto borders = LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT | LV_BORDER_SIDE_BOTTOM |
                             (rowIndex == 0 ? LV_BORDER_SIDE_TOP : LV_BORDER_SIDE_NONE);
        lv_obj_set_style_border_side(row, static_cast<lv_border_side_t>(borders), LV_PART_MAIN);
        lv_obj_set_style_text_color(row, gmColor(palette.text), LV_PART_MAIN);
        lv_obj_set_style_text_font(row, HorizonTheme::fontSmall(), LV_PART_MAIN);
        auto *from = lv_label_create(row);
        lv_obj_set_width(from, lv_pct(57));
        lv_obj_align(from, LV_ALIGN_LEFT_MID, 5, 0);
        lv_label_set_long_mode(from, LV_LABEL_LONG_DOT);
        lv_label_set_text(from, name.c_str());
        auto *amount = lv_label_create(row);
        char digits[21];
        const auto value = HzWallet::decimalText(entry.amount, digits);
        if (entry.phase == HzWallet::Phase::Settled || entry.phase == HzWallet::Phase::Committed)
            lv_label_set_text_fmt(amount, "%s%s", entry.sender == state.owner ? "-" : "+", value);
        else if (entry.phase == HzWallet::Phase::Rejected)
            lv_label_set_text(amount, "Отклонена");
        else
            lv_label_set_text(amount, value);
        lv_obj_set_size(amount, lv_pct(40), lv_pct(100));
        lv_obj_align(amount, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_style_border_side(amount, LV_BORDER_SIDE_LEFT, LV_PART_MAIN);
        lv_obj_set_style_border_width(amount, 1, LV_PART_MAIN);
        lv_obj_set_style_border_color(amount, gmColor(palette.textDim), LV_PART_MAIN);
        lv_obj_set_style_border_opa(amount, LV_OPA_50, LV_PART_MAIN);
        lv_obj_set_style_text_align(amount, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_set_style_pad_right(amount, 5, LV_PART_MAIN);
        lv_obj_set_style_pad_top(amount, 3, LV_PART_MAIN);
        lv_obj_set_user_data(row, reinterpret_cast<void *>(rowIndex));
        lv_obj_add_event_cb(row, [](lv_event_t *e) {
            auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(e));
            const auto index = reinterpret_cast<size_t>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_current_target(e))));
            if (index < self->walletVisibleHistory.size())
                self->buildWalletDetail(self->walletVisibleHistory[index]);
        }, LV_EVENT_CLICKED, this);
    };
    const size_t pageEnd = walletHistoryOffset + pageSize;
    size_t index = 0;
    for (size_t i = state.entries.size(); i > 0 && index < pageEnd; --i) {
        const auto &entry = state.entries[i - 1];
        if (entry.phase == HzWallet::Phase::Empty) continue;
        if (index >= walletHistoryOffset) {
            auto current = entry;
            current.economy = state.economy;
            addEntry(current);
        }
        ++index;
    }
    if (index < walletHistoryOffset) index = walletHistoryOffset;
    for (; index < total && index < pageEnd; ++index) {
        HzWallet::Entry entry{};
        if (ledger.history(state.historyStart + uint32_t(total - index - 1), entry) != HzWallet::ArchiveRead::Found) {
            lv_label_set_text(lv_label_create(walletHistoryRows), "Ошибка чтения истории");
            break;
        }
        addEntry(entry);
    }
}

void HorizonUI::updateWalletRecipients()
{
    if (!view || !walletRecipient || lv_dropdown_is_open(walletRecipient)) return;
    auto peers = view->walletRecipientNodes();
    if (walletContact) {
        // A contact shortcut must never silently select another wallet.
        peers.erase(std::remove_if(peers.begin(), peers.end(),
                                   [this](uint32_t id) { return id != walletContact; }), peers.end());
    }
    std::vector<std::string> callsigns;
    for (const uint32_t node : peers) {
        std::string callsign = view->walletCallsign(node);
        for (char &ch : callsign)
            if (ch == '\n' || ch == '\r') ch = ' ';
        callsigns.push_back(callsign.empty() ? gmTr("Неизвестно") : callsign);
    }
    std::string options = gmTr(peers.empty() ? "Нет доступных получателей" : "Выберите получателя");
    for (size_t i = 0; i < callsigns.size(); ++i) {
        options += "\n" + callsigns[i];
        if (std::count(callsigns.begin(), callsigns.end(), callsigns[i]) > 1) {
            char suffix[16];
            snprintf(suffix, sizeof(suffix), " · %08lX", (unsigned long)peers[i]);
            options += suffix;
        }
    }
    if (walletPeers == peers && options == lv_dropdown_get_options(walletRecipient)) return;
    const auto index = lv_dropdown_get_selected(walletRecipient);
    const uint32_t selected = walletContact ? walletContact :
        (index && index <= walletPeers.size() ? walletPeers[index - 1] : 0);
    walletPeers = std::move(peers);
    lv_dropdown_set_options(walletRecipient, options.c_str());
    const auto replacement = std::find(walletPeers.begin(), walletPeers.end(), selected);
    lv_dropdown_set_selected(walletRecipient,
                             replacement == walletPeers.end() ? 0 : replacement - walletPeers.begin() + 1);
}

void HorizonUI::buildWalletTransfer(uint32_t contact)
{
    if (!view || !HorizonConfig::instance().walletEnabled) return;
    if (contact && (contact == UINT32_MAX || contact == view->getMyNodeNum())) return;
    if (contact && HzWallet::runtime().open(view->getMyNodeNum()) != HzWallet::BootResult::Ready) {
        showWallet(); // same storage and identity diagnostics as the normal entry point
        return;
    }
    auto *body = walletScreenBody(Screen::WALLET_SEND, "Отправить");
    walletContact = contact;
    walletBody = body;
    walletPeers.clear();
    walletRecipient = lv_dropdown_create(body);
    lv_obj_set_width(walletRecipient, lv_pct(100));
    if (walletContact) lv_obj_add_state(walletRecipient, LV_STATE_DISABLED);
    updateWalletRecipients();
    view->announceWalletPresence(true);
    walletSearchTries = 1;
    walletSearchAt = nowMs() + 30000;
    styleDropdownList(walletRecipient);
    const auto addField = [&](const char *placeholder, uint32_t maxLength) {
        auto *input = lv_textarea_create(body);
        HorizonTheme::styleField(input);
        lv_obj_set_size(input, lv_pct(100), 38);
        lv_textarea_set_one_line(input, true);
        lv_textarea_set_max_length(input, maxLength);
        lv_textarea_set_placeholder_text(input, placeholder);
        lv_obj_add_event_cb(input, cbInputFocus, LV_EVENT_SHORT_CLICKED, this);
        lv_obj_add_event_cb(input, cbInputFocus, LV_EVENT_DEFOCUSED, this);
        return input;
    };
    walletAmount = addField("Сумма перевода", 19);
    lv_textarea_set_accepted_chars(walletAmount, "0123456789");
    walletComment = addField("Комментарий перевода", HzWallet::kCommentBytes - 1);
    lv_obj_t *send = lv_btn_create(body);
    HorizonTheme::styleButton(send, true);
    lv_obj_set_width(send, lv_pct(100));
    lv_obj_set_height(send, 42);
    lv_obj_t *label = lv_label_create(send);
    lv_label_set_text(label, "Отправить");
    lv_obj_center(label);
    lv_obj_add_event_cb(send, [](lv_event_t *event) {
        auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
        const size_t selected = lv_dropdown_get_selected(self->walletRecipient);
        uint64_t amount = 0;
        if (!selected || selected > self->walletPeers.size() ||
            !HzWallet::parseDecimal(lv_textarea_get_text(self->walletAmount), amount) ||
            !amount || amount > HzWallet::kMaxBalance) {
            self->toast("Проверьте получателя и сумму");
            return;
        }
        HzWallet::Comment comment{};
        const char *text = lv_textarea_get_text(self->walletComment);
        if (strlen(text) >= comment.size()) {
            self->toast("Комментарий слишком длинный");
            return;
        }
        memcpy(comment.data(), text, strlen(text));
        if (!HzWallet::validComment(comment)) {
            self->toast("Некорректный комментарий");
            return;
        }
        self->kbdHide();
        const auto confirm = [self, peer = self->walletPeers[selected - 1], amount, comment]() {
            self->askPin("Введите PIN", nullptr, true,
                         [self, peer, amount, comment](const std::string &pin) {
                if (!self->view->isWalletRecipient(peer)) {
                    self->toast("Получатель недоступен. Перевод не начат");
                    return;
                }
                bool accepted = false;
                const char *status = self->view->requestWalletTransfer(peer, amount, pin.c_str(), comment, accepted);
                if (accepted) {
                    self->walletHistoryOffset = 0;
                    self->showWallet();
                }
                self->toast("%s", gmTr(status));
            });
        };
        if (HorizonConfig::instance().userPin[0]) {
            confirm();
        } else {
            self->askConfirm("Установить PIN для переводов?", "Установить PIN",
                             [self, confirm]() { self->setUserPin(confirm); }, confirm, "Ввести PIN");
        }
    }, LV_EVENT_CLICKED, this);
}

void HorizonUI::showDossier(void)
{
    if (HorizonConfig::instance().walletEnabled) {
        showSettings();
        settingsOpen(SetSel::DOSSIER);
        return;
    }
    buildDossier();
}

void HorizonUI::buildDossier(void)
{
    const bool inlinePane=setTwoPane()&&current==Screen::SETTINGS&&setContent&&lv_obj_is_valid(setContent);
    if(!inlinePane){clearScreen(Screen::DOSSIER);addStatusBar(scr);addNavHeader(scr,profileSectionTitle("dossier","Досье"),"Персонаж игрока");}
    const HorizonPalette &p=HorizonTheme::current();HorizonConfig &cfg=HorizonConfig::instance();
    lv_obj_t *host=inlinePane?setContent:scr;lv_obj_t *body=inlinePane?setBody():lv_obj_create(host);
    if(!inlinePane){lv_obj_set_pos(body,0,gStatusH()+gHeaderH()+2);lv_obj_set_size(body,lv_pct(100),H()-(gStatusH()+gHeaderH()+2)-56);}
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(body, 6, LV_PART_MAIN);

    // Карточка
    lv_obj_t *card = lv_obj_create(body);
    HorizonTheme::stylePanel(card);
    lv_obj_set_width(card, lv_pct(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(card, 10, LV_PART_MAIN);
    lv_obj_set_style_pad_column(card, 12, LV_PART_MAIN);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    // Аватар: первая буква позывного
    char initial[8] = "?";
    if (cfg.callsign[0]) {
        unsigned char c0 = (unsigned char)cfg.callsign[0];
        size_t ilen = 1;
        if ((c0 & 0xE0) == 0xC0)
            ilen = 2;
        else if ((c0 & 0xF0) == 0xE0)
            ilen = 3;
        else if ((c0 & 0xF8) == 0xF0)
            ilen = 4;
        strncpy(initial, cfg.callsign, ilen);
        initial[ilen] = '\0';
    }
    lv_obj_t *ava = lv_obj_create(card);
    lv_obj_set_size(ava, 64, 64);
    lv_obj_set_style_bg_color(ava, gmColor(p.accent), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ava, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(ava, 6, LV_PART_MAIN);
    lv_obj_set_style_border_width(ava, 0, LV_PART_MAIN);
    lv_obj_remove_flag(ava, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *al = lv_label_create(ava);
    lv_label_set_text(al, initial);
    lv_obj_set_style_text_font(al, HorizonTheme::fontBig(), LV_PART_MAIN);
    lv_obj_set_style_text_color(al, gmColor(p.accentText), LV_PART_MAIN);
    lv_obj_center(al);

    lv_obj_t *col = lv_obj_create(card);
    // Ширина - точная, иначе проценты от flex-родителя не дают обёртке
    // границ и длинные имя/позывной режутся: аватар 64 + зазор 12 +
    // пады карточки 20 + пады body 16.
    lv_obj_set_width(col, W() - 112);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(col, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(col, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *call = lv_label_create(col);
    lv_label_set_text_fmt(call, "«%s»", cfg.callsign);
    lv_obj_set_style_text_font(call, HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_width(call, lv_pct(100));
    lv_label_set_long_mode(call, LV_LABEL_LONG_WRAP);
    lv_obj_t *nm = lv_label_create(col);
    lv_label_set_text(nm, cfg.charName[0] ? cfg.charName : "Досье не заполнено");
    lv_obj_set_style_text_color(nm, gmColor(p.textDim), LV_PART_MAIN);
    lv_obj_set_width(nm, lv_pct(100));
    lv_label_set_long_mode(nm, LV_LABEL_LONG_WRAP);

    struct Field {
        const char *k;
        const char *v;
    };
    Field fields[] = {
        {"Ранг", HorizonProfileRuntime::characterRankLabel()},
        {"Подразделение", HorizonProfileRuntime::characterGroupLabel()},
    };
    for (auto &f : fields) {
        lv_obj_t *row = lv_obj_create(body);
        HorizonTheme::stylePanel(row);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(row, 8, LV_PART_MAIN);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *k = lv_label_create(row);
        lv_label_set_text(k, f.k);
        lv_obj_set_style_text_color(k, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_t *v = lv_label_create(row);
        lv_label_set_text(v, f.v);
        lv_obj_set_width(v, lv_pct(62));
        lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    }

    lv_obj_t *edit = lv_btn_create(host);
    HorizonTheme::styleButton(edit, true);
    lv_obj_set_size(edit, 64, 40);
    lv_obj_align(edit, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lv_obj_t *el = HorizonTheme::icon(edit, HorizonIcon::Edit, 24, p.accentText);
    lv_obj_center(el);
    lv_obj_add_event_cb(edit, cbDossierEdit, LV_EVENT_CLICKED, this);
}

void HorizonUI::cbDossierEdit(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->askPin("Мастер-PIN для досье:", [self]() { self->buildDossierEdit(); });
}

void HorizonUI::buildDossierEdit(void)
{
    clearScreen(Screen::DOSSIER_EDIT);
    HorizonConfig &cfg = HorizonConfig::instance();
    addStatusBar(scr);
    addNavHeader(scr, "Досье: правка", "Доступ мастера");

    lv_obj_t *body = lv_obj_create(scr);
    lv_obj_set_pos(body, 0, gStatusH() + gHeaderH() + 2);
    lv_obj_set_size(body, lv_pct(100), H() - (gStatusH() + gHeaderH() + 2) - 56);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(body, 4, LV_PART_MAIN);

    sectionLabel(body, "Имя персонажа");
    editName = lv_textarea_create(body);
    HorizonTheme::styleField(editName);
    lv_textarea_set_one_line(editName, true);
    lv_textarea_set_max_length(editName, 30);
    lv_textarea_set_text(editName, cfg.charName[0] ? cfg.charName : cfg.callsign);
    lv_obj_set_width(editName, lv_pct(100));
    lv_obj_set_height(editName, 40);
    lv_obj_add_event_cb(editName, cbInputFocus, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(editName, cbInputFocus, LV_EVENT_DEFOCUSED, this);

    sectionLabel(body, "Позывной");
    editCall = lv_textarea_create(body);
    HorizonTheme::styleField(editCall);
    lv_textarea_set_one_line(editCall, true);
    lv_textarea_set_max_length(editCall, 20);
    lv_textarea_set_text(editCall, cfg.callsign);
    lv_obj_set_width(editCall, lv_pct(100));
    lv_obj_set_height(editCall, 40);
    lv_obj_add_event_cb(editCall, cbInputFocus, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(editCall, cbInputFocus, LV_EVENT_DEFOCUSED, this);

    const auto selector = [&](const char *caption,
                              const std::vector<HorizonProfileRuntime::CharacterOption> &options,
                              const std::string &currentId) {
        sectionLabel(body, caption);
        auto *dropdown = lv_dropdown_create(body);
        HorizonTheme::styleField(dropdown);
        uint32_t selected = 0;
        std::string labels;
        for (size_t i = 0; i < options.size(); ++i) {
            if (i) labels += '\n';
            labels += options[i].label;
            if (options[i].id == currentId) selected = i;
        }
        lv_dropdown_set_options(dropdown, labels.c_str());
        lv_dropdown_set_selected(dropdown, selected);
        lv_obj_set_width(dropdown, lv_pct(100));
        styleDropdownList(dropdown);
        return dropdown;
    };
    editRank = selector("Ранг", HorizonProfileRuntime::characterRankOptions(),
                        HorizonProfileRuntime::characterRankKey());
    editGroup = selector("Подразделение", HorizonProfileRuntime::characterGroupOptions(),
                         HorizonProfileRuntime::characterGroupKey());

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
    lv_obj_add_event_cb(save, cbDossierSave, LV_EVENT_CLICKED, this);
}

void HorizonUI::cbDossierSave(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->saveDossier();
}

void HorizonUI::saveDossier(void)
{
    HorizonConfig &cfg = HorizonConfig::instance();
    const char *nm = editName ? lv_textarea_get_text(editName) : "";
    const char *cs = editCall ? lv_textarea_get_text(editCall) : "";
    if (!nm || !*nm || !cs || !*cs) {
        toast("Заполни имя и позывной");
        return;
    }
    // Копирование с обрезкой по границе UTF-8 (30 символов кириллицы
    // не влезут в 40 байт); целые строки copyUtf8 не трогает.
    // Сравнение - после обрезки: иначе «изменение» из одних обрезанных
    // хвостов дёрнет радио и перезапуск.
    char newName[sizeof(cfg.charName)];
    char newCall[sizeof(cfg.callsign)];
    copyUtf8(newName, sizeof(newName), nm);
    copyUtf8(newCall, sizeof(newCall), cs);
    const auto oldRankKey = HorizonProfileRuntime::characterRankKey();
    const auto oldGroupKey = HorizonProfileRuntime::characterGroupKey();
    const auto ranks = HorizonProfileRuntime::characterRankOptions();
    const auto groups = HorizonProfileRuntime::characterGroupOptions();
    const auto rankIndex = editRank ? lv_dropdown_get_selected(editRank) : ranks.size();
    const auto groupIndex = editGroup ? lv_dropdown_get_selected(editGroup) : groups.size();
    const auto newRank = rankIndex < ranks.size() ? ranks[rankIndex] :
                        HorizonProfileRuntime::CharacterOption{oldRankKey, nullptr, cfg.rank};
    const auto newGroup = groupIndex < groups.size() ? groups[groupIndex] :
                         HorizonProfileRuntime::CharacterOption{oldGroupKey, nullptr, cfg.group};
    if (!strcmp(newName, cfg.charName) && !strcmp(newCall, cfg.callsign) &&
        newRank.id == oldRankKey && newGroup.id == oldGroupKey) {
        toast("Без изменений");
        showDossier();
        return;
    }

    // Сетевое имя меняется при изменении позывного или тега группы.
    // Имя персонажа и ранг не входят ни в long_name, ни в short_name.
    const std::string oldMeshLongName = cfg.meshLongName(HorizonProfileRuntime::characterGroupTag());
    const std::string oldMeshShortName = cfg.meshShortName();

    char oldName[sizeof(cfg.charName)], oldCall[sizeof(cfg.callsign)];
    memcpy(oldName, cfg.charName, sizeof(oldName));
    memcpy(oldCall, cfg.callsign, sizeof(oldCall));
    const uint8_t oldRank = cfg.rank, oldGroup = cfg.group;
    strcpy(cfg.charName, newName);
    strcpy(cfg.callsign, newCall);
    const auto oldRankId = cfg.characterRankId;
    const auto oldGroupId = cfg.characterGroupId;
    cfg.rank = newRank.index;
    cfg.group = newGroup.index;
    cfg.characterRankId = newRank.id;
    cfg.characterGroupId = newGroup.id;
    const bool meshOwnerChanged = oldMeshLongName != cfg.meshLongName(HorizonProfileRuntime::characterGroupTag()) ||
                                  oldMeshShortName != cfg.meshShortName();
    const bool oldMeshOwnerManaged = cfg.meshOwnerManaged;
    cfg.meshOwnerManaged |= meshOwnerChanged;
    if (!cfg.save()) {
        cfg.meshOwnerManaged = oldMeshOwnerManaged;
        memcpy(cfg.charName, oldName, sizeof(oldName));
        memcpy(cfg.callsign, oldCall, sizeof(oldCall));
        cfg.rank = oldRank;
        cfg.group = oldGroup;
        cfg.characterRankId = oldRankId;
        cfg.characterGroupId = oldGroupId;
        toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }

    if (meshOwnerChanged)
        view->syncDossierOwner();
    view->announceDossier();
    toast("Досье сохранено");
    showDossier();
}

// ---------------- настройки: список ----------------

void HorizonUI::showSettings(void)
{
    buildSettings();
}

// ---------------- настройки: каркас двухпанельного экрана ----------------

// Пункты левого меню: порядок и подписи. Один список и для меню, и для
// «шага назад» - держать две копии значило бы развести их.
namespace {
struct SetItem {
    HorizonUI::SetSel sel;
    const char *title;
};
const SetItem kSetItems[] = {
    {HorizonUI::SetSel::DISPLAY_SETTINGS, "Экран и тема"},
    {HorizonUI::SetSel::TIME, "Время"},
    {HorizonUI::SetSel::SOUND, "Звук"},
    {HorizonUI::SetSel::DOSSIER, "Досье"},
    {HorizonUI::SetSel::LOCK, "Безопасность"},
    {HorizonUI::SetSel::MASTER, "Мастер"},
    {HorizonUI::SetSel::ABOUT, "О приборе"},
};
const SetItem kMasterItems[] = {
    {HorizonUI::SetSel::MASTER, "Мастер"},
    {HorizonUI::SetSel::CHANNELS, "Каналы чатов"},
    {HorizonUI::SetSel::DEVICE, "Устройство"},
    {HorizonUI::SetSel::BATTERY, "Батарея"},
    {HorizonUI::SetSel::PIN, "Мастер-PIN"},
    {HorizonUI::SetSel::TOOLS, "Инструменты Mesh"},
    {HorizonUI::SetSel::RESET, "Сброс"},
};
const int kSetItemCount = (int)(sizeof(kSetItems) / sizeof(kSetItems[0]));

int setItemIndex(HorizonUI::SetSel sel)
{
    // Вложенные разделы мастера показываются в правой панели, но в левом
    // меню подсвечен их родитель - так видно, откуда пришёл.
    if (sel == HorizonUI::SetSel::CHANNELS || sel == HorizonUI::SetSel::DEVICE || sel == HorizonUI::SetSel::BATTERY ||
        sel == HorizonUI::SetSel::PIN || sel == HorizonUI::SetSel::RESET || sel == HorizonUI::SetSel::TOOLS ||
        sel == HorizonUI::SetSel::CHANNEL_DETAIL)
        sel = HorizonUI::SetSel::MASTER;
    for (int i = 0; i < kSetItemCount; i++) {
        if (kSetItems[i].sel == HorizonUI::SetSel::DOSSIER && !HorizonConfig::instance().walletEnabled) continue;
        if (kSetItems[i].sel == sel)
            return i;
    }
    return -1;
}
} // namespace

bool HorizonUI::setTwoPane(void)
{
    return HorizonBoard::ui().twoPane;
}

// Левое меню строится один раз на экран: при переходе между разделами
// правая панель перерисовывается, а меню остаётся (не мигает, скролл не
// сбрасывается) - ровно как в чате и инструментах.
void HorizonUI::setNavBuild(void)
{
    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    const int16_t top = gStatusH() + gHeaderH() + 2;
    const int16_t h = H() - top - 2;

    setNav = lv_obj_create(scr);
    HorizonTheme::styleList(setNav);
    lv_obj_set_pos(setNav, 0, top);
    lv_obj_set_size(setNav, m.paneSplit, h);
    lv_obj_set_flex_flow(setNav, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(setNav, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(setNav, m.pad / 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(setNav, gmColor(HorizonTheme::current().panel2), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(setNav, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(setNav, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(setNav, gmColor(HorizonTheme::current().border), LV_PART_MAIN);
    lv_obj_set_style_radius(setNav, 0, LV_PART_MAIN);
    lv_obj_set_style_border_side(setNav, LV_BORDER_SIDE_RIGHT, LV_PART_MAIN); // шов панелей

    // Только разделы: возврат уже есть в шапке.
    const int16_t navRows = (int16_t)(kSetItemCount - (HorizonConfig::instance().walletEnabled ? 0 : 1));
    const int16_t gapRow = 2;
    int16_t rowH = (int16_t)((h - m.pad - navRows * gapRow) / navRows);
    if (rowH > m.rowH)
        rowH = m.rowH;
    const bool tight = rowH < m.rowH - 6; // тесно: мельче шрифт
    for (int i = 0; i < kSetItemCount; i++) {
        if (kSetItems[i].sel == SetSel::DOSSIER && !HorizonConfig::instance().walletEnabled) continue;
        lv_obj_t *b = lv_btn_create(setNav);
        HorizonTheme::styleButton(b, false);
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_height(b, rowH);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, kSetItems[i].title);
        lv_obj_set_style_text_font(l, tight ? HorizonTheme::fontSmall() : HorizonTheme::fontNormal(), LV_PART_MAIN);
        lv_obj_set_width(l, m.paneSplit - 3 * m.pad);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 6, 0);
        lv_obj_set_user_data(b, (void *)(intptr_t)kSetItems[i].sel);
        lv_obj_add_event_cb(b, cbSetNav, LV_EVENT_CLICKED, this);
    }

    setPane = lv_obj_create(scr);
    lv_obj_set_pos(setPane, m.paneSplit, top);
    lv_obj_set_size(setPane, W() - m.paneSplit, h);
    lv_obj_set_style_bg_opa(setPane, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(setPane, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(setPane, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(setPane, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(setPane, LV_FLEX_FLOW_COLUMN);
}

void HorizonUI::setNavSelect(SetSel sel, bool restyle)
{
    setSel = sel;
    if (!setNav || !lv_obj_is_valid(setNav) || !restyle)
        return;
    const bool master = setItemIndex(sel) == setItemIndex(SetSel::MASTER);
    const bool wasMaster = lv_obj_get_user_data(setNav) != nullptr;
    if (master != wasMaster) {
        lv_obj_clean(setNav);
        lv_obj_set_user_data(setNav, master ? (void *)1 : nullptr);
        const SetItem *items = master ? kMasterItems : kSetItems;
        const unsigned count = master ? sizeof(kMasterItems)/sizeof(kMasterItems[0]) : kSetItemCount;
        for (unsigned i = 0; i < count; ++i) {
            if (!master && items[i].sel == SetSel::DOSSIER && !HorizonConfig::instance().walletEnabled) continue;
            lv_obj_t *button = lv_btn_create(setNav);
            HorizonTheme::styleButton(button, false);
            lv_obj_set_width(button, lv_pct(100));
            lv_obj_set_height(button, master ? 38 : HorizonBoard::ui().rowH);
            lv_obj_set_user_data(button, (void *)(intptr_t)items[i].sel);
            lv_obj_t *label = lv_label_create(button);
            lv_label_set_text(label, items[i].title);
            lv_obj_set_width(label, HorizonBoard::ui().paneSplit - 3 * HorizonBoard::ui().pad);
            lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_font(label, HorizonTheme::fontSmall(), LV_PART_MAIN);
            lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_add_event_cb(button, cbSetNav, LV_EVENT_CLICKED, this);
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(setNav); ++i) {
        lv_obj_t *button = lv_obj_get_child(setNav, i);
        HorizonTheme::styleButton(button, (SetSel)(intptr_t)lv_obj_get_user_data(button) == sel);
    }
}

void HorizonUI::cbSetNav(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    const SetSel selected = (SetSel)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    bool valid = false;
    for (const auto &item : kSetItems) if (item.sel == selected) valid = true;
    for (const auto &item : kMasterItems) if (item.sel == selected) valid = true;
    if (!valid) return;
    if (selected == self->setSel)
        return;
    if (selected == SetSel::DOSSIER && !HorizonConfig::instance().walletEnabled) return;
    if (selected == SetSel::MASTER && setItemIndex(self->setSel) != setItemIndex(SetSel::MASTER)) {
        self->askPin("Мастер-PIN:", [self]() { self->settingsOpen(SetSel::MASTER); });
        return;
    }
    if (selected != self->setSel)
        self->settingsOpen(selected);
}

// «Назад» в правой панели: сначала из вложенного раздела в его родителя,
// потом из «Настроек» в главное меню. Так кнопка «<» в шапке ведёт себя
// предсказуемо на любом уровне.
void HorizonUI::setNavPrev(void)
{
    switch (setSel) {
    case SetSel::LOCK:
    case SetSel::DOSSIER:
        buildSettings();
        return;
    case SetSel::MASTER:
        buildSettings();
        return;
    case SetSel::CHANNEL_DETAIL:
        settingsOpen(SetSel::CHANNELS);
        return;
    case SetSel::CHANNELS:
    case SetSel::DEVICE:
    case SetSel::BATTERY:
    case SetSel::PIN:
    case SetSel::RESET:
    case SetSel::TOOLS:
        settingsOpen(SetSel::MASTER);
        return;
    default:
        showMenu();
        return;
    }
}

// Тело раздела. На планшете - внутри правой панели (шапка и левое меню
// остаются на месте), на 3.5" - прежний полноэкранный список.
lv_obj_t *HorizonUI::setBody(bool reserveFooter)
{
    lv_obj_t *host = setTwoPane() ? (setContent ? setContent : setPane) : scr;
    lv_obj_t *body = lv_obj_create(host);
    const int16_t y0 = setTwoPane() ? 0 : (int16_t)(gStatusH() + gHeaderH() + 2);
    lv_obj_set_pos(body, 0, y0);
    if (setTwoPane()) {
        lv_obj_set_size(body, lv_pct(100), 0);
        lv_obj_set_flex_grow(body, 1);
    }
    else
        lv_obj_set_size(body, lv_pct(100), H() - y0 - (reserveFooter ? 56 : 2));
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, HorizonBoard::ui().pad, LV_PART_MAIN);
    lv_obj_set_style_pad_row(body, HorizonBoard::ui().gap, LV_PART_MAIN);
    return body;
}

// Возврат наверх раздела: на планшете - строка в правой панели (шапка
// занята заголовком экрана), на 3.5" не нужна - там есть «<» в шапке.
void HorizonUI::addSetBackRow(void)
{
    // Возврат — только в шапке; не дублировать его внутри раздела.

}

void HorizonUI::cbSetBack(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->setNavPrev();
}

// Открыть раздел. На планшете раздел живёт в правой панели: тело
// пересобирается, левое меню и шапка остаются, экран не пересоздаётся.
void HorizonUI::cbSetExit(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    // Из настроек - в главное меню, как было/стало на 3.5".
    self->showMenu();
}

// Экран, на котором живёт раздел в однопанельном режиме (3.5"). На планшете
// всё это один SETTINGS, поэтому остальные ветки не нужны.
HorizonUI::Screen HorizonUI::screenFor(SetSel sel)
{
    switch (sel) {
    case SetSel::DISPLAY_SETTINGS:
        return Screen::SET_DISPLAY;
    case SetSel::TIME:
        return Screen::SET_TIME;
    case SetSel::SOUND:
        return Screen::SET_SOUND;
    case SetSel::ABOUT:
        return Screen::SET_ABOUT;
    case SetSel::DOSSIER:
        return Screen::DOSSIER;
    case SetSel::MASTER:
        return Screen::SET_MASTER;
    case SetSel::CHANNELS:
        return Screen::SET_CHANNELS;
    case SetSel::CHANNEL_DETAIL:
        return Screen::SET_CHANNEL_DETAIL;
    case SetSel::DEVICE:
        return Screen::SET_DEVICE;
    case SetSel::BATTERY:
        return Screen::SET_BATTERY;
    case SetSel::PIN:
        return Screen::SET_PIN;
    case SetSel::LOCK:
        return Screen::SET_LOCK;
    case SetSel::RESET:
        return Screen::SET_RESET;
    case SetSel::TOOLS:
        return Screen::SET_TOOLS;
    default:
        return Screen::SETTINGS;
    }
}

// Однопанельный режим: развернуть раздел отдельным экраном (шапка + статусбар).
void HorizonUI::openSetScreen(SetSel sel, const char *title, const char *sub)
{
    clearScreen(screenFor(sel));
    addStatusBar(scr);
    addNavHeader(scr, title, sub);
}

void HorizonUI::settingsOpen(SetSel sel)
{
    if (displayDirty) {
        if (!HorizonConfig::instance().save()) {
            toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
            return;
        }
        displayDirty = false;
    }

    if (!setTwoPane()) {
        // 3.5": по-прежнему отдельные полноэкранные списки.
        switch (sel) {
        case SetSel::DISPLAY_SETTINGS:
            if (screenFor(SetSel::DISPLAY_SETTINGS) != Screen::SETTINGS)
                openSetScreen(SetSel::DISPLAY_SETTINGS, "Экран и тема", "Яркость, таймаут, вид");
            buildSetDisplay();
            return;
        case SetSel::TIME:
            if (screenFor(SetSel::TIME) != Screen::SETTINGS)
                openSetScreen(SetSel::TIME, "Время", "Часы прибора");
            buildSetTime();
            return;
        case SetSel::SOUND:
            if (screenFor(SetSel::SOUND) != Screen::SETTINGS)
                openSetScreen(SetSel::SOUND, "Звук", "Уведомления");
            buildSetSound();
            return;
        case SetSel::CHANNELS:
            openSetScreen(SetSel::CHANNELS, "Каналы чатов", "");
            buildSetChannels();
            return;
        case SetSel::CHANNEL_DETAIL:
            openSetScreen(SetSel::CHANNEL_DETAIL, "Каналы чатов", "");
            buildSetChannelDetail();
            return;
        case SetSel::DEVICE:
            openSetScreen(SetSel::DEVICE, "Устройство", "");
            buildSetDevice();
            return;
        case SetSel::BATTERY:
            openSetScreen(SetSel::BATTERY, "Батарея", "");
            buildSetBattery();
            return;
        case SetSel::PIN:
            openSetScreen(SetSel::PIN, "Мастер-PIN", "");
            buildSetPin();
            return;
        case SetSel::RESET:
            openSetScreen(SetSel::RESET, "Сброс", "");
            buildSetReset();
            return;
        case SetSel::TOOLS:
            openSetScreen(SetSel::TOOLS, "Инструменты", "");
            buildSetTools();
            return;
        case SetSel::DOSSIER:
            if (!HorizonConfig::instance().walletEnabled) { showDossier(); return; }
            dossierReturnToSettings = !setTwoPane();
            openSetScreen(SetSel::DOSSIER, "Досье", "Персонаж игрока");
            buildDossier();
            return;
        case SetSel::ABOUT:
            if (screenFor(SetSel::ABOUT) != Screen::SETTINGS)
                openSetScreen(SetSel::ABOUT, "О приборе", "");
            buildSetAbout();
            return;
        case SetSel::LOCK:
            if (screenFor(SetSel::LOCK) != Screen::SETTINGS)
                openSetScreen(SetSel::LOCK, "Безопасность", "PIN и таймаут блокировки");
            buildSetLock();
            return;
        case SetSel::MASTER:
            askPin("Мастер-PIN:", [this]() {
                openSetScreen(SetSel::MASTER, "Мастер", "Каналы, радио, сброс");
                buildSetMaster();
            });
            return;
        default:
            showMenu();
            return;
        }
    }

    // Первый вход: строим меню и правую панель.
    if (!setNav || !lv_obj_is_valid(setNav) || !setPane || !lv_obj_is_valid(setPane))
        setNavBuild();

    setNavSelect(sel);
    setSel = sel;

    // Правая панель: строка возврата + прокручиваемое тело раздела.
    // Drop borrowed widget pointers BEFORE deleting their owner. In particular
    // addSetBackRow must never use the previous (deleted) setContent.
    kbdHide();
    if (kbd && lv_obj_is_valid(kbd)) lv_obj_delete(kbd);
    kbd = kbdMatrix = kbdTarget = nullptr;
    setContent = setApplyBtn = setBackRow = nullptr;
    setBrightness = setBrightnessVal = setTimeout = setOrientation = setTheme = nullptr;
    setDetailCh = setDetailName = setDetailKey = nullptr;
    setRegion = setPreset = setHops = setRole = setTx = nullptr;
    setVbatScale = setVbatInfo = nullptr;
    timeHVal = timeMVal = timeDVal = timeMoVal = timeYVal = timeCur = nullptr;
    pinOld = pinNew1 = pinNew2 = nullptr;
    lv_obj_clean(setPane);
    setContent = lv_obj_create(setPane);
    lv_obj_set_width(setContent, lv_pct(100));
    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    lv_obj_set_height(setContent, 0);
    lv_obj_set_flex_grow(setContent, 1);
    lv_obj_set_style_bg_opa(setContent, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(setContent, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(setContent, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(setContent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(setContent, m.gap, LV_PART_MAIN);
    (void)m;

    addSetBackRow(); // parent is the NEW content container, never a deleted one
    switch (sel) {
    case SetSel::MASTER:
        buildSetMaster();
        break;
    case SetSel::DISPLAY_SETTINGS:
        buildSetDisplay();
        break;
    case SetSel::TIME:
        buildSetTime();
        break;
    case SetSel::SOUND:
        buildSetSound();
        break;
    case SetSel::ABOUT:
        buildSetAbout();
        break;
    case SetSel::DOSSIER:
        buildDossier();
        break;
    case SetSel::CHANNELS:
        buildSetChannels();
        break;
    case SetSel::CHANNEL_DETAIL:
        buildSetChannelDetail();
        break;
    case SetSel::DEVICE:
        buildSetDevice();
        break;
    case SetSel::BATTERY:
        buildSetBattery();
        break;
    case SetSel::PIN:
        buildSetPin();
        break;
    case SetSel::LOCK:
        buildSetLock();
        break;
    case SetSel::RESET:
        buildSetReset();
        break;
    case SetSel::TOOLS:
        buildSetTools();
        break;
    default:
        break;
    }
}

// Экран настроек: на планшете сразу открывает первый раздел, на 3.5" -
// прежний список пунктов.
static uint8_t displayThemeCount()
{
    const auto *profile = HorizonProfileRuntime::active();
    return profile ? (profile->themeCount ? profile->themeCount : 1) : 10;
}

static const char *displayThemeName(uint8_t index)
{
    static const char *const builtinThemes[] = {
        "Терминал", "Белый терминал", "Красный терминал", "Стальной терминал", "Матрица",
        "Янтарь", "Светлая", "Красная", "Стальная", "Зелёная",
    };
    const auto *profile = HorizonProfileRuntime::active();
    if (profile) {
        if (!profile->themeCount) return "Тема профиля";
        return profile->themes[index < profile->themeCount ? index : 0].name;
    }
    return builtinThemes[index < 10 ? index : HorizonStrings::kDefaultTheme];
}

void HorizonUI::buildSettings(void)
{
    if (!setTwoPane()) {
        clearScreen(Screen::SETTINGS);
        addStatusBar(scr);
#ifdef HORIZON_PACKET_LINK
        addNavHeader(scr, "Настройки", "Прибор");
#else
        addNavHeader(scr, "Настройки", "Прибор и радиомодуль");
#endif
        lv_obj_t *body = setBody();
        HorizonConfig &cfg = HorizonConfig::instance();
        const auto selectedTheme = HorizonProfileRuntime::active() ? cfg.profileTheme : cfg.theme;
        rowButton(body, "Экран и тема", displayThemeName(selectedTheme), 0);
        char timesub[16];
        fmtTime(view->getActTime(), timesub, sizeof(timesub));
        rowButton(body, "Время", timesub, 1);
        rowButton(body, "Звук", cfg.silent ? "Бесшумный режим" : "Звук включён", 2);
        if (cfg.walletEnabled) rowButton(body, "Досье", "Персонаж игрока", 8);
        rowButton(body, "Безопасность", "PIN и таймаут блокировки", 9);
        rowButton(body, "Мастер", "Каналы, радио, сброс (PIN)", 5);
        rowButton(body, "О приборе", "Версия и состояние", 3);
        return;
    }

    // Планшет: шапка + левое меню + первый раздел справа. Дальше разделы
    // переключаются без пересоздания экрана.
    clearScreen(Screen::SETTINGS);
    addStatusBar(scr);
    addNavHeader(scr, "Настройки", "");
    setSel = SetSel::NONE;
    setNavBuild();
    settingsOpen(SetSel::DISPLAY_SETTINGS);
}

void HorizonUI::buildLanguageControl(lv_obj_t *body)
{
    sectionLabel(body, "Язык интерфейса");
    lv_obj_t *language = lv_btn_create(body);
    HorizonTheme::styleButton(language, false);
    lv_obj_set_size(language, lv_pct(100), HorizonBoard::ui().buttonH);
    lv_obj_t *label = lv_label_create(language);
    const uint8_t lang = HorizonConfig::instance().lang;
    lv_label_set_text(label, HorizonLang::kNames[lang < (uint8_t)HorizonLang::Lang::COUNT ? lang : 0]);
    lv_obj_center(label);
    lv_obj_add_event_cb(language, [](lv_event_t *e) {
        static_cast<HorizonUI *>(lv_event_get_user_data(e))->askLanguage();
    }, LV_EVENT_CLICKED, this);
}

void HorizonUI::askLanguage(void)
{
    HorizonConfig &cfg = HorizonConfig::instance();
    const uint8_t cur = cfg.lang < (uint8_t)HorizonLang::Lang::COUNT ? cfg.lang : 0;
    const bool toEn = cur == 0;
    // Диалог дублируем на обоих языках: человек, случайно попавший в
    // английский интерфейс, должен понимать, как вернуться.
    const char *text = toEn ? "Переключить интерфейс на English?\nSwitch the device language to English?"
                            : "Switch the interface to Russian?\nПереключить язык устройства на русский?";
    const char *okl = toEn ? "English" : "Русский";
    askConfirm(text, okl,
               [this, toEn]() {
                   HorizonConfig &c = HorizonConfig::instance();
                   const uint8_t previous = c.lang;
                   c.lang = toEn ? 1 : 0;
                   if (!c.save()) {
                       c.lang = previous;
                       toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
                       return;
                   }
                   HorizonLang::set((HorizonLang::Lang)c.lang);
                   toast(toEn ? "Language: English" : "Язык: русский");
                   buildSettings();
                   settingsOpen(SetSel::DISPLAY_SETTINGS);
               });
}

// ---------------- настройки: раздел мастера ----------------

void HorizonUI::showMaster(void)
{
    // Планшет: «Мастер» - раздел правой панели настроек (левое меню и шапка
    // остаются). 3.5": отдельный полноэкранный список, как раньше.
    if (setTwoPane() && current == Screen::SETTINGS) {
        settingsOpen(SetSel::MASTER);
        return;
    }
    if (setTwoPane()) {
        buildSettings(); // прежние setPane/setContent могли погибнуть на экране инструментов
        settingsOpen(SetSel::MASTER);
    } else {
        openSetScreen(SetSel::MASTER, "Мастер", "Каналы, радио, сброс");
        buildSetMaster();
    }
}

void HorizonUI::cbMasterRow(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    // На планшете «Мастер» - раздел правой панели в SETTINGS, на 3.5" -
    // отдельный экран SET_MASTER.
    if (self->current != Screen::SET_MASTER && self->current != Screen::SETTINGS)
        return;
    switch (id) {
    case 0:
        self->settingsOpen(SetSel::CHANNELS);
        break;
    case 1:
        self->settingsOpen(SetSel::DEVICE);
        break;
    case 2:
        self->settingsOpen(SetSel::TOOLS);
        break;
    case 3:
        self->settingsOpen(SetSel::PIN);
        break;
    case 4: {
        // Рассылка времени мастером: подтверждение с датой/временем,
        // отправка - в виде (там же проверки связи и часов).
        uint32_t ep = self->view->getActTime();
        char db[16], tb[16];
        fmtDate(ep, db, sizeof(db));
        fmtTime(ep, tb, sizeof(tb));
        gsnprintf(gTimeSyncConfirm, sizeof(gTimeSyncConfirm), "Разослать %s %s всем устройствам?", db, tb);
        self->askConfirm(gTimeSyncConfirm, "Отправить", [self]() { self->view->broadcastTimeSync(); });
        break;
    }
    case 5:
        // Сюда уже вошли по PIN - повтор не спрашиваем, у каждого
        // сброса своё подтверждение.
        self->settingsOpen(SetSel::RESET);
        break;
    case 6:
        self->settingsOpen(SetSel::BATTERY);
        break;
    default:
        break;
    }
}

void HorizonUI::buildSetMaster(void)
{
    // 3.5": раздел - отдельный экран (шапка + статусбар). На планшете экран
    // уже собран каркасом настроек, и этот блок не выполняется.
    if (!setTwoPane() && current != screenFor(SetSel::MASTER))
        openSetScreen(SetSel::MASTER, "Мастер", "Каналы, радио, сброс");
    lv_obj_t *body = setBody();
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    HorizonConfig &cfg = HorizonConfig::instance();
    char chsub[64];
    gsnprintf(chsub, sizeof(chsub), "Общий %u · Подразд. %u · Объявл. %u", cfg.generalCh, cfg.groupCh, cfg.announceCh);
    struct MRow {
        const char *t;
        const char *s;
        int id;
    };
    // В UTF-8 подпись занимает 28 байт, плюс завершающий ноль.
    char vbsub[32] = "замер не найден";
    if (view->batteryMv() > 0)
        gsnprintf(vbsub, sizeof(vbsub), "%d.%02d В", view->batteryMv() / 1000, (view->batteryMv() % 1000) / 10);
    const MRow rows[] = {
        {"Каналы чатов", chsub, 0},
        {"Устройство (LoRa)", "Регион, пресет, роль, радиомолчание", 1},
        {"Батарея", vbsub, 6},
        {"Инструменты Mesh", "Детектор, сканер, маршрут", 2},
        {"Мастер-пароль", "Смена PIN", 3},
        {"Синхронизация времени", "Разослать дату/время всем", 4},
        {"Сброс", "Прибор, NodeDB, заводской", 5},
    };
    for (const MRow &row : rows) {
        lv_obj_t *b = rowButton(body, row.t, row.s, row.id);
        // rowButton вешает cbRow (работает только на экране SETTINGS) -
        // переназначить на обработчик раздела.
        lv_obj_remove_event_cb(b, cbRow);
        lv_obj_add_event_cb(b, cbMasterRow, LV_EVENT_CLICKED, this);
    }
}

// ---------------- настройки: время ----------------

void HorizonUI::buildSetTime(void)
{
    lv_obj_t *body = setBody();
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    sectionLabel(body, "Текущее время");
    timeCur = lv_label_create(body);
    lv_obj_set_style_text_font(timeCur, HorizonTheme::fontMedium(), LV_PART_MAIN);
    {
        char tb[16];
        fmtTime(view->getActTime(), tb, sizeof(tb));
        lv_label_set_text_fmt(timeCur, "Сейчас: %s", tb);
    }
    {
        char db[16];
        fmtDate(manualTimeBase(view), db, sizeof(db));
        lv_obj_t *dl = lv_label_create(body);
        lv_label_set_text_fmt(dl, "Дата: %s", db);
        lv_obj_set_style_text_font(dl, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(dl, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
    }

    // Черновик - из базы (часы, сохранённые или дата сборки): всегда валиден.
    {
        time_t tt = (time_t)manualTimeBase(view);
        struct tm tmv;
        gmtime_r(&tt, &tmv);
        timeH = tmv.tm_hour;
        timeM = tmv.tm_min;
        timeD = tmv.tm_mday;
        timeMo = tmv.tm_mon + 1;
        timeY = tmv.tm_year + 1900;
        if (timeY < kTimeYearMin) // дата сборки старше диапазона - подтянуть
            timeY = kTimeYearMin;
        if (timeY > kTimeYearMax)
            timeY = kTimeYearMax;
    }
    sectionLabel(body, "Установить время");
    timeHVal = makeStepper(body, "Часы", timeH, 0, cbTimeStep, this);
    timeMVal = makeStepper(body, "Минуты", timeM, 2, cbTimeStep, this);
    sectionLabel(body, "Установить дату");
    timeDVal = makeStepper(body, "День", timeD, 4, cbTimeStep, this);
    timeMoVal = makeStepper(body, "Месяц", timeMo, 6, cbTimeStep, this);
    timeYVal = makeStepper(body, "Год", timeY, 8, cbTimeStep, this);
    lv_obj_set_width(timeYVal, 56); // 4 цифры не влезают в 44

    lv_obj_t *apply = lv_btn_create(body);
    HorizonTheme::styleButton(apply, true);
    lv_obj_set_width(apply, lv_pct(100));
    lv_obj_set_height(apply, 44);
    lv_obj_t *al = lv_label_create(apply);
    lv_label_set_text(al, "Применить");
    lv_obj_center(al);
    lv_obj_add_event_cb(apply, cbTimeApply, LV_EVENT_CLICKED, this);

    lv_obj_t *hint = lv_label_create(body);
    lv_label_set_text(hint, "Дата и время сохраняются и переживают перезагрузку; "
                            "после долгого выключения их подправит сеть.");
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint, lv_pct(100));
    lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
}

void HorizonUI::cbTimeStep(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    if (id == 0)
        self->timeH = (self->timeH + 23) % 24;
    else if (id == 1)
        self->timeH = (self->timeH + 1) % 24;
    else if (id == 2)
        self->timeM = (self->timeM + 59) % 60;
    else if (id == 3)
        self->timeM = (self->timeM + 1) % 60;
    else if (id == 4 || id == 5) {
        int dim = timeDaysIn(self->timeY, self->timeMo);
        self->timeD = id == 4 ? (self->timeD + dim - 2) % dim + 1 : self->timeD % dim + 1;
    } else if (id == 6)
        self->timeMo = (self->timeMo + 10) % 12 + 1;
    else if (id == 7)
        self->timeMo = self->timeMo % 12 + 1;
    else if (id == 8)
        self->timeY = self->timeY <= kTimeYearMin ? kTimeYearMax : self->timeY - 1;
    else if (id == 9)
        self->timeY = self->timeY >= kTimeYearMax ? kTimeYearMin : self->timeY + 1;
    else
        return;
    // Смена месяца/года может укоротить месяц - подтянуть день.
    if (id >= 6) {
        int dim = timeDaysIn(self->timeY, self->timeMo);
        if (self->timeD > dim) {
            self->timeD = dim;
            if (self->timeDVal && lv_obj_is_valid(self->timeDVal)) {
                char db[8];
                gsnprintf(db, sizeof(db), "%02d", self->timeD);
                lv_label_set_text(self->timeDVal, db);
            }
        }
    }
    char vb[8];
    lv_obj_t *lbl = nullptr;
    if (id < 2) {
        gsnprintf(vb, sizeof(vb), "%02d", self->timeH);
        lbl = self->timeHVal;
    } else if (id < 4) {
        gsnprintf(vb, sizeof(vb), "%02d", self->timeM);
        lbl = self->timeMVal;
    } else if (id < 6) {
        gsnprintf(vb, sizeof(vb), "%02d", self->timeD);
        lbl = self->timeDVal;
    } else if (id < 8) {
        gsnprintf(vb, sizeof(vb), "%02d", self->timeMo);
        lbl = self->timeMoVal;
    } else {
        gsnprintf(vb, sizeof(vb), "%04d", self->timeY);
        lbl = self->timeYVal;
    }
    if (lbl && lv_obj_is_valid(lbl))
        lv_label_set_text(lbl, vb);
}

void HorizonUI::cbTimeApply(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int32_t days = timeDaysSinceEpoch(self->timeY, self->timeMo, self->timeD);
    uint32_t epoch = (uint32_t)days * 86400 + (uint32_t)self->timeH * 3600 + (uint32_t)self->timeM * 60;
    self->view->setManualTime(epoch);
    // Пересобрать раздел через штатный вход: он удаляет старое содержимое
    // экрана/панели перед созданием новых виджетов. Прямой buildSetTime()
    // оставлял прежний body на месте и при каждом «Применить» дублировал UI.
    self->settingsOpen(SetSel::TIME);
    self->toast("Дата и время установлены");
}

// ---------------- настройки: звук ----------------

void HorizonUI::buildSetSound(void)
{
    // На планшете экран уже собран каркасом (шапка + левое меню): раздел
    // строится в правой панели. На 3.5" - по-прежнему полный экран.
    HorizonConfig &cfg = HorizonConfig::instance();

    lv_obj_t *body = setBody();
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    sectionLabel(body, "Режим");
    lv_obj_t *row = lv_obj_create(body);
    HorizonTheme::stylePanel(row);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 52);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(row, 8, LV_PART_MAIN);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = lv_label_create(row);
    lv_label_set_text(t, "Бесшумный режим");
    lv_obj_set_flex_grow(t, 1);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_t *sw = lv_switch_create(row);
    if (cfg.silent)
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cbSoundToggle, LV_EVENT_VALUE_CHANGED, this);

    sectionLabel(body, "Набор звуков");
    lv_obj_t *sounds = lv_dropdown_create(body);
    HorizonTheme::styleField(sounds);
    lv_obj_set_width(sounds, lv_pct(100));
    lv_dropdown_set_options(sounds, "Тройной\nДвойной\nОдиночный");
    lv_dropdown_set_selected(sounds, cfg.soundSet);
    styleDropdownList(sounds);
    lv_obj_add_event_cb(sounds, cbSoundSet, LV_EVENT_VALUE_CHANGED, this);

    sectionLabel(body, "Проверка");
    lv_obj_t *test = lv_btn_create(body);
    HorizonTheme::styleButton(test, false);
    lv_obj_set_width(test, lv_pct(100));
    lv_obj_set_height(test, 44);
    lv_obj_t *tl = lv_label_create(test);
    lv_label_set_text(tl, "Проверить звук");
    lv_obj_center(tl);
    lv_obj_add_event_cb(test, cbSoundTest, LV_EVENT_CLICKED, this);


}

void HorizonUI::cbSoundToggle(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    lv_obj_t *sw = (lv_obj_t *)lv_event_get_current_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    HorizonSound::instance().stop();
    HorizonConfig &cfg = HorizonConfig::instance();
    const bool previous = cfg.silent;
    cfg.silent = on;
    if (!cfg.save()) {
        cfg.silent = previous;
        if (previous)
            lv_obj_add_state(sw, LV_STATE_CHECKED);
        else
            lv_obj_remove_state(sw, LV_STATE_CHECKED);
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    self->toast(on ? "Бесшумный режим включён" : "Звук включён");
}

void HorizonUI::cbSoundSet(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    lv_obj_t *dropdown = (lv_obj_t *)lv_event_get_current_target(e);
    int id = (int)lv_dropdown_get_selected(dropdown);
    if (id < 0 || id > 2)
        return;
    HorizonSound::instance().stop();
    HorizonConfig &cfg = HorizonConfig::instance();
    const uint8_t previous = cfg.soundSet;
    cfg.soundSet = (uint8_t)id;
    if (!cfg.save()) {
        cfg.soundSet = previous;
        lv_dropdown_set_selected(dropdown, previous);
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    if (!cfg.silent)
        HorizonSound::instance().play(HorizonSound::MESSAGE); // сразу послушать
    // Список уже отражает выбор: не пересобирать экран из его события.
}

void HorizonUI::cbSoundTest(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (HorizonConfig::instance().silent) {
        self->toast("Сейчас бесшумный режим");
        return;
    }
    HorizonSound::instance().play(HorizonSound::MESSAGE);
}

// ---------------- настройки: каналы ----------------

void HorizonUI::buildSetChannels(void)
{
    // 3.5": раздел - отдельный экран (шапка + статусбар). На планшете экран
    // уже собран каркасом настроек, и этот блок не выполняется.
    if (!setTwoPane() && current != screenFor(SetSel::CHANNELS))
        openSetScreen(SetSel::CHANNELS, "Каналы чатов", "Выбери раздел");
    // На планшете экран уже собран каркасом (шапка + левое меню): раздел
    // строится в правой панели. На 3.5" - по-прежнему полный экран.
    HorizonConfig &cfg = HorizonConfig::instance();

    lv_obj_t *body = setBody();
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    struct ChRow {
        const char *title;
        uint8_t ch;
    };
    ChRow rows[3] = {
        {"Общий чат", cfg.generalCh},
        {"Чат подразделения", cfg.groupCh},
        {"Объявления", cfg.announceCh},
    };
    for (int i = 0; i < 3; i++) {
        char sub[64];
        gsnprintf(sub, sizeof(sub), "%s · %s", view->channelLabel(rows[i].ch),
                 view->channelIsLocked(rows[i].ch) ? "PSK" : "---");
        lv_obj_t *b = rowButton(body, rows[i].title, sub, i);
        // rowButton вешает cbRow (работает только на экране SETTINGS) -
        // переназначить на выбор канала.
        lv_obj_remove_event_cb(b, cbRow);
        lv_obj_add_event_cb(b, cbSetChannelPick, LV_EVENT_CLICKED, this);
    }

    lv_obj_t *hint = lv_label_create(body);
    lv_label_set_text(hint, "Закрытый чат: одинаковый ключ подразделения на всех приборах.");
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint, lv_pct(100));
    lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
}

void HorizonUI::cbSetChannelPick(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    if (id < 0 || id > 2)
        return;
    self->setDetailKind = (uint8_t)id;
    self->settingsOpen(SetSel::CHANNEL_DETAIL);
}

void HorizonUI::buildSetChannelDetail(void)
{
    HorizonConfig &cfg = HorizonConfig::instance();
    static const char *titles[3] = {"Общий чат - канал", "Чат подразделения - канал", "Объявления - канал"};
    // 3.5": раздел - отдельный экран (шапка по типу канала). На планшете
    // экран уже собран каркасом настроек, и этот блок не выполняется.
    if (!setTwoPane() && current != screenFor(SetSel::CHANNEL_DETAIL))
        openSetScreen(SetSel::CHANNEL_DETAIL, titles[setDetailKind > 2 ? 0 : setDetailKind], "Номер, имя и ключ");
    static const char *defaults[3] = {"GENERAL", "GROUP", "INFO"};
    uint8_t kind = setDetailKind > 2 ? 0 : setDetailKind;
    uint8_t cur = kind == 0 ? cfg.generalCh : (kind == 1 ? cfg.groupCh : cfg.announceCh);

    lv_obj_t *body = setBody(true);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    sectionLabel(body, "Номер канала");
    setDetailCh = channelDropdown(body, cur);
    char info[96];
    gsnprintf(info, sizeof(info), "Сейчас: %s %s", view->channelLabel(cur),
             view->channelIsLocked(cur) ? "PSK" : "---");
    lv_obj_t *ci = lv_label_create(body);
    lv_label_set_text(ci, info);
    lv_obj_set_style_text_font(ci, HorizonTheme::fontSmall(), LV_PART_MAIN);

    sectionLabel(body, "Имя канала в эфире");
    setDetailName = lv_textarea_create(body);
    HorizonTheme::styleField(setDetailName);
    lv_textarea_set_one_line(setDetailName, true);
    lv_textarea_set_max_length(setDetailName, 11);
    {
        const meshtastic_Channel *c = view->radioChannel(cur);
        lv_textarea_set_text(setDetailName,
                             (c && c->has_settings && c->settings.name[0]) ? c->settings.name : defaults[kind]);
    }
    lv_obj_set_width(setDetailName, lv_pct(100));
    lv_obj_set_height(setDetailName, 40);
    lv_obj_add_event_cb(setDetailName, cbInputFocus, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(setDetailName, cbInputFocus, LV_EVENT_DEFOCUSED, this);

    sectionLabel(body, "Ключ канала");
    setDetailKey = simpleKeyDropdown(body, currentKeyIndex(view, cur));
    if (hasCustomKey(view, cur)) {
        lv_obj_t *w = lv_label_create(body);
        lv_label_set_text(w, "На канале свой ключ. Он сохранится, пока вы явно не выберете другой.");
        lv_obj_set_style_text_font(w, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(w, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
    }

    // Компактно: кнопка по ширине содержимого у правого края панели, а не
    // полоса на весь экран. На планшете места по вертикали мало, и широкая
    // плашка «Применить» была самой громоздкой частью раздела.
    lv_obj_t *apply = lv_btn_create(setTwoPane() ? setContent : scr);
    HorizonTheme::styleButton(apply, true);
    setApplyBtn = apply;
    if (setTwoPane()) {
        // Планшет: узкая кнопка у правого края панели, а не плашка на всю
        // ширину - при 800x480 это было самой громоздкой частью раздела.
        lv_obj_set_size(apply, LV_SIZE_CONTENT, HorizonBoard::ui().rowH);
        lv_obj_set_style_pad_hor(apply, 4 * HorizonBoard::ui().pad, LV_PART_MAIN);
        lv_obj_align(apply, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    } else {
        lv_obj_set_size(apply, lv_pct(70), 40);
        lv_obj_align(apply, LV_ALIGN_BOTTOM_MID, 0, -8);
    }
    lv_obj_t *al = lv_label_create(apply);
    lv_label_set_text(al, "Применить");
    lv_obj_center(al);
    lv_obj_add_event_cb(apply, cbSetApplyChannelDetail, LV_EVENT_CLICKED, this);
}

void HorizonUI::cbSetApplyChannelDetail(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    HorizonConfig &cfg = HorizonConfig::instance();
    uint8_t kind = self->setDetailKind > 2 ? 0 : self->setDetailKind;
    uint8_t ch = self->setDetailCh ? (uint8_t)lv_dropdown_get_selected(self->setDetailCh) : 0;
    uint8_t o1 = kind == 0 ? cfg.groupCh : cfg.generalCh;
    uint8_t o2 = kind == 2 ? cfg.groupCh : cfg.announceCh;
    if (ch == o1 || ch == o2) {
        self->toast("Канал уже занят другим разделом");
        return;
    }
    if (kind != 0 && ch == 0) {
        self->toast("Канал 0 - только для общего чата");
        return;
    }
    const uint8_t oldGeneral = cfg.generalCh, oldGroup = cfg.groupCh, oldAnnounce = cfg.announceCh;
    if (kind == 0)
        cfg.generalCh = ch;
    else if (kind == 1)
        cfg.groupCh = ch;
    else
        cfg.announceCh = ch;
    if (!cfg.save()) {
        cfg.generalCh = oldGeneral;
        cfg.groupCh = oldGroup;
        cfg.announceCh = oldAnnounce;
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    self->view->refreshGroupContacts(); // смена локального слота сразу сбрасывает наблюдения

    const char *nm = self->setDetailName ? lv_textarea_get_text(self->setDetailName) : "";
    uint8_t key = self->setDetailKey ? (uint8_t)lv_dropdown_get_selected(self->setDetailKey) : 0xFF;
    if (key == kSimpleKeyCount)
        key = 0xFF; // «Не менять»: сохранить текущий PSK без пересоздания ключа
    // Что реально меняется на радио: сравнить с ТЕКУЩИМ состоянием целевого
    // канала ДО отправки. Перезагрузку спросим позже, на выходе из каналов.
    const meshtastic_Channel *rc = self->view->radioChannel(ch);
    char curName[12] = "";
    if (rc && rc->has_settings) {
        strncpy(curName, rc->settings.name, sizeof(curName) - 1);
        curName[sizeof(curName) - 1] = '\0';
    }
    const char *newName = (nm && *nm) ? nm : nullptr;
    bool nameChanged = newName && strcmp(newName, curName) != 0;
    bool keyChanged =
        (key != 0xFF) && (hasCustomKey(self->view, ch) || key != (uint8_t)currentKeyIndex(self->view, ch));
    if (nameChanged || keyChanged)
        self->channelsDirty = true;
    self->view->applyChannelSettings(ch, newName, key);
#ifdef HORIZON_PACKET_LINK
    self->toast("Канал отправлен");
#else
    self->toast("Канал отправлен на узел");
#endif
    // Назад к списку разделов: остальные правки - без лишних вопросов,
    // перезагрузку спросим один раз на выходе (см. cbBack).
    self->settingsOpen(SetSel::CHANNELS);
}

// ---------------- настройки: устройство ----------------

static int findRegionIndex(int code)
{
    for (uint8_t i = 0; i < kRegionCount; i++) {
        if (kRegions[i].code == code)
            return i;
    }
    return 0;
}

static int findPresetIndex(int code)
{
    for (uint8_t i = 0; i < kPresetCount; i++) {
        if (kPresets[i].code == code)
            return i;
    }
    return 0;
}

static int findRoleIndex(int code)
{
    for (uint8_t i = 0; i < kRoleCount; i++) {
        if (kRoles[i].code == code)
            return i;
    }
    return 0;
}

void HorizonUI::buildSetDevice(void)
{
    // 3.5": раздел - отдельный экран (шапка + статусбар). На планшете экран
    // уже собран каркасом настроек, и этот блок не выполняется.
    if (!setTwoPane() && current != screenFor(SetSel::DEVICE))
        openSetScreen(SetSel::DEVICE, "Устройство", "Настройки радио");
    // На планшете экран уже собран каркасом (шапка + левое меню): раздел
    // строится в правой панели. На 3.5" - по-прежнему полный экран.
#ifdef HORIZON_PACKET_LINK
#else
    addNavHeader(scr, "Устройство", "Настройки радиомодуля");
#endif

    lv_obj_t *body = setBody(true);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    // Дефолты при отсутствии данных от радио = дефолты прошивки (регион UNSET=0,
    // иначе свежая плата показывала бы «Россия (RU)» при молчащем эфире).
    int curRegion = 0, curPreset = 0, curHops = 3, curRole = 0;
    bool curTx = true;
    if (view->hasLoRaConfig()) {
        curRegion = (int)view->loraConfig().region;
        curPreset = (int)view->loraConfig().modem_preset;
        curHops = (int)view->loraConfig().hop_limit;
        curTx = view->loraConfig().tx_enabled;
    }
    if (view->hasDeviceConfig())
        curRole = (int)view->deviceConfig().role;

    sectionLabel(body, "Регион LoRa");
    setRegion = lv_dropdown_create(body);
    HorizonTheme::styleField(setRegion);
    {
        char opts[256] = "";
        for (uint8_t i = 0; i < kRegionCount; i++) {
            strcat(opts, kRegions[i].name);
            if (i + 1 < kRegionCount)
                strcat(opts, "\n");
        }
        lv_dropdown_set_options(setRegion, opts);
    }
    lv_dropdown_set_selected(setRegion, findRegionIndex(curRegion));
    lv_obj_set_width(setRegion, lv_pct(100));
    styleDropdownList(setRegion);

    sectionLabel(body, "Модем-пресет");
    setPreset = lv_dropdown_create(body);
    HorizonTheme::styleField(setPreset);
    {
        char opts[256] = "";
        for (uint8_t i = 0; i < kPresetCount; i++) {
            strcat(opts, kPresets[i].name);
            if (i + 1 < kPresetCount)
                strcat(opts, "\n");
        }
        lv_dropdown_set_options(setPreset, opts);
    }
    lv_dropdown_set_selected(setPreset, findPresetIndex(curPreset));
    lv_obj_set_width(setPreset, lv_pct(100));
    styleDropdownList(setPreset);

    sectionLabel(body, "Хопы (дальность)");
    setHops = lv_dropdown_create(body);
    HorizonTheme::styleField(setHops);
    lv_dropdown_set_options(setHops, "1\n2\n3\n4\n5\n6\n7");
    lv_dropdown_set_selected(setHops, curHops >= 1 && curHops <= 7 ? curHops - 1 : 2);
    lv_obj_set_width(setHops, lv_pct(100));
    styleDropdownList(setHops);

    sectionLabel(body, "Роль устройства");
    setRole = lv_dropdown_create(body);
    HorizonTheme::styleField(setRole);
    {
        char opts[160] = "";
        for (uint8_t i = 0; i < kRoleCount; i++) {
            strcat(opts, kRoles[i].name);
            if (i + 1 < kRoleCount)
                strcat(opts, "\n");
        }
        lv_dropdown_set_options(setRole, opts);
    }
    lv_dropdown_set_selected(setRole, findRoleIndex(curRole));
    lv_obj_set_width(setRole, lv_pct(100));
    styleDropdownList(setRole);

    // Передача в эфир (радиомолчание)
    lv_obj_t *txrow = lv_obj_create(body);
    HorizonTheme::stylePanel(txrow);
    lv_obj_set_width(txrow, lv_pct(100));
    lv_obj_set_height(txrow, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(txrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(txrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(txrow, 8, LV_PART_MAIN);
    lv_obj_remove_flag(txrow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *txl = lv_label_create(txrow);
    lv_label_set_text(txl, "Передача в эфир");
    setTx = lv_switch_create(txrow);
    if (curTx)
        lv_obj_add_state(setTx, LV_STATE_CHECKED);

    lv_obj_t *hint = lv_label_create(body);
    lv_label_set_text(hint, "Выкл. передача = радиомолчание:\nприбор только слушает эфир.");
    lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
    lv_obj_t *apply = lv_btn_create(setTwoPane() ? setContent : scr);
    HorizonTheme::styleButton(apply, true);
    setApplyBtn = apply;
    if (setTwoPane()) {
        // Планшет: узкая кнопка у правого края панели, а не плашка на всю
        // ширину - при 800x480 это было самой громоздкой частью раздела.
        lv_obj_set_size(apply, LV_SIZE_CONTENT, HorizonBoard::ui().rowH);
        lv_obj_set_style_pad_hor(apply, 4 * HorizonBoard::ui().pad, LV_PART_MAIN);
        lv_obj_align(apply, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    } else {
        lv_obj_set_size(apply, lv_pct(70), 40);
        lv_obj_align(apply, LV_ALIGN_BOTTOM_MID, 0, -8);
    }
    lv_obj_t *al = lv_label_create(apply);
    lv_label_set_text(al, "Применить");
    lv_obj_center(al);
    lv_obj_add_event_cb(apply, cbSetApplyDevice, LV_EVENT_CLICKED, this);
}

void HorizonUI::cbSetApplyDevice(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int region = kRegions[lv_dropdown_get_selected(self->setRegion)].code;
    int preset = kPresets[lv_dropdown_get_selected(self->setPreset)].code;
    uint32_t hops = (uint32_t)lv_dropdown_get_selected(self->setHops) + 1;
    int role = kRoles[lv_dropdown_get_selected(self->setRole)].code;
    bool tx = lv_obj_has_state(self->setTx, LV_STATE_CHECKED);
    self->view->applyLoRaConfig(region, preset, hops, tx);
    self->view->applyDeviceRole(role);
#ifdef HORIZON_PACKET_LINK
    self->toast("Настройки отправлены");
#else
    self->toast("Настройки отправлены на узел");
#endif
#ifdef HORIZON_PACKET_LINK
    self->askConfirm("Перезагрузить прибор для применения?", "Да", [self]() {
#else
    self->askConfirm("Перезагрузить радиомодуль для применения?", "Да", [self]() {
#endif
        self->view->rebootNode();
#ifdef HORIZON_PACKET_LINK
        self->toast("Прибор перезагружается...");
#else
        self->toast("Узел перезагружается...");
#endif
    });
}

// ---------------- настройки: экран ----------------

void HorizonUI::buildSetDisplay(void)
{
    // На планшете экран уже собран каркасом (шапка + левое меню): раздел
    // строится в правой панели. На 3.5" - по-прежнему полный экран.
    HorizonConfig &cfg = HorizonConfig::instance();
    displayDirty = false;

    lv_obj_t *body = setBody();

    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    buildLanguageControl(body);

    sectionLabel(body, "Яркость экрана");
#if defined(HORIZON_PANEL_50) && !defined(HORIZON_STC_PWM_DIMMING)
    lv_obj_t *quietHint = lv_label_create(body);
    lv_label_set_text(quietHint, "Тихое затемнение изображения. Подсветка работает на полной мощности.");
    lv_obj_set_width(quietHint, lv_pct(100));
    lv_label_set_long_mode(quietHint, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(quietHint, HorizonTheme::fontSmall(), LV_PART_MAIN);
#endif
    setBrightness = lv_slider_create(body);
    lv_slider_set_range(setBrightness, 20, 255);
    lv_slider_set_value(setBrightness, cfg.brightness, LV_ANIM_OFF);
    lv_obj_set_width(setBrightness, lv_pct(100));
    lv_obj_set_style_bg_color(setBrightness, gmColor(HorizonTheme::current().panel), LV_PART_MAIN);
    lv_obj_set_style_bg_color(setBrightness, gmColor(HorizonTheme::current().accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(setBrightness, gmColor(HorizonTheme::current().accent), LV_PART_KNOB);
    lv_obj_add_event_cb(setBrightness, cbBrightness, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(setBrightness, cbSetApplyDisplay, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(setBrightness, cbSetApplyDisplay, LV_EVENT_PRESS_LOST, this);
    setBrightnessVal = lv_label_create(body);
    lv_label_set_text_fmt(setBrightnessVal, "%u%%", (unsigned)(cfg.brightness * 100 / 255));
    lv_obj_set_style_text_font(setBrightnessVal, HorizonTheme::fontSmall(), LV_PART_MAIN);

    sectionLabel(body, "Таймаут экрана");
    setTimeout = lv_dropdown_create(body);
    HorizonTheme::styleField(setTimeout);
    {
        char opts[128] = "";
        for (uint8_t i = 0; i < kTimeoutCount; i++) {
            strcat(opts, kTimeouts[i].name);
            if (i + 1 < kTimeoutCount)
                strcat(opts, "\n");
        }
        lv_dropdown_set_options(setTimeout, opts);
    }
    {
        int sel = 2;
        for (uint8_t i = 0; i < kTimeoutCount; i++) {
            if (kTimeouts[i].seconds == cfg.timeoutSec) {
                sel = i;
                break;
            }
        }
        lv_dropdown_set_selected(setTimeout, sel);
    }
    lv_obj_set_width(setTimeout, lv_pct(100));
    styleDropdownList(setTimeout);
    lv_obj_add_event_cb(setTimeout, cbSetApplyDisplay, LV_EVENT_VALUE_CHANGED, this);

    sectionLabel(body, "Тема");
    setTheme = lv_dropdown_create(body);
    HorizonTheme::styleField(setTheme);
    std::string themeOptions;
    const auto themeCount = displayThemeCount();
    for (uint8_t i = 0; i < themeCount; ++i) {
        if (i) themeOptions += '\n';
        themeOptions += displayThemeName(i);
    }
    lv_dropdown_set_options(setTheme, themeOptions.c_str());
    const uint8_t selectedTheme = HorizonProfileRuntime::active() ? cfg.profileTheme : cfg.theme;
    lv_dropdown_set_selected(setTheme, selectedTheme < themeCount ? selectedTheme : 0);
    lv_obj_add_event_cb(setTheme, cbThemeChanged, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_set_width(setTheme, lv_pct(100));
    styleDropdownList(setTheme);

    // Ориентация - ТОЛЬКО у 3.5". На 5"/7" книжной нет: RGB-панель с кадром
    // в PSRAM, поворот ломает тайминги шины, а у 7.0" экран физически шире,
    // чем выше (см. horizonIsPortrait в HorizonView.cpp). Не показываем пункт
    // вовсе, чтобы нельзя было выбрать заведомо нерабочий режим.
#if !HORIZON_PANEL_RGB
    sectionLabel(body, "Ориентация");
    setOrientation = lv_dropdown_create(body);
    HorizonTheme::styleField(setOrientation);
    lv_dropdown_set_options(setOrientation, "Альбомная\nКнижная");
    lv_dropdown_set_selected(setOrientation, cfg.orientation);
    lv_obj_set_width(setOrientation, lv_pct(100));
    styleDropdownList(setOrientation);
    lv_obj_add_event_cb(setOrientation, cbSetApplyDisplay, LV_EVENT_VALUE_CHANGED, this);
#endif

#if !HORIZON_PANEL_RGB
    lv_obj_t *hint = lv_label_create(body);
    lv_label_set_text(hint, "Ориентация применится после перезагрузки прибора.");
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP); // без переноса вылезал скроллбар
    lv_obj_set_width(hint, lv_pct(100));
    lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
#endif

    // Изменения применяются на месте; отдельной кнопки применения нет.

}

void HorizonUI::cbBrightness(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int v = lv_slider_get_value(self->setBrightness);
    HorizonConfig::instance().brightness = (uint8_t)v;
    self->displayDirty = true;
    if (self->setBrightnessVal && lv_obj_is_valid(self->setBrightnessVal))
        lv_label_set_text_fmt(self->setBrightnessVal, "%u%%", (unsigned)(v * 100 / 255));
    DisplayDriver *dd = self->view->getDisplayDriver();
    if (dd)
        dd->setBrightness((uint8_t)v);
}

void HorizonUI::cbThemeChanged(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    lv_obj_t *dropdown = (lv_obj_t *)lv_event_get_current_target(e);
    HorizonConfig &cfg = HorizonConfig::instance();
    const uint8_t previousAppearance = cfg.theme;
    const HorizonPalette previousPalette = HorizonTheme::current();
    uint8_t &activeTheme = HorizonProfileRuntime::active() ? cfg.profileTheme : cfg.theme;
    const uint8_t previous = activeTheme;
    const uint32_t selected = lv_dropdown_get_selected(dropdown);
    if (selected >= displayThemeCount() || selected == previous) return;
    activeTheme = static_cast<uint8_t>(selected);
    if (!cfg.save()) {
        activeTheme = previous;
        lv_dropdown_set_selected(dropdown, previous);
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    self->displayDirty = false;
    HorizonTheme::recolorTree(self->scr, previousPalette, previousAppearance);
    if (auto *list = lv_dropdown_get_list(dropdown))
        HorizonTheme::recolorTree(list, previousPalette, previousAppearance);
}

void HorizonUI::cbSetApplyDisplay(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    HorizonConfig &cfg = HorizonConfig::instance();
    lv_obj_t *target = (lv_obj_t *)lv_event_get_current_target(e);
#if !HORIZON_PANEL_RGB
    if (target == self->setOrientation) {
        const uint8_t oldOrient = cfg.orientation;
        const uint8_t requested = (uint8_t)lv_dropdown_get_selected(target);
        if (requested == oldOrient) return;
        // Вернуть dropdown сразу: окно подтверждения может пережить форму.
        lv_dropdown_set_selected(target, oldOrient);
        self->askConfirm("Перезагрузить прибор для смены ориентации?", "Да", [self, requested, oldOrient]() {
            HorizonConfig &c = HorizonConfig::instance();
            c.orientation = requested;
            if (!c.save()) {
                c.orientation = oldOrient;
                self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
                return;
            }
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
            self->view->batteryStats().save();
            delay(300);
            ESP.restart();
#else
            self->toast("Перезапусти приложение");
#endif
        });
        return;
    }
#endif
    const uint16_t previous = cfg.timeoutSec;
    if (target == self->setTimeout) {
        const uint32_t selected = lv_dropdown_get_selected(target);
        if (selected >= kTimeoutCount) return;
        cfg.timeoutSec = (uint16_t)kTimeouts[selected].seconds;
    } else if (target != self->setBrightness) {
        return;
    }
    if (!self->displayDirty && cfg.timeoutSec == previous) return;
    if (!cfg.save()) {
        cfg.timeoutSec = previous;
        if (target == self->setTimeout) {
            for (uint8_t i=0; i<kTimeoutCount; ++i)
                if (kTimeouts[i].seconds == previous) lv_dropdown_set_selected(target, i);
        }
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    self->displayDirty = false;
    // Яркость уже применена cbBrightness. Наш сон читает cfg.timeoutSec.
    // Не трогать повторно драйвер, не пересоздавать экран и не играть звук.
}

// ---------------- настройки: батарея ----------------

void HorizonUI::refreshVbatInfo(int scale)
{
    (void)scale;
    if (!setVbatInfo || !lv_obj_is_valid(setVbatInfo))
        return;
    if (view->fuelPresent()) {
        const GmBatteryStats &bs = view->batteryStats();
        const int pct = view->fuelPercent();
        const int mv = view->batteryMv();
        if (pct < 0 || mv < 0) {
            lv_label_set_text(setVbatInfo, "MAX17048 обнаружен, но SOC/напряжение сейчас недоступны. Проверьте соединение J13.");
            return;
        }
        const int remaining = bs.remainingMinutes(pct, view->batteryRateKnown(), view->batteryRate());
        using State = GmBatteryStats::State;
        const char *status = gmTr("Пауза · разряд не подтверждён");
        switch (bs.state()) {
        case State::UsbHost: status = gmTr("Пауза · USB подключён к ПК"); break;
        case State::Charging: status = gmTr("Пауза · идёт зарядка по датчику"); break;
        case State::Discharging: status = gmTr("Разряд по датчику"); break;
        case State::Paused: break;
        }
        char session[32], last[32], estimate[64], lastInfo[128];
        auto duration = [](uint32_t sec, char *out, size_t cap) {
            gsnprintf(out, cap, "%lu ч %02lu мин", (unsigned long)(sec / 3600),
                      (unsigned long)((sec % 3600) / 60));
        };
        duration(bs.sessionSeconds, session, sizeof(session));
        duration(bs.lastSessionSeconds, last, sizeof(last));
        if (bs.sessions) {
            gsnprintf(lastInfo, sizeof(lastInfo), "Последний разряд: %s · %d%% → %d%%%s",
                      last, bs.lastSessionStartPct, bs.lastSessionEndPct,
                      bs.lastSessionIncomplete ? " · прерван" : "");
        } else {
            gsnprintf(lastInfo, sizeof(lastInfo), "Завершённых сессий пока нет");
        }
        if (remaining >= 0)
            gsnprintf(estimate, sizeof(estimate), "%d ч %02d мин", remaining / 60, remaining % 60);
        else
            gsnprintf(estimate, sizeof(estimate), "пока недостаточно данных");
        char text[512];
        if (bs.sessionActive) {
            gsnprintf(text, sizeof(text),
                "%s\nЗаряд: %d%% · %d.%02d В\nРабота от батареи: %s\nОсталось до 10%%: %s\nСессия: %d%% → %d%% · %d–%d мВ\nВсего разрядов: %lu ч %02lu мин",
                status, pct, mv / 1000, (mv % 1000) / 10, session, estimate,
                bs.sessionStartPct, bs.sessionEndPct, bs.sessionMinMv, bs.sessionMaxMv,
                (unsigned long)(bs.dischargeSeconds / 3600),
                (unsigned long)((bs.dischargeSeconds % 3600) / 60));
        } else {
            gsnprintf(text, sizeof(text),
                "%s\nЗаряд: %d%% · %d.%02d В\nРабота от батареи: %s\nПрогноз: %s\n%s\nСессий: %lu · всего разряд: %lu ч %02lu мин",
                status, pct, mv / 1000, (mv % 1000) / 10, session, estimate, lastInfo,
                (unsigned long)bs.sessions, (unsigned long)(bs.dischargeSeconds / 3600),
                (unsigned long)((bs.dischargeSeconds % 3600) / 60));
        }
        if (bs.persistenceBlocked || bs.saveFailed) {
            const size_t used = strlen(text);
            gsnprintf(text + used, sizeof(text) - used, "\n%s", gmTr("Статистика батареи не сохранена"));
        }
        // Already translated. Avoid a second pass through the 256-byte format buffer.
        (lv_label_set_text)(setVbatInfo, text);
        return;
    }
    int raw = view->batteryRawMv();
    if (raw < 0) {
        lv_label_set_text(setVbatInfo, "MAX17048 не обнаружен. Проверьте J13, питание и I2C.");
        return;
    }
    int mv = raw * 2 * scale / 1000;
    lv_label_set_text_fmt(setVbatInfo, "Замер: %d.%02d В (GPIO%d)", mv / 1000, (mv % 1000) / 10,
                          view->batteryPin());
}

void HorizonUI::buildSetBattery(void)
{
    // 3.5": раздел - отдельный экран (шапка + статусбар). На планшете экран
    // уже собран каркасом настроек, и этот блок не выполняется.
    if (!setTwoPane() && current != screenFor(SetSel::BATTERY))
        openSetScreen(SetSel::BATTERY, "Батарея", "Автономность и состояние");
    // На планшете экран уже собран каркасом (шапка + левое меню): раздел
    // строится в правой панели. На 3.5" - по-прежнему полный экран.
    HorizonConfig &cfg = HorizonConfig::instance();

    lv_obj_t *body = setBody(true);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    if (view->fuelPresent() || view->batteryRawMv() < 0) {
        sectionLabel(body, "Монитор аккумулятора");
        setVbatInfo = lv_label_create(body);
        lv_label_set_long_mode(setVbatInfo, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(setVbatInfo, lv_pct(100));
        lv_obj_set_style_text_font(setVbatInfo, HorizonTheme::fontMedium(), LV_PART_MAIN);
        refreshVbatInfo(cfg.vbatScale);
        sectionLabel(body, "Оценка автономности");
        lv_obj_t *hint = lv_label_create(body);
        lv_label_set_text(hint, "MAX17048 оценивает разряд по снижению заряда. Сетевая зарядка по USB может не определяться. Время выключения не учитывается.");
        lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(hint, lv_pct(100));
        lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);

        lv_obj_t *reset = lv_btn_create(setTwoPane() ? setContent : scr);
        HorizonTheme::styleButton(reset, false);
        lv_obj_set_size(reset, setTwoPane() ? LV_SIZE_CONTENT : lv_pct(85), setTwoPane() ? HorizonBoard::ui().rowH : 40);
        lv_obj_align(reset, setTwoPane() ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_MID, 0, setTwoPane() ? 0 : -8);
        lv_obj_t *label = lv_label_create(reset);
        lv_label_set_text(label, "Сбросить время");
        lv_obj_center(label);
        lv_obj_add_event_cb(reset, cbResetBatteryRuntime, LV_EVENT_CLICKED, this);
        return;
    }

    sectionLabel(body, "Замер делителя");
    setVbatInfo = lv_label_create(body);
    lv_label_set_long_mode(setVbatInfo, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(setVbatInfo, lv_pct(100));
    lv_obj_set_style_text_font(setVbatInfo, HorizonTheme::fontMedium(), LV_PART_MAIN);
    refreshVbatInfo(cfg.vbatScale);

    sectionLabel(body, "Калибровка");
    setVbatScale = lv_slider_create(body);
    lv_slider_set_range(setVbatScale, 900, 1100);
    lv_slider_set_value(setVbatScale, cfg.vbatScale, LV_ANIM_OFF);
    lv_obj_set_width(setVbatScale, lv_pct(100));
    lv_obj_set_style_bg_color(setVbatScale, gmColor(HorizonTheme::current().panel), LV_PART_MAIN);
    lv_obj_set_style_bg_color(setVbatScale, gmColor(HorizonTheme::current().accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(setVbatScale, gmColor(HorizonTheme::current().accent), LV_PART_KNOB);
    lv_obj_add_event_cb(setVbatScale, cbVbatScale, LV_EVENT_VALUE_CHANGED, this);

    lv_obj_t *hint = lv_label_create(body);
    lv_label_set_text(hint, "Замерьте батарею мультиметром, подгоните ползунок под его показания и нажмите Применить.");
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint, lv_pct(100));
    lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
    lv_obj_t *apply = lv_btn_create(setTwoPane() ? setContent : scr);
    HorizonTheme::styleButton(apply, true);
    setApplyBtn = apply;
    if (setTwoPane()) {
        // Планшет: узкая кнопка у правого края панели, а не плашка на всю
        // ширину - при 800x480 это было самой громоздкой частью раздела.
        lv_obj_set_size(apply, LV_SIZE_CONTENT, HorizonBoard::ui().rowH);
        lv_obj_set_style_pad_hor(apply, 4 * HorizonBoard::ui().pad, LV_PART_MAIN);
        lv_obj_align(apply, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    } else {
        lv_obj_set_size(apply, lv_pct(70), 40);
        lv_obj_align(apply, LV_ALIGN_BOTTOM_MID, 0, -8);
    }
    lv_obj_t *al = lv_label_create(apply);
    lv_label_set_text(al, "Применить");
    lv_obj_center(al);
    lv_obj_add_event_cb(apply, cbSetApplyBattery, LV_EVENT_CLICKED, this);
}

void HorizonUI::cbResetBatteryRuntime(lv_event_t *e)
{
    auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(e));
    self->askConfirm("Обнулить время текущего разряда? Общая статистика сохранится.", "Сбросить", [self]() {
        if (!self->view->batteryStats().resetRuntime()) {
            self->toast("Не удалось сбросить время");
            return;
        }
        self->refreshVbatInfo(HorizonConfig::instance().vbatScale);
        self->toast("Время работы сброшено");
    });
}

void HorizonUI::cbVbatScale(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (self->setVbatScale)
        self->refreshVbatInfo(lv_slider_get_value(self->setVbatScale));
}

void HorizonUI::cbSetApplyBattery(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    HorizonConfig &cfg = HorizonConfig::instance();
    const uint16_t previous = cfg.vbatScale;
    if (self->setVbatScale) {
        int v = lv_slider_get_value(self->setVbatScale);
        if (v < 800)
            v = 800;
        if (v > 1200)
            v = 1200;
        cfg.vbatScale = (uint16_t)v;
    }
    if (!cfg.save()) {
        cfg.vbatScale = previous;
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    self->toast("Калибровка сохранена");
    self->showMaster();
}

void HorizonUI::cbRebootNow(lv_event_t *e)
{
    (void)e;
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
    ESP.restart();
#endif
}

// ---------------- настройки: PIN ----------------

void HorizonUI::buildSetPin(void)
{
    // 3.5": раздел - отдельный экран (шапка + статусбар). На планшете экран
    // уже собран каркасом настроек, и этот блок не выполняется.
    if (!setTwoPane() && current != screenFor(SetSel::PIN))
        openSetScreen(SetSel::PIN, "Мастер-пароль", "PIN для досье и сброса");
    lv_obj_t *body = setBody(true);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    auto pinField = [&](const char *label, uint8_t limit) {
        sectionLabel(body, label);
        auto *field = lv_textarea_create(body);
        HorizonTheme::styleField(field);
        lv_textarea_set_one_line(field, true);
        lv_textarea_set_password_mode(field, true);
        lv_textarea_set_password_show_time(field, 0);
        lv_textarea_set_max_length(field, limit);
        lv_textarea_set_accepted_chars(field, "0123456789");
        lv_textarea_set_cursor_click_pos(field, false);
        lv_obj_remove_flag(field, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_size(field, lv_pct(100), 40);
        lv_obj_add_event_cb(field, cbMasterPinField, LV_EVENT_SHORT_CLICKED, this);
        return field;
    };
    pinOld = pinField("Старый PIN", 8);
    pinNew1 = pinField("Новый PIN (4 цифры)", 4);
    pinNew2 = pinField("Новый PIN ещё раз", 4);

    // Мастер-PIN не запирает ничего сам по себе: он открывает Мастер,
    // досье и сбросы. Отдельный запор экрана - в разделе «Запор экрана».
    lv_obj_t *hint = lv_label_create(body);
    lv_label_set_text(hint, "Заводской PIN: 0000.\nНовый PIN - ровно 4 цифры.\n"
                            "Блокировка при простое — в разделе «Безопасность».");
    lv_obj_set_style_text_font(hint, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
    lv_obj_t *apply = lv_btn_create(setTwoPane() ? setContent : scr);
    HorizonTheme::styleButton(apply, true);
    setApplyBtn = apply;
    if (setTwoPane()) {
        // Планшет: узкая кнопка у правого края панели, а не плашка на всю
        // ширину - при 800x480 это было самой громоздкой частью раздела.
        lv_obj_set_size(apply, LV_SIZE_CONTENT, HorizonBoard::ui().rowH);
        lv_obj_set_style_pad_hor(apply, 4 * HorizonBoard::ui().pad, LV_PART_MAIN);
        lv_obj_align(apply, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    } else {
        lv_obj_set_size(apply, lv_pct(70), 40);
        lv_obj_align(apply, LV_ALIGN_BOTTOM_MID, 0, -8);
    }
    lv_obj_t *al = lv_label_create(apply);
    lv_label_set_text(al, "Сменить PIN");
    lv_obj_center(al);
    lv_obj_add_event_cb(apply, cbSetApplyPin, LV_EVENT_CLICKED, this);
}

void HorizonUI::cbMasterPinField(lv_event_t *e)
{
    auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(e));
    auto *field = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
    if (!field || (field != self->pinOld && field != self->pinNew1 && field != self->pinNew2))
        return;
    // Only an accepted entry replaces the masked field. Cancel keeps the previous value.
    auto fill = [field](const std::string &value) {
        if (lv_obj_is_valid(field))
            lv_textarea_set_text(field, value.c_str());
    };
    if (field == self->pinOld) {
        // Master only, including existing 5–8 digit codes and the failed-attempt cooldown.
        self->askPin("Старый PIN", nullptr, false, fill);
    } else {
        self->askPinEntry(field == self->pinNew1 ? "Новый PIN (4 цифры)" : "Повторите PIN", fill);
    }
}

void HorizonUI::cbSetApplyPin(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    const char *o = self->pinOld ? lv_textarea_get_text(self->pinOld) : "";
    const char *n1 = self->pinNew1 ? lv_textarea_get_text(self->pinNew1) : "";
    const char *n2 = self->pinNew2 ? lv_textarea_get_text(self->pinNew2) : "";
    HorizonConfig &cfg = HorizonConfig::instance();
    if (!cfg.checkPin(o)) {
        self->toast("Старый PIN неверный");
        return;
    }
    // Новый мастер-PIN - ровно 4 цифры, как и PIN пользователя: два разных
    // правила длины в одном приборе только путают владельца.
    size_t len = strlen(n1);
    if (len != 4) {
        self->toast("PIN: ровно 4 цифры");
        return;
    }
    for (size_t i = 0; i < len; i++) {
        if (!isdigit((unsigned char)n1[i])) {
            self->toast("PIN: только цифры");
            return;
        }
    }
    if (strcmp(n1, n2)) {
        self->toast("PIN не совпадают");
        return;
    }
    char oldPin[sizeof(cfg.masterPin)];
    memcpy(oldPin, cfg.masterPin, sizeof(oldPin));
    cfg.setPin(n1);
    if (!cfg.save()) {
        memcpy(cfg.masterPin, oldPin, sizeof(oldPin));
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    self->toast("PIN изменён");
    self->showMaster();
}

void HorizonUI::buildSetLock(void)
{
    // 3.5": раздел - отдельный экран (шапка + статусбар). На планшете экран
    // уже собран каркасом настроек, и этот блок не выполняется.
    if (!setTwoPane() && current != screenFor(SetSel::LOCK))
        openSetScreen(SetSel::LOCK, "Безопасность", "PIN и таймаут блокировки");
    lv_obj_t *body = setBody();
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    HorizonConfig &cfg = HorizonConfig::instance();

    if (cfg.userPin[0]) {
        lv_obj_t *row = lv_obj_create(body);
        HorizonTheme::stylePanel(row);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_height(row, 38);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(row, 8, LV_PART_MAIN);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *tl = lv_label_create(row);
        lv_label_set_text(tl, "Блокировать при простое");
        lv_obj_t *sw = lv_switch_create(row);
        if (cfg.lockEnabled)
            lv_obj_add_state(sw, LV_STATE_CHECKED);
        lv_obj_add_event_cb(sw, cbLockToggle, LV_EVENT_VALUE_CHANGED, this);

        lockTimeoutControls = lv_obj_create(body);
        lv_obj_remove_style_all(lockTimeoutControls);
        lv_obj_set_size(lockTimeoutControls, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(lockTimeoutControls, LV_FLEX_FLOW_COLUMN);
        if (!cfg.lockEnabled) lv_obj_add_flag(lockTimeoutControls, LV_OBJ_FLAG_HIDDEN);
        sectionLabel(lockTimeoutControls, "Таймаут блокировки");
        static const uint16_t kSteps[] = {60, 120, 300, 600, 1800};
        lv_obj_t *timeout = lv_dropdown_create(lockTimeoutControls);
        HorizonTheme::styleField(timeout);
        lv_obj_set_width(timeout, lv_pct(100));
        lv_dropdown_set_options(timeout, "1 мин\n2 мин\n5 мин\n10 мин\n30 мин");
        for (uint8_t i = 0; i < 5; ++i)
            if (cfg.lockTimeoutSec == kSteps[i]) lv_dropdown_set_selected(timeout, i);
        styleDropdownList(timeout);
        lv_obj_add_event_cb(timeout, cbLockTimeout, LV_EVENT_VALUE_CHANGED, this);
    }

    sectionLabel(body, "PIN пользователя");
    lv_obj_t *setBtn = lv_btn_create(body);
    HorizonTheme::styleButton(setBtn, true);
    lv_obj_set_width(setBtn, lv_pct(100));
    lv_obj_set_height(setBtn, 44);
    lv_obj_t *sl = lv_label_create(setBtn);
    lv_label_set_text(sl, cfg.userPin[0] ? "Поменять PIN" : "Установить PIN");
    lv_obj_center(sl);
    lv_obj_add_event_cb(setBtn, cbLockSetPin, LV_EVENT_CLICKED, this);

    if (cfg.userPin[0]) {
        lv_obj_t *clearBtn = lv_btn_create(body);
        HorizonTheme::styleDangerButton(clearBtn);
        lv_obj_set_width(clearBtn, lv_pct(100));
        lv_obj_set_height(clearBtn, 44);
        lv_obj_t *cl = lv_label_create(clearBtn);
        lv_label_set_text(cl, "Удалить PIN");
        lv_obj_center(cl);
        lv_obj_add_event_cb(clearBtn, cbLockClearPin, LV_EVENT_CLICKED, this);
    }

}

void HorizonUI::cbLockToggle(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    lv_obj_t *sw = (lv_obj_t *)lv_event_get_current_target(e);
    HorizonConfig &cfg = HorizonConfig::instance();
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (on && !cfg.userPin[0]) {
        lv_obj_remove_state(sw, LV_STATE_CHECKED);
        return;
    }
    const bool previous = cfg.lockEnabled;
    cfg.lockEnabled = on;
    if (!cfg.save()) {
        cfg.lockEnabled = previous;
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        if (previous)
            lv_obj_add_state(sw, LV_STATE_CHECKED);
        else
            lv_obj_remove_state(sw, LV_STATE_CHECKED);
        return;
    }
    self->lastTouchMs = nowMs();
    if (self->lockTimeoutControls && lv_obj_is_valid(self->lockTimeoutControls)) {
        if (on) lv_obj_remove_flag(self->lockTimeoutControls, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(self->lockTimeoutControls, LV_OBJ_FLAG_HIDDEN);
    }
}

void HorizonUI::cbLockTimeout(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    lv_obj_t *dropdown = (lv_obj_t *)lv_event_get_current_target(e);
    static const uint16_t steps[] = {60, 120, 300, 600, 1800};
    const uint32_t index = lv_dropdown_get_selected(dropdown);
    if (index >= 5) return;
    const int sec = steps[index];
    HorizonConfig &cfg = HorizonConfig::instance();
    const uint16_t previous = cfg.lockTimeoutSec;
    cfg.lockTimeoutSec = HorizonSecurity::normalizeLockTimeout(sec);
    if (!cfg.save()) {
        cfg.lockTimeoutSec = previous;
        for (uint8_t i = 0; i < 5; ++i)
            if (steps[i] == previous) lv_dropdown_set_selected(dropdown, i);
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    // Не пересоздавать панель при выборе таймаута.
}

void HorizonUI::setUserPin(std::function<void()> onSaved)
{
    const auto enterPin = [this, onSaved]() {
        askPinEntry("Новый PIN (4 цифры)", [this, onSaved](std::string value) {
            askPinEntry("Повторите PIN", [this, onSaved, value](std::string repeated) {
                if (value != repeated || !HorizonSecurity::validFourDigitPin(value.c_str())) {
                    toast("PIN не совпадают");
                    return;
                }
                auto &cfg = HorizonConfig::instance();
                char previous[sizeof(cfg.userPin)];
                memcpy(previous, cfg.userPin, sizeof(previous));
                cfg.setUserPin(value.c_str());
                if (!cfg.save()) {
                    memcpy(cfg.userPin, previous, sizeof(previous));
                    toast("PIN не сохранён");
                    return;
                }
                lastTouchMs = nowMs();
                if (onSaved) onSaved();
            });
        });
    };
    const auto &cfg = HorizonConfig::instance();
    if (cfg.userPin[0])
        askPin("Введите PIN", enterPin, true);
    else if (cfg.masterPin[0])
        askPin("Введите PIN", enterPin);
    else if (!cfg.loadFailed())
        enterPin();
}

void HorizonUI::cbLockSetPin(lv_event_t *e)
{
    auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(e));
    self->setUserPin([self]() { self->settingsOpen(SetSel::LOCK); });
}

void HorizonUI::cbLockClearPin(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->askPin("Введите PIN", [self]() {
        self->askConfirm("Удалить PIN и отключить блокировку при простое?", "Удалить", [self]() {
            HorizonConfig &cfg = HorizonConfig::instance();
            char previous[sizeof(cfg.userPin)];
            memcpy(previous, cfg.userPin, sizeof(previous));
            const bool previousLock = cfg.lockEnabled;
            memset(cfg.userPin, 0, sizeof(cfg.userPin));
            cfg.lockEnabled = false;
            if (!cfg.save()) {
                memcpy(cfg.userPin, previous, sizeof(previous));
                cfg.lockEnabled = previousLock;
                self->toast("PIN не удалён");
                return;
            }
            self->toast("PIN пользователя убран");
            self->settingsOpen(SetSel::LOCK);
        });
    }, true);
}

// ---------------- настройки: сброс ----------------

void HorizonUI::buildSetReset(void)
{
    // 3.5": раздел - отдельный экран (шапка + статусбар). На планшете экран
    // уже собран каркасом настроек, и этот блок не выполняется.
    if (!setTwoPane() && current != screenFor(SetSel::RESET))
        openSetScreen(SetSel::RESET, "Сброс", "Осторожно: данные удалятся");
    lv_obj_t *body = setBody();
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    struct ResetRow {
        const char *t;
        const char *s;
    };
    static const ResetRow rows[] = {
        {"Сбросить настройки прибора", "Досье, каналы, тема, чаты, PIN=0000"},
#ifdef HORIZON_PACKET_LINK
        {"Сбросить NodeDB", "Забыть все узлы сети"},
#else
        {"Сбросить NodeDB узла", "Забыть все узлы сети"},
#endif
#ifdef HORIZON_PACKET_LINK
        {"Заводской сброс прибора", "Полный сброс прибора (мастер)"},
#else
        {"Заводской сброс узла", "Полный сброс радиомодуля (мастер)"},
#endif
        {"Очистить историю чатов", "Только сообщения, настройки целы"},
        {"Стереть историю транзакций", "Баланс и защита переводов сохранятся"},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        lv_obj_t *b = lv_btn_create(body);
        HorizonTheme::styleDangerButton(b);
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_height(b, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(b, 58, LV_PART_MAIN);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(b, 8, LV_PART_MAIN);
        lv_obj_t *t = lv_label_create(b);
        lv_label_set_text(t, rows[i].t);
        lv_obj_t *s = lv_label_create(b);
        lv_label_set_text(s, rows[i].s);
        lv_obj_set_style_text_font(s, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, cbSetReset, LV_EVENT_CLICKED, this);
    }
}

bool HorizonUI::canResetWalletDependencies()
{
    const auto &config = HorizonConfig::instance();
    const auto status = config.loadFailed() ? HzWallet::Result::StorageUncertain :
                        config.walletProfilePending ? HzWallet::Result::NotReady : HzWallet::runtime().checkReset();
    if (status == HzWallet::Result::Ok) return true;
    toast(status == HzWallet::Result::NotReady ? "Сначала завершите восстановление переводов"
                                               : "Не удалось проверить настройки или журнал кошелька");
    return false;
}

bool HorizonUI::wipeLocalData(bool full)
{
    if (!view->canClearHistory()) {
        toast("Дождитесь загрузки истории");
        return false;
    }
    if (!canResetWalletDependencies()) return false;
    HorizonConfig defaults;
    defaults.resetToDefaults();
    if (HorizonConfig::instance().loadFailed() || !defaults.save()) {
        toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return false;
    }
    HorizonConfig::instance().resetToDefaults();
    const bool cleared = view->getStore().clearAll();
    const bool transportCleared = cleared && view->clearTransportHistory();
    if (!transportCleared || (full && !view->getStore().clearDossiers())) {
        toast("Настройки сброшены. Очистка данных не завершена.");
        return false;
    }
    DisplayDriver *dd = view->getDisplayDriver();
    if (dd) {
        dd->setBrightness(HorizonConfig::instance().brightness);
        dd->setScreenTimeout(HorizonConfig::instance().timeoutSec);
    }
    return true;
}

void HorizonUI::cbSetReset(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    if (id == 0) {
        self->askConfirm("Сбросить настройки, включая PIN, и удалить все чаты?", "Сбросить", [self]() {
            uint8_t oldOrient = HorizonConfig::instance().orientation;
            if (!self->wipeLocalData(false)) return; // конфиг+чаты; чужие досье живут дальше
            if (oldOrient != HorizonConfig::instance().orientation) {
                self->askConfirm("Нужна перезагрузка прибора. Перезагрузить?", "Да", [self]() {
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
                    self->view->batteryStats().save();
                    delay(300);
                    ESP.restart();
#endif
                });
                return;
            }
            self->toast("Прибор сброшен");
            self->showMenu();
        });
    } else if (id == 1) {
        self->askConfirm("Забыть все узлы сети, включая собеседников? История не очищается, сведения о ключах могут пропасть.",
                         "Сбросить", [self]() {
            if (!self->canResetWalletDependencies()) return;
            self->view->resetNodeDb(); // вид сообщает о состоянии запроса и локального кэша
        });
    } else if (id == 2) {
        // PIN уже спрошен на входе в меню сбросов - здесь только подтверждение.
#ifdef HORIZON_PACKET_LINK
        self->askConfirm("ПОЛНЫЙ сброс прибора? Всё сотрётся!", "Сбросить", [self]() {
#else
        self->askConfirm("Удалить местные настройки, чаты и досье и полностью сбросить радиомодуль?", "Сбросить", [self]() {
#endif
            if (!self->view->radioConnected()) {
                self->toast("Нет связи. Локальные данные сохранены");
                return;
            }
            if (!self->wipeLocalData(true)) return; // «Всё сотрётся» - включая локальное
            const bool requested = self->view->factoryResetNode();
            self->showMenu();
            self->toast(requested ? "Сброс запрошен. Выполнение не подтверждено."
                                  : "Локальные данные сброшены. Запрос заводского сброса отклонён.");
        });
    } else if (id == 3) {
        self->askConfirm("Удалить ВСЮ историю сообщений на этом приборе?", "Удалить", [self]() {
            if (!self->view->canClearHistory()) {
                self->toast("Дождитесь загрузки истории");
                return;
            }
            if (!self->view->getStore().clearAll()) {
                self->toast("Не удалось очистить историю");
                return;
            }
            const bool cleared = self->view->clearTransportHistory();
            self->refreshStatus();
            self->refreshMenuBadges();
            self->toast(cleared ? "История очищена" : "Журнал сообщений очищен не полностью");
        });
    } else if (id == 4) {
        self->askPin("Мастер-PIN:", [self]() {
            self->askConfirm("Необратимо очистить список транзакций? Защитные записи останутся.", "Удалить", [self]() {
                auto &wallet = HzWallet::runtime();
                if (!self->canResetWalletDependencies()) return;
                const auto result = wallet.clearHistory();
                if (result != HzWallet::Result::Ok) {
                    self->toast(result == HzWallet::Result::Full ? "Недостаточно места для очистки"
                                                                : "Очистка транзакций не подтверждена");
                    return;
                }
                self->walletHistoryOffset = 0;
                self->toast("История транзакций очищена");
            });
        });
    }
}

// ---------------- настройки: о ПТП ----------------

void HorizonUI::buildSetAbout(void)
{
    // На планшете раздел живёт в правой панели настроек, на 3.5" - отдельным
    // экраном (каркас и шапку строит вызывающий).
    const HorizonPalette &p = HorizonTheme::current();
    lv_obj_t *body = setBody();
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    if (view->radioSaveFailed()) {
        lv_obj_t *warning = lv_label_create(body);
        lv_label_set_text(warning, "Ошибка базы или записи радио. Данные могут не сохраняться.");
        lv_label_set_long_mode(warning, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(warning, lv_pct(100));
        lv_obj_set_style_text_font(warning, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(warning, gmColor(p.dangerFg), LV_PART_MAIN);
    }

    HorizonConfig &cfg = HorizonConfig::instance();
    char lines[11][128];
    gsnprintf(lines[0], sizeof(lines[0]), "Horizon OS v.%s", HorizonStrings::kFirmwareVersion);
    // Плата - из профиля сборки (3.5"/5.0"/7.0"), а не строкой-константой:
    // экран «О приборе» - первое, куда смотрят при путанице с образом.
    gsnprintf(lines[1], sizeof(lines[1]), "Плата: %s", HorizonBoard::profileName());
    if (view->getMyNodeNum())
        gsnprintf(lines[2], sizeof(lines[2]), "Сетевой узел: !%08x", (unsigned)view->getMyNodeNum());
    else
        gsnprintf(lines[2], sizeof(lines[2]), "Сетевой узел: нет данных");
    gsnprintf(lines[3], sizeof(lines[3]), "Узлов в базе: %u, в сети: %u", (unsigned)view->nodeCount(),
             (unsigned)view->onlineCount());
    gsnprintf(lines[4], sizeof(lines[4]), "Чаты: общий %u, группа %u, инфо %u", cfg.generalCh, cfg.groupCh,
             cfg.announceCh);
    // Эфир словами: регион UNSET (0) в свежей прошивке радиомодуля глушит
    // приём и передачу целиком - устройства рядом друг друга не услышат.
    bool airBad = true;
    if (view->hasLoRaConfig()) {
        int rg = (int)view->loraConfig().region;
        int pr = (int)view->loraConfig().modem_preset;
        const char *rname = nullptr;
        const char *pname = nullptr;
        for (uint8_t i = 0; i < kRegionCount; i++) {
            if (kRegions[i].code == rg)
                rname = kRegions[i].name;
        }
        for (uint8_t i = 0; i < kPresetCount; i++) {
            if (kPresets[i].code == pr)
                pname = kPresets[i].name;
        }
        if (rg == 0)
            gsnprintf(lines[5], sizeof(lines[5]), "ЭФИР ВЫКЛ: регион LoRa не задан!");
        else if (!view->loraConfig().tx_enabled)
            gsnprintf(lines[5], sizeof(lines[5]), "Эфир: %s / %s, только приём", rname ? rname : "?",
                     pname ? pname : "?");
        else {
            gsnprintf(lines[5], sizeof(lines[5]), "Эфир: %s / %s, хопы %u", rname ? rname : "?",
                     pname ? pname : "?", (unsigned)view->loraConfig().hop_limit);
            airBad = false;
        }
    } else
#ifdef HORIZON_PACKET_LINK
        gsnprintf(lines[5], sizeof(lines[5]), "Эфир: нет данных");
#else
        gsnprintf(lines[5], sizeof(lines[5]), "Эфир: нет данных от радиомодуля");
#endif
#ifdef HORIZON_PACKET_LINK
    gsnprintf(lines[6], sizeof(lines[6]), "Обмен: внутренний (PacketAPI)");
#else
    gsnprintf(lines[6], sizeof(lines[6]), "UART от радио: %u байт / %u кадров", (unsigned)gmUartRxBytes,
             (unsigned)gmUartRxFrames);
#endif
#ifdef HORIZON_PACKET_LINK
    gsnprintf(lines[7], sizeof(lines[7]), "Связь: %s", view->radioConnected() ? "да" : "нет");
#else
    gsnprintf(lines[7], sizeof(lines[7]), "Связь с узлом: %s", view->radioConnected() ? "да" : "нет");
#endif
    // Сейчас работает только стек Meshtastic. Не называем его HzMesh: это
    // создавало бы впечатление, что собственная закрытая сеть уже готова.
    // Название стека и языка понятны без отдельной строки перевода формата.
    gsnprintf(lines[8], sizeof(lines[8]), "Meshtastic · %s",
              gmTr(HorizonLang::kNames[cfg.lang < (uint8_t)HorizonLang::Lang::COUNT ? cfg.lang : 0]));
    // Причина прошлой загрузки: по ней видно, прибор выключили кнопкой,
    // села батарея или его перезапустил сторож. Код рядом с названием -
    // чтобы по одному слову не гадать, что именно случилось.
    gsnprintf(lines[9], sizeof(lines[9]), "Перезапуск: %s (код %d)", gmTr(view->resetReasonName()),
              view->resetReasonCode());
    // Наблюдения, а не паспортные циклы: считаем только то, что видели сами.
    const GmBatteryStats &bs = view->batteryStats();
    if (bs.maxMv > 0)
        gsnprintf(lines[10], sizeof(lines[10]),
                  "Батарея: зарядов %u, разрядов %u, циклов %u.%u, %d-%d мВ, заряд/разряд %u/%u мин",
                  (unsigned)bs.chargeStarts, (unsigned)bs.dischargeStarts,
                  (unsigned)(bs.cyclesDeci() / 10u), (unsigned)(bs.cyclesDeci() % 10u), bs.minMv,
                  bs.maxMv, (unsigned)(bs.chargeSeconds / 60u), (unsigned)(bs.dischargeSeconds / 60u));
    else
        gsnprintf(lines[10], sizeof(lines[10]),
                  "Батарея: наблюдений пока нет (зарядов %u, разрядов %u)",
                  (unsigned)bs.chargeStarts, (unsigned)bs.dischargeStarts);

    auto addLine = [&](lv_obj_t *parent, const char *text, bool heading = false, bool warning = false) {
        lv_obj_t *label = lv_label_create(parent);
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(label, lv_pct(100));
        lv_label_set_text(label, text);
        lv_obj_set_style_text_color(label, gmColor(warning ? p.dangerFg : heading ? p.accent : p.textDim), LV_PART_MAIN);
        lv_obj_set_style_text_font(label, heading ? HorizonTheme::fontNormal() : HorizonTheme::fontSmall(), LV_PART_MAIN);
    };
    addLine(body, lines[0], true);
    addLine(body, lines[1]);
    char info[128];
    gsnprintf(info, sizeof(info), "Позывной: %s", cfg.callsign[0] ? cfg.callsign : gmTr("не задан"));
    addLine(body, info);
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
    const uint64_t chip = ESP.getEfuseMac();
    if (chip) {
        gsnprintf(info, sizeof(info), "ID прибора: %04X%08X", (unsigned)((chip >> 32) & 0xffff), (unsigned)chip);
        addLine(body, info);
    } else
#endif
        addLine(body, "ID прибора: нет данных");

    lv_obj_t *toggle = lv_button_create(body);
    HorizonTheme::styleButton(toggle, true);
    lv_obj_set_size(toggle, lv_pct(100), 44);
    lv_obj_t *caption = lv_label_create(toggle);
    lv_label_set_text(caption, "Техническая информация");
    lv_obj_set_style_text_font(caption, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_center(caption);
    lv_obj_t *details = lv_obj_create(body);
    lv_obj_remove_style_all(details);
    lv_obj_set_size(details, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(details, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(details, 5, LV_PART_MAIN);
    lv_obj_add_flag(details, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(toggle, [](lv_event_t *event) {
        auto *panel = static_cast<lv_obj_t *>(lv_event_get_user_data(event));
        if (lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN))
            lv_obj_remove_flag(panel, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
    }, LV_EVENT_CLICKED, details);

    addLine(details, "Аппаратная ревизия: нет данных");
#ifdef HZ_HAS_APP_DESC
    const auto *sha = esp_app_get_description()->app_elf_sha256;
    gsnprintf(info, sizeof(info), "Сборка (ELF): %02x%02x%02x%02x", sha[0], sha[1], sha[2], sha[3]);
    addLine(details, info);
#endif
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
    const size_t total = LittleFS.totalBytes();
    const size_t used = LittleFS.usedBytes();
    if (total && used <= total) {
        gsnprintf(info, sizeof(info), "LittleFS: свободно %u из %u КиБ", (unsigned)((total - used) / 1024),
                  (unsigned)(total / 1024));
        addLine(details, info);
    } else
        addLine(details, "LittleFS: нет данных");
    if (ESP.getFlashChipSize()) {
        gsnprintf(info, sizeof(info), "Flash: %u КиБ", (unsigned)(ESP.getFlashChipSize() / 1024));
        addLine(details, info);
    }
    if (ESP.getPsramSize()) {
        gsnprintf(info, sizeof(info), "PSRAM: %u КиБ", (unsigned)(ESP.getPsramSize() / 1024));
        addLine(details, info);
    }
#endif
#ifdef HORIZON_RADIO_BASE
    addLine(details, "Meshtastic " HORIZON_RADIO_BASE);
#endif
    const auto &rtc = HorizonRtc::instance();
    addLine(details, !rtc.present() ? "RTC: не обнаружены" :
                     rtc.voltageLow() ? "RTC: проверьте время и батарейку" : "RTC: обнаружены");
    addLine(details, view->batteryRawMv() > 0 ? "Аккумулятор: есть измерение" : "Аккумулятор: нет измерения");
    for (int i = 2; i < 11; ++i)
        addLine(details, lines[i], false, i == 5 && airBad);

}

#endif // HORIZON_UI
