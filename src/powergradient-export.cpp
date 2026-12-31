// SPDX-License-Identifier: GPL-2.0-or-later
#include "live_effects/powergradient-export.h"

#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <string_view>
#include <glibmm/miscutils.h>
#include <2geom/transforms.h>

#include "document.h"
#include "display/cairo-utils.h"
#include "display/drawing-context.h"
#include "display/drawing-item.h"
#include "display/drawing.h"
#include "extension/db.h"
#include "extension/output.h"
#include "helper/pixbuf-ops.h"
#include "live_effects/lpe-powergradient.h"
#include "object/sp-image.h"
#include "object/sp-mesh-gradient.h"
#include "object/sp-shape.h"
#include "style.h"
#include "util/scope_exit.h"
#include "xml/repr.h"
#include "xml/simple-document.h"

namespace Inkscape::PowerGradientExport {
namespace {

using Node = XML::Node;
using Gradient = LivePathEffect::LPEPowerGradient;

bool definition(Node *node)
{
    return !strcmp(node->name(), "inkscape:path-effect") &&
           !g_strcmp0(node->attribute("effect"), "powergradient");
}

bool mesh(Node *node)
{
    return !strcmp(node->name(), "svg:meshgradient");
}

bool containsGradient(Node *parent)
{
    for (auto n = parent->firstChild(); n; n = n->next()) {
        if (definition(n) || mesh(n) || containsGradient(n)) return true;
    }
    return false;
}

template <typename Visit>
void walk(Node *parent, Visit const &visit)
{
    for (auto n = parent->firstChild(); n;) {
        auto next = n->next();
        if (visit(n)) walk(n, visit);
        n = next;
    }
}

// Cairo image dimensions and a 256 MB limit per ARGB surface.
bool fitsBitmap(double w, double h)
{
    return w > 0 && h > 0 && w <= 32767 && h <= 32767 && w * h <= 64000000;
}

// Render in local coordinates. The replacement inherits the same transform,
// ancestors and stacking order. Only the item's own opacity, mask and filters
// are baked in, so an enclosing translucent layer is composited just once.
bool bitmap(Node *image, SPItem *item, double dpi)
{
    auto box = item->visualBounds();
    if (!box || box->hasZeroArea()) return false;
    auto affine = item->i2doc_affine();
    double scale = dpi / 96 * std::max(affine.expansionX(), affine.expansionY());
    double w = std::ceil(box->width() * scale) + 2;
    double h = std::ceil(box->height() * scale) + 2;
    if (scale <= 0 || !fitsBitmap(w, h)) return false;
    auto origin = box->min() - Geom::Point(1, 1) / scale;
    Drawing drawing;
    auto key = SPItem::display_key_new(1);
    auto root = item->invoke_show(drawing, key, SP_ITEM_SHOW_DISPLAY);
    if (!root) return false;
    drawing.setRoot(root);
    auto hide = scope_exit([&] { item->invoke_hide(key); });
    root->setTransform(Geom::Translate(-origin) * Geom::Scale(scale));
    drawing.setExact();
    auto area = Geom::IntRect::from_xywh(0, 0, int(w), int(h));
    drawing.update(area);
    auto surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, int(w), int(h));
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return false;
    }
    {
        DrawingContext dc(surface, Geom::Point(0, 0));
        drawing.render(dc, area, DrawingItem::RENDER_BYPASS_CACHE);
    }
    Pixbuf pixels(surface);
    sp_embed_image(image, &pixels);
    image->setAttributeSvgDouble("x", origin.x());
    image->setAttributeSvgDouble("y", origin.y());
    image->setAttributeSvgDouble("width", w / scale);
    image->setAttributeSvgDouble("height", h / scale);
    image->setAttribute("preserveAspectRatio", "none");
    return true;
}

std::string rasterizePage(SPDocument &copy, XML::Document *xml, double dpi)
{
    // Metafile exporters write RGB DIBs. Composite the page once instead
    // of placing opaque rectangles over other objects in the drawing.
    auto area = *copy.preferredBounds();
    auto bounds = copy.getViewBox();
    auto scale = dpi / 96.;
    if (!fitsBitmap(std::ceil(area.width() * scale), std::ceil(area.height() * scale))) {
        return "Page is too large to rasterize.";
    }
    std::unique_ptr<Pixbuf> pixels(sp_generate_internal_bitmap(&copy, area, dpi));
    if (!pixels) return "Cannot rasterize the export page.";
    auto cr = cairo_create(pixels->getSurfaceRaw());
    cairo_set_operator(cr, CAIRO_OPERATOR_DEST_OVER);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    cairo_destroy(cr);
    auto root = xml->root();
    while (auto first = root->firstChild()) root->removeChild(first);
    auto image = xml->createElement("svg:image");
    sp_embed_image(image, pixels.get());
    image->setAttributeSvgDouble("x", bounds.left());
    image->setAttributeSvgDouble("y", bounds.top());
    image->setAttributeSvgDouble("width", bounds.width());
    image->setAttributeSvgDouble("height", bounds.height());
    root->appendChild(image);
    GC::release(image);
    return {};
}

void removeHiddenEffects(Node *node, std::set<std::string> const &effects)
{
    // A hidden Power Gradient displays ordinary paint. Drop just
    // that effect reference, retaining e.g. an active PowerStroke.
    if (auto stack = node->attribute("inkscape:path-effect")) {
        auto refs = g_strsplit(stack, ";", -1);
        std::string keep;
        for (auto ref = refs; *ref; ++ref) {
            if (effects.count(g_strstrip(*ref))) continue;
            if (!keep.empty()) keep += ";";
            keep += *ref;
        }
        g_strfreev(refs);
        if (keep.empty()) node->removeAttribute("inkscape:path-effect");
        else node->setAttribute("inkscape:path-effect", keep);
    }
}

void copyAttributes(Node *node, Node *replacement, bool vector, Format format)
{
    auto css = sp_repr_css_attr(node, "style");
    // Rasterization already includes the local clipping, opacity and filters.
    auto copy = [&](char const *key) {
        if (auto value = sp_repr_css_property(css, key, node->attribute(key))) replacement->setAttribute(key, value);
    };
    copy("mix-blend-mode");
    copy("isolation");
    if (vector) {
        for (auto key : {"display", "visibility", "filter", "mask", "clip-path"}) copy(key);
    }
    sp_repr_css_attr_unref(css);
    for (auto key : {"transform", "inkscape:label"}) {
        if (auto value = node->attribute(key)) replacement->setAttribute(key, value);
    }
    if (format == Format::Plain) replacement->removeAttribute("inkscape:label");
}

} // namespace

bool needed(SPDocument *doc)
{
    return doc && containsGradient(doc->getReprRoot());
}

Format format(Extension::Output const *extension, SPDocument *document)
{
    if (!extension || extension->is_raster() || !needed(document)) return Format::Other;
    std::string_view id = extension->get_id();
    if (id == SP_MODULE_KEY_OUTPUT_SVG || id == SP_MODULE_KEY_OUTPUT_SVGZ) return Format::Plain;
    if (id == SP_MODULE_KEY_OUTPUT_SVG_INKSCAPE || id == SP_MODULE_KEY_OUTPUT_SVGZ_INKSCAPE) return Format::Mesh;
    std::string_view suffix = extension->get_extension() ? extension->get_extension() : "";
    if (suffix == ".emf" || suffix == ".wmf") return Format::Page;
    for (auto geometry : {".dxf", ".plt", ".hpgl", ".gcode", ".pov"}) {
        if (suffix == geometry) return Format::Unsupported;
    }
    return Format::Bitmap;
}

bool isSource(SPDocument const *doc, std::string const &filename)
{
    auto original = doc->getDocumentFilename();
    if (!original || !*original) return false;
    std::error_code ec;
    return Glib::canonicalize_filename(filename) == Glib::canonicalize_filename(original) ||
           std::filesystem::equivalent(filename, original, ec);
}

std::string save(SPDocument &copy, Extension::Output &extension, Format format, std::string const &filename)
{
    if (!copy.getOriginalDocument() || isSource(&copy, filename)) return "Choose a separate export file.";
    copy.ensureUpToDate();
    std::map<std::string, SPItem *> targets;
    std::set<std::string> ids;
    std::set<std::string> effects;
    std::string error;
    walk(copy.getReprRoot(), [&](Node *node) {
        auto id = node->attribute("id");
        if (!id) return true;
        ids.insert(id);
        if (definition(node)) effects.insert("#" + std::string(id));
        auto item = dynamic_cast<SPItem *>(copy.getObjectByRepr(node));
        if (!item) return true;
        auto lpe = dynamic_cast<SPLPEItem *>(item);
        auto pg = lpe ? dynamic_cast<Gradient *>(lpe->getFirstPathEffectOfType(LivePathEffect::POWERGRADIENT)) : nullptr;
        if (pg && pg->isVisible()) {
            auto path = dynamic_cast<SPShape *>(item);
            if (!path) error = std::string("Unsupported Power Gradient on ") + id;
            else if (auto reason = pg->diagnostic(path); !reason.empty()) error = reason;
            targets.emplace(id, item);
        } else if (format != Format::Mesh &&
                   (dynamic_cast<SPMeshGradient *>(item->style->getFillPaintServer()) ||
                    dynamic_cast<SPMeshGradient *>(item->style->getStrokePaintServer()))) {
            targets.emplace(id, item);
        }
        return true;
    });
    if (!error.empty()) return "Cannot export Power Gradient " + error;

    if (format == Format::Unsupported) {
        if (!targets.empty()) return "This format cannot preserve gradient paint. Choose PDF, SVG or a bitmap format.";
        extension.save(&copy, filename.c_str());
        return {};
    }

    // Run native SVG processing (including Plain SVG namespace pruning) on
    // a small copy. Retain evaluated live paint until every replacement is
    // complete. Binding thousands of generated stops to SPObjects here would
    // create redundant IDs and trigger another full round of style updates.
    std::unique_ptr<SPDocument> processed;
    if (format == Format::Plain || format == Format::Mesh) {
        processed = copy.copy();
        processed->ensureUpToDate();
        // The SVGZ wrappers omit the processing actions defined on SVG.
        auto svg = Extension::db.get(format == Format::Plain ? SP_MODULE_KEY_OUTPUT_SVG : SP_MODULE_KEY_OUTPUT_SVG_INKSCAPE);
        if (!svg) throw Extension::Output::save_failed();
        svg->run_processing_actions(processed.get());
    }
    auto xml = new XML::SimpleDocument();
    auto release = scope_exit([&] { if (xml) GC::release(xml); });
    auto source = processed ? processed.get() : &copy;
    for (auto node = source->getReprDoc()->firstChild(); node; node = node->next()) {
        auto child = node->duplicate(xml);
        xml->appendChild(child);
        GC::release(child);
    }
    processed.reset();
    auto dpi = extension.get_param_int("resolution", 192);
    if (format == Format::Page && !targets.empty()) {
        if (auto reason = rasterizePage(copy, xml, dpi); !reason.empty()) return reason;
        targets.clear();
    }
    unsigned serial = 0;
    walk(xml->root(), [&](Node *node) {
        if (!error.empty()) return false;
        if (definition(node) || (format != Format::Mesh && mesh(node))) {
            node->parent()->removeChild(node);
            return false;
        }
        if (node->attribute("powergradient-owned")) node->removeAttribute("powergradient-owned");
        auto id = node->attribute("id");
        if (!id) return true;
        auto it = targets.find(id);
        if (it == targets.end()) {
            removeHiddenEffects(node, effects);
            return true;
        }
        auto item = it->second;
        auto path = dynamic_cast<SPShape *>(item);
        auto pg = path ? path->getFirstPathEffectOfType(LivePathEffect::POWERGRADIENT) : nullptr;
        bool vector = format != Format::Bitmap && pg && pg->isVisible();
        auto replacement = xml->createElement(vector ? "svg:g" : "svg:image");
        auto done = scope_exit([&] { GC::release(replacement); });
        if (vector) {
            std::string prefix;
            do {
                prefix = "pg" + std::to_string(++serial);
                auto first = ids.lower_bound(prefix);
                if (first == ids.end() || !first->starts_with(prefix)) break;
            } while (true);
            if (!LivePathEffect::renderPowerGradient(replacement, path, prefix, format == Format::Mesh)) {
                error = std::string("Cannot flatten Power Gradient ") + id;
                return false;
            }
        } else if (!bitmap(replacement, item, dpi)) {
            error = std::string("Cannot rasterize ") + id + ". Check the object bounds or reduce the export resolution.";
            return false;
        }
        replacement->setAttribute("id", id);
        copyAttributes(node, replacement, vector, format);
        auto parent = node->parent();
        parent->addChild(replacement, node);
        parent->removeChild(node);
        targets.erase(it);
        return false;
    });
    if (!error.empty()) return error;
    if (!targets.empty()) return "Could not locate gradient object " + targets.begin()->first + " in export copy.";
    if (format == Format::Bitmap || format == Format::Page) {
        std::unique_ptr<SPDocument> result(SPDocument::createDoc(xml, copy.getDocumentFilename(),
                                            copy.getDocumentBase(), copy.getDocumentName(), false, nullptr));
        xml = nullptr; // owned by result
        result->ensureUpToDate();
        extension.save(result.get(), filename.c_str());
    } else if (!writeCompact(xml, copy.getDocumentBase(), filename)) {
        throw Extension::Output::save_failed();
    }
    return {};
}

} // namespace Inkscape::PowerGradientExport
