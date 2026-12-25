// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>
#include <cairo.h>

namespace Inkscape::LivePathEffect {

// NRStyle caches one pattern across different target surfaces, including
// successive PNG bands. Never size this to the first clip or paintbox (which
// can even have zero height for a horizontal stroke). Bound the complete
// mesh, including caps, overscan and the fitted cubic control polygons.
class RibbonSampling {
    static constexpr int tile = 32;
    static constexpr int max_side = 8192;
    static constexpr int max_pixels = 1024 * 1024;
    static constexpr int cache_pixels = 24 * max_pixels;
    struct Box {
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        void include(double x, double y) {
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x);
            y1 = std::max(y1, y);
        }
    };
    using RGBA = std::array<double, 4>;
    struct Vertex { double x, y; RGBA color; };
    Vertex vertices[4]{};
    cairo_matrix_t matrix{};
    Box bounds, patch;
    // Bound long oblique strips in diagonal directions too. Their ordinary
    // axis-aligned boxes can consist almost entirely of empty space.
    struct Risk { Box xy, diagonal; unsigned char rate; };
    Box diagonal;
    std::vector<Risk> risks;

    // Cap both an individual raster and the total held by the style caches.
    struct Reservation {
        static inline std::atomic<int> pixels{0};
        int size;
        explicit Reservation(int n) : size(n) { pixels += n; }
        ~Reservation() { pixels -= size; }
    };

    using Surface = std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)>;
    Surface render(cairo_pattern_t *mesh, int x, int y, int width, int height, int scale) const {
        Surface image(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width*scale, height*scale),
                      cairo_surface_destroy);
        auto cr = cairo_create(image.get());
        cairo_scale(cr, scale, scale);
        cairo_translate(cr, -x, -y);
        cairo_transform(cr, &matrix);
        cairo_set_source(cr, mesh);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        cairo_paint(cr);
        auto status = cairo_status(cr);
        cairo_destroy(cr);
        cairo_surface_flush(image.get());
        if (status || cairo_surface_status(image.get())) image.reset();
        return image;
    }

    static uint32_t *row(cairo_surface_t *s, int y) {
        return reinterpret_cast<uint32_t *>(cairo_image_surface_get_data(s) + y*cairo_image_surface_get_stride(s));
    }

    // Average premultiplied ARGB32. An uncovered *mesh* sample is not a
    // transparent stop: the original fill/stroke supplies silhouette coverage
    // once, later. A white companion mesh disambiguates zero-alpha paint.
    static void resolve(int rate, uint32_t *out, int width, uint32_t const *src, int stride, uint32_t const *mask) {
        for (int x = 0; x < width; ++x) {
            unsigned rb = 0, ag = 0, n = 0;
            for (int j = 0; j < rate; ++j) {
                for (int i = 0; i < rate; ++i) {
                    int k = j*stride + x*rate + i;
                    auto p = src[k];
                    if (!(mask ? mask[k] : p)) continue;
                    rb += p & 0xff00ff;
                    ag += (p >> 8) & 0xff00ff;
                    ++n;
                }
            }
            if (n) {
                auto average = [n](unsigned v) {
                    return (((v & 65535) + n/2) / n) | ((((v >> 16) + n/2) / n) << 16);
                };
                out[x] = average(rb) | (average(ag) << 8);
            }
        }
    }

public:
    bool enabled = false;
    bool needs_mask = false;

    explicit RibbonSampling(cairo_t *cr) {
        if (!cr || cairo_status(cr)) return;
        auto target = cairo_get_group_target(cr);
        if (cairo_surface_get_type(target) != CAIRO_SURFACE_TYPE_IMAGE) return;
        double sx, sy, dx, dy;
        cairo_surface_get_device_scale(target, &sx, &sy);
        cairo_surface_get_device_offset(target, &dx, &dy);
        // DrawingSurface origins differ by whole logical pixels. Other
        // surface scales/offsets need not share the same sampling phase.
        if (sx != sy || sx < 1 || sx != std::floor(sx) ||
            dx != std::floor(dx) || dy != std::floor(dy)) return;
        cairo_get_matrix(cr, &matrix);
        cairo_matrix_t device{sx, 0, 0, sy, dx, dy};
        cairo_matrix_multiply(&matrix, &matrix, &device);
        enabled = true;
    }

    void point(double x, double y, int corner = -1, RGBA c = {}) {
        cairo_matrix_transform_point(&matrix, &x, &y);
        if (!(std::abs(x) < 1e8 && std::abs(y) < 1e8)) enabled = false;
        patch.include(x, y);
        diagonal.include(x+y, x-y);
        if (corner >= 0) {
            for (int i = 0; i < 3; ++i) c[i] *= c[3];
            vertices[corner] = {x, y, c};
            needs_mask |= c[3] < .01;
        }
    }

    void finishPatch() {
        bounds.include(patch.x0, patch.y0);
        bounds.include(patch.x1, patch.y1);
        if (bounds.x1-bounds.x0 > max_side || bounds.y1-bounds.y0 > max_side) {
            enabled = false;
            return;
        }
        // Projected color slope along and across the strip. Test both ends
        // so a collapsed tip is included even if its other end is broad.
        double slope = 0;
        for (int i = 0; i < 4; ++i) {
            auto &a = vertices[i], &b = vertices[(i+1)%4];
            double delta = 0;
            for (int k = 0; k < 4; ++k) delta = std::max(delta, std::abs(a.color[k]-b.color[k]));
            if (delta == 0) continue;
            // Under shear, row length overestimates strip separation.
            auto &c = vertices[(i+3)%4];
            double dx = b.x-a.x, dy = b.y-a.y;
            double tx = c.x-a.x, ty = c.y-a.y;
            double length = std::hypot(tx, ty);
            double distance = length > 1e-6 ? std::abs(tx*dy-ty*dx)/length : std::hypot(dx, dy);
            slope = std::max(slope, delta*255/std::max(.25, distance));
        }
        // Estimated maximum channel change per device pixel, in 8-bit units.
        // Reserve 8x for steep peaks where the extra samples recover
        // highlights that fit within one or two pixels.
        if (slope > 5) {
            try {
                unsigned char rate = slope > 160 ? 8 : slope > 10 ? 4 : 2;
                risks.push_back({patch, diagonal, rate});
            } catch (std::bad_alloc const &) {
                enabled = false;
            }
        }
        patch = diagonal = {};
    }

    bool needed() const {
        return enabled && !risks.empty() &&
               (bounds.x1-bounds.x0)*(bounds.y1-bounds.y0) <= max_pixels;
    }

    cairo_pattern_t *sample(cairo_pattern_t *mesh, cairo_pattern_t *mask) {
        if (!needed() || cairo_pattern_status(mesh) || (mask && cairo_pattern_status(mask))) return nullptr;
        int left = std::floor(bounds.x0)-1, top = std::floor(bounds.y0)-1;
        int w = std::ceil(bounds.x1)-left+1, h = std::ceil(bounds.y1)-top+1;
        if (w > max_side || h > max_side || w*h > max_pixels) return nullptr;
        auto budget = std::make_unique<Reservation>(w*h);
        if (Reservation::pixels > cache_pixels) return nullptr;
        matrix.x0 -= left;
        matrix.y0 -= top;
        int cols = (w+tile-1)/tile, rows = (h+tile-1)/tile;
        std::vector<unsigned char> active(cols*rows);
        for (auto const &[r, d, rate] : risks) {
            int x0 = int(r.x0-left-1)/tile, x1 = int(r.x1-left+1)/tile;
            int y0 = int(r.y0-top-1)/tile, y1 = int(r.y1-top+1)/tile;
            for (int y = y0; y <= y1; ++y) {
                double a = top+y*tile-1, b = a+tile+2;
                for (int x = x0; x <= x1; ++x) {
                    double lo = left+x*tile-1, hi = lo+tile+2;
                    if (lo+a <= d.x1 && hi+b >= d.x0 && lo-b <= d.y1 && hi-a >= d.y0) {
                        active[y*cols+x] = std::max(active[y*cols+x], rate);
                    }
                }
            }
        }
        auto output = render(mesh, 0, 0, w, h, 1);
        if (!output) return nullptr;
        static cairo_user_data_key_t key;
        if (cairo_surface_set_user_data(output.get(), &key, budget.get(),
                [](void *p) { delete static_cast<Reservation *>(p); })) return nullptr;
        budget.release();

        // Coalesce neighboring tiles. Pad each run by one device pixel and
        // write disjoint interiors on the same integer-aligned sample grid.
        // At most 12 tiles per run, under 3.3 MiB per 8x scratch surface.
        for (int j = 0; j < rows; ++j) {
            for (int i = 0; i < cols;) {
                int rate = active[j*cols+i];
                if (!rate) { ++i; continue; }
                int first = i++;
                while (i < cols && i-first < 8 && active[j*cols+i] == rate) ++i;
                int x = first*tile, y = j*tile;
                int end = j+1;
                while (end < rows && (end-j+1)*(i-first) <= 12) {
                    auto begin = active.begin() + end*cols + first;
                    if (!std::all_of(begin, begin+(i-first), [rate](int n) { return n == rate; })) break;
                    std::fill_n(begin, i-first, 0);
                    ++end;
                }
                int width = std::min(w, i*tile)-x, height = std::min(h, end*tile)-y;
                auto high = render(mesh, x-1, y-1, width+2, height+2, rate);
                Surface coverage(nullptr, cairo_surface_destroy);
                if (mask) coverage = render(mask, x-1, y-1, width+2, height+2, rate);
                if (!high || (mask && !coverage)) return nullptr;
                for (int k = 0; k < height; ++k) {
                    int line = (k+1)*rate;
                    resolve(rate, row(output.get(), y+k)+x, width, row(high.get(), line)+rate,
                            (width+2)*rate, mask ? row(coverage.get(), line)+rate : nullptr);
                }
            }
        }
        cairo_surface_mark_dirty(output.get());
        auto result = cairo_pattern_create_for_surface(output.get());
        cairo_pattern_set_matrix(result, &matrix);
        cairo_pattern_set_filter(result, CAIRO_FILTER_NEAREST);
        if (!cairo_pattern_status(result)) return result;
        cairo_pattern_destroy(result);
        return nullptr;
    }
};

} // namespace Inkscape::LivePathEffect
