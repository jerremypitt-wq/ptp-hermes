#include "horizon_target.h"
#ifdef HORIZON_UI
#include "horizon/HorizonUI.h"
#include "horizon/HorizonBoard.h"
#include "horizon/HorizonGnss.h"
#include "horizon/HorizonDisplay.h"
#include <string.h>
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonLangWrap.h"

namespace {
using HorizonGnss::State;
const char *interfaceName() {
#if defined(HORIZON_PANEL_35)
    return "J15 / UART1 / RX IO18";
#else
    return "J13 / I2C / SDA15 SCL16";
#endif
}
void put(lv_obj_t *label, const char *s) {
    if (strcmp(lv_label_get_text(label), s)) (lv_label_set_text)(label, s);
}
}

void HorizonUI::showGnss()
{
    clearScreen(Screen::GNSS);
    addStatusBar(scr);
    addNavHeader(scr, "GPS", interfaceName());
    const auto &m = HorizonBoard::ui();
    int top = m.statusH + m.headerH + m.pad;
    int width = W() - 2 * m.pad;
    gpsTitle = lv_label_create(scr);
    lv_obj_set_pos(gpsTitle, m.pad, top);
    lv_obj_set_width(gpsTitle, width);
    lv_obj_set_style_text_font(gpsTitle, HorizonTheme::fontBig(), LV_PART_MAIN);
    top += m.compact ? 34 : 52;
    const bool narrow = W() < 400;
    const int height = m.compact ? 42 : 56;
    const int y = H() - m.pad - (narrow ? 3 * height + 2 * m.gap : height);
    gpsText = lv_label_create(scr);
    lv_obj_set_pos(gpsText, m.pad, top);
    lv_obj_set_size(gpsText, width, y - top - m.gap);
    lv_obj_set_style_text_font(gpsText, m.compact ? HorizonTheme::fontNormal() : HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_style_text_line_space(gpsText, m.compact ? 3 : 7, LV_PART_MAIN);
    for (int i = 0; i < 3; ++i) {
        auto *b = gpsButtons[i] = lv_btn_create(scr);
        HorizonTheme::styleButton(b, i == 0);
        lv_obj_set_style_pad_all(b, 0, LV_PART_MAIN);
        const int w = narrow ? width : (width - 2 * m.gap) / 3;
        lv_obj_set_size(b, w, height);
        lv_obj_set_pos(b, m.pad + (narrow ? 0 : i * (w + m.gap)), y + (narrow ? i * (height + m.gap) : 0));
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, cbGnss, LV_EVENT_CLICKED, this);
        gpsLabels[i] = lv_label_create(b);
        lv_obj_set_style_text_font(gpsLabels[i], m.compact ? HorizonTheme::fontSmall() : HorizonTheme::fontNormal(), LV_PART_MAIN);
        lv_obj_center(gpsLabels[i]);
    }
    gpsPage = GnssPage::Main;
    gpsPaused = false;
    if (gpsRemembered && gpsAuto) HorizonGnss::start(nowMs());
    refreshGnss();
}

void HorizonUI::pollGnss(uint32_t now)
{
    const auto &s = HorizonGnss::session();
    if (horizonPanelAsleep()) {
        if (s.active()) {
            gpsPaused = true;
            HorizonGnss::stop();
        }
        return;
    }
    const auto prior = s.state;
    if (gpsPaused) {
        gpsPaused = false;
        HorizonGnss::start(now);
    }
    HorizonGnss::poll(now);
    if (prior != s.state || (s.active() && now - gpsPainted >= gpsRefreshMs))
        refreshGnss();
}

void HorizonUI::refreshGnss()
{
    const auto &s = HorizonGnss::session();
    const auto &r = s.rx;
    const bool online = s.state == State::Online;
    const uint32_t now = gpsPainted = nowMs();
    const auto &palette = HorizonTheme::current();
    if (!online && !s.active()) gpsPage = GnssPage::Main;
    if (online) gpsRemembered = true;
    else if (!s.active()) gpsRemembered = false;
    auto button = [&](int i, const char *caption) {
        if (!caption) {
            lv_obj_add_flag(gpsButtons[i], LV_OBJ_FLAG_HIDDEN);
            return;
        }
        put(gpsLabels[i], gmTr(caption));
        lv_obj_remove_flag(gpsButtons[i], LV_OBJ_FLAG_HIDDEN);
    };
    auto heading = [&](const char *caption, uint32_t color) {
        put(gpsTitle, gmTr(caption));
        lv_obj_set_style_text_color(gpsTitle, gmColor(color), LV_PART_MAIN);
    };
    char text[384];
    char port[52];
    if (s.baud) snprintf(port, sizeof(port), "UART1 / %u / 8N1", unsigned(s.baud));
    else snprintf(port, sizeof(port), "I2C / 0x50 + 0x54");
    if (!online) {
        button(0, s.active() ? "Отмена" : "Проверка GPS");
        button(1, nullptr);
        button(2, nullptr);
        if (s.state == State::Idle) {
            heading("Проверка подключения", palette.accent);
#if defined(HORIZON_PANEL_35)
            put(gpsText, gmTr("TX модуля подключите к RX1 панели.\nПроверим 9600 и 115200 бод.\nСпутники для проверки не нужны."));
#else
            put(gpsText, gmTr("Для LC76G на J13. Проверьте SDA и SCL.\nАдреса 0x50 и 0x54 нужны только GPS.\nСпутники для проверки не нужны."));
#endif
            return;
        }
        if (s.state == State::Looking) heading("Поиск модуля", palette.accent);
        else if (s.state == State::PortError) heading("Порт недоступен", palette.dangerFg);
        else if (s.state == State::Lost) heading("Связь с GPS потеряна", palette.dangerFg);
        else heading("GPS не найден", palette.dangerFg);
        const char *hint = s.active() ? "Ожидание двух строк NMEA" :
            s.state == State::PortError ? "Проверьте занятость порта" :
            s.state == State::Lost ? "Нет свежих данных уже 5 с" :
            s.i2c.errors ? "Проверьте J13, питание и линии I2C" :
            (r.bytes || s.previousBytes) ? "Есть байты, нет подтверждения GPS" :
            "Нет данных. Проверьте кабель и питание";
        gsnprintf(text, sizeof(text), "%s\nПринято байт: %u\nNMEA: %u / 2\n%s", port,
                  unsigned(r.bytes + s.previousBytes), unsigned(r.valid), gmTr(hint));
    } else if (gpsPage == GnssPage::Preferences) {
        heading("Настройки GPS", palette.accent);
        gsnprintf(text, sizeof(text), "Проверка при входе: %s\nОбновление экрана: %u мс\nДо перезапуска КПК.\nНастройки модуля не меняются.",
                  gmTr(gpsAuto ? "Вкл" : "Выкл"), unsigned(gpsRefreshMs));
        button(0, "Автопроверка");
        button(1, "Интервал");
        button(2, "К GPS");
    } else if (gpsPage == GnssPage::Stream) {
        heading("Тест потока NMEA", palette.accent);
        gsnprintf(text, sizeof(text), "%s\nБайт: %u   Строк: %u\nRMC %u   GGA %u   GSV %u\nОшибки NMEA: %u   I2C: %u\n%s   %u мс назад",
                  port, unsigned(r.bytes), unsigned(r.valid), unsigned(r.rmc), unsigned(r.gga), unsigned(r.gsv),
                  unsigned(r.errors), unsigned(s.i2c.errors), r.lastType, unsigned(now - r.last));
        button(0, "Новый тест");
        button(1, "Спутники");
        button(2, "К GPS");
    } else {
        const int fix = r.fixState(now);
        const int used = r.used(now), signal = r.signal(now);
        char sats[12] = "-", peak[12] = "-";
        if (used >= 0) snprintf(sats, sizeof(sats), "%d", used);
        if (signal >= 0) snprintf(peak, sizeof(peak), "%d", signal);
        const char *status = fix < 0 ? "Статус неизвестен" : fix ? "Есть фиксация" : "Поиск спутников";
        if (gpsPage == GnssPage::Satellites) {
            heading("Тест спутников", palette.accent);
            gsnprintf(text, sizeof(text), "%s\nВ решении: %s\nПик C/N0 за 5 с: %s dB-Hz\nСтрок GSV: %u\nПрочерк означает отсутствие данных.",
                      gmTr(status), sats, peak, unsigned(r.gsv));
            button(0, "Новый тест");
            button(1, "Поток NMEA");
            button(2, "К GPS");
        } else {
            heading("Модуль GPS найден", palette.ok);
            gsnprintf(text, sizeof(text), "%s\nПротокол NMEA   /   %s\n%s\nСпутников в решении: %s\nПоследние данные: %u мс назад",
                      port, r.lastType, gmTr(status), sats, unsigned(now - r.last));
            button(0, "Настройки GPS");
            button(1, "Тест NMEA");
            button(2, "Тест спутников");
        }
    }
    put(gpsText, text);
}

void HorizonUI::cbGnss(lv_event_t *event)
{
    auto *ui = static_cast<HorizonUI *>(lv_event_get_user_data(event));
    auto *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
    int i = int(intptr_t(lv_obj_get_user_data(obj)));
    const auto &s = HorizonGnss::session();
    if (s.state != State::Online) {
        if (s.active()) HorizonGnss::stop();
        else HorizonGnss::start(nowMs());
    } else if (ui->gpsPage == GnssPage::Main) {
        ui->gpsPage = i == 0 ? GnssPage::Preferences : i == 1 ? GnssPage::Stream : GnssPage::Satellites;
    } else if (i == 2) {
        ui->gpsPage = GnssPage::Main;
    } else if (ui->gpsPage == GnssPage::Preferences) {
        if (i == 0) ui->gpsAuto = !ui->gpsAuto;
        else ui->gpsRefreshMs = ui->gpsRefreshMs == 1000 ? 500 : 1000;
    } else if (i == 0) {
        HorizonGnss::start(nowMs());
    } else {
        ui->gpsPage = ui->gpsPage == GnssPage::Stream ? GnssPage::Satellites : GnssPage::Stream;
    }
    ui->refreshGnss();
}
#endif
