#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <utility>

// Stored in thousandths of the image. Vertex 1 supplies the x/y fields of the record.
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
            const int32_t side = turn(a,b,{(uint16_t)x,(uint16_t)y});
            if (!side && !separate(a.x,b.x,x,x) && !separate(a.y,b.y,y,y)) return true;
            if ((a.y > y) != (b.y > y) && ((side > 0) == (b.y > a.y))) inside = !inside;
        }
        return inside;
    }

    // Rasterize the actual edge, never an artificial line along the clipped viewport.
    // A three-pixel stroke stays visible at each zoom level. Skip off-screen spans.
    static void stroke(uint16_t *buf, int w, int h, int x0, int y0, int x1, int y1, uint16_t color)
    {
        if (separate(x0, x1, -1, w) || separate(y0, y1, -1, h)) return;
        const int dx = x1 >= x0 ? x1 - x0 : x0 - x1;
        const int dy = y1 >= y0 ? y1 - y0 : y0 - y1;
        const bool steep = dy > dx;
        if (steep) {
            std::swap(x0, y0);
            std::swap(x1, y1);
        }
        if (x0 > x1) {
            std::swap(x0, x1);
            std::swap(y0, y1);
        }
        const int limit = steep ? h : w;
        const int across = steep ? w : h;
        const int first = x0 < 0 ? 0 : x0;
        // Start the integer line at the first visible column, retaining its slope.
        const int length = x1 == x0 ? 1 : x1 - x0;
        const int rise = steep ? dx : dy;
        const int step = y1 < y0 ? -1 : 1;
        const int initial = (first - x0) * rise + length / 2;
        int center = y0 + step * (initial / length);
        int error = initial % length;
        for (int pos = first; pos < limit && pos <= x1; ++pos) {
            for (int k = center - 1; k <= center + 1; ++k)
                if (k >= 0 && k < across)
                    buf[steep ? pos * w + k : k * w + pos] = color;
            error += rise;
            if (error >= length) {
                center += step;
                error -= length;
            }
        }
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
            const float sx = (v[i].x*(mapW-1)/1000.0f-ox)*scale;
            const float sy = (v[i].y*(mapH-1)/1000.0f-oy)*scale;
            x[i] = int(sx + (sx >= 0 ? 0.5f : -0.5f));
            y[i] = int(sy + (sy >= 0 ? 0.5f : -0.5f));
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
        for (unsigned i = 1; i < count; ++i)
            stroke(buf,w,h,x[i-1],y[i-1],x[i],y[i],color);
        if (count >= 3)
            stroke(buf,w,h,x[count-1],y[count-1],x[0],y[0],color);
        if (draft) {
            for (unsigned i = 0; i < count; ++i)
                for (int dy = -5; dy <= 5; ++dy)
                    for (int dx = -5; dx <= 5; ++dx)
                        if (x[i]+dx >= 0 && x[i]+dx < w && y[i]+dy >= 0 && y[i]+dy < h)
                            buf[(y[i]+dy)*w+x[i]+dx] = dx*dx+dy*dy < 20 ? color : 0xffff;
        }
    }
};
