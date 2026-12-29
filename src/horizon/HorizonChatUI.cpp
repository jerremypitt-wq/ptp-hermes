#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - экраны чатов, контактов и открытых диалогов.
#ifdef HORIZON_UI

#include "horizon/HorizonBoard.h"
#include "horizon/HorizonChatNav.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HorizonProfileRuntime.h"
#include "horizon/HzDossierProfileMap.h"
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonUI.h"
#include "horizon/HorizonView.h"
#include "graphics/common/ViewController.h"
#include <algorithm>
#include <stdio.h>
#include <stdlib.h> // malloc/free для ссылок на точки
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
struct GmChatMapLink {
    char id[28];
    bool incoming;
};

// Сокращаем только подпись в панели навигации. История остаётся целой.
const char *convoLastText(const HorizonConvo &c)
{
    if (c.messages.empty())
        return "";
    return c.messages.back().text.c_str();
}

// Последнее сообщение диалога - проваленное исходящее?
bool convoFailed(const HorizonConvo &c)
{
    return !c.messages.empty() && c.messages.back().sendStatus == kHzSendFailed;
}
} // namespace

// ---------------- чат ----------------

void HorizonUI::showChatChannel(uint8_t ch, int role)
{
    chatIsChannel = true;
    chatRole = role;
    chatCh = ch;
    chatPeer = 0;
    buildChat();
}

void HorizonUI::showChatDm(uint32_t peer)
{
    chatIsChannel = false;
    chatPeer = peer;
    view->getStore().loadDmHistory(peer);
    buildChat();
}

int16_t HorizonUI::chatPaneX(void) const
{
    // На 5" планшете список каналов/личек и открытая переписка всегда рядом.
    // На 3.5" twoPane=false, поэтому чат остаётся полноэкранным.
    return HorizonBoard::ui().twoPane ? HorizonBoard::ui().paneSplit : 0;
}

void HorizonUI::buildChat(void)
{
    clearScreen(Screen::CHAT);
    HorizonConfig &cfg = HorizonConfig::instance();

    char title[64];
    char sub[80];
    if (chatIsChannel) {
        int role = chatRole;
        if (role < 0) {
            if (chatCh == cfg.generalCh) role = 0;
            else if (chatCh == cfg.groupCh) role = 1;
            else if (chatCh == cfg.announceCh) role = 2;
        }
        gsnprintf(title, sizeof(title), "%s", chatSectionTitle(role));
        const char *lock = view->channelIsLocked(chatCh) ? "PSK" : "---";
        gsnprintf(sub, sizeof(sub), "%s · %s", view->channelLabel(chatCh), lock);
    } else {
        formatSender(chatPeer, title, sizeof(title));
        // PKI лишь запрашивается. Текущий API не подтверждает личность,
        // входящую защиту и поведение внешнего радио, а история не шифруется.
        // Не заменять это предупреждение состоянием узла при обновлении UI.
        gsnprintf(sub, sizeof(sub), "Защита не подтверждена");
    }

    addStatusBar(scr);
    addNavHeader(pageRoot(), title, sub);
    if (!chatIsChannel && chatSub)
        lv_obj_set_style_text_color(chatSub, gmColor(HorizonTheme::current().text), LV_PART_MAIN);

    int16_t top = gStatusH() + gHeaderH() + 2;
    // Двухпанельная раскладка планшета: слева каналы и личные диалоги,
    // справа открытая переписка. На 3.5" навигации нет - чат полноэкранный.
    if (chatPaneX() > 0)
        buildChatNav(top);

    const int16_t cx = chatPaneX();
    const int16_t cw = W() - cx;
    chatList = lv_obj_create(pageRoot());
    HorizonTheme::styleList(chatList);
    lv_obj_set_pos(chatList, cx, top);
    lv_obj_set_size(chatList, cw, H() - top - gInputH() - 4);
    lv_obj_set_flex_flow(chatList, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(chatList, 4, LV_PART_MAIN);

    // Строка ввода
    lv_obj_t *bar = lv_obj_create(pageRoot());
    HorizonTheme::styleHeader(bar);
    lv_obj_set_size(bar, cw, gInputH());
    lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, cx, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, LV_PART_MAIN);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, 6, LV_PART_MAIN);

    chatInput = lv_textarea_create(bar);
    HorizonTheme::styleChatInput(chatInput, 38);
    lv_textarea_set_max_length(chatInput, 200);
    lv_textarea_set_placeholder_text(chatInput, "Сообщение...");
    lv_obj_set_flex_grow(chatInput, 1);
    lv_obj_add_event_cb(chatInput, cbInputFocus, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(chatInput, cbInputFocus, LV_EVENT_DEFOCUSED, this);

    chatSendBtn = lv_btn_create(bar);
    HorizonTheme::styleButton(chatSendBtn, true);
    lv_obj_set_size(chatSendBtn, 76, 38);
    lv_obj_t *sl = lv_label_create(chatSendBtn);
    lv_label_set_text(sl, ">>");
    lv_obj_center(sl);
    lv_obj_add_event_cb(chatSendBtn, cbSend, LV_EVENT_CLICKED, this);

    rebuildChatList();
}

// ---------------- навигация по эфиру (левая панель) ----------------

// Левая панель чата: каналы, помеченные в настройках, и личные диалоги.
// Зачем: на планшете переключение между каналами и личками иначе требует
// «назад → меню → другой раздел», а в игре это лишние секунды. На 3.5"
// панель не строится - там каждая мелочь по вертикали на счету.
void HorizonUI::buildChatNav(int16_t top)
{
    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    const HorizonPalette &p = HorizonTheme::current();
    HorizonConfig &cfg = HorizonConfig::instance();
    HorizonStore &st = view->getStore();

    lv_obj_t *nav = lv_obj_create(scr);
    HorizonTheme::styleList(nav);
    lv_obj_set_pos(nav, 0, top);
    lv_obj_set_size(nav, m.paneSplit, H() - top - 2);
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(nav, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(nav, m.pad / 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(nav, gmColor(p.panel2), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(nav, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(nav, gmColor(p.border), LV_PART_MAIN);
    lv_obj_set_style_radius(nav, 0, LV_PART_MAIN);
    lv_obj_set_style_border_side(nav, LV_BORDER_SIDE_RIGHT, LV_PART_MAIN); // шов панелей

    const int32_t lines = lv_font_get_line_height(HorizonTheme::chatChannelFont()) +
                          lv_font_get_line_height(HorizonTheme::fontSmall());
    // Строка навигации. user_data: канал кодируется как ch, личка - как
    // полный 32-битный peer; тип события задаётся callback, не битом node ID.
    auto entry = [&](const char *title, const char *sub, bool sel, HorizonIcon::Id ic, uint32_t key,
                     uint32_t unread, bool direct = false) {
        lv_obj_t *b = lv_btn_create(nav);
        HorizonTheme::styleButton(b, sel);
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_height(b, std::max<int32_t>(m.rowH, lines + 4));
        lv_obj_set_style_pad_hor(b, m.gap / 2, LV_PART_MAIN);
        lv_obj_set_style_pad_ver(b, 0, LV_PART_MAIN);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *icon = HorizonTheme::icon(b, ic, m.rowH - 2 * m.gap, sel ? p.accentText : p.accent);
        lv_obj_align(icon, LV_ALIGN_LEFT_MID, 2, 0);
        horizonChatNavText(b, m.rowH + m.gap / 2, m.gap, gmTr(title), sub, direct, sel, unread);
        lv_obj_set_user_data(b, (void *)(intptr_t)key);
        lv_obj_add_event_cb(b, direct ? cbChatNavDm : cbChatNav, LV_EVENT_CLICKED, this);
    };

    // Каналы: привязанные к экранам, без дублей (два раздела могут смотреть
    // в один канал - тогда в панели он один).
    const uint8_t chans[3] = {cfg.generalCh, cfg.groupCh, cfg.announceCh};
    for (int i = 0; i < 3; i++) {
        bool dup = false;
        for (int j = 0; j < i; j++)
            if (chans[j] == chans[i])
                dup = true;
        if (dup)
            continue;
        const HorizonConvo *c = st.findChannelConvo(chans[i]);
        static const HorizonConvo kEmpty{};
        if (!c)
            c = &kEmpty;
        const HorizonIcon::Id ic = (i == 0)   ? HorizonIcon::GeneralChat
                                  : (i == 1) ? HorizonIcon::SquadChat
                                             : HorizonIcon::Announce;
        entry(chatSectionTitle(i), convoLastText(*c), chatIsChannel && chatCh == chans[i], ic, chans[i],
              c->unread);
    }

    // Личные диалоги - свежие сверху, не больше пяти (остальные - в «Открытых
    // чатах»): панель не должна уезжать в бесконечный скролл.
    auto dms = st.dmList();
    for (size_t i = 0; i < dms.size() && i < 5; i++) {
        const HorizonConvo *c = dms[i];
        if (!c)
            continue;
        char nm[40];
        formatSender(c->peer, nm, sizeof(nm));
        entry(nm, convoLastText(*c), !chatIsChannel && chatPeer == c->peer, HorizonIcon::Chats,
              c->peer, c->unread, true);
    }
}

void HorizonUI::cbChatNav(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    uint32_t key = (uint32_t)(uintptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->showChatChannel((uint8_t)key);
}

void HorizonUI::cbChatNavDm(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    uint32_t peer = (uint32_t)(uintptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->showChatDm(peer); // preserve bit 31 of valid Meshtastic IDs
}

void HorizonUI::rebuildChatList(void)
{
    if (current != Screen::CHAT || !chatList || !lv_obj_is_valid(chatList))
        return;
    HorizonStore &st = view->getStore();
    HorizonConvo &c = chatIsChannel ? st.channelConvo(chatCh) : st.dmConvo(chatPeer);
    lv_obj_clean(chatList);
    if (c.messages.empty()) {
        lv_obj_t *e = lv_label_create(chatList);
        lv_label_set_text(e, "Пока тихо в эфире...\nНапиши первым.");
        lv_obj_set_style_text_color(e, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_width(e, lv_pct(100));
    } else {
        for (auto &m : c.messages)
            appendChatBubble(m.from, m.text.c_str(), m.time, m.outgoing, m.sendStatus == kHzSendFailed,
                             true, m.sendStatus == kHzSendUnknown); // раскладка один раз в конце, а не O(n^2)
        // в конец
        uint32_t n = lv_obj_get_child_count(chatList);
        if (n > 0) {
            lv_obj_update_layout(chatList);
            lv_obj_scroll_to_view(lv_obj_get_child(chatList, n - 1), LV_ANIM_OFF);
        }
    }
    chatRevShown = c.rev;
    st.markRead(c);
    refreshStatus();
    refreshMenuBadges();
}

void HorizonUI::appendChatBubble(uint32_t from, const char *text, uint32_t time, bool outgoing, bool failed,
                                bool deferLayout, bool unknown)
{
    if (current != Screen::CHAT || !chatList || !lv_obj_is_valid(chatList))
        return;
    const HorizonPalette &p = HorizonTheme::current();

    // убрать плейсхолдер
    if (lv_obj_get_child_count(chatList) == 1) {
        lv_obj_t *only = lv_obj_get_child(chatList, 0);
        if (lv_obj_check_type(only, &lv_label_class))
            lv_obj_clean(chatList);
    }

    lv_obj_t *row = lv_obj_create(chatList);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, outgoing ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    // Недоставленное исходящее - красным.
    lv_color_t bg = gmColor(failed ? p.danger : (outgoing ? p.outgoing : p.incoming));
    lv_color_t bd = gmColor(failed ? p.danger : (outgoing ? p.accent : p.border));
    // accentText рассчитан на яркий акцент кнопки, но не на фон пузыря.
    // Основной текст читаем на incoming/outgoing во всех шести темах;
    // отдельный dangerText обеспечивает контраст и на красном фоне ошибки.
    lv_color_t fg = gmColor(failed ? p.dangerText : p.text);
    lv_color_t mg = fg;

    lv_obj_t *b = lv_obj_create(row);
    lv_obj_set_width(b, lv_pct(86));
    lv_obj_set_height(b, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(b, bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(b, bd, LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(b, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(b, 6, LV_PART_MAIN);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(b, 1, LV_PART_MAIN);

    char tm[8];
    fmtTime(time, tm, sizeof(tm));
    lv_obj_t *meta = lv_label_create(b);
    if (outgoing) {
        if (failed)
            lv_label_set_text_fmt(meta, "Вы · %s · не доставлено", tm);
        else if (unknown)
            lv_label_set_text_fmt(meta, "Вы · %s · доставка неизвестна", tm);
        else
            lv_label_set_text_fmt(meta, "Вы · %s", tm);
    } else if (chatIsChannel) {
        char who[64];
        formatSender(from, who, sizeof(who));
        lv_label_set_text_fmt(meta, "%s · %s", who, tm);
    } else {
        lv_label_set_text_fmt(meta, "%s", tm);
    }
    lv_obj_set_width(meta, lv_pct(100));
    lv_label_set_long_mode(meta, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(meta, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_set_style_text_color(meta, mg, LV_PART_MAIN);

    // Ссылка на точку карты (GM:MAPLINK:<id>|<название>) - не служебная
    // строка, а кликабельная подпись: в личке это единственный способ вернуть
    // командира к точке, которую ему отправили час назад.
    char linkId[28];
    bool mapLink = !chatIsChannel && gmPoiLinkId(text, linkId);
    lv_obj_t *body = lv_label_create(b);
    if (mapLink)
        lv_label_set_text_fmt(body, "Точка: %s", strchr(text, '|') + 1);
    else
        lv_label_set_text(body, text ? text : "");
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_style_text_color(body, fg, LV_PART_MAIN);
    if (mapLink) {
        // Копия ID принадлежит пузырю: история перестраивается, строки
        // переезжают, и указатель на чужой буфер здесь жил бы недолго.
        GmChatMapLink *owned = (GmChatMapLink *)malloc(sizeof(GmChatMapLink));
        if (owned) {
            strncpy(owned->id, linkId, sizeof(owned->id));
            owned->id[sizeof(owned->id) - 1] = '\0';
            owned->incoming = !outgoing;
            lv_obj_set_user_data(b, owned);
            lv_obj_add_event_cb(b, cbMapChatLink, LV_EVENT_CLICKED, this);
            lv_obj_add_event_cb(b, cbMapChatLink, LV_EVENT_DELETE, this);
            lv_obj_set_style_text_decor(body, LV_TEXT_DECOR_UNDERLINE, LV_PART_MAIN);
            lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        }
    }

    {
        HorizonStore &st = view->getStore();
        const HorizonConvo *c = chatIsChannel ? st.findChannelConvo(chatCh) : st.findDmConvo(chatPeer);
        chatRevShown = c ? c->rev : 0;
    }
    if (!deferLayout) {
        lv_obj_update_layout(chatList);
        lv_obj_scroll_to_view(row, LV_ANIM_OFF);
    }
}

void HorizonUI::cbMapChatLink(lv_event_t *e)
{
    lv_obj_t *bubble = (lv_obj_t *)lv_event_get_current_target(e);
    GmChatMapLink *link = (GmChatMapLink *)lv_obj_get_user_data(bubble);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) {
        free(link); // пузырь умирает вместе с экраном - освобождаем копию
        return;
    }
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    if (!self || !link)
        return;
    char copy[28];
    memcpy(copy, link->id, sizeof(copy));
    copy[sizeof(copy) - 1] = '\0';
    bool incoming = link->incoming; // showMap удалит пузырь вместе с link
    self->mapOpenPoint(copy, incoming);
}

void HorizonUI::sendChatInput(void)
{
    if (!chatInput || !lv_obj_is_valid(chatInput))
        return;
    const char *txt = lv_textarea_get_text(chatInput);
    if (!txt || !*txt)
        return;
    const auto &cfg = HorizonConfig::instance();
    const auto rank = HorizonProfileRuntime::characterPermissionRank();
    if (chatIsChannel && chatCh == cfg.announceCh && (rank < kRankOfficer || rank >= kRankCount)) {
        toast("Нет права отправлять сообщения в канал объявлений");
        return;
    }
    HorizonStore &st = view->getStore();
    if (chatIsChannel) {
        view->sendChannelMessage(chatCh, txt);
        HorizonConvo &c = st.channelConvo(chatCh);
        appendChatBubble(view->getMyNodeNum(), txt, view->getActTime(), true, convoFailed(c));
        st.markRead(c);
    } else {
        view->sendDirectMessage(chatPeer, txt);
        HorizonConvo &c = st.dmConvo(chatPeer);
        appendChatBubble(view->getMyNodeNum(), txt, view->getActTime(), true, convoFailed(c));
        st.markRead(c);
    }
    lv_textarea_set_text(chatInput, "");
    kbdHide();
    refreshStatus();
}

void HorizonUI::cbSend(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->sendChatInput();
}

void HorizonUI::cbInputFocus(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *ta = (lv_obj_t *)lv_event_get_current_target(e);
    if (code == LV_EVENT_SHORT_CLICKED) {
        self->kbdShow(ta);
    } else if (code == LV_EVENT_DEFOCUSED && self->kbdTarget == ta) {
        // Тап по самой клавиатуре (панель/клавиши без CLICK_FOCUSABLE)
        // фокус не отбирает, но на всякий случай проверяем: если нажат
        // объект внутри kbd - клавиатуру не прячем, иначе буква потеряется.
        if (self->kbdVisible()) {
            bool onKbd = false;
            lv_obj_t *act = lv_indev_get_active_obj();
            for (lv_obj_t *o = act; o && !onKbd; o = lv_obj_get_parent(o))
                onKbd = (o == self->kbd);
            if (!onKbd) {
                lv_indev_t *indev = lv_indev_active();
                if (indev) {
                    lv_point_t pt;
                    lv_indev_get_point(indev, &pt);
                    if (lv_obj_hit_test(self->kbd, &pt))
                        onKbd = true;
                }
            }
            if (onKbd)
                return;
        }
        self->kbdHide();
    }
}

// ---------------- контакты ----------------

void HorizonUI::showContacts(void)
{
    buildContacts();
}

void HorizonUI::buildContacts(void)
{
    clearScreen(Screen::CONTACTS);
    addStatusBar(scr);
    addNavHeader(pageRoot(), profileSectionTitle("contacts", "Контакты"), mapPickMode ? "Кому отправить точку" : nullptr);

    // Четыре фильтра: в узком портрете они переносятся на вторую строку,
    // на планшете кнопки и подписи крупнее, а список остаётся двухпанельным.
    const HorizonBoard::Metrics &m = HorizonBoard::ui();
    const int16_t filterButtonH = m.compact ? 28 : 38;
    // Include both horizontal gaps and padding. On the portrait 5" panel
    // the four tablet-width tabs also need two rows.
    const int16_t filterH = W() < (m.compact ? 400 : 520) ? (int16_t)(filterButtonH * 2 + 10) : (int16_t)(filterButtonH + 8);
    lv_obj_t *frow = lv_obj_create(pageRoot());
    lv_obj_set_size(frow, lv_pct(100), filterH);
    lv_obj_set_pos(frow, 0, gStatusH() + gHeaderH());
    lv_obj_set_style_bg_opa(frow, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(frow, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(frow, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(frow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(frow, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(frow, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(frow, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(frow, 8, LV_PART_MAIN);
    lv_obj_remove_flag(frow, LV_OBJ_FLAG_SCROLLABLE); // фильтры всегда видны целиком

    lv_obj_t *fAll = lv_btn_create(frow);
    HorizonTheme::styleButton(fAll, contactsFilter == 0);
    lv_obj_set_size(fAll, m.compact ? 56 : 72, filterButtonH);
    lv_obj_set_style_pad_hor(fAll, 4, LV_PART_MAIN);
    lv_obj_t *fal = lv_label_create(fAll);
    lv_obj_set_style_text_font(fal, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_label_set_text(fal, "Все");
    lv_obj_center(fal);
    lv_obj_set_user_data(fAll, (void *)(intptr_t)0);
    lv_obj_add_event_cb(fAll, cbFilter, LV_EVENT_CLICKED, this);

    lv_obj_t *fOn = lv_btn_create(frow);
    HorizonTheme::styleButton(fOn, contactsFilter == 1);
    lv_obj_set_size(fOn, m.compact ? 72 : 88, filterButtonH);
    lv_obj_set_style_pad_hor(fOn, 4, LV_PART_MAIN);
    lv_obj_t *fol = lv_label_create(fOn);
    lv_obj_set_style_text_font(fol, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_label_set_text(fol, "В сети");
    lv_obj_center(fol);
    lv_obj_set_user_data(fOn, (void *)(intptr_t)1);
    lv_obj_add_event_cb(fOn, cbFilter, LV_EVENT_CLICKED, this);

    lv_obj_t *fGroup = lv_btn_create(frow);
    HorizonTheme::styleButton(fGroup, contactsFilter == 2);
    lv_obj_set_size(fGroup, m.compact ? 118 : 158, filterButtonH);
    lv_obj_set_style_pad_hor(fGroup, 4, LV_PART_MAIN);
    lv_obj_t *fgl = lv_label_create(fGroup);
    lv_obj_set_style_text_font(fgl, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_label_set_text(fgl, "Группировка");
    lv_obj_center(fgl);
    lv_obj_set_user_data(fGroup, (void *)(intptr_t)2);
    lv_obj_add_event_cb(fGroup, cbFilter, LV_EVENT_CLICKED, this);

    lv_obj_t *fFav = lv_btn_create(frow);
    HorizonTheme::styleButton(fFav, contactsFilter == 3);
    lv_obj_set_size(fFav, m.compact ? 112 : 158, filterButtonH);
    lv_obj_set_style_pad_hor(fFav, 4, LV_PART_MAIN);
    contactsFavLabel = lv_label_create(fFav);
    lv_obj_set_style_text_font(contactsFavLabel, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_label_set_text_fmt(contactsFavLabel, "Избранные (%u)", 0u);
    lv_obj_center(contactsFavLabel);
    lv_obj_set_user_data(fFav, (void *)(intptr_t)3);
    lv_obj_add_event_cb(fFav, cbFilter, LV_EVENT_CLICKED, this);

    int16_t top = gStatusH() + gHeaderH() + filterH + 2;
    // Двухпанельный режим (планшет, альбом): слева список, справа карточка
    // выбранного. На 3.5" одна панель на всю ширину, карточка - отдельным
    // экраном (как раньше): два столбца там физически не читаются.
    const int16_t listW = m.twoPane ? m.paneSplit + 74 : W(); // additional 10 mm on the 5-inch panel
    contactsList = lv_obj_create(pageRoot());
    HorizonTheme::styleList(contactsList);
    lv_obj_set_pos(contactsList, 0, top);
    // Reserve the bottom strip in the list pane only. The button must
    // neither scroll with rows nor cover the last contact or the detail pane.
    const int16_t refreshSize = m.compact ? 38 : 44;
    lv_obj_set_size(contactsList, listW, H() - top - refreshSize - 2 * m.gap);
    auto *refresh = lv_btn_create(pageRoot());
    HorizonTheme::styleButton(refresh, false);
    // Keep the accent-coloured arrow visible while the button is held.
    const lv_style_selector_t pressed = (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED;
    lv_obj_set_style_bg_color(refresh, gmColor(HorizonTheme::current().panel2), pressed);
    lv_obj_set_style_border_width(refresh, 2, pressed);
    lv_obj_set_size(refresh, refreshSize, refreshSize);
    lv_obj_set_style_pad_all(refresh, 0, LV_PART_MAIN);
    lv_obj_align(refresh, LV_ALIGN_BOTTOM_LEFT, m.gap, -m.gap);
    auto *arrow = HorizonTheme::icon(refresh, HorizonIcon::Refresh, m.compact ? 24 : 28,
                                    HorizonTheme::current().accent);
    lv_obj_center(arrow);
    lv_obj_add_event_cb(refresh, [](lv_event_t *event) {
        auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
        const char *error = self->view->requestContactRefresh();
        self->toast(error ? error : "Поиск КПК запрошен");
    }, LV_EVENT_CLICKED, this);

    lv_obj_set_flex_flow(contactsList, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(contactsList, 4, LV_PART_MAIN);
    if (m.twoPane) {
        lv_obj_set_style_bg_color(contactsList, gmColor(HorizonTheme::current().panel2), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(contactsList, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(contactsList, 1, LV_PART_MAIN);
        lv_obj_set_style_border_color(contactsList, gmColor(HorizonTheme::current().border), LV_PART_MAIN);
        lv_obj_set_style_border_side(contactsList, LV_BORDER_SIDE_RIGHT, LV_PART_MAIN);
    }

    if (m.twoPane) {
        // Правая панель: контейнер под карточку. Создаём всегда, даже пустым -
        // иначе при выборе контакта пришлось бы пересобирать весь экран.
        contactPane = lv_obj_create(scr);
        lv_obj_set_pos(contactPane, listW, top);
        lv_obj_set_size(contactPane, W() - listW, H() - top - 2);
        lv_obj_set_style_bg_opa(contactPane, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(contactPane, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(contactPane, 0, LV_PART_MAIN);
        lv_obj_remove_flag(contactPane, LV_OBJ_FLAG_SCROLLABLE);
        if (cardInline && cardNode) {
            buildContactCardInto(contactPane, cardNode);
        } else {
            lv_obj_t *hint = lv_label_create(contactPane);
            lv_label_set_text(hint, "Выбери контакт слева");
            lv_obj_set_style_text_color(hint, gmColor(HorizonTheme::current().textDim), LV_PART_MAIN);
            lv_obj_set_width(hint, lv_pct(100));
            lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
            lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 24);
        }
    }

    rebuildContactsList();
}

void HorizonUI::rebuildContactsList(void)
{
    if (current != Screen::CONTACTS || !contactsList || !lv_obj_is_valid(contactsList))
        return;
    const HorizonPalette &p = HorizonTheme::current();
    const int32_t scroll = lv_obj_get_scroll_y(contactsList);
    lv_obj_clean(contactsList);
    addNodeStorageNotices(contactsList);

    using Row = ContactRow;
    // A real callsign can precede the hardware model in NodeInfo.
    // The dossier itself does not prove presence or payment eligibility.
    auto &rows = contactRows;
    rows.clear();
    HorizonConfig &cfg = HorizonConfig::instance();
    unsigned favoriteCount = 0;
    if (contactsFilter == 2)
        view->refreshGroupContacts();
    const auto activity = view->nodeActivity();
    contactsRefresh.reset(activity.now);
    view->forEachNode([&](const HzNodeInfo &node) {
        if (node.id == view->getMyNodeNum())
            return;
        bool fav = cfg.isFavorite(node.id);
        if (fav) ++favoriteCount;
        if (contactsFilter == 2 && !view->isGroupContact(node.id))
            return;
        if (contactsFilter == 3 && !fav)
            return;
        const bool online = activity.online(node.lastHeard);
        if ((!fav || contactsFilter == 1) && !online) {
            if (node.lastHeard > activity.now) contactsRefresh.watch(node.lastHeard, activity.onlineWindow);
            return;
        }
        if (!fav && !node.hasContactName) {
            const auto *identity = view->getStore().findDossier(node.id);
            if (!identity || !identity->callsign[0]) return;
        }
        contactsRefresh.watch(node.lastHeard, activity.onlineWindow);
        rows.push_back({node.id, node.lastHeard, fav});
    });
    // избранное сверху, дальше свежие сверху
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        if (a.fav != b.fav)
            return a.fav > b.fav;
        return a.lh > b.lh;
    });

    rowTextRefresh.reset(activity.now);
    if (contactsFavLabel && lv_obj_is_valid(contactsFavLabel))
        lv_label_set_text_fmt(contactsFavLabel, "Избранные (%u)", favoriteCount);

    if (rows.empty()) {
        lv_obj_t *e = lv_label_create(contactsList);
        lv_label_set_text(e, contactsFilter == 1   ? "Никого нет в сети"
                             : contactsFilter == 2 ? "Нет подтверждённых контактов\nв чате подразделения"
                             : contactsFilter == 3 ? "Нет избранных контактов"
                                                   : "Никого на связи\nСырые узлы - в детекторе");
        lv_obj_set_style_text_color(e, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_set_width(e, lv_pct(100));
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        return;
    }

    for (auto &r : rows) {
        HzNodeInfo rec;
        const bool haveRec = view->findNode(r.id, rec);
        const bool online = activity.online(r.lh);

        lv_obj_t *b = lv_btn_create(contactsList);
        // Подсветка выбранного: в двухпанельном режиме список - это ещё и
        // индикатор того, чья карточка справа.
        HorizonTheme::styleButton(b, cardInline && cardNode == r.id);
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_height(b, 54);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, LV_PART_MAIN);

        // бейдж короткого имени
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
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(col, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(col, 0, LV_PART_MAIN);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *nm = lv_label_create(col);
        lv_label_set_text(nm, view->displayName(r.id));
        if (r.fav) lv_obj_set_style_text_color(nm, gmColor(p.accent), LV_PART_MAIN);
        lv_obj_set_width(nm, lv_pct(100));

        char sub[72];
        char lh[24];
        fmtLastHeard(activity.now, r.lh, lh, sizeof(lh));
        r.signal = haveRec && rec.hasSignal;
        if (r.signal) r.snr = rec.snr;
        rowTextRefresh.watchText(r.lh);
        gsnprintf(sub, sizeof(sub), r.signal ? "%s · SNR %.1f" : "%s", lh, r.snr);
        lv_obj_t *sb = lv_label_create(col);
        r.timeLabel = sb;
        lv_label_set_text(sb, sub);
        lv_obj_set_style_text_font(sb, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(sb, gmColor(p.textDim), LV_PART_MAIN);

        // непрочитанные лички
        const HorizonConvo *dm = view->getStore().findDmConvo(r.id);
        if (dm && dm->unread > 0) {
            lv_obj_t *ub = lv_label_create(b);
            lv_label_set_text_fmt(ub, "%u", (unsigned)dm->unread);
            lv_obj_set_style_bg_color(ub, gmColor(p.accent), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(ub, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_text_color(ub, gmColor(p.accentText), LV_PART_MAIN);
            lv_obj_set_style_text_font(ub, HorizonTheme::fontSmall(), LV_PART_MAIN);
            lv_obj_set_style_radius(ub, 8, LV_PART_MAIN);
            lv_obj_set_style_pad_hor(ub, 6, LV_PART_MAIN);
        }

        // явная кнопка перехода справа - тап по ней ведёт в карточку
        lv_obj_t *go = lv_btn_create(b);
        HorizonTheme::styleButton(go, true);
        lv_obj_set_size(go, 40, 40);
        lv_obj_t *gl = lv_label_create(go);
        lv_label_set_text(gl, ">");
        lv_obj_center(gl);
        lv_obj_set_user_data(go, (void *)(uintptr_t)r.id);
        lv_obj_add_event_cb(go, cbContactGo, LV_EVENT_CLICKED, this);

        lv_obj_set_user_data(b, (void *)(uintptr_t)r.id);
        lv_obj_add_event_cb(b, cbContact, LV_EVENT_CLICKED, this);
    }
    // lv_obj_clean resets the offset. LVGL clamps it to the new content.
    if (scroll > 0) lv_obj_scroll_to_y(contactsList, scroll, LV_ANIM_OFF);
}

void HorizonUI::cbFilter(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->contactsFilter = (id >= 0 && id <= 3) ? (uint8_t)id : 0;
    self->buildContacts();
}

void HorizonUI::cbContact(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    uint32_t id = (uint32_t)(uintptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    if (self->mapPickMode) {
        self->mapPickPeer = id;
        self->mapPickMode = false;
        self->buildMapForm(); // черновик + выбранный контакт
        return;
    }
    self->showContactCard(id);
}

void HorizonUI::cbContactGo(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    lv_event_stop_bubbling(e); // строка тоже кликабельна - не открывать карточку дважды
    uint32_t id = (uint32_t)(uintptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    if (self->mapPickMode) {
        self->mapPickPeer = id;
        self->mapPickMode = false;
        self->buildMapForm(); // черновик + выбранный контакт
        return;
    }
    self->showContactCard(id);
}

void HorizonUI::showContactCard(uint32_t node)
{
    cardNode = node;
    // Планшет (альбом): список и карточка на одном экране. 3.5": отдельный
    // экран, как и было - места для двух панелей там нет.
    if (HorizonBoard::ui().twoPane) {
        cardInline = true;
        // Уже на экране контактов - меняем только правую панель и подсветку
        // в списке. Полная пересборка экрана на каждое нажатие мигала бы
        // статусбаром и сбрасывала скролл списка.
        if (current == Screen::CONTACTS && contactPane && lv_obj_is_valid(contactPane)) {
            lv_obj_clean(contactPane);
            buildContactCardInto(contactPane, node);
            rebuildContactsList();
        } else {
            buildContacts();
        }
    } else {
        cardInline = false;
        buildContactCard();
    }
}

// Отдельный экран карточки (3.5"): создаёт экран и передаёт работу общему
// построителю. На планшете сюда не попадают - там карточка живёт в панели.
void HorizonUI::buildContactCard(void)
{
    cardInline = false;
    clearScreen(Screen::CONTACT_CARD);
    HzNodeInfo rec;
    const bool haveRec = view->findNode(cardNode, rec);
    const auto activity = view->nodeActivity();
    const bool online = haveRec && activity.online(rec.lastHeard);
    char sub[48];
    char lh[24];
    fmtLastHeard(activity.now, haveRec ? rec.lastHeard : 0, lh, sizeof(lh));
    gsnprintf(sub, sizeof(sub), "0x%08X · %s", (unsigned)cardNode, online ? "в сети" : lh);
    addStatusBar(scr);
    addNavHeader(pageRoot(), view->displayName(cardNode), sub);
    buildContactCardInto(pageRoot(), cardNode);
}

// Построитель карточки без создания экрана: одна и та же карточка живёт
// либо отдельным экраном (3.5" - там панель не делится), либо правой
// панелью экрана «Контакты» (планшет). Вызывающему важно только передать
// родителя; сам он отвечает за позицию/размер области.
void HorizonUI::buildContactCardInto(lv_obj_t *parent, uint32_t node)
{
    const HorizonPalette &p = HorizonTheme::current();
    HorizonConfig &cfg = HorizonConfig::instance();
    uint32_t id = node;
    HzNodeInfo rec;
    const bool haveRec = view->findNode(id, rec);
    const HorizonDossierInfo *d = view->getStore().findDossier(id);
    const auto activity = view->nodeActivity();
    const uint32_t heard = haveRec ? rec.lastHeard : 0;
    cardRefresh.reset(activity.now);
    cardRefresh.watchText(heard);
    if (!cardInline) cardRefresh.watch(heard, activity.onlineWindow);
    char lh[32];
    fmtLastHeard(activity.now, heard, lh, sizeof(lh));

    // Два режима одной карточки:
    //  - панель планшета (cardInline): отступ сверху 0 (статусбар и шапку
    //    нарисовал экран «Контакты»), высота - от родительской панели;
    //  - отдельный экран 3.5": отступ под шапкой, высота - от дисплея.
    const int16_t cardTop = cardInline ? 0 : (int16_t)(gStatusH() + gHeaderH() + 2);
    const int16_t cardH = cardInline ? (int16_t)(lv_obj_get_height(parent) - 60)
                                     : (int16_t)(H() - cardTop - 60);
    lv_obj_t *body = lv_obj_create(parent);
    lv_obj_set_pos(body, 0, cardTop);
    lv_obj_set_size(body, lv_pct(100), cardH);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(body, 6, LV_PART_MAIN);

    // Карточка: аватар + имя
    lv_obj_t *card = lv_obj_create(body);
    HorizonTheme::stylePanel(card);
    lv_obj_set_width(card, lv_pct(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(card, 10, LV_PART_MAIN);
    lv_obj_set_style_pad_column(card, 12, LV_PART_MAIN);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    // Аватар: первая буква отображаемого имени
    const char *dn = view->displayName(id);
    char initial[8] = "?";
    if (dn && dn[0]) {
        unsigned char c0 = (unsigned char)dn[0];
        size_t ilen = 1;
        if ((c0 & 0xE0) == 0xC0)
            ilen = 2;
        else if ((c0 & 0xF0) == 0xE0)
            ilen = 3;
        else if ((c0 & 0xF8) == 0xF0)
            ilen = 4;
        strncpy(initial, dn, ilen);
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
    lv_obj_set_flex_grow(col, 1); // ширина панели бывает разной - не считаем от W()
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(col, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(col, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *call = lv_label_create(col);
    lv_label_set_text_fmt(call, "«%s»", view->displayName(id));
    lv_obj_set_style_text_font(call, HorizonTheme::fontMedium(), LV_PART_MAIN);
    lv_obj_set_width(call, lv_pct(100));
    lv_label_set_long_mode(call, LV_LABEL_LONG_WRAP);
    lv_obj_t *nm = lv_label_create(col);
    if (d && d->callsign[0]) {
        char who[96];
        const char *rankLabel = nullptr;
        const char *groupLabel = nullptr;
        if (d->hasStableKeys) {
            if (HorizonProfileRuntime::active()) {
                rankLabel = HorizonProfileRuntime::rankLabel(d->rankId);
                groupLabel = HorizonProfileRuntime::groupLabel(d->groupId);
            } else {
                uint8_t rank, group;
                if (HzDossierProfileMap::rankKnown(d->rankId, rank))
                    rankLabel = kRanks[rank];
                if (HzDossierProfileMap::groupIndex(d->groupId, group, HzDossierProfileMap::GroupCatalog::Horizon))
                    groupLabel = kHorizonGroups[group];
                else if (HzDossierProfileMap::groupIndex(d->groupId, group))
                    groupLabel = kGroups[group];
            }
        } else {
            if (d->rank < kRankCount) rankLabel = kRanks[d->rank];
            if (d->group < kGroupCount) groupLabel = kGroups[d->group];
        }
        gsnprintf(who, sizeof(who), "%s, %s", gmTr(rankLabel ? rankLabel : "Неизвестно"),
                  gmTr(groupLabel ? groupLabel : "Неизвестно"));
        lv_label_set_text(nm, who);
    } else {
        lv_label_set_text(nm, "Досье неизвестно");
    }
    lv_obj_set_style_text_color(nm, gmColor(p.textDim), LV_PART_MAIN);
    lv_obj_set_width(nm, lv_pct(100));
    lv_label_set_long_mode(nm, LV_LABEL_LONG_WRAP);

    // Строки сведений
    struct Field {
        const char *k;
        char v[72];
    };
    Field fields[6];
    fields[0].k = "Позывной";
    if (d && d->callsign[0])
        gsnprintf(fields[0].v, sizeof(fields[0].v), "%s", d->callsign);
    else
        gsnprintf(fields[0].v, sizeof(fields[0].v), "—");
    fields[1].k = "Узел";
    gsnprintf(fields[1].v, sizeof(fields[1].v), "0x%08X", (unsigned)id);
    fields[2].k = "Имя в сети";
    if (haveRec && rec.hasUser && rec.longName[0])
        gsnprintf(fields[2].v, sizeof(fields[2].v), "%s", rec.longName);
    else
        gsnprintf(fields[2].v, sizeof(fields[2].v), "—");
    fields[3].k = "Короткое";
    if (haveRec && rec.hasUser && rec.shortName[0])
        gsnprintf(fields[3].v, sizeof(fields[3].v), "%s", rec.shortName);
    else
        gsnprintf(fields[3].v, sizeof(fields[3].v), "—");
    fields[4].k = "Слышен";
    gsnprintf(fields[4].v, sizeof(fields[4].v), "%s", lh);
    fields[5].k = "SNR";
    if (haveRec && rec.hasSignal)
        gsnprintf(fields[5].v, sizeof(fields[5].v), "%.1f", rec.snr);
    else
        gsnprintf(fields[5].v, sizeof(fields[5].v), "—");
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
        if (&f == &fields[4]) cardHeard = v;
        if (&f == &fields[5]) cardSnr = v;
        lv_label_set_text(v, f.v);
        lv_obj_set_width(v, lv_pct(62));
        lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    }

    // Кнопки: написать + избранное
    lv_obj_t *btnrow = lv_obj_create(parent);
    lv_obj_set_size(btnrow, lv_pct(100), 56);
    lv_obj_align(btnrow, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_opa(btnrow, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(btnrow, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(btnrow, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_column(btnrow, 4, LV_PART_MAIN);
    lv_obj_set_flex_flow(btnrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btnrow, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(btnrow, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *write = lv_btn_create(btnrow);
    HorizonTheme::styleButton(write, true);
    lv_obj_set_size(write, 0, 40);
    lv_obj_set_flex_grow(write, 1);
    lv_obj_set_style_pad_hor(write, 0, LV_PART_MAIN);
    lv_obj_t *wl = lv_label_create(write);
    lv_label_set_text(wl, "Написать");
    lv_obj_center(wl);
    lv_obj_set_style_text_font(wl, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_add_event_cb(write, cbCardWrite, LV_EVENT_CLICKED, this);

    const bool pay = cfg.walletEnabled && id && id != UINT32_MAX && id != view->getMyNodeNum();
    if (pay) {
        auto *transfer = lv_btn_create(btnrow);
        HorizonTheme::styleButton(transfer, true);
        lv_obj_set_size(transfer, 0, 40);
        lv_obj_set_style_pad_hor(transfer, 0, LV_PART_MAIN);
        lv_obj_set_flex_grow(transfer, 1);
        auto *caption = lv_label_create(transfer);
        lv_label_set_text(caption, "Перевести");
        lv_obj_set_style_text_font(caption, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_center(caption);
        lv_obj_set_user_data(transfer, (void *)(uintptr_t)id);
        lv_obj_add_event_cb(transfer, [](lv_event_t *event) {
            auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
            const auto target = (uint32_t)(uintptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(event));
            if (target && target == self->cardNode) self->buildWalletTransfer(target);
        }, LV_EVENT_CLICKED, this);
    }

    lv_obj_t *favb = lv_btn_create(btnrow);
    HorizonTheme::styleButton(favb, false);
    lv_obj_set_size(favb, 48, 40);
    lv_obj_set_style_pad_all(favb, 0, LV_PART_MAIN);
    const bool selected = cfg.isFavorite(id);
    const auto &palette = HorizonTheme::current();
    auto *star = HorizonTheme::icon(favb, selected ? HorizonIcon::FavoriteFilled : HorizonIcon::FavoriteOutline,
                                    28, selected ? palette.accent : palette.text);
    lv_obj_center(star);
    lv_obj_add_event_cb(favb, cbCardFav, LV_EVENT_CLICKED, this);
}

void HorizonUI::cbCardWrite(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->showChatDm(self->cardNode);
}

void HorizonUI::cbCardFav(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    HorizonConfig &cfg = HorizonConfig::instance();
    auto previous = cfg.favorites;
    cfg.toggleFavorite(self->cardNode);
    if (!cfg.save()) {
        cfg.favorites.swap(previous);
        self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
        return;
    }
    self->toast(cfg.isFavorite(self->cardNode) ? "В избранном" : "Убрано из избранного");
    // В двухпанельном режиме карточка - часть экрана «Контакты»: перерисовка
    // только карточки оставила бы список отдельным вызовом и разъехалась.
    if (self->cardInline)
        self->buildContacts();
    else
        self->buildContactCard();
}

// ---------------- открытые чаты ----------------

void HorizonUI::showOpenChats(void)
{
    buildOpenChats();
}

void HorizonUI::buildOpenChats(void)
{
    clearScreen(Screen::OPENCHATS);
    const HorizonPalette &p = HorizonTheme::current();
    addStatusBar(scr);
    addNavHeader(pageRoot(), profileSectionTitle("chats.open", "Открытые чаты"), "История личных сообщений");

    HorizonStore &st = view->getStore();
    auto dms = st.dmList();
    openRevShown = st.dmRev;

    int16_t top = gStatusH() + gHeaderH() + 2;
    const int16_t bottomBar = 52;
    lv_obj_t *browse = lv_btn_create(pageRoot());
    HorizonTheme::styleButton(browse, false);
    lv_obj_set_size(browse, W() - 80, 40);
    lv_obj_align(browse, LV_ALIGN_BOTTOM_RIGHT, -8, -8);
    lv_obj_t *caption = lv_label_create(browse);
    lv_label_set_text(caption, "Архив личных сообщений");
    lv_obj_set_style_text_font(caption, HorizonTheme::fontSmall(), LV_PART_MAIN);
    lv_obj_center(caption);
    lv_obj_add_event_cb(browse, [](lv_event_t *event) {
        static_cast<HorizonUI *>(lv_event_get_user_data(event))->openArchive(0);
    }, LV_EVENT_CLICKED, this);
    lv_obj_t *list = lv_obj_create(pageRoot());
    HorizonTheme::styleList(list);
    lv_obj_set_pos(list, 0, top);
    lv_obj_set_size(list, lv_pct(100), H() - top - bottomBar);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 4, LV_PART_MAIN);

    if (dms.empty()) {
        lv_obj_t *e = lv_label_create(list);
        lv_label_set_text(e, "Личных чатов пока нет.\nОткрой Контакты и напиши бойцу.");
        lv_obj_set_style_text_color(e, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_set_width(e, lv_pct(100));
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        return;
    }

    for (auto c : dms) {
        lv_obj_t *b = lv_btn_create(list);
        HorizonTheme::styleButton(b, c->unread > 0);
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_height(b, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(b, 58, LV_PART_MAIN);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(b, 6, LV_PART_MAIN);

        lv_obj_t *row1 = lv_obj_create(b);
        lv_obj_set_width(row1, lv_pct(100));
        lv_obj_set_height(row1, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(row1, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(row1, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(row1, 0, LV_PART_MAIN);
        lv_obj_set_flex_flow(row1, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row1, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(row1, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *nm = lv_label_create(row1);
        lv_label_set_text(nm, view->displayName(c->peer));
        lv_obj_set_flex_grow(nm, 1);

        char tm[8];
        fmtTime(c->lastActivity, tm, sizeof(tm));
        lv_obj_t *t = lv_label_create(row1);
        lv_label_set_text(t, tm);
        lv_obj_set_style_text_font(t, HorizonTheme::fontSmall(), LV_PART_MAIN);

        const HorizonMessage &last = c->messages.back();
        char prev[96];
        strncpy(prev, last.text.c_str(), sizeof(prev) - 1);
        prev[sizeof(prev) - 1] = '\0';
        // не разрывать UTF-8 символ на границе
        {
            size_t pl = strlen(prev);
            while (pl > 0 && (((unsigned char)prev[pl - 1] & 0xC0) == 0x80))
                pl--;
            if (pl > 0 && ((unsigned char)prev[pl - 1] & 0x80))
                pl--;
            prev[pl] = '\0';
        }
        for (char *q = prev; *q; q++) {
            if (*q == '\n' || *q == '\r')
                *q = ' ';
        }
        lv_obj_t *pv = lv_label_create(b);
        lv_label_set_long_mode(pv, LV_LABEL_LONG_DOT);
        if (c->unread > 0)
            lv_label_set_text_fmt(pv, "%s%u  %s%s", ">", (unsigned)c->unread, last.outgoing ? "Вы: " : "", prev);
        else
            lv_label_set_text_fmt(pv, "%s%s", last.outgoing ? "Вы: " : "", prev);
        lv_obj_set_style_text_font(pv, HorizonTheme::fontSmall(), LV_PART_MAIN);
        if (c->unread == 0)
            lv_obj_set_style_text_color(pv, gmColor(p.textDim), LV_PART_MAIN);
        lv_obj_set_width(pv, lv_pct(100));

        lv_obj_set_user_data(b, (void *)(uintptr_t)c->peer);
        lv_obj_add_event_cb(b, cbOpenChat, LV_EVENT_CLICKED, this);
    }

    // Кнопка очистки личек: маленькая корзина слева внизу.
    lv_obj_t *clr = lv_btn_create(pageRoot());
    HorizonTheme::styleDangerButton(clr);
    lv_obj_set_size(clr, 52, 40);
    lv_obj_align(clr, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lv_obj_t *cl = HorizonTheme::icon(clr, HorizonIcon::Trash, 24, p.dangerFg);
    lv_obj_center(cl);
    lv_obj_add_event_cb(clr, cbClearChats, LV_EVENT_CLICKED, this);
}

void HorizonUI::openArchive(uint32_t peer, uint32_t cursor, bool reverse)
{
    clearScreen(Screen::DM_ARCHIVE);
    if (!peer) {
        archiveDirectoryCursor = cursor;
        archiveDirectoryReverse = reverse;
    }
    archive.start(peer, cursor, reverse);
    addStatusBar(scr);
    char title[80] = {};
    if (peer) formatSender(peer, title, sizeof(title));
    addNavHeader(pageRoot(), peer ? title : "Архив личных сообщений", peer ? "Сначала новые" : "По номеру узла");
    int16_t top = gStatusH() + gHeaderH() + 2;
    archiveList = lv_obj_create(pageRoot());
    HorizonTheme::styleList(archiveList);
    lv_obj_set_pos(archiveList, 0, top);
    lv_obj_set_size(archiveList, lv_pct(100), H() - top - 52);
    lv_obj_set_flex_flow(archiveList, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(archiveList, 6, LV_PART_MAIN);
    lv_obj_t *loading = lv_label_create(archiveList);
    lv_label_set_text(loading, "Чтение архива…");
    lv_obj_set_style_text_font(loading, HorizonTheme::fontSmall(), LV_PART_MAIN);
}

void HorizonUI::pollArchive()
{
    auto &st = view->getStore();
    st.scanArchive(archive);
    if (archive.state == HzArchivePage::State::Scanning)
        return;
    auto *list = archiveList;
    archiveList = nullptr; // stop polling and let clearScreen own the widget tree
    lv_obj_clean(list);
    const auto &p = HorizonTheme::current();
    auto label = [&](lv_obj_t *parent) {
        lv_obj_t *l = lv_label_create(parent);
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(l, HorizonTheme::fontSmall(), LV_PART_MAIN);
        return l;
    };
    if (archive.rows.empty()) {
        auto *l = label(list);
        lv_label_set_text(l, archive.state == HzArchivePage::State::Error ?
                           "Архив недоступен или изменился. Откройте его снова." : "В архиве нет сообщений");
        return;
    }
    for (const auto &row : archive.rows) {
        char date[16], time[8];
        fmtDate(row.time, date, sizeof(date));
        fmtTime(row.time, time, sizeof(time));
        if (archive.peer) {
            auto *header = label(list);
            lv_label_set_text_fmt(header, "%s  %s  %s", date, time, row.outgoing ? gmTr("Вы") : gmTr("Собеседник"));
            lv_obj_set_style_text_color(header, gmColor(p.accent), LV_PART_MAIN);
            auto *text = label(list);
            (lv_label_set_text)(text, row.text.c_str());
            continue;
        }
        auto *button = lv_btn_create(list);
        HorizonTheme::styleButton(button, false);
        lv_obj_set_size(button, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(button, 52, LV_PART_MAIN);
        char name[80];
        formatSender(row.key, name, sizeof(name));
        auto *caption = label(button);
        if (row.unread)
            lv_label_set_text_fmt(caption, "[%u] %s\n!%08x   %s  %s", (unsigned)row.unread, name, (unsigned)row.key, date, time);
        else
            lv_label_set_text_fmt(caption, "%s\n!%08x   %s  %s", name, (unsigned)row.key, date, time);
        lv_obj_set_user_data(button, (void *)(uintptr_t)row.key);
        lv_obj_add_event_cb(button, [](lv_event_t *event) {
            auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
            auto *target = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
            self->openArchive((uint32_t)(uintptr_t)lv_obj_get_user_data(target));
        }, LV_EVENT_CLICKED, this);
    }
    auto control = [&](const char *name, lv_align_t align, int x, lv_event_cb_t action) {
        auto *button = lv_btn_create(pageRoot());
        HorizonTheme::styleButton(button, false);
        lv_obj_set_size(button, (W() - 32) / 3, 40);
        lv_obj_align(button, align, x, -6);
        auto *caption = lv_label_create(button);
        lv_label_set_text(caption, name);
        lv_obj_set_style_text_font(caption, HorizonTheme::fontSmall(), LV_PART_MAIN);
        lv_obj_center(caption);
        lv_obj_add_event_cb(button, action, LV_EVENT_CLICKED, this);
    };
    if (archive.previous)
        control("<", LV_ALIGN_BOTTOM_LEFT, 6, [](lv_event_t *event) {
            auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
            self->openArchive(self->archive.peer, self->archive.rows.front().key, true);
        });
    if (archive.next)
        control(">", LV_ALIGN_BOTTOM_RIGHT, -6, [](lv_event_t *event) {
            auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
            self->openArchive(self->archive.peer, self->archive.rows.back().key);
        });
    if (archive.peer)
        control("В чат", LV_ALIGN_BOTTOM_MID, 0, [](lv_event_t *event) {
            auto *self = static_cast<HorizonUI *>(lv_event_get_user_data(event));
            self->showChatDm(self->archive.peer);
        });
    for (auto &row : archive.rows) std::string().swap(row.text);
}

void HorizonUI::cbOpenChat(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    uint32_t id = (uint32_t)(uintptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e));
    self->showChatDm(id);
}

void HorizonUI::cbClearChats(lv_event_t *e)
{
    HorizonUI *self = (HorizonUI *)lv_event_get_user_data(e);
    self->askConfirm("Удалить ВСЮ историю личных сообщений на этом приборе?", "Удалить", [self]() {
        // Только лички: каналы не трогаем. Журнал контроллера выборочно
        // удалять не умеет - старые лички останутся в нём, но рестор
        // их отсечёт по метке (см. restoreMessage).
        HorizonConfig &cfg = HorizonConfig::instance();
        uint32_t cut = self->view->getActTime();
        uint32_t mt = self->view->getStore().maxDmTime();
        if (!self->view->getStore().clearAllDms()) {
            self->toast("Ошибка истории. Новые сообщения могут не сохраниться.");
            return;
        }
        cfg.dmsClearedAt = cut > mt ? cut : mt;
        const bool markerSaved = cfg.save();
        self->buildOpenChats();
        self->refreshStatus();
        self->refreshMenuBadges();
        if (markerSaved) self->toast("Личные чаты очищены");
        else self->toast("Ошибка сохранения настроек. Изменения могут быть потеряны.");
    });
}

#endif // HORIZON_UI
