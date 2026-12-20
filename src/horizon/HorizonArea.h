#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Stored in thousandths of the original image. Vertex 1 is the POI anchor.
struct GmArea {
    struct Vertex { uint16_t x, y; };
    Vertex v[6]{};
    uint8_t count = 0;

    static int32_t turn(Vertex a, Vertex b, Vertex c)
    {
        return (int32_t(b.x)-a.x)*(int32_t(c.y)-a.y) - (int32_t(b.y)-a.y)*(int32_t(c.x)-a.x);
    }
    static bool separate(int a, int b, int c, int d)
    {
        return (a < c && a < d && b < c && b < d) || (a > c && a > d && b > c && b > d);
    }
    static bool sameSign(int32_t a, int32_t b) { return (a < 0 && b < 0) || (a > 0 && b > 0); }

    bool valid(uint16_t x, uint16_t y) const
    {
        if (count < 3 || count > 6 || v[0].x != x || v[0].y != y) return false;
        for (unsigned i = 0; i < count; ++i)
            if (v[i].x > 1000 || v[i].y > 1000) return false;
        for (unsigned i = 0; i < count; ++i) {
            const Vertex a = v[i], b = v[(i+1)%count];
            if (!turn(a, b, v[(i+2)%count])) return false;
            for (unsigned j = i+2; j < count; ++j) {
                if (i == 0 && j+1 == count) continue;
                const Vertex c = v[j], d = v[(j+1)%count];
                if (!separate(a.x,b.x,c.x,d.x) && !separate(a.y,b.y,c.y,d.y) &&
                    !sameSign(turn(a,b,c),turn(a,b,d)) && !sameSign(turn(c,d,a),turn(c,d,b))) return false;
            }
        }
        return true;
    }
    bool operator==(const GmArea &other) const
    {
        return count == other.count && count <= 6 && !memcmp(v, other.v, sizeof(Vertex)*count);
    }
    static bool readCoord(const char *&p, const char *end, uint16_t &value)
    {
        const char *start = p;
        unsigned n = 0;
        while (p < end && *p >= '0' && *p <= '9') {
            if (p-start >= 4) return false;
            n = n*10 + unsigned(*p++ - '0');
        }
        if (p == start || n > 1000) return false;
        value = (uint16_t)n;
        return true;
    }
    bool parse(const char *p, const char *end, uint16_t x, uint16_t y)
    {
        GmArea candidate;
        candidate.v[candidate.count++] = {x,y};
        while (p < end) {
            if (candidate.count >= 6) return false;
            auto &vertex = candidate.v[candidate.count++];
            if (!readCoord(p, end, vertex.x) || p == end || *p++ != ',' || !readCoord(p,end,vertex.y))
                return false;
            if (p < end && (*p++ != ';' || p == end)) return false;
        }
        if (!candidate.valid(x,y)) return false;
        *this = candidate;
        return true;
    }
    bool encode(char *out, size_t cap, uint16_t x, uint16_t y) const
    {
        if (!valid(x,y)) return false;
        for (unsigned i = 1; i < count; ++i) {
            int n = snprintf(out,cap,"%s%u,%u",i > 1 ? ";" : "",unsigned(v[i].x),unsigned(v[i].y));
            if (n < 0 || size_t(n) >= cap) return false;
            cap -= n;
            out += n;
        }
        return true;
    }
    bool contains(int x, int y) const
    {
        if (count < 3 || count > 6 || x < 0 || x > 1000 || y < 0 || y > 1000) return false;
        bool inside = false;
        for (unsigned i = 0; i < count; ++i) {
            Vertex a = v[i], b = v[(i+1)%count];
            if ((a.y > y) != (b.y > y) &&
                ((turn(a,b,{(uint16_t)x,(uint16_t)y}) > 0) == (b.y > a.y))) inside = !inside;
        }
        return inside;
    }

    // Clip each scanline to the existing viewport. No full-screen overlay
    // allocation, and no modification of the original or preview bitmap.
    void paint(uint16_t *buf, int w, int h, int mapW, int mapH, float ox, float oy,
               float scale, uint32_t rgb, bool draft = false) const
    {
        if (!buf || !count || count > 6 || w <= 0 || h <= 0) return;
        const uint16_t color = ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 31);
        int x[6], y[6], top = h, bottom = 0;
        for (unsigned i = 0; i < count; ++i) {
            x[i] = int((v[i].x*(mapW-1)/1000.0f-ox)*scale+0.5f);
            y[i] = int((v[i].y*(mapH-1)/1000.0f-oy)*scale+0.5f);
            if (y[i] < top) top = y[i];
            if (y[i] > bottom) bottom = y[i];
        }
        if (top < 0) top = 0;
        if (bottom > h) bottom = h;
        for (int row = top; count >= 3 && row < bottom; ++row) {
            int cuts[6], n = 0;
            for (unsigned i = 0; i < count; ++i) {
                unsigned j = (i+1)%count;
                if ((y[i] > row) == (y[j] > row)) continue;
                const int col = x[i] + (row-y[i])*(x[j]-x[i])/(y[j]-y[i]);
                int k = n++;
                while (k && cuts[k-1] > col) { cuts[k] = cuts[k-1]; --k; }
                cuts[k] = col;
            }
            for (int i = 0; i+1 < n; i+=2) {
                int begin = cuts[i] < 0 ? 0 : cuts[i], end = cuts[i+1] > w ? w : cuts[i+1];
                for (int col = begin; col < end; ++col) {
                    uint16_t &pixel = buf[row*w+col];
                    pixel = (pixel & color) + (((pixel ^ color) & 0xf7de) >> 1);
                }
            }
        }
        if (draft) {
            for (unsigned i = 0; i < count; ++i)
                for (int dy = -5; dy <= 5; ++dy)
                    for (int dx = -5; dx <= 5; ++dx)
                        if (x[i]+dx >= 0 && x[i]+dx < w && y[i]+dy >= 0 && y[i]+dy < h)
                            buf[(y[i]+dy)*w+x[i]+dx] = dx*dx+dy*dy < 20 ? color : 0xffff;
        }
    }
};
