// Извлечённые методы настоящего GermesUI с doubles, без LVGL/экрана.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>

static bool asleep = false;
static bool germesPanelAsleep() { return asleep; }
// Текст и создание меток моделируются без проверки реальной геометрии LVGL.
struct FakeObject { std::string text; bool hidden = false; };
static FakeObject labels[8];
static unsigned labelCount = 0;
static bool lv_obj_is_valid(FakeObject *object) { return object != nullptr; }
static bool lv_obj_has_flag(FakeObject *object, int) { return object->hidden; }
static FakeObject *lv_label_create(FakeObject *) { assert(labelCount < 8); return &labels[labelCount++]; }
static void lv_label_set_text(FakeObject *label, const char *text) { label->text = text; }
static void lv_label_set_long_mode(FakeObject *, int) {}
static void lv_obj_set_width(FakeObject *, int) {}
static void lv_obj_set_style_text_font(FakeObject *, int, int) {}
static void lv_obj_set_style_text_color(FakeObject *, uint32_t, int) {}
static int lv_pct(int value) { return value; }
static uint32_t gmColor(uint32_t color) { return color; }
constexpr int LV_LABEL_LONG_WRAP = 0, LV_PART_MAIN = 0, LV_OBJ_FLAG_HIDDEN = 1;
struct GermesPalette { uint32_t danger = 1, textDim = 2; };
struct GermesTheme {
    static int fontSmall() { return 0; }
    static const GermesPalette &current() { static GermesPalette palette; return palette; }
};
using lv_obj_t = FakeObject;

struct GermesConfig {
    bool failed=false;
    bool saveFailed() const {return failed;}
    static GermesConfig &instance(){static GermesConfig c;return c;}
};
struct FakeView {
    bool historyFailed = false, incomplete=false;
    bool dmUnreadIncomplete() const {return incomplete;}
    FakeView &getStore() { return *this; }
    bool messageSaveFailed() const { return historyFailed; }
    bool blocked = false, radioBlocked = false, radioFailed = false, nodesDirty = false, toolsDirty = false;
    bool nodeAdmissionBlocked() const { return blocked; }
    bool radioAdmissionBlocked() const { return radioBlocked; }
    bool radioSaveFailed() const { return radioFailed; }
    bool takeNodesDirty() { const bool value = nodesDirty; nodesDirty = false; return value; }
    bool takeToolsDirty() { const bool value = toolsDirty; toolsDirty = false; return value; }
    void pokeNodesDirty() { nodesDirty = true; }
};

class GermesUI {
  public:
    enum class Screen { BOOT, MENU, LOCK, TOOL_DETECTOR, TOOL_SCAN, TOOL_ROUTE, TOOL_STATS, TOOL_LOG };
    FakeView *view;
    Screen current = Screen::BOOT;
    bool nodeCapacityNoticeShown = false, radioCapacityNoticeShown = false, radioSaveNoticeShown = false;
    bool historySaveNoticeShown = false, configSaveNoticeShown=false, dmCacheNoticeShown=false;
    bool finger = false, detectorWarning = false;
    uint32_t now = 0, lastDetectorMs = 0;
    unsigned toastCount = 0, refreshCount = 0;
    const char *toastText = nullptr;
    FakeObject detectorList, toastObject;
    FakeObject *detList = &detectorList, *toastBtn = nullptr;
    explicit GermesUI(FakeView *v) : view(v) {}
    uint32_t nowMs() const { return now; }
    bool fingerDown() const { return finger; }
    void toast(const char *text) { ++toastCount; toastText = text; toastBtn = &toastObject; toastBtn->hidden = false; }
    void refreshDetector(); // настоящий ранний guard; остальная отрисовка — double
    void refreshScan() {}
    void refreshRoute() {}
    void refreshStats() {}
    void refreshLog() {}
    void addNodeStorageNotices(lv_obj_t *parent);
    void maybeShowNodeCapacityNotice();
    void maybeShowRadioSaveNotice();
    void maybeShowHistorySaveNotice();
    void maybeShowConfigSaveNotice();
    void maybeShowDmCacheNotice();
    void refreshTools();
};

// @ACTUAL_UI_METHODS@

int main()
{
    FakeView view;
    GermesUI ui(&view);
    ui.maybeShowNodeCapacityNotice();
    assert(ui.toastCount == 0 && !ui.nodeCapacityNoticeShown);
    FakeObject parent;
    ui.addNodeStorageNotices(&parent);
    assert(labelCount == 1 && labels[0].text == "База радио может забывать узлы независимо от экрана.");
    view.blocked = true; // переполнение во время заставки
    labelCount = 0;
    ui.addNodeStorageNotices(&parent);
    assert(labelCount == 2 && labels[0].text == "Список узлов экрана был заполнен. Некоторые узлы могли не добавиться.");
    assert(labels[1].text == "База радио может забывать узлы независимо от экрана.");
    ui.maybeShowNodeCapacityNotice();
    assert(ui.toastCount == 0 && !ui.nodeCapacityNoticeShown);
    ui.current = GermesUI::Screen::LOCK;
    ui.maybeShowNodeCapacityNotice();
    assert(ui.toastCount == 0 && !ui.nodeCapacityNoticeShown);
    ui.current = GermesUI::Screen::MENU; asleep = true;
    ui.maybeShowNodeCapacityNotice();
    assert(ui.toastCount == 0 && !ui.nodeCapacityNoticeShown);
    asleep = false;
    ui.maybeShowNodeCapacityNotice();
    assert(ui.toastCount == 1 && ui.nodeCapacityNoticeShown);
    assert(std::strcmp(ui.toastText, "Список узлов экрана был заполнен. Некоторые узлы могли не добавиться.") == 0);
    ui.maybeShowNodeCapacityNotice();
    assert(ui.toastCount == 1);

    FakeView radioFull; radioFull.radioBlocked = true;
    GermesUI radioUi(&radioFull); radioUi.current = GermesUI::Screen::MENU;
    labelCount = 0;
    radioUi.addNodeStorageNotices(&parent);
    assert(labelCount == 2 && labels[0].text == "Радио не добавило узел: база полна или мало памяти.");
    radioUi.maybeShowNodeCapacityNotice();
    assert(radioUi.toastCount == 1 && radioUi.radioCapacityNoticeShown && !radioUi.nodeCapacityNoticeShown);
    assert(radioFull.nodesDirty);
    assert(std::strcmp(radioUi.toastText, "Радио не добавило узел: база полна или мало памяти.") == 0);
    // Если кэш экрана заполнится позднее, он получит отдельный тост.
    radioFull.blocked = true; radioUi.maybeShowNodeCapacityNotice();
    assert(radioUi.toastCount == 1);
    radioUi.toastBtn->hidden = true; radioUi.maybeShowNodeCapacityNotice();
    assert(radioUi.toastCount == 2 && radioUi.nodeCapacityNoticeShown);

    // Если первым предупредил экран, радио позже тоже получает свой тост.
    view.radioBlocked = true; ui.maybeShowNodeCapacityNotice();
    assert(ui.toastCount == 1 && !ui.radioCapacityNoticeShown);
    ui.toastBtn->hidden = true; ui.maybeShowNodeCapacityNotice();
    assert(ui.toastCount == 2 && ui.radioCapacityNoticeShown && view.nodesDirty);

    // Одновременные сбои после запуска: сначала запись радио, затем кэш.
    // Заставка, PIN, сон и занятый тост откладывают оба предупреждения.
    FakeView faults; faults.blocked = true; faults.radioFailed = true;
    GermesUI queued(&faults);
    queued.maybeShowRadioSaveNotice();
    assert(queued.toastCount == 0);
    queued.current = GermesUI::Screen::LOCK;
    queued.maybeShowRadioSaveNotice();
    assert(queued.toastCount == 0);
    queued.current = GermesUI::Screen::MENU; asleep = true;
    queued.maybeShowRadioSaveNotice();
    assert(queued.toastCount == 0);
    asleep = false;
    FakeObject otherToast; queued.toastBtn = &otherToast;
    queued.maybeShowRadioSaveNotice();
    assert(queued.toastCount == 0 && !queued.radioSaveNoticeShown);
    otherToast.hidden = true;
    queued.maybeShowRadioSaveNotice();
    assert(queued.toastCount == 1 && queued.radioSaveNoticeShown);
    assert(std::strcmp(queued.toastText, "Ошибка базы или записи радио. Данные могут не сохраняться.") == 0);
    queued.maybeShowNodeCapacityNotice();
    assert(queued.toastCount == 1 && !queued.nodeCapacityNoticeShown);
    queued.toastBtn->hidden = true;
    queued.maybeShowNodeCapacityNotice();
    assert(queued.toastCount == 2 && queued.nodeCapacityNoticeShown);
    queued.toastBtn->hidden = true;
    queued.maybeShowRadioSaveNotice();
    assert(queued.toastCount == 2); // ошибка остаётся липкой, тост один раз

    FakeView history; history.historyFailed = true;
    GermesUI h(&history);
    h.maybeShowHistorySaveNotice(); assert(h.toastCount == 0);
    h.current = GermesUI::Screen::LOCK;
    h.maybeShowHistorySaveNotice(); assert(h.toastCount == 0);
    h.current = GermesUI::Screen::MENU; asleep = true;
    h.maybeShowHistorySaveNotice(); assert(h.toastCount == 0);
    asleep = false; h.toast("busy");
    h.maybeShowHistorySaveNotice(); assert(!h.historySaveNoticeShown);
    h.toastBtn->hidden = true;
    h.maybeShowHistorySaveNotice();
    assert(h.historySaveNoticeShown && h.toastCount == 2);
    assert(std::strcmp(h.toastText, "Ошибка истории. Новые сообщения могут не сохраниться.") == 0);
    h.toastBtn->hidden = true; h.maybeShowHistorySaveNotice();
    assert(h.toastCount == 2);

    FakeView archive;archive.incomplete=true;
    GermesUI a(&archive);
    a.maybeShowDmCacheNotice();assert(!a.toastCount);
    a.current=GermesUI::Screen::LOCK;a.maybeShowDmCacheNotice();assert(!a.toastCount);
    a.current=GermesUI::Screen::MENU;asleep=true;
    a.maybeShowDmCacheNotice();assert(!a.toastCount);asleep=false;
    GermesConfig::instance().failed=true;
    a.maybeShowConfigSaveNotice();assert(a.toastCount==1 && a.configSaveNoticeShown);
    a.maybeShowDmCacheNotice();assert(a.toastCount==1 && !a.dmCacheNoticeShown);
    a.toastBtn->hidden=true;a.maybeShowDmCacheNotice();
    assert(a.toastCount==2 && a.dmCacheNoticeShown);
    a.toastBtn->hidden=true;a.maybeShowConfigSaveNotice();a.maybeShowDmCacheNotice();
    assert(a.toastCount==2);

    // Полное хранилище возникло в детекторе до окончания троттлинга.
    ui.current = GermesUI::Screen::TOOL_DETECTOR;
    view.nodesDirty = true; view.toolsDirty = true; ui.now = 1000;
    ui.refreshTools();
    assert(ui.refreshCount == 0 && view.nodesDirty && !view.toolsDirty);
    ui.now = 3100; ui.finger = true;
    ui.refreshTools();
    assert(ui.refreshCount == 0 && view.nodesDirty); // не перерисовать под пальцем
    ui.finger = false;
    ui.refreshTools();
    assert(ui.refreshCount == 1 && ui.detectorWarning && !view.nodesDirty);
    ui.now = 7000;
    ui.refreshTools();
    assert(ui.refreshCount == 1); // флаг не зациклен

    // При первом открытии экран мог не успеть отрисоваться под пальцем.
    // Настоящий guard обязан запросить повтор даже без нового пакета.
    ui.finger = true;
    ui.refreshDetector();
    assert(view.nodesDirty && ui.refreshCount == 1);
    ui.finger = false;
    ui.refreshTools();
    assert(!view.nodesDirty && ui.refreshCount == 2 && ui.detectorWarning);
}
