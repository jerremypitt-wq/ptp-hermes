#pragma once
struct LGFX_ELECROW_ADV_70 {
    void init() {} void setRotation(int) {}
    void fillScreen(int) {} void setTextColor(int,int) {} void setTextSize(int) {}
    void setCursor(int,int) {} void println(const char *) {}
    template<typename... T> void printf(const char *,T...) {}
    void fillRect(int,int,int,int,int) {}
    bool getTouch(uint16_t *,uint16_t *) { return false; }
};
