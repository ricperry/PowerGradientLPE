// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/powergradient-sampling.h"
#include <cassert>

using Inkscape::LivePathEffect::RibbonSampling;

// Model NRStyle reusing a single pattern across disjoint drawing surfaces.
// Build on a clipped band, then use on another band with a different origin.
static cairo_pattern_t *ribbon(cairo_t *cr, double length, double width)
{
    RibbonSampling plan(cr);
    auto mesh = cairo_pattern_create_mesh();
    cairo_mesh_pattern_begin_patch(mesh);
    for (int i = 0; i < 4; ++i) {
        double x = i == 1 || i == 2 ? length : 0;
        double y = i >= 2 ? width : 0;
        double v = i >= 2 ? 1 : 0;
        if (i) cairo_mesh_pattern_line_to(mesh, x, y);
        else cairo_mesh_pattern_move_to(mesh, x, y);
        cairo_mesh_pattern_set_corner_color_rgb(mesh, i, v, v, v);
        plan.point(x, y, i, {v, v, v, 1});
    }
    plan.finishPatch();
    cairo_mesh_pattern_end_patch(mesh);
    auto result = plan.sample(mesh, nullptr);
    cairo_pattern_destroy(mesh);
    return result;
}

static std::vector<uint32_t> band(int scale, int origin, int height, cairo_pattern_t *&cached)
{
    int w = 512*scale, h = height*scale;
    std::vector<uint32_t> pixels(w*h);
    auto image = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char *>(pixels.data()),
                                                    CAIRO_FORMAT_ARGB32, w, h, w*4);
    cairo_surface_set_device_scale(image, scale, scale);
    cairo_surface_set_device_offset(image, 0, -origin*scale);
    auto cr = cairo_create(image);
    cairo_rectangle(cr, 0, origin, 512, height);
    cairo_clip(cr);
    cairo_translate(cr, 16.25, 8.75);
    cairo_rotate(cr, .27);
    cairo_scale(cr, 1.07, .73);
    if (!cached) cached = ribbon(cr, 460, 4);
    assert(cached && cairo_pattern_get_type(cached) == CAIRO_PATTERN_TYPE_SURFACE);
    cairo_set_source(cr, cached);
    cairo_paint(cr);
    assert(!cairo_status(cr));
    cairo_destroy(cr);
    cairo_surface_destroy(image);
    assert(std::count_if(pixels.begin(), pixels.end(), [](auto v) { return v != 0; }) > 100);
    return pixels;
}

// A top patch can erase an earlier one even where its alpha is zero.
// Compare independent batches with one Cairo mesh on the same device grid.
static std::vector<uint32_t> overlaps(bool batched, bool adaptive)
{
    std::vector<uint32_t> pixels(256*96);
    auto target = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char *>(pixels.data()),
                                                     CAIRO_FORMAT_ARGB32, 256, 96, 256*4);
    auto cr = cairo_create(target);
    cairo_translate(cr, 12.25, 6.75);
    cairo_rotate(cr, .06);
    RibbonSampling plan(cr);
    if (batched) plan.beginBatches(adaptive);
    auto patch = [&](int n, cairo_pattern_t *mesh, cairo_pattern_t *mask) {
        cairo_mesh_pattern_begin_patch(mesh);
        cairo_mesh_pattern_begin_patch(mask);
        for (int i = 0; i < 4; ++i) {
            double x = (i == 1 || i == 2 ? 155 : 0) + 26*n;
            double y = (i >= 2 ? 28 : 0) + 9*n;
            double alpha = n == 2 ? 0 : .6;
            double red = n == 0 ? 1 : 0;
            double blue = i >= 2 ? 1 : 0;
            for (auto p : {mesh, mask}) {
                if (i) cairo_mesh_pattern_line_to(p, x, y);
                else cairo_mesh_pattern_move_to(p, x, y);
            }
            cairo_mesh_pattern_set_corner_color_rgba(mesh, i, red, 0, blue, alpha);
            cairo_mesh_pattern_set_corner_color_rgb(mask, i, 1, 1, 1);
            plan.point(x, y, i, {red, 0, blue, alpha});
        }
        plan.finishPatch();
        cairo_mesh_pattern_end_patch(mesh);
        cairo_mesh_pattern_end_patch(mask);
        if (batched) plan.finishBatch();
    };
    std::vector<cairo_pattern_t *> meshes, masks;
    for (int i = 0; i < 3; ++i) {
        if (batched || i == 0) {
            meshes.push_back(cairo_pattern_create_mesh());
            masks.push_back(cairo_pattern_create_mesh());
        }
        patch(i, meshes.back(), masks.back());
    }
    auto pattern = batched ? plan.composite([&](size_t i, auto draw) {
        return draw(meshes[i], masks[i]);
    }, [] { assert(false); }) : adaptive ? plan.sample(meshes[0], masks[0]) : cairo_pattern_reference(meshes[0]);
    assert(pattern);
    cairo_set_source(cr, pattern);
    cairo_paint(cr);
    assert(!cairo_status(cr));
    cairo_pattern_destroy(pattern);
    for (auto p : meshes) cairo_pattern_destroy(p);
    for (auto p : masks) cairo_pattern_destroy(p);
    cairo_destroy(cr);
    cairo_surface_destroy(target);
    assert(pixels[20*256+30] && !pixels[40*256+100]);
    return pixels;
}

int main()
{
    for (bool adaptive : {false, true}) assert(overlaps(false, adaptive) == overlaps(true, adaptive));
    for (int scale : {1, 2}) {
        cairo_pattern_t *cached = nullptr, *fresh = nullptr;
        auto bottom = band(scale, 64, 96, cached);
        auto top = band(scale, 0, 64, cached);
        top.insert(top.end(), bottom.begin(), bottom.end());
        assert(top == band(scale, 0, 160, fresh));
        cairo_pattern_destroy(cached);
        cairo_pattern_destroy(fresh);
    }

    auto surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 16);
    auto cr = cairo_create(surface);
    assert(!ribbon(cr, 500, 150));   // broad
    assert(!ribbon(cr, 12000, 1));   // side cap
    cairo_rotate(cr, .78);
    assert(!ribbon(cr, 2000, 1));    // area cap
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    auto recording = cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, nullptr);
    cr = cairo_create(recording);
    assert(!ribbon(cr, 500, 1));     // vector backend
    cairo_destroy(cr);
    cairo_surface_destroy(recording);
}
