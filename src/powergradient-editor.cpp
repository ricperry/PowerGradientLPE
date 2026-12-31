// SPDX-License-Identifier: GPL-2.0-or-later
#include "live_effects/lpe-powergradient.h"
#include "live_effects/powergradient-text.h"

#include <algorithm>
#include <array>
#include <glibmm/i18n.h>
#include <atkmm/object.h>
#include <gtkmm/box.h>
#include <gtkmm/image.h>
#include <gtkmm/listbox.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/stack.h>
#include <gtkmm/stackswitcher.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/searchentry.h>
#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/grid.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/window.h>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <gtkmm/label.h>
#include <gtkmm/spinbutton.h>

#include "desktop.h"
#include "desktop-style.h"
#include "display/curve.h"
#include "document.h"
#include "document-undo.h"
#include "gradient-chemistry.h"
#include "inkscape.h"
#include "live_effects/lpeobject.h"
#include "object/sp-defs.h"
#include "object/sp-root.h"
#include <gtkmm/entry.h>
#include <gtkmm/expander.h>
#include "object/sp-linear-gradient.h"
#include "object/sp-path.h"
#include "object/sp-stop.h"
#include "object/sp-text.h"
#include "selection.h"
#include "style.h"
#include "ui/controller.h"
#include "ui/tools/node-tool.h"
#include "ui/shape-editor.h"
#include "ui/tools/dropper-tool.h"
#include "ui/widget/color-picker.h"
#include "ui/widget/gradient-with-stops.h"
#include "xml/repr.h"

namespace Inkscape::LivePathEffect {
namespace {

bool onFill(SPShape *path)
{
    for (auto effect : path->getPathEffects()) {
        if (effect->isVisible() && effect->effectType() == POWERSTROKE) return true;
    }
    return false;
}

SPLinearGradient *primary(SPShape *path)
{
    auto style = path->style;
    return dynamic_cast<SPLinearGradient *>(onFill(path) ? style->getFillPaintServer()
                                                         : style->getStrokePaintServer());
}

struct StopData {
    double offset;
    SPColor color;
    double alpha;
};
using Stops = std::vector<StopData>;

// Internal clipboard holds values only. A copied ramp survives a selection
// change and never holds another document or a live stop open.
Stops clipboard;

Stops readStops(SPGradient *vector)
{
    Stops stops;
    for (auto stop = vector->getFirstStop(); stop; stop = stop->getNextStop()) {
        stops.push_back({stop->offset, stop->getColor(), stop->getOpacity()});
    }
    return stops;
}

void appendStops(XML::Node *gradient, Stops const &stops)
{
    for (auto const &s : stops) {
        auto node = gradient->document()->createElement("svg:stop");
        node->setAttributeCssDouble("offset", s.offset);
        SPStop::setColorRepr(node, s.color, s.alpha);
        gradient->appendChild(node);
        GC::release(node);
    }
}

SPLinearGradient *makeVector(SPDocument *doc, Stops const &stops)
{
    auto node = doc->getReprDoc()->createElement("svg:linearGradient");
    node->setAttribute("id", doc->generate_unique_id("powerRamp"));
    appendStops(node, stops);
    doc->getDefs()->getRepr()->appendChild(node);
    auto gradient = dynamic_cast<SPLinearGradient *>(doc->getObjectByRepr(node));
    GC::release(node);
    return gradient;
}

// Give new solid strokes two opaque stops so applying the effect alone
// preserves the illustration. Keep object and paint opacity on the object.
void createPaint(SPShape *path)
{
    bool fill = onFill(path);
    auto const &paint = fill ? static_cast<SPIPaint const &>(path->style->fill) : path->style->stroke;
    auto color = paint.isColor() ? paint.value.color : SPColor(0.f, 0.f, 0.f);
    auto other = paint.isColor() ? color : SPColor(1.f, 1.f, 1.f);
    auto vector = makeVector(path->document, {{0, color, 1}, {1, other, 1}});
    sp_item_set_gradient(path, sp_gradient_ensure_vector_normalized(vector),
                         SP_GRADIENT_TYPE_LINEAR, fill ? FOR_FILL : FOR_STROKE);
}

} // namespace
namespace {
using PG = LPEPowerGradient;
constexpr char const *ramps[] = {"powergradient-primary", "powergradient-center", "powergradient-right",
                                 "powergradient-inner-left", "powergradient-inner-right"};
constexpr char const *link_key = "powergradient-preset";

PG *treatment(SPShape *path)
{
    return dynamic_cast<PG *>(path->getFirstPathEffectOfType(POWERGRADIENT));
}

PG *master(SPDocument *doc, char const *href)
{
    auto obj = href && *href == '#' ? dynamic_cast<LivePathEffectObject *>(doc->getObjectById(href+1)) : nullptr;
    auto name = obj ? obj->getRepr()->attribute("preset_name") : nullptr;
    return name && *name ? dynamic_cast<PG *>(obj->get_lpe()) : nullptr;
}

std::vector<PG *> library(SPDocument *doc)
{
    std::vector<PG *> list;
    for (auto &obj : doc->getDefs()->children) {
        auto lpe = dynamic_cast<LivePathEffectObject *>(&obj);
        if (!lpe) continue;
        auto name = obj.getRepr()->attribute("preset_name");
        if (name && *name) {
            if (auto pg = dynamic_cast<PG *>(lpe->get_lpe())) list.push_back(pg);
        }
    }
    return list;
}

std::vector<SPShape *> members(SPDocument *doc, char const *href = nullptr)
{
    std::vector<SPShape *> paths;
    auto scan = [&](auto &&self, SPObject *parent) -> void {
        for (auto &obj : parent->children) {
            if (auto path = dynamic_cast<SPShape *>(&obj)) {
                auto pg = treatment(path);
                if (pg && (!href || !g_strcmp0(href, pg->getRepr()->attribute(link_key)))) paths.push_back(path);
            } else if (dynamic_cast<SPItem *>(&obj)) self(self, &obj);
        }
    };
    scan(scan, doc->getRoot());
    return paths;
}

SPLinearGradient *copyVector(SPDocument *doc, SPGradient *source, bool shared)
{
    auto copy = makeVector(doc, readStops(source->getVector()));
    copy->getRepr()->setAttribute("powergradient-owned", shared ? "linked" : "private");
    return copy;
}

SPObject *makePaint(SPShape *path, SPGradient *vector)
{
    // Keep each object's own SVG gradient handles and transform.
    auto doc = path->document;
    auto old = primary(path);
    auto node = old ? old->getRepr()->duplicate(doc->getReprDoc())
                    : doc->getReprDoc()->createElement("svg:linearGradient");
    node->setAttribute("id", doc->generate_unique_id("powerPaint"));
    while (node->firstChild()) node->removeChild(node->firstChild());
    node->setAttribute("xlink:href", std::string("#")+vector->getId());
    node->setAttribute("powergradient-owned", "paint");
    doc->getDefs()->getRepr()->appendChild(node);
    auto paint = doc->getObjectByRepr(node);
    GC::release(node);
    return paint;
}

void assignPaint(SPShape *path, SPGradient *vector)
{
    sp_style_set_property_url(path, onFill(path) ? "fill" : "stroke", makePaint(path, vector), false);
}

constexpr char const *settings[] = {"mapping", "reverse", "smooth_shading", "use_center", "edge_source",
                                    "strip_positions", "position_interpolation", "position_splits"};

void copySettings(XML::Node *from, XML::Node *to)
{
    for (auto key : settings) {
        to->setAttribute(key, from->attribute(key));
    }
}

// The build converts the versioned catalog to immutable strings. No SVG
// objects are created until a particular material is applied.
struct Material {
    char const *id, *category, *name, *description;
    std::vector<std::pair<char const *, char const *>> settings;
    struct Stop { char const *offset, *color, *alpha; };
    struct Ramp { char const *key; std::vector<Stop> stops; };
    std::vector<Ramp> vectors;
};
#include "live_effects/powergradient-materials.inc"

bool acceptsMaterial(SPShape *path)
{
    auto pg = treatment(path);
    auto stack = path->getPathEffects();
    if (pg && (!pg->isVisible() || stack.empty() || stack.back() != pg)) return false;
    bool expanded = false;
    for (auto effect : stack) {
        if (!effect->isVisible()) continue;
        if (effect == pg) break;
        if (expanded) return false;
        expanded = effect->effectType() == POWERSTROKE;
    }
    if (!expanded && (path->style->vector_effect.stroke || !(path->style->stroke_width.computed > 0))) return false;
    auto curve = expanded ? path->curveBeforeLPE() : path->curve();
    if (!curve) return false;
    auto const &paths = curve->get_pathvector();
    return std::any_of(paths.begin(), paths.end(), [](auto const &p) { return !p.empty(); });
}

void instantiate(SPDocument *doc, Material const &material, XML::Node *effect, SPShape *independent)
{
    // Reset omitted settings and hidden strips when changing material.
    for (auto key : settings) effect->removeAttribute(key);
    for (auto const &[key, value] : material.settings) effect->setAttribute(key, value);
    for (auto key : ramps) effect->removeAttribute(key);
    effect->removeAttribute(link_key);
    for (auto const &ramp : material.vectors) {
        auto node = doc->getReprDoc()->createElement("svg:linearGradient");
        node->setAttribute("id", doc->generate_unique_id("powerRamp"));
        node->setAttribute("powergradient-owned", independent ? "private" : "linked");
        for (auto const &s : ramp.stops) {
            auto stop = doc->getReprDoc()->createElement("svg:stop");
            stop->setAttribute("offset", s.offset);
            stop->setAttribute("style", std::string("stop-color:")+s.color+";stop-opacity:"+s.alpha);
            node->appendChild(stop);
            GC::release(stop);
        }
        doc->getDefs()->getRepr()->appendChild(node);
        auto gradient = cast<SPLinearGradient>(doc->getObjectByRepr(node));
        if (independent && !g_strcmp0(ramp.key, ramps[0])) assignPaint(independent, gradient);
        else effect->setAttribute(ramp.key, std::string("#")+gradient->getId());
        GC::release(node);
    }
}

PG *newPreset(SPDocument *doc, Material const &material)
{
    auto node = doc->getReprDoc()->createElement("inkscape:path-effect");
    node->setAttribute("effect", "powergradient");
    node->setAttribute("id", doc->generate_unique_id("powerPreset"));
    node->setAttribute("preset_name", material.name);
    instantiate(doc, material, node, nullptr);
    doc->getDefs()->getRepr()->appendChild(node);
    auto preset = cast<LivePathEffectObject>(doc->getObjectByRepr(node));
    GC::release(node);
    return dynamic_cast<PG *>(preset->get_lpe());
}

constexpr char text_stroke[] = "powergradient-text-stroke";

bool generatedStroke(SPPath *path, SPText *text, LivePathEffectObject *clone)
{
    if (path->parent != text->parent || !path->style->fill.isNone()) return false;
    auto node = path->getRepr();
    // Older builds identified the generated outline only by its label.
    auto label = node->attribute("inkscape:label");
    if (g_strcmp0(node->attribute(text_stroke), "true") &&
        g_strcmp0(label, "Power Gradient text stroke") &&
        g_strcmp0(label, _("Power Gradient text stroke"))) return false;

    auto link = clone->getRepr();
    if (!g_strcmp0(link->attribute("allow_transforms"), "true")) return false;
    for (auto key : {"attributes", "css_properties"}) {
        auto value = link->attribute(key);
        if (value && *value) return false;
    }
    auto effects = path->getPathEffects();
    auto paint = primary(path);
    return effects.size() == 2 && effects[0]->getLPEObj() == clone &&
           effects[0]->effectType() == CLONE_ORIGINAL && effects[0]->isVisible() &&
           effects[1]->effectType() == POWERGRADIENT && paint && paint->getVector();
}

SPCSSAttr *strokeStyle(SPPath *outline)
{
    // Only import stroke properties. Native text conversion owns the fill,
    // transform, glyph contours, accessibility label and span styling.
    auto style = outline->style;
    auto source = sp_css_attr_from_style(style, SP_STYLE_FLAG_ALWAYS);
    auto stroke = sp_repr_css_attr_new();
    for (auto key : {"stroke", "stroke-linecap", "stroke-linejoin", "stroke-miterlimit",
                     "stroke-dasharray", "stroke-dashoffset"}) {
        sp_repr_css_set_property(stroke, key, sp_repr_css_property(source, key, nullptr));
    }
    // The separate stroke was drawn above the text, even if its former
    // ordinary stroke was painted underneath the fill.
    sp_repr_css_set_property(stroke, "paint-order", "normal");
    sp_repr_css_set_property_double(stroke, "stroke-width", style->stroke_width.computed);
    sp_repr_css_set_property_double(stroke, "stroke-opacity",
        SP_SCALE24_TO_FLOAT(style->stroke_opacity.value) * SP_SCALE24_TO_FLOAT(style->opacity.value));
    sp_repr_css_attr_unref(source);
    return stroke;
}

std::string copySpanEffect(SPPath *outline, SPCSSAttr *stroke)
{
    auto pg = treatment(outline);
    // Each additional span needs its own LPE and gradient handles. Share
    // the color ramps only when the original was linked to a preset.
    auto doc = outline->document;
    bool linked = master(doc, pg->getRepr()->attribute(link_key));
    auto copy = pg->getRepr()->duplicate(doc->getReprDoc());
    copy->setAttribute("id", doc->generate_unique_id("path-effect"));
    for (unsigned i = 0; i < std::size(ramps); ++i) {
        auto vector = PG::laneVector(outline, i, false);
        if (!vector) continue;
        if (!linked) vector = copyVector(doc, vector, false);
        if (i == 0) {
            auto paint = makePaint(outline, vector);
            auto url = std::string("url(#") + paint->getId() + ")";
            sp_repr_css_set_property(stroke, "stroke", url.c_str());
        } else {
            copy->setAttribute(ramps[i], std::string("#") + vector->getId());
        }
    }
    doc->getDefs()->getRepr()->appendChild(copy);
    std::string id = copy->attribute("id");
    GC::release(copy);
    return id;
}
} // namespace

TextStrokeTransfers::TextStrokeTransfers(std::vector<SPItem *> const &items)
{
    for (auto item : items) {
        auto text = dynamic_cast<SPText *>(item);
        if (!text || !text->getId()) continue;
        // Follow actual references, so renaming or reordering a marked
        // outline is harmless. Transfer the lowest stroke, keeping any
        // additional strokes stacked above the newly converted path.
        SPPath *found = nullptr;
        auto href = std::string("#") + text->getId();
        for (auto ref : text->hrefList) {
            auto clone = dynamic_cast<LivePathEffectObject *>(ref);
            if (!clone || g_strcmp0(clone->getRepr()->attribute("linkeditem"), href.c_str())) continue;
            for (auto owner : clone->hrefList) {
                auto path = dynamic_cast<SPPath *>(owner);
                if (!path || !generatedStroke(path, text, clone)) continue;
                if (!found || path->getRepr()->position() < found->getRepr()->position()) found = path;
            }
        }
        if (found) {
            sources.emplace(text, found);
            outlines.insert(found);
        }
    }
}

void TextStrokeTransfers::transfer(SPItem *source, XML::Node *result, std::vector<SPItem *> &selected) const
{
    auto it = sources.find(source);
    if (it == sources.end()) return;
    auto outline = it->second;

    // Inkscape has successfully outlined the glyphs. Attach the existing
    // effect to the detached path before the text ID changes owners. This
    // also avoids Clone Original trying to follow a group on undo or redo.
    auto stroke = strokeStyle(outline);
    bool first = true;
    auto attach = [&](XML::Node *path) {
        if (!path->attribute("d")) return;
        auto id = first ? std::string(treatment(outline)->getLPEObj()->getId())
                        : copySpanEffect(outline, stroke);
        sp_repr_css_change(path, stroke, "style");
        path->setAttribute("inkscape:original-d", path->attribute("d"));
        path->setAttribute("inkscape:path-effect", "#" + id);
        first = false;
    };
    if (result->attribute("d")) {
        attach(result);
    } else {
        for (auto child = result->firstChild(); child; child = child->next()) attach(child);
    }
    sp_repr_css_attr_unref(stroke);
    if (first) return;

    selected.erase(std::remove(selected.begin(), selected.end(), outline), selected.end());
    auto clone = outline->getPathEffects().front()->getLPEObj();
    // deleteObject would run the removal hook on the transferred LPE.
    sp_repr_unparent(outline->getRepr());
    clone->collectOrphan();
}

void LPEPowerGradient::setting(char const *key, std::string const &value)
{
    auto doc = getLPEObj()->document;
    auto href = preset.get_value();
    auto update = [&](PG *pg) {
        pg->getRepr()->setAttributeOrRemoveIfEmpty(key, value);
    };
    // Share only paint state. Every target retains an independent LPE stack.
    if (auto source = master(doc, href.c_str())) {
        update(source);
        for (auto path : members(doc, href.c_str())) update(treatment(path));
    } else update(this);
}

std::string LPEPowerGradient::scope(SPShape *path)
{
    auto href = preset.get_value();
    if (href.empty()) return {};
    auto source = master(path->document, href.c_str());
    if (!source) return _("Missing preset. Detach to keep the local treatment.");
    auto list = members(path->document, href.c_str());
    std::string result = std::string(_("Linked edits affect ")) + std::to_string(list.size()) +
                         " · " + source->preset_name.get_value().raw() + "\n";
    for (auto member : list) result += std::string(member->getId()) + " ";
    return result;
}

std::string LPEPowerGradient::command(Selection *selection, std::string const &cmd)
{
    if (!selection || !selection->document()) return _("Open a document.");
    auto doc = selection->document();
    if (cmd == "find") {
        std::vector<SPShape *> failed;
        std::string reason;
        for (auto path : members(doc)) {
            auto warning = treatment(path)->diagnostic(path);
            if (!warning.empty()) {
                if (reason.empty()) reason = warning;
                failed.push_back(path);
            }
        }
        if (failed.empty()) return _("No Power Gradient fallbacks.");
        selection->setList(failed);
        return std::to_string(failed.size()) + _(" selected · ") + reason;
    }
    std::vector<SPShape *> targets;
    for (auto item : selection->items()) {
        // Some SVG primitives (e.g. polyline) have curves but cannot own LPEs.
        if (auto shape = dynamic_cast<SPShape *>(item); shape && can_have_lpe(shape)) targets.push_back(shape);
    }
    auto text = dynamic_cast<SPText *>(selection->singleItem());
    if (targets.empty() && !text) return _("Select paths, shapes, or one text object.");
    auto undo = [&](char const *label) {
        DocumentUndo::done(doc, label, "dialog-path-effects");
        return std::string(label);
    };
    auto split = cmd.find(' ');
    auto action = cmd.substr(0, split);
    auto name = split == std::string::npos ? "" : cmd.substr(split+1);
    Material const *material = nullptr;
    bool builtin = action == "material-linked" || action == "material-independent";
    if (text && !builtin && action != "linked" && action != "independent") {
        return _("Select the outline path to edit its Power Gradient.");
    }
    if (cmd == "members") {
        auto pg = treatment(targets.front());
        if (!pg || pg->preset.get_value().empty()) return _("Select a linked path or shape first.");
        auto paths = members(doc, pg->preset.get_value().c_str());
        selection->setList(paths);
        return std::to_string(paths.size()) + _(" linked objects selected");
    }
    if (builtin) {
        for (auto const &m : materials) if (name == m.id) material = &m;
        if (!material) return _("Unknown material.");
    }
    PG *source = builtin ? nullptr : master(doc, name.c_str());
    if (!builtin && !source) {
        for (auto pg : library(doc)) {
            if (pg->preset_name.get_value().raw() != name) continue;
            if (source) return _("More than one preset has this name. Choose its document ID.");
            source = pg;
        }
    }
    if (action == "save") {
        if (name.empty() || source) return _("Choose a new preset name.");
        auto path = targets.front();
        auto pg = treatment(path);
        if (targets.size() != 1 || !pg || !primary(path) || !primary(path)->getVector())
            return _("Select one painted Power Gradient path or shape.");
        auto node = doc->getReprDoc()->createElement("inkscape:path-effect");
        node->setAttribute("effect", "powergradient");
        node->setAttribute("id", doc->generate_unique_id("powerPreset"));
        node->setAttribute("preset_name", name);
        copySettings(pg->getRepr(), node);
        SPGradient *vectors[] = {primary(path), pg->center.get(), pg->right.get(),
                                 pg->inner_left.get(), pg->inner_right.get()};
        for (unsigned i = 0; i < 5; ++i) {
            auto vector = vectors[i];
            if (!vector && i < 3) vector = primary(path);
            if (vector && vector->getVector()) node->setAttribute(ramps[i], std::string("#")+copyVector(doc, vector, true)->getId());
        }
        doc->getDefs()->getRepr()->appendChild(node);
        GC::release(node);
        return undo(_("Saved Power Gradient preset"));
    }
    if (action == "positions") {
        auto pg = treatment(targets.front());
        if (!pg || targets.size() != 1) return _("Select one Power Gradient path or shape.");
        targets.front()->forkPathEffectsIfNecessary(1, false, true);
        treatment(targets.front())->setting("position_splits", "");
        treatment(targets.front())->setting("strip_positions", name);
        return undo(_("Moved Power Gradient strips"));
    }
    bool linked = action == "linked" || action == "material-linked", detach = action == "detach";
    if (!builtin && !detach && ((!linked && action != "independent") || !source || !source->primary_ref.get()))
        return _("Choose a saved preset.");
    // Text itself cannot own path effects. Inkscape's Clone Original
    // follows the glyph contours and transform, with independent paint.
    // Create it only after validating the material, in the same undo step.
    if (text) {
        doc->ensureUpToDate();
        if (text->getNormalizedBpath().get_pathvector().empty()) return _("The text has no visible glyphs.");
        selection->cloneOriginalPathLPE(false, false, true);
        auto outline = dynamic_cast<SPPath *>(selection->singleItem());
        if (!outline) return _("Could not create a linked text outline.");
        auto repr = outline->getRepr();
        repr->setPosition(text->getRepr()->position() + 1);
        repr->setAttribute(text_stroke, "true");
        repr->setAttribute("inkscape:label", _("Power Gradient text stroke"));
        repr->setAttribute("style", "fill:none;stroke:none;stroke-linejoin:round");
        auto width = text->style->stroke_width.computed;
        if (text->style->stroke.isNone() || width <= 0) width = text->style->font_size.computed / 20;
        repr->setAttributeSvgDouble("stroke-width", width);
        targets.push_back(outline);
    }
    size_t count = 0;
    size_t total = selection->size();
    for (auto path : targets) {
        if (builtin && !acceptsMaterial(path)) continue;
        auto pg = treatment(path);
        if (detach && (!pg || pg->preset.get_value().empty())) continue;
        if (!pg) Effect::createAndApply(POWERGRADIENT, doc, path);
        path->forkPathEffectsIfNecessary(1, false, true);
        pg = treatment(path);
        if (!pg) continue;
        auto repr = pg->getRepr();
        if (material && !linked) {
            instantiate(doc, *material, repr, path);
            path->requestDisplayUpdate(SP_OBJECT_MODIFIED_FLAG | SP_OBJECT_STYLE_MODIFIED_FLAG);
            ++count;
            continue;
        }
        // One fresh master per linked application, even on a name collision.
        if (material && !source) source = newPreset(doc, *material);
        auto from = detach ? pg : source;
        SPGradient *vectors[] = {detach ? primary(path) : from->primary_ref.get(), from->center.get(),
                                 from->right.get(), from->inner_left.get(), from->inner_right.get()};
        if (!vectors[0] || !vectors[0]->getVector()) continue;
        if (!detach) copySettings(from->getRepr(), repr);
        repr->setAttributeOrRemoveIfEmpty(link_key, linked ? std::string("#")+source->getLPEObj()->getId() : "");
        for (unsigned i = 0; i < 5; ++i) {
            auto vector = vectors[i];
            if (vector && !linked && vector->getVector()) vector = copyVector(doc, vector, false);
            if (i == 0) assignPaint(path, vector);
            else repr->setAttributeOrRemoveIfEmpty(ramps[i], vector ? std::string("#")+vector->getId() : "");
        }
        path->requestDisplayUpdate(SP_OBJECT_MODIFIED_FLAG | SP_OBJECT_STYLE_MODIFIED_FLAG);
        ++count;
    }
    if (!count) return _("No eligible objects. Select stroked paths, shapes, or PowerStroke outlines.");
    if (text) {
        // Replace the source stroke only after the linked path has paint.
        // Include explicitly styled spans in the same undo transaction.
        auto css = sp_repr_css_attr_new();
        sp_repr_css_set_property(css, "stroke", "none");
        sp_desktop_apply_css_recursive(text, css, false);
        sp_repr_css_attr_unref(css);
    }
    auto skipped = total > count ? _(" · Skipped ") + std::to_string(total-count) : std::string{};
    return undo(detach ? _("Detached Power Gradient") : linked ? _("Applied linked preset") :
                _("Applied independent preset")) + " · " + std::to_string(count) + skipped;
}

namespace {
class MaterialBrowser final : public Gtk::Box {
    Gtk::SearchEntry query;
    Gtk::ComboBoxText category;
    Gtk::ScrolledWindow scroll;
    Gtk::ListBox list;
    Gtk::Label selected;
    std::vector<Gtk::ListBoxRow *> rows;
    std::vector<Gtk::Label *> marks;

    bool navigate(GdkEventKey *event) {
        if (event->keyval != GDK_KEY_Up && event->keyval != GDK_KEY_Down) return false;
        int step = event->keyval == GDK_KEY_Up ? -1 : 1;
        auto current = list.get_selected_row();
        int i = current ? current->get_index() : -1;
        while ((i += step) >= 0 && i < int(rows.size())) {
            if (!rows[i]->get_visible()) continue;
            list.select_row(*rows[i]);
            rows[i]->grab_focus();
            auto rect = rows[i]->get_allocation();
            scroll.get_vadjustment()->clamp_page(rect.get_y(), rect.get_y()+rect.get_height());
            break;
        }
        return true;
    }

    void filter() {
        auto group = category.get_active_text();
        auto needle = query.get_text().casefold();
        Gtk::ListBoxRow *first = nullptr;
        for (size_t i = 0; i < rows.size(); ++i) {
            auto const &m = materials[i];
            bool match = (category.get_active_row_number() == 0 || group == m.category) &&
                         Glib::ustring(m.name).casefold().find(needle) != Glib::ustring::npos;
            rows[i]->set_visible(match);
            if (match && !first) first = rows[i];
        }
        if (first) list.select_row(*first);
        else list.unselect_all();
        scroll.get_vadjustment()->set_value(0);
        showSelection();
    }

    void showSelection() {
        auto row = list.get_selected_row();
        for (size_t i = 0; i < marks.size(); ++i) marks[i]->set_text(rows[i] == row ? "✓" : "");
        if (row) {
            auto const &m = materials[row->get_index()];
            selected.set_text(m.name);
            selected.set_tooltip_text(m.description);
        } else {
            selected.set_text(_("No matches. Try another name or category."));
            selected.set_tooltip_text("");
        }
    }

    static auto const &thumbnails() {
        static auto const images = [] {
            auto atlas = Gdk::Pixbuf::create_from_resource("/org/inkscape/powergradient/previews.png");
            std::vector<Glib::RefPtr<Gdk::Pixbuf>> result;
            for (unsigned i = 0; i < std::size(materials); ++i) {
                auto tile = Gdk::Pixbuf::create_subpixbuf(atlas, (i%4)*370, (i/4)*202, 370, 202);
                result.push_back(tile->scale_simple(128, 70, Gdk::INTERP_BILINEAR));
            }
            return result;
        }();
        return images;
    }

public:
    MaterialBrowser() : Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4) {
        query.set_placeholder_text(_("Search by name or code"));
        query.get_accessible()->set_name(_("Search materials"));
        category.get_accessible()->set_name(_("Material category"));
        category.append(_("All categories"));
        category.set_active(0);
        pack_start(query, Gtk::PACK_SHRINK);
        pack_start(category, Gtk::PACK_SHRINK);
        scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
        scroll.set_min_content_height(248);
        scroll.set_shadow_type(Gtk::SHADOW_IN);
        list.get_accessible()->set_name(_("Materials"));
        list.set_selection_mode(Gtk::SELECTION_SINGLE);
        scroll.add(list);
        pack_start(scroll, Gtk::PACK_SHRINK);
        selected.set_line_wrap(true);
        selected.set_max_width_chars(30);
        pack_start(selected, Gtk::PACK_SHRINK);
        // The dock theme can override the row background independently
        // of the selected foreground. Keep the name and check legible.
        auto style = Gtk::CssProvider::create();
        style->load_from_data("row:selected { background: #146270; color: white; }"
                              "row:selected label { color: white; }");
        std::set<std::string> groups;
        for (auto const &m : materials) {
            if (groups.insert(m.category).second) category.append(m.category);
            auto row = Gtk::make_managed<Gtk::ListBoxRow>();
            auto content = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_HORIZONTAL, 8);
            content->set_border_width(2);
            content->pack_start(*Gtk::make_managed<Gtk::Image>(thumbnails()[rows.size()]), Gtk::PACK_SHRINK);
            auto label = Gtk::make_managed<Gtk::Label>(m.name);
            auto mark = Gtk::make_managed<Gtk::Label>();
            mark->set_width_chars(2);
            marks.push_back(mark);
            for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{row, label, mark})
                w->get_style_context()->add_provider(style, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
            label->set_line_wrap(true);
            label->set_max_width_chars(14);
            label->set_xalign(0);
            content->pack_start(*label);
            content->pack_end(*mark, Gtk::PACK_SHRINK);
            row->set_can_focus(true);
            row->signal_key_press_event().connect(sigc::mem_fun(*this, &MaterialBrowser::navigate), false);
            row->add(*content);
            row->set_tooltip_text(m.description);
            row->get_accessible()->set_name(m.name);
            row->get_accessible()->set_description(m.description);
            row->show_all();
            row->set_no_show_all(true);
            list.add(*row);
            rows.push_back(row);
        }
        query.signal_key_press_event().connect(sigc::mem_fun(*this, &MaterialBrowser::navigate), false);
        list.signal_row_selected().connect([this](Gtk::ListBoxRow *) { showSelection(); });
        query.signal_changed().connect(sigc::mem_fun(*this, &MaterialBrowser::filter));
        category.signal_changed().connect(sigc::mem_fun(*this, &MaterialBrowser::filter));
        filter();
    }

    char const *id() {
        auto row = list.get_selected_row();
        return row && row->get_visible() ? materials[row->get_index()].id : nullptr;
    }
};
} // namespace

Gtk::Widget *LPEPowerGradient::studio(std::function<SPDesktop *()> owner)
{
    auto panel = Gtk::make_managed<Gtk::Expander>(_("Power Gradient presets & checks"));
    auto box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL, 4);
    panel->add(*box);
    auto tabs = Gtk::make_managed<Gtk::Stack>();
    auto switcher = Gtk::make_managed<Gtk::StackSwitcher>();
    tabs->set_homogeneous(false);
    switcher->set_stack(*tabs);
    switcher->set_homogeneous(true);
    box->pack_start(*switcher, Gtk::PACK_SHRINK);
    auto browser = Gtk::make_managed<MaterialBrowser>();
    auto local = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL, 4);
    browser->set_border_width(5);
    local->set_border_width(5);
    tabs->add(*browser, "materials", _("Materials"));
    tabs->add(*local, "document", _("Document"));
    box->pack_start(*tabs, Gtk::PACK_SHRINK);
    auto name = Gtk::make_managed<Gtk::Entry>();
    name->set_placeholder_text(_("New preset name"));
    auto choices = Gtk::make_managed<Gtk::ComboBoxText>();
    choices->get_accessible()->set_name(_("Document presets"));
    choices->set_popup_fixed_width(false);
    auto status = Gtk::make_managed<Gtk::Label>();
    status->set_line_wrap(true);
    status->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    status->set_max_width_chars(32);
    auto reload = [=] {
        auto desktop = owner();
        auto previous = choices->get_active_id();
        choices->remove_all();
        if (!desktop) return;
        for (auto pg : library(desktop->doc())) {
            auto id = std::string("#")+pg->getLPEObj()->getId();
            auto label = pg->preset_name.get_value();
            if (label.size() > 16) label = label.substr(0, 15) + "…";
            choices->append(id, label + " · " + id);
        }
        if (previous.empty() || !choices->set_active_id(previous)) choices->set_active(0);
        bool any = choices->get_active_row_number() >= 0;
        if (!any) {
            choices->append(_("No saved presets"));
            choices->set_active(0);
        }
        choices->set_sensitive(any);
    };
    panel->property_expanded().signal_changed().connect(reload);
    auto hint = Gtk::make_managed<Gtk::Label>();
    hint->set_line_wrap(true);
    hint->set_max_width_chars(32);
    auto explain = [=] {
        reload();
        status->set_text("");
        hint->set_text(tabs->get_visible_child() == local ? _("Paths, shapes, or one text object · Link to this preset")
                             : _("Paths, shapes, or one text object · Link as a new preset"));
    };
    tabs->property_visible_child().signal_changed().connect(explain);
    box->pack_start(*hint, Gtk::PACK_SHRINK);
    auto button = [=](Gtk::Box *container, char const *label, std::string action) {
        auto b = Gtk::make_managed<Gtk::Button>(label);
        container->pack_start(*b, Gtk::PACK_SHRINK);
        if (action == "independent" || action == "linked") {
            b->set_tooltip_text(_("Apply directly to paths and editable shapes. For text, replace the stroke with a linked outline that follows the letters."));
        }
        b->signal_clicked().connect([=] {
            auto desktop = owner();
            if (!desktop) return;
            auto cmd = action;
            if (action == "save") cmd += " " + name->get_text().raw();
            if (action == "independent" || action == "linked") {
                if (tabs->get_visible_child() == browser) {
                    auto id = browser->id();
                    if (!id) return status->set_text(_("Select a material first."));
                    cmd = "material-" + action + " " + id;
                } else cmd += " " + choices->get_active_id().raw();
            }
            status->set_text(command(desktop->getSelection(), cmd));
            if (action == "save" || action == "linked") reload();
        });
    };
    local->pack_start(*name, Gtk::PACK_SHRINK);
    button(local, _("Save current treatment"), "save");
    local->pack_start(*choices, Gtk::PACK_SHRINK);
    button(box, _("Apply independently"), "independent");
    button(box, _("Apply linked"), "linked");
    auto links = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_HORIZONTAL, 4);
    box->pack_start(*links, Gtk::PACK_SHRINK);
    button(links, _("Select linked objects"), "members");
    button(links, _("Detach"), "detach");
    button(box, _("Find & select fallbacks"), "find");
    box->pack_start(*status, Gtk::PACK_SHRINK);
    panel->show_all();
    explain();
    return panel;
}

void LPEPowerGradient::initialize(SPShape *path)
{
    auto paint = primary(path);
    auto original = paint ? paint->getVector() : nullptr;
    if (!original) return;
    for (auto key : {"powergradient-center", "powergradient-right"}) {
        auto href = getRepr()->attribute(key);
        if (href && *href) continue;
        auto gradient = makeVector(path->document, readStops(original));
        setting(key, std::string("#") + gradient->getId());
    }
}

void LPEPowerGradient::doOnApply(SPLPEItem const *)
{
    if (auto path = dynamic_cast<SPShape *>(sp_lpe_item)) {
        auto const &paint = onFill(path) ? static_cast<SPIPaint const &>(path->style->fill) : path->style->stroke;
        if (paint.isColor()) createPaint(path);
        if (mapping == PARALLEL) initialize(path);
    }
}

// Both canvas and panel edits use the same copy-on-write rules. In
// particular, clicking a linked guide must never fork a preset vector.
SPGradient *LPEPowerGradient::laneVector(SPShape *path, unsigned lane, bool edit)
{
    auto pg = path ? treatment(path) : nullptr;
    if (!pg || lane >= std::size(ramps)) return nullptr;
    if (edit && pg->getLPEObj()->hrefcount > 1) {
        auto side = pg->canvasSide();
        path->forkPathEffectsIfNecessary(1, false, true);
        pg = treatment(path);
        if (!pg) return nullptr;
        pg->canvas_side = side;
    }
    auto paint = lane == 0 ? primary(path) : lane == 1 ? pg->center.get() : lane == 2 ? pg->right.get() :
                 lane == 3 ? pg->inner_left.get() : pg->inner_right.get();
    auto stops = paint ? paint->getVector() : nullptr;
    if (!edit || !stops) return stops;
    auto source = master(path->document, pg->preset.get_value().c_str());
    if (source && (lane || source->primary_ref.get() == stops)) return stops;
    if (paint->hrefcount <= 1 && stops->hrefcount <= 1 && !stops->isSwatch()) return stops;
    auto fork = copyVector(path->document, stops, false);
    if (lane) pg->setting(ramps[lane], std::string("#")+fork->getId());
    else assignPaint(path, fork);
    return fork;
}

class PowerGradientEditor final : public Gtk::Box {
    using Strip = UI::Widget::GradientWithStops;
    using PG = LPEPowerGradient;
    SPDesktop *desktop;
    SPShape *path;
    Gtk::ComboBoxText mapping, edges;
    Gtk::Box edge_row{Gtk::ORIENTATION_HORIZONTAL, 5};
    Gtk::CheckButton center{_("Centerline")};
    Gtk::CheckButton smooth{_("Smooth shading")};
    Gtk::CheckButton quality{_("High-quality rendering")};
    auto_connection quality_connection;
    Gtk::Button create{_("Create linear gradient")};
    Gtk::Box controls{Gtk::ORIENTATION_VERTICAL, 4};
    std::array<Gtk::Label, 5> labels;
    std::array<Gtk::Box *, 5> headers{};
    std::array<Gtk::Button, 5> mirrors;
    std::array<Strip, 5> strips;
    std::array<SPGradient *, 5> bound{};
    std::array<auto_connection, 5> unbind;
    std::shared_ptr<PowerGradientGeometry> geometry;
    Gtk::Label selected, warning, linked;
    Gtk::Expander layout{_("Strip positions")};
    Gtk::CheckButton left{_("Inner left")}, right{_("Inner right")}, overlay{_("Show geometry concerns")};
    Gtk::ComboBoxText lane, station, interpolation;
    Gtk::SpinButton along, across;
    Gtk::Button insert{_("Add")}, erase_key{_("Remove")}, reset{_("Center")};
    class Unfolded;
    // Only the window's own binding has a back pointer. Docks can come
    // and go independently, even with both entry points visible.
    Unfolded *unfolded = nullptr;
    auto_connection teardown;
    Gtk::Button open{_("Unfolded editor…")};
    void openUnfolded();
    void refreshUnfolded();
    size_t key = 0;
    int slot = 2;
    std::string last_scope, last_positions;
    unsigned handle_layout = 0;
    bool handles_previewed = false;

    void refreshHandles(PG *pg, bool three) {
        unsigned shape = three ? 4*pg->profile().size() + (pg->inner_left.get() ? 1 : 0)
                                                         + (pg->inner_right.get() ? 2 : 0) : 0;
        auto value = pg->positions.get_value().raw();
        auto p = pg->preview.lock();
        bool dragging = p && !p->keys.empty();
        if (!dragging && !handles_previewed && handle_layout == shape && value == last_positions) return;
        handles_previewed = dragging;
        bool rebuild = shape != handle_layout;
        handle_layout = shape;
        last_positions = value;
        auto tool = desktop ? dynamic_cast<UI::Tools::NodeTool *>(desktop->getTool()) : nullptr;
        if (!tool || path->getCurrentLPE() != pg) return;
        auto it = tool->_shape_editors.find(path);
        if (it == tool->_shape_editors.end() || !it->second) return;
        auto &editor = *it->second;
        if (rebuild) {
            editor.unset_item();
            editor.set_item(path);
        } else editor.update_knotholder();
    }

    Gtk::Button previous_stop, next_stop;
    Gtk::SpinButton offset, opacity;
    UI::Widget::ColorPicker swatch{_("Stop color"), _("Choose a stop color"), 0, false};
    Gtk::Button paste{_("Paste")}, remove{_("Delete")};
    unsigned active = 0;
    unsigned index = 0;
    bool updating = false;
    auto_connection released, modified, picking, idle, selection_changed, external;

    PG *effect() const {
        return path ? dynamic_cast<PG *>(path->getFirstPathEffectOfType(POWERGRADIENT)) : nullptr;
    }

    SPGradient *vector(unsigned lane) const { return PG::laneVector(path, lane, false); }
    SPGradient *edit(unsigned lane) { return PG::laneVector(path, lane, true); }

    void privateEffect() {
        auto side = effect()->canvasSide();
        if (effect()->getLPEObj()->hrefcount > 1) path->forkPathEffectsIfNecessary(1, false, true);
        effect()->canvas_side = side;
    }

    void activate(unsigned lane) {
        active = lane;
        if (effect()->canvasLane() != lane) effect()->canvas_side = lane;
        if (lane == 1 || lane > 2) slot = lane == 1 ? 2 : lane == 3 ? 1 : 3;
    }

    void done(char const *label) {
        DocumentUndo::done(path->document, label, "dialog-path-effects");
        sync();
    }

    void choose(unsigned lane, unsigned stop, bool notify = true) {
        if (updating || !vector(lane) || stop >= unsigned(vector(lane)->getStopCount())) return;
        if (lane != active || index != stop) DocumentUndo::resetKey(path->document);
        activate(lane);
        index = stop;
        sync();
        if (notify && desktop && desktop->getSelection()->singleItem() == path) {
            desktop->emit_gradient_stop_selected(this, sp_get_nth_stop(vector(lane), index));
        }
    }

    void followSelection(SPDesktop *desktop, SPStop *stop) {
        if (updating || !path || (!unfolded && !is_visible()) || desktop->getSelection()->singleItem() != path) return;
        auto pg = effect();
        if (!pg) return;
        if (!stop) {
            // The Gradient tool signals a subselection change with a null
            // stop. Ask for the tagged style just as Fill and Stroke does.
            SPStyle query(desktop->doc());
            sp_desktop_query_style(desktop, &query, QUERY_STYLE_PROPERTY_FILL);
            stop = cast<SPStop>(query.fill.getTag());
        }
        if (!stop) return;
        for (auto lane : {pg->canvasLane(), 0u, 1u, 2u, 3u, 4u}) {
            if (lane && pg->mapping != PG::PARALLEL) continue;
            if ((lane == 1 || lane > 2) && !pg->use_center) continue;
            if (pg->sourceLane(lane) != lane) continue;
            auto g = vector(lane);
            if (g && stop->parent == g) {
                choose(lane, sp_number_of_stops_before_stop(g, stop), false);
                break;
            }
        }
    }

    void schedule() {
        if (!idle.connected()) idle = Glib::signal_idle().connect([this] { sync(); return false; });
    }

    bool closed() const {
        auto curve = path->curveBeforeLPE() ? path->curveBeforeLPE() : path->curve();
        return curve && !curve->get_pathvector().empty() && curve->get_pathvector().front().closed();
    }

    PG::Profile visibleKeys() const {
        auto pg = effect();
        if (auto p = pg->preview.lock(); p && p->owner == path && !p->keys.empty()) return p->keys;
        return pg->profile();
    }

    void syncLayout(PG *pg) {
        interpolation.set_active(pg->smoothPositions() ? 1 : 0);
        left.set_active(pg->inner_left.get());
        right.set_active(pg->inner_right.get());
        if ((slot == 1 && !left.get_active()) || (slot == 3 && !right.get_active())) slot = 2;
        lane.remove_all();
        if (left.get_active()) lane.append("1", _("Inner left"));
        lane.append("2", _("Center"));
        if (right.get_active()) lane.append("3", _("Inner right"));
        lane.set_active_id(std::to_string(slot));
        auto keys = visibleKeys();
        key = std::min(key, keys.size()-1);
        station.remove_all();
        for (size_t i = 0; i < keys.size(); ++i) station.append(std::to_string(i+1));
        station.set_active(key);
        auto k = keys[key];
        bool seam = closed() && keys.front()[0] == 0 && k[0] == 1;
        across.set_sensitive(!seam);
        across.set_tooltip_text(seam ? _("Station 1 controls this closed seam. Move Along below 100% to separate it.")
                                     : _("Measured from the left edge. 50% follows the spine."));
        auto bounds = [&](int axis) {
            return StripCurve::range(keys, seam && axis ? 0 : key, axis, closed(), left.get_active(), right.get_active());
        };
        auto [start, end] = bounds(0);
        along.set_range(100*start, 100*end);
        along.set_value(100*k[0]);
        if (seam) k = keys.front();
        auto [low, high] = bounds(slot);
        across.set_range(100*low, 100*high);
        across.set_value(100*k[slot]);
        insert.set_sensitive(keys.size() < 32);
        erase_key.set_sensitive(keys.size() > 1);
    }

    void toggleStrip(int side, bool on) {
        if (updating || !effect() || !vector(1)) return;
        privateEffect();
        auto pg = effect();
        auto keys = pg->profile();
        auto name = ramps[side == 1 ? 3 : 4];
        if (on) {
            auto copy = copyVector(path->document, vector(1), !pg->preset.get_value().empty());
            pg->setting(name, std::string("#")+copy->getId());
            for (auto &k : keys) k[side] = (k[2] + (side == 1 ? 0 : 1))/2;
            pg->setProfile(keys);
        } else {
            pg->setting(name, "");
        }
        slot = on ? side : 2;
        activate(on ? side == 1 ? 3 : 4 : 1);
        index = 0;
        done(on ? _("Insert interior strip") : _("Remove interior strip"));
    }

    void addStation(double u) {
        auto pg = effect();
        if (!pg) return;
        auto keys = pg->profile();
        if (keys.size() >= 32 || u < 0 || u > 1) return;
        for (auto const &k : keys) {
            double d = std::abs(k[0]-u);
            if (std::min(d, closed() ? 1-d : d) < StripCurve::step-1e-12) return;
        }
        auto curve = pg->positionCurve(closed());
        auto marks = pg->subdivisions();
        auto it = std::lower_bound(keys.begin(), keys.end(), u, [](auto k, double x){ return k[0] < x; });
        if (active == 0 || active == 2) choose(1,0);
        pg->selected_station = key = it-keys.begin();
        keys.insert(it, curve.at(u));
        if (curve.smooth) marks.insert(u);
        privateEffect();
        effect()->setProfile(keys, marks);
        done(_("Add strip station"));
    }

    void makeLayout() {
        controls.pack_start(layout, Gtk::PACK_SHRINK);
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL, 3);
        layout.add(*box);
        auto &method = row(*box);
        method.pack_start(*Gtk::make_managed<Gtk::Label>(_("Position interpolation")), Gtk::PACK_SHRINK);
        interpolation.append(_("Linear"));
        interpolation.append(_("Smooth"));
        method.pack_start(interpolation);
        interpolation.signal_changed().connect([this] {
            if (updating || !effect()) return;
            bool cubic = interpolation.get_active_row_number() == 1;
            if (cubic == effect()->smoothPositions()) return;
            privateEffect();
            effect()->setting("position_interpolation", cubic ? "smooth" : "linear");
            done(_("Change position interpolation"));
        });
        auto &extra = row(*box);
        extra.pack_start(left);
        extra.pack_start(right);
        for (auto b : {&left, &right}) b->set_tooltip_text(_("Insert a copy of Center or remove this strip. Undo restores a removed strip."));
        left.signal_toggled().connect([this] { toggleStrip(1, left.get_active()); });
        right.signal_toggled().connect([this] { toggleStrip(3, right.get_active()); });
        auto &keys = row(*box);
        keys.pack_start(*Gtk::make_managed<Gtk::Label>(_("Station")));
        keys.pack_start(station);
        keys.pack_start(insert);
        keys.pack_start(erase_key);
        auto &which = row(*box);
        which.pack_start(lane);
        which.pack_start(reset);
        reset.set_tooltip_text(_("Reset the center strip at every station"));
        auto &nums = row(*box);
        for (auto spin : {&along, &across}) {
            auto col = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL);
            nums.pack_start(*col);
            col->pack_start(*Gtk::make_managed<Gtk::Label>(spin == &along ? _("Along %") : _("Across %")));
            col->pack_start(*spin);
            spin->set_range(0,100);
            spin->set_digits(2);
            spin->set_width_chars(5);
            spin->set_increments(.5,5.);
            spin->set_numeric(true);
            spin->signal_value_changed().connect([this, spin] {
                if (updating || !effect()) return;
                privateEffect();
                auto profile = effect()->profile();
                if (key >= profile.size()) return;
                auto axis = spin == &along ? 0 : slot;
                StripCurve::move(profile, key, axis, spin->get_value()/100, closed(),
                                 left.get_active(), right.get_active());
                effect()->setProfile(profile);
                DocumentUndo::maybeDone(path->document, spin == &along ? "pg:along" : "pg:across",
                                        _("Position strip"), "dialog-path-effects");
                schedule();
            });
        }
        station.signal_changed().connect([this] {
            if (updating || station.get_active_row_number() < 0) return;
            if (!effect()) return;
            effect()->selected_station = key = station.get_active_row_number();
            choose(active, index);
            DocumentUndo::resetKey(path->document);
            sync();
        });
        lane.signal_changed().connect([this] {
            if (updating || lane.get_active_id().empty()) return;
            slot = lane.get_active_id()[0]-'0';
            choose(slot == 2 ? 1 : slot == 1 ? 3 : 4, 0);
        });
        insert.signal_clicked().connect([this] {
            if (!effect()) return;
            auto keys = effect()->profile();
            if (!closed() && keys.front()[0] >= .001) return addStation(0);
            if (!closed() && keys.back()[0] <= .999) return addStation(1);
            double widest = 0, u = 0;
            for (size_t i = 1; i < keys.size()+closed(); ++i) {
                double a = keys[i-1][0], b = keys[i%keys.size()][0]+(i == keys.size());
                if (b-a <= widest) continue;
                widest = b-a;
                u = (a+b)/2;
            }
            addStation(u >= 1 ? u-1 : u);
        });
        erase_key.signal_clicked().connect([this] {
            if (!effect()) return;
            privateEffect();
            auto profile = effect()->profile();
            if (profile.size() <= 1 || key >= profile.size()) return;
            auto marks = effect()->subdivisions();
            marks.erase(profile[key][0]);
            profile.erase(profile.begin()+key);
            effect()->setProfile(profile, marks);
            done(_("Remove strip station"));
        });
        reset.signal_clicked().connect([this] {
            if (!effect()) return;
            privateEffect();
            auto profile = effect()->profile();
            for (auto &k : profile) {
                k[1] = std::min(k[1], .495);
                k[2] = .5;
                k[3] = std::max(k[3], .505);
            }
            slot = 2;
            effect()->setProfile(profile);
            done(_("Center highlight"));
        });
        layout.show_all_children();
    }


    void sync() {
        auto pg = effect();
        if (!pg) return refreshUnfolded();
        if (updating) return;
        updating = true;
        mapping.set_active_id(pg->mapping.param_getSVGValue());
        center.set_active(pg->use_center);
        bool parallel = pg->mapping == PG::PARALLEL;
        smooth.set_visible(parallel);
        smooth.set_active(pg->smooth);
        bool three = parallel && pg->use_center;
        bool useLeft = three && pg->edge_source == PG::LEFT;
        bool useRight = three && pg->edge_source == PG::RIGHT;
        edges.set_active_id(pg->edge_source.param_getSVGValue());
        edge_row.set_visible(three);
        bool available = vector(0) && vector(0)->getStopCount() > 0;
        controls.set_visible(available);
        create.set_visible(!available);
        refreshHandles(pg, three);
        layout.set_visible(three);
        open.set_visible(parallel);
        if (pg->selected_station >= 0) key = pg->selected_station;
        activate(pg->canvasLane());
        if (three) syncLayout(pg);
        overlay.set_active(pg->overlay);
        if (last_scope != pg->preset.get_value().raw()) {
            last_scope = pg->preset.get_value().raw();
            auto info = pg->scope(path);
            linked.set_text(info.substr(0, info.find('\n')));
            linked.set_tooltip_text(info);
        }
        linked.set_visible(!last_scope.empty());
        auto failure = pg->failures.find(path->getId() ? path->getId() : "(unnamed)");
        auto issue = !pg->isVisible() || failure == pg->failures.end() ? std::string{} :
                     failure->first + " — " + failure->second;
        warning.set_text(issue);
        warning.set_visible(!issue.empty());
        active = pg->canvasLane();
        if (!vector(active)) active = 0;
        labels[0].set_text(useLeft ? _("Both edges · Left") : parallel ? _("Left edge") : _("Gradient"));
        labels[2].set_text(useRight ? _("Both edges · Right") : _("Right edge"));
        for (unsigned i = 0; i < 5; ++i) {
            bool visible = i == 0 ? !useRight : i == 1 ? three : i == 2 ? parallel && !useLeft : three && vector(i);
            headers[i]->set_visible(i == 1 ? parallel : visible);
            mirrors[i].set_visible(visible);
            strips[i].set_visible(visible);
            auto g = visible ? vector(i) : nullptr;
            mirrors[i].set_sensitive(g && g->getStopCount() > 1);
            if (bound[i] != g) {
                strips[i].set_gradient(g);
                bound[i] = g;
                unbind[i].disconnect();
                if (g) unbind[i] = g->connectRelease([this, i](SPObject *) { bound[i] = nullptr; });
            }
            if (g && active == i && g->getStopCount()) index = std::min(index, unsigned(g->getStopCount()-1));
            auto pending = pg->preview.lock();
            if (pending && pending->owner == path && pending->lane == i)
                strips[i].preview_offset(pending->stop, pending->offset);
            else strips[i].clear_preview();
            strips[i].set_focused_stop(active == i ? int(index) : -1);
        }
        if (auto g = vector(active); g && g->getStopCount()) {
            auto stop = sp_get_nth_stop(g, index);
            auto title = active == 1 ? center.get_label() : labels[active].get_text();
            selected.set_markup(Glib::ustring::compose(_("<b>%1</b> · Stop %2 of %3"),
                Glib::Markup::escape_text(title), index+1, g->getStopCount()));
            offset.set_value(100. * pg->displayOffset(path, active, index, stop->offset));
            opacity.set_value(100. * stop->getOpacity());
            auto color = stop->get_rgba32();
            if (swatch.get_current_color() != color) swatch.setRgba32(color);
            previous_stop.set_sensitive(index > 0);
            next_stop.set_sensitive(index + 1 < unsigned(g->getStopCount()));
            remove.set_sensitive(g->getStopCount() > 2);
            paste.set_sensitive(!clipboard.empty());
        }
        refreshUnfolded();
        updating = false;
    }

    void move(unsigned lane, unsigned i, double position) {
        if (updating || !vector(lane)) return;
        auto stop = sp_get_nth_stop(vector(lane), i);
        if (!stop) return;
        auto prev = stop->getPrevStop(), next = stop->getNextStop();
        auto low = prev ? double(prev->offset) : 0.;
        auto high = next ? double(next->offset) : 1.;
        if (low > high) return; // malformed, non-monotone stop list
        float value = std::clamp(position, low, high);
        if (value != position) schedule();
        if (value == stop->offset) return;
        activate(lane);
        index = i;
        stop = sp_get_nth_stop(edit(lane), i);
        stop->offset = value;
        stop->getRepr()->setAttributeCssDouble("offset", value);
        DocumentUndo::maybeDone(path->document, "powergradient:offset", _("Move gradient stop"), "color-gradient");
        schedule();
    }

    void color(SPColor const &value, double alpha) {
        if (updating || !vector(active)) return;
        auto stop = sp_get_nth_stop(vector(active), index);
        if (!stop || (stop->getColor().isClose(value, 1e-6) && std::abs(stop->getOpacity()-alpha) < 1e-6)) return;
        sp_set_gradient_stop_color(path->document, sp_get_nth_stop(edit(active), index), value, alpha);
        schedule();
    }

    void add(unsigned lane, double position) {
        if (!vector(lane) || vector(lane)->getStopCount() >= 256) return;
        auto g = edit(lane);
        if (auto stop = sp_gradient_add_stop_at(g, position)) {
            choose(lane, sp_number_of_stops_before_stop(g, stop));
        }
    }

    void erase(unsigned lane, unsigned i) {
        if (!vector(lane) || vector(lane)->getStopCount() <= 2) return;
        auto g = edit(lane);
        if (auto stop = sp_get_nth_stop(g, i)) sp_gradient_delete_stop(g, stop);
        activate(lane);
        index = i;
        sync();
    }

    void mirror(unsigned lane) {
        auto g = vector(lane);
        if (!g || g->getStopCount() < 2) return;
        auto count = unsigned(g->getStopCount());
        unsigned new_index = active == lane && index < count ? count-1-index : 0;
        // Use the same operation as Fill and Stroke, on this strip's private vector.
        sp_gradient_reverse_vector(edit(lane));
        activate(lane);
        index = new_index;
        done(_("Reverse gradient"));
    }

    void pasteGradient() {
        if (!vector(active) || clipboard.empty()) return;
        auto g = edit(active);
        index = 0;
        while (auto stop = g->getFirstStop()) g->getRepr()->removeChild(stop->getRepr());
        appendStops(g->getRepr(), clipboard);
        done(_("Paste gradient"));
    }

    void pick() {
        if (!desktop || !path || desktop->doc() != path->document) return;
        picking.disconnect();
        UI::Tools::sp_toggle_dropper(desktop);
        if (auto tool = dynamic_cast<UI::Tools::DropperTool *>(desktop->getTool())) {
            picking = tool->onetimepick_signal.connect([this](ColorRGBA *c) {
                picking.disconnect();
                if (!desktop || desktop->getSelection()->singleItem() != path) return;
                if (auto g = vector(active)) {
                    if (auto stop = sp_get_nth_stop(g, index)) color(SPColor(c->getIntValue()), stop->getOpacity());
                }
            });
        }
    }

    static Gtk::Box &row(Gtk::Box &parent) {
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_HORIZONTAL, 5);
        parent.pack_start(*box, Gtk::PACK_SHRINK);
        return *box;
    }

public:
    PowerGradientEditor(SPShape *item, SPDesktop *owner) : Gtk::Box(Gtk::ORIENTATION_VERTICAL, 5), desktop(owner), path(item) {
        activate(effect()->canvasLane());
        geometry = effect()->beginEditing();
        effect()->diagnostic(path);
        set_border_width(5);
        for (auto label : {&warning, &linked}) {
            label->set_line_wrap(true);
            label->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
            label->set_max_width_chars(30);
            pack_start(*label, Gtk::PACK_SHRINK);
        }
        pack_start(overlay, Gtk::PACK_SHRINK);
        overlay.set_tooltip_text(_("Node tool only. Marks possible folds, width jumps and crossings. Intentional crossings are OK."));
        overlay.signal_toggled().connect([this] {
            if (updating || !effect()) return;
            effect()->overlay = overlay.get_active();
            effect()->update_helperpath();
        });
        auto &mode = row(*this);
        mode.pack_start(*Gtk::make_managed<Gtk::Label>(_("Mapping")), Gtk::PACK_SHRINK);
        for (unsigned i = 0; i <= PG::PARALLEL; ++i) {
            mapping.append(PG::converter.get_key(i), _((PG::converter.get_label(i)).c_str()));
        }
        mode.pack_start(mapping);
        pack_start(smooth, Gtk::PACK_SHRINK);
        smooth.set_tooltip_text(_("Soften highlights at stops and along the centerline. Coincident stops stay sharp."));
        pack_start(quality, Gtk::PACK_SHRINK);
        quality.set_tooltip_text(_("Enable adaptive supersampling for all Power Gradients in all open documents. "
                                   "This may slow editing. Enable before exporting artwork."));
        quality.set_active(PG::high_quality);
        quality.signal_toggled().connect([this] {
            if (quality.get_active() == PG::high_quality) return;
            PG::high_quality = quality.get_active();
            PG::quality_changed.emit();
        });
        quality_connection = PG::quality_changed.connect([this] {
            quality.set_active(PG::high_quality);
        });
        pack_start(create, Gtk::PACK_SHRINK);
        pack_start(controls, Gtk::PACK_SHRINK);
        edge_row.pack_start(*Gtk::make_managed<Gtk::Label>(_("Edge colors")), Gtk::PACK_SHRINK);
        for (unsigned i = 0; i <= PG::RIGHT; ++i) {
            edges.append(PG::edges.get_key(i), _(PG::edges.get_label(i).c_str()));
        }
        edge_row.pack_start(edges);
        controls.pack_start(edge_row, Gtk::PACK_SHRINK);
        edges.set_tooltip_text(_("Link both edges to one gradient. Independent restores the saved colors."));
        controls.pack_start(open, Gtk::PACK_SHRINK);
        open.set_no_show_all(true);
        open.signal_clicked().connect(sigc::mem_fun(*this, &PowerGradientEditor::openUnfolded));
        makeLayout();
        labels[3].set_text(_("Inner left"));
        labels[4].set_text(_("Inner right"));
        for (unsigned i : {0u, 3u, 1u, 4u, 2u}) {
            auto &header = row(controls);
            headers[i] = &header;
            header.set_no_show_all(true);
            if (i == 1) {
                header.pack_start(center, Gtk::PACK_SHRINK);
            } else {
                labels[i].set_xalign(0);
                header.pack_start(labels[i], Gtk::PACK_SHRINK);
            }
            auto &button = mirrors[i];
            button.set_image_from_icon_name("object-flip-horizontal", Gtk::ICON_SIZE_BUTTON);
            button.set_relief(Gtk::RELIEF_NONE);
            button.set_focus_on_click(false);
            button.set_tooltip_text(_("Reverse the direction of this gradient"));
            button.signal_clicked().connect([this,i] { mirror(i); });
            header.pack_end(button, Gtk::PACK_SHRINK);
            header.show_all_children();
            auto &strip = strips[i];
            controls.pack_start(strip, Gtk::PACK_SHRINK);
            strip.set_tooltip_text(_("Double-click to add a stop. Drag a handle to move it. Delete removes the selected stop."));
            strip.signal_stop_selected().connect([this,i](size_t k) {
                if (k != size_t(-1)) choose(i, k);
            });
            strip.signal_add_stop_at().connect([this,i](double t) { add(i, t); });
            strip.signal_delete_stop().connect([this,i](size_t k) { erase(i, k); });
            strip.signal_stop_offset_changed().connect([this,i](size_t k, double t) { move(i, k, t); });
            UI::Controller::add_click(strip, [this,i](Gtk::GestureMultiPress &, int, double, double) {
                if (path) DocumentUndo::resetKey(path->document);
                if (active != i) choose(i, 0);
                return Gtk::EVENT_SEQUENCE_NONE;
            }, {}, UI::Controller::Button::left, Gtk::PHASE_CAPTURE);
        }
        selected.set_xalign(0);
        auto &selection = row(controls);
        selection.pack_start(selected);
        // Coincident stops share a handle. Keep both sides of a hard edge accessible.
        previous_stop.set_image_from_icon_name("go-previous", Gtk::ICON_SIZE_MENU);
        next_stop.set_image_from_icon_name("go-next", Gtk::ICON_SIZE_MENU);
        previous_stop.set_tooltip_text(_("Previous stop"));
        next_stop.set_tooltip_text(_("Next stop"));
        selection.pack_start(previous_stop, Gtk::PACK_SHRINK);
        selection.pack_start(next_stop, Gtk::PACK_SHRINK);
        previous_stop.signal_clicked().connect([this] { if (index) choose(active, index-1); });
        next_stop.signal_clicked().connect([this] { choose(active, index+1); });
        auto &colors = row(controls);
        colors.pack_start(swatch);
        auto pick_button = Gtk::make_managed<Gtk::Button>();
        pick_button->set_image_from_icon_name("color-picker", Gtk::ICON_SIZE_BUTTON);
        pick_button->set_tooltip_text(_("Pick a stop color from the drawing"));
        colors.pack_start(*pick_button, Gtk::PACK_SHRINK);
        auto plus = Gtk::make_managed<Gtk::Button>(_("Add"));
        colors.pack_start(*plus, Gtk::PACK_SHRINK);
        colors.pack_start(remove, Gtk::PACK_SHRINK);
        auto numbers = Gtk::make_managed<Gtk::Grid>();
        numbers->set_column_spacing(5);
        numbers->set_column_homogeneous(true);
        controls.pack_start(*numbers, Gtk::PACK_SHRINK);
        auto number = [&](Gtk::SpinButton &spin, char const *label, int column) {
            auto title = Gtk::make_managed<Gtk::Label>(label);
            title->set_xalign(0);
            numbers->attach(*title, column, 0);
            spin.set_range(0., 100.);
            spin.set_increments(1., 10.);
            spin.set_digits(2);
            spin.set_width_chars(6);
            spin.set_numeric(true);
            spin.set_hexpand(true);
            numbers->attach(spin, column, 1);
        };
        number(offset, _("Offset %"), 0);
        number(opacity, _("Opacity %"), 1);
        auto &buttons = row(controls);
        auto copy = Gtk::make_managed<Gtk::Button>(_("Copy"));
        buttons.pack_start(*copy);
        buttons.pack_start(paste);
        copy->set_tooltip_text(_("Copy all stops of the active gradient"));
        paste.set_tooltip_text(_("Replace the active gradient with the copied stops"));
        for (auto w : std::initializer_list<Gtk::Widget *>{&create, &controls, &smooth, &edge_row, &strips[0], &strips[1], &strips[2], &strips[3], &strips[4], &warning, &linked, &layout}) {
            w->set_no_show_all(true);
        }
        create.signal_clicked().connect([this] {
            if (!effect()) return;
            privateEffect();
            createPaint(path);
            if (effect()->mapping == PG::PARALLEL) effect()->initialize(path);
            done(_("Create linear gradient"));
        });
        mapping.signal_changed().connect([this] {
            if (updating || !effect()) return;
            privateEffect();
            if (mapping.get_active_id() == "parallel") effect()->initialize(path);
            effect()->setting("mapping", mapping.get_active_id());
            done(_("Change Power Gradient mapping"));
        });
        edges.signal_changed().connect([this] {
            if (updating || !effect()) return;
            privateEffect();
            effect()->setting("edge_source", edges.get_active_id());
            done(_("Change edge colors"));
        });
        smooth.signal_toggled().connect([this] {
            if (updating || !effect()) return;
            privateEffect();
            effect()->setting("smooth_shading", smooth.get_active() ? "true" : "false");
            done(_("Toggle smooth shading"));
        });
        center.signal_toggled().connect([this] {
            if (updating || !effect()) return;
            privateEffect();
            effect()->initialize(path);
            effect()->setting("use_center", center.get_active() ? "true" : "false");
            activate(center.get_active() ? 1 : 0);
            index = 0;
            done(_("Toggle centerline gradient"));
        });
        offset.signal_value_changed().connect([this] { move(active, index, offset.get_value()/100); });
        opacity.signal_value_changed().connect([this] {
            if (updating || !vector(active)) return;
            if (auto stop = sp_get_nth_stop(vector(active), index)) color(stop->getColor(), opacity.get_value()/100);
        });
        swatch.connectChanged([this](uint32_t rgba) { color(SPColor(rgba), (rgba & 255)/255.); });
        pick_button->signal_clicked().connect(sigc::mem_fun(*this, &PowerGradientEditor::pick));
        plus->signal_clicked().connect([this] {
            if (!vector(active)) return;
            if (auto stop = sp_get_nth_stop(vector(active), index)) {
                auto next = stop->getNextStop();
                auto prev = stop->getPrevStop();
                add(active, (stop->offset + (next ? next->offset : prev ? prev->offset : 1.))/2);
            }
        });
        remove.signal_clicked().connect([this] { erase(active, index); });
        copy->signal_clicked().connect([this] {
            if (auto g = vector(active)) clipboard = readStops(g);
            paste.set_sensitive(!clipboard.empty());
        });
        paste.signal_clicked().connect(sigc::mem_fun(*this, &PowerGradientEditor::pasteGradient));
        if (desktop) {
            teardown = desktop->connectDestroy([this](SPDesktop *) {
                desktop = nullptr;
                path = nullptr;
                idle.disconnect();
                picking.disconnect();
                set_sensitive(false);
            });
            selection_changed = desktop->connect_gradient_stop_selected([this](void *sender, SPStop *stop) {
                if (sender != this) followSelection(desktop, stop);
            });
        }
        external = INKSCAPE.signal_external_change.connect([this]{ schedule(); });
        released = path->connectRelease([this](SPObject *) { path = nullptr; set_sensitive(false); refreshUnfolded(); });
        modified = path->connectModified([this](SPObject *, unsigned) { schedule(); });
        show_all_children();
        controls.show_all_children();
        edge_row.show_all_children();
        sync();
    }
};

// Each desktop owns one transient window. A private, replaceable binding
// reuses the same edit, preview and undo callbacks even with both docks closed.
class PowerGradientEditor::Unfolded final : public Gtk::Window {
    SPDesktop *desktop;
    std::unique_ptr<PowerGradientEditor> panel;
    PG *bound_effect = nullptr; // identity only, cleared on release
    auto_connection selection, modified, replacement, teardown, pending, released, undo;
    Gtk::DrawingArea view;
    Gtk::ComboBoxText method;
    Gtk::Label values;
    Gtk::Button add_key{_("Add station")}, remove_key{_("Remove station")}, delete_stop{_("Delete stop")};
    enum class Kind { None, Guide, Station, Stop };
    struct Handle {
        Kind kind = Kind::None;
        unsigned side = 0, number = 0;
        double x = 0, y = 0;
        uint32_t color = 0;
    };
    std::vector<Handle> handles;
    std::shared_ptr<PG::Preview> preview;
    Handle drag;
    double start_x = 0, start_y = 0, start_offset = 0;
    int axis = 0;
    static constexpr double x0 = 56, y0 = 43;
    PG *target() const {
        if (!panel || !panel->path || !bound_effect ||
            desktop->getSelection()->singleItem() != panel->path ||
            desktop->doc() != panel->path->document) return nullptr;
        auto pg = panel->effect();
        if (pg != bound_effect || !pg->isVisible() || pg->mapping != PG::PARALLEL) return nullptr;
        auto primary = panel->vector(0);
        return primary && primary->getStopCount() >= 2 ? pg : nullptr;
    }

    void disabled() {
        handles.clear();
        set_title(_("Power Gradient — Unfolded editor"));
        values.set_text(_("Select one path or shape with visible Parallel gradients."));
        for (auto widget : std::initializer_list<Gtk::Widget *>{&method, &add_key, &remove_key, &delete_stop, &view})
            widget->set_sensitive(false);
        view.queue_draw();
    }

    void invalidate() {
        // Synchronous invalidation precedes both dock rebuilds. Destruction
        // waits for idle so a signal can safely release its own object.
        bound_effect = nullptr;
        finish(false);
        handles.clear();
        if (pending) return;
        pending = Glib::signal_idle().connect([this] {
            pending.disconnect();
            rebind();
            return false;
        });
    }

    void rebind() {
        released.disconnect();
        panel.reset();
        if (!get_visible()) return;
        auto path = dynamic_cast<SPShape *>(desktop->getSelection()->singleItem());
        auto pg = path && path->document == desktop->doc() ? treatment(path) : nullptr;
        if (!pg || !pg->isVisible() || pg->mapping != PG::PARALLEL) return disabled();
        bound_effect = pg;
        released = pg->getLPEObj()->connectRelease([this](SPObject *) { invalidate(); });
        panel = std::make_unique<PowerGradientEditor>(path, desktop);
        panel->unfolded = this;
        panel->sync();
    }

    double width() const { return view.get_allocated_width()-x0-26; }
    double height() const { return view.get_allocated_height()-y0-34; }
    static bool interiorSide(unsigned side) { return side != 0 && side != 2; }
    static int column(unsigned side) {
        constexpr int positions[] = {0,2,4,1,3};
        return positions[side];
    }
    double along(double u) const { return panel->effect()->reverse ? 1-u : u; }
    StripCurve curve() const {
        auto pg = target();
        if (preview && !preview->keys.empty()) return StripCurve(preview->keys, pg->smoothPositions(), panel->closed());
        return pg->positionCurve(panel->closed());
    }
    static double across(StripCurve const &c, unsigned side, double u) {
        if (side == 0 || side == 2) return side/2.;
        return c.at(u)[column(side)];
    }
    double offsetOf(unsigned lane, unsigned i, SPStop *stop) const {
        return panel->effect()->displayOffset(panel->path, lane, i, stop->offset);
    }

    bool draw(Cairo::RefPtr<Cairo::Context> const &ctx) {
        auto pg = target();
        auto w = width(), h = height();
        handles.clear();
        if (!pg || w <= 0 || h <= 0) return true;
        auto cr = ctx->cobj();
        cairo_translate(cr, x0, y0);
        auto ink = [&](double v, double a = 1.) { cairo_set_source_rgba(cr,v,v,v,a); };
        auto accent = [&] { cairo_set_source_rgb(cr,.12,.89,1.); };
        auto line = [&](double x, double y, double a, double b) {
            cairo_move_to(cr,x,y);
            cairo_line_to(cr,a,b);
            cairo_stroke(cr);
        };
        ink(.14);
        cairo_paint(cr);
        cairo_save(cr);
        cairo_rectangle(cr,0,0,w,h);
        cairo_clip(cr);
        for (int j = 0; j < h; j += 10) for (int i = 0; i < w; i += 10) {
            ink((i+j)%20 ? .6 : .78);
            cairo_rectangle(cr,i,j,10,10);
            cairo_fill(cr);
        }
        bool painted = PG::drawUnfolded(panel->path,cr,w,h);
        cairo_restore(cr);
        if (!painted) {
            ink(0);
            cairo_move_to(cr,20,h/2);
            cairo_show_text(cr,_("Check the live effect and its fallback message in Path Effects."));
            return true;
        }
        cairo_set_line_width(cr,1);
        cairo_set_font_size(cr,12);
        auto label = [&](int percent, double x, double y) {
            auto text = std::to_string(percent)+"%";
            cairo_text_extents_t ext;
            cairo_text_extents(cr,text.c_str(),&ext);
            ink(.94);
            cairo_move_to(cr,x-ext.width/2,y);
            cairo_show_text(cr,text.c_str());
        };
        for (int i = 0; i <= 10; ++i) {
            double x = w*i/10;
            label(10*i,x,-26);
            ink(1,.17);
            line(x,0,x,h);
        }
        double dash[] = {5,4};
        cairo_set_dash(cr,dash,2,0);
        for (int i = 0; i <= 4; ++i) {
            double y = h*i/4;
            label(25*i,-30,y+4);
            ink(0,i == 2 ? .6 : .13);
            line(0,y,w,y);
            ink(1,i == 2 ? .8 : .17);
            line(0,y+1,w,y+1);
        }
        cairo_set_dash(cr,nullptr,0,0);
        auto keys = panel->visibleKeys();
        auto c = curve();
        auto selected = pg->canvasSide();
        std::set<double> samples;
        for (int i=0; i<w; i+=2) samples.insert(i/w);
        samples.insert(1.);
        for (auto const &k : keys) samples.insert(along(k[0]));
        c.probes(samples,pg->reverse);
        auto guide = [&](unsigned side) {
            auto lane = pg->sourceLane(side);
            auto g = panel->vector(lane);
            if (!g || (interiorSide(side) && !pg->use_center)) return;
            bool current = side == selected;
            cairo_new_path(cr);
            for (double t : samples) cairo_line_to(cr,w*t,h*across(c,side,along(t)));
            ink(0,.62);
            cairo_set_line_width(cr,current ? 3.8 : 2.6);
            cairo_stroke_preserve(cr);
            if (current) accent();
            else ink(1,.88);
            cairo_set_line_width(cr,current ? 2. : 1.);
            cairo_stroke(cr);
            if (interiorSide(side)) for (unsigned i=0; i<keys.size(); ++i) {
                auto u = keys[i][0];
                if (u == 1 && panel->closed() && keys.front()[0] == 0) continue;
                handles.push_back({Kind::Station,side,i,w*along(u),h*across(c,side,u)});
            }
            unsigned i=0;
            for (auto stop = sp_get_nth_stop(g,0); stop; stop = stop->getNextStop(), ++i) {
                double u = offsetOf(lane,i,stop), x = w*along(u), y = h*across(c,side,u);
                // Keep swatches on a consistent side of their strip as
                // they travel across the spine. The edge swatches sit outside.
                double dy = side == 0 || side == 1 || side == 3 ? -15 : 15;
                // Separate the two swatches of a hard stop without
                // changing either offset or the color of the jump.
                if (auto prev = stop->getPrevStop(); prev && prev->offset == stop->offset) {
                    dy = y+2*dy > h+20 || y+2*dy < -20 ? -dy : 2*dy;
                }
                ink(0,.72);
                cairo_set_line_width(cr,3);
                line(x,y,x,y+dy);
                ink(1);
                cairo_set_line_width(cr,1);
                line(x,y,x,y+dy);
                handles.push_back({Kind::Stop,side,i,x,y+dy,stop->get_rgba32()});
            }
        };
        for (unsigned side : {0u,3u,1u,4u,2u}) if (side != selected) guide(side);
        guide(selected);
        for (auto a : handles) {
            bool current = a.side == selected;
            bool focus = current && a.number == (a.kind == Kind::Station ? panel->key : panel->index);
            double r = focus ? 7 : current ? 6 : 5;
            if (a.kind == Kind::Station) {
                cairo_move_to(cr,a.x-r,a.y);
                cairo_line_to(cr,a.x,a.y-r);
                cairo_line_to(cr,a.x+r,a.y);
                cairo_line_to(cr,a.x,a.y+r);
                cairo_close_path(cr);
                if (current) accent(); else ink(.98);
            } else {
                cairo_arc(cr,a.x,a.y,r,0,2*G_PI);
                cairo_set_source_rgb(cr,(a.color>>24)/255.,((a.color>>16)&255)/255.,((a.color>>8)&255)/255.);
            }
            cairo_fill_preserve(cr);
            ink(0,.88);
            cairo_set_line_width(cr,3.5);
            cairo_stroke_preserve(cr);
            if (focus) accent(); else ink(1.);
            cairo_set_line_width(cr,focus ? 2.2 : 1.);
            cairo_stroke(cr);
        }
        return true;
    }

    Handle hit(double x, double y) const {
        Handle result;
        double best = 10;
        auto pg = target();
        for (auto const &a : handles) {
            auto d = std::hypot(x-a.x,y-a.y);
            if (d <= best) { result = a; best = d; }
        }
        if (result.kind != Kind::None || x < 0 || x > width()) return result;
        auto c = curve();
        for (unsigned side : {0u,3u,1u,4u,2u}) {
            if ((interiorSide(side) && !pg->use_center) || !panel->vector(pg->sourceLane(side))) continue;
            auto d = std::abs(y-height()*across(c,side,along(x/width())));
            if (d < best) { result = {Kind::Guide,side}; best = d; }
        }
        return result;
    }

    bool press(GdkEventButton *e) {
        auto pg = target();
        if (e->button != 1 || !pg) return false;
        view.grab_focus();
        start_x = e->x-x0;
        start_y = e->y-y0;
        auto a = hit(start_x,start_y);
        if (e->type == GDK_2BUTTON_PRESS) {
            finish(false);
            double u = along(std::clamp(start_x/width(),0.,1.));
            if (a.kind == Kind::Guide) panel->add(pg->sourceLane(a.side),u);
            else if (a.kind == Kind::None && pg->use_center && start_y >= 0 && start_y <= height()
                     && start_x >= 0 && start_x <= width()) panel->addStation(u);
            return true;
        }
        if (e->type != GDK_BUTTON_PRESS || a.kind == Kind::None) return true;
        // An earlier draw may still be queued after a canvas edit.
        if (a.kind == Kind::Station && a.number >= pg->profile().size()) return true;
        pg->canvas_side = a.side;
        auto lane = pg->sourceLane(a.side);
        if (a.kind == Kind::Station) pg->selected_station = panel->key = a.number;
        if (a.kind != Kind::Guide) drag = a;
        panel->choose(lane, a.kind == Kind::Stop ? a.number : lane == panel->active ? panel->index : 0);
        if (a.kind == Kind::Guide) return true;
        if (a.kind == Kind::Stop) {
            auto g = panel->vector(lane);
            auto stop = g ? sp_get_nth_stop(g,a.number) : nullptr;
            if (!stop) return finish(false);
            start_offset = stop->offset;
        }
        axis = 0;
        return true;
    }

    bool motion(GdkEventMotion *e) {
        auto pg = target();
        if (!pg || drag.kind == Kind::None) return false;
        double dx = e->x-x0-start_x, dy = e->y-y0-start_y;
        if (!axis) {
            if (std::hypot(dx,dy) < 2) return true;
            axis = std::abs(dx) > std::abs(dy) ? 1 : 2;
            preview = std::make_shared<PG::Preview>();
            preview->owner = panel->path;
            pg->preview = preview;
        }
        double du = (pg->reverse ? -dx : dx)/width();
        if (drag.kind == Kind::Station) {
            auto keys = pg->profile();
            if (drag.number >= keys.size()) return finish(false);
            auto &k = keys[drag.number];
            auto j = axis == 1 ? 0 : column(drag.side);
            StripCurve::move(keys, drag.number, j, k[j]+(axis == 1 ? du : dy/height()),
                             panel->closed(), pg->inner_left.get(), pg->inner_right.get());
            preview->keys = std::move(keys);
        } else {
            auto lane = pg->sourceLane(drag.side);
            auto g = panel->vector(lane);
            auto stop = g ? sp_get_nth_stop(g,drag.number) : nullptr;
            if (!stop) return finish(false);
            auto prev = stop->getPrevStop(), next = stop->getNextStop();
            double low = prev ? prev->offset : 0., high = next ? next->offset : 1.;
            if (low > high) return finish(false);
            preview->offset = std::clamp(start_offset+du,low,high);
            panel->strips[lane].preview_offset(drag.number, preview->offset);
            preview->lane = lane;
            preview->stop = drag.number;
            preview->padded = sp_get_nth_stop(g,0)->offset > 0;
        }
        panel->path->requestDisplayUpdate(SP_OBJECT_MODIFIED_FLAG | SP_OBJECT_STYLE_MODIFIED_FLAG);
        panel->schedule();
        return true;
    }

    bool finish(bool commit) {
        drag = {};
        auto p = std::move(preview);
        if (!p) return true;
        if (p->lane < 5) panel->strips[p->lane].clear_preview();
        auto pg = panel->effect();
        if (!pg || pg->preview.lock() != p || panel->path != p->owner) return true;
        commit = commit && target() == pg;
        pg->preview.reset();
        panel->path->requestDisplayUpdate(SP_OBJECT_MODIFIED_FLAG | SP_OBJECT_STYLE_MODIFIED_FLAG);
        if (commit && !p->keys.empty() && p->keys != panel->effect()->profile()) {
            panel->privateEffect();
            panel->effect()->setProfile(p->keys);
            panel->done(_("Position strip"));
        } else if (commit && p->lane < 5) {
            DocumentUndo::resetKey(panel->path->document);
            panel->move(p->lane,p->stop,p->offset);
            DocumentUndo::resetKey(panel->path->document);
        }
        panel->schedule();
        return true;
    }

    bool keyboard(GdkEventKey *e) {
        if (e->keyval == GDK_KEY_Escape) {
            if (drag.kind != Kind::None) finish(false); else hide();
            return true;
        }
        if (!target()) return false;
        auto key = gdk_keyval_to_lower(e->keyval);
        if ((e->state & GDK_CONTROL_MASK) && (key == GDK_KEY_z || key == GDK_KEY_y)) {
            finish(false);
            auto doc = panel->path->document;
            if (key == GDK_KEY_y || (e->state & GDK_SHIFT_MASK)) DocumentUndo::redo(doc);
            else DocumentUndo::undo(doc);
            return true;
        }
        return false;
    }

public:
    static auto &windows() {
        static std::map<SPDesktop *, std::unique_ptr<Unfolded>> instances;
        return instances;
    }

    explicit Unfolded(SPDesktop *owner) : desktop(owner) {
        PG::quality_changed.connect(sigc::mem_fun(view, &Gtk::Widget::queue_draw));
        teardown = desktop->connectDestroy([](SPDesktop *owner) {
            windows().erase(owner);
        });
        selection = desktop->getSelection()->connectChangedFirst([this](Selection *) {
            if (get_visible()) invalidate();
        });
        modified = desktop->getSelection()->connectModified([this](Selection *, unsigned) {
            if (!get_visible() || pending) return;
            if (target()) panel->schedule();
            else if (panel || dynamic_cast<SPShape *>(desktop->getSelection()->singleItem())) invalidate();
        });
        replacement = desktop->connectDocumentReplaced([this](SPDesktop *, SPDocument *) { invalidate(); });
        undo = INKSCAPE.signal_external_change.connect([this] {
            if (get_visible()) invalidate();
        });
        set_title(_("Power Gradient — Unfolded editor"));
        set_default_size(900,500);
        if (auto parent = desktop->getToplevel()) set_transient_for(*parent);
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL,8);
        box->set_border_width(10);
        add(*box);
        auto &bar = PowerGradientEditor::row(*box);
        bar.pack_start(*Gtk::make_managed<Gtk::Label>(_("Position interpolation")),Gtk::PACK_SHRINK);
        method.append(_("Linear"));
        method.append(_("Smooth"));
        bar.pack_start(method,Gtk::PACK_SHRINK);
        bar.pack_start(add_key,Gtk::PACK_SHRINK);
        bar.pack_start(remove_key,Gtk::PACK_SHRINK);
        bar.pack_start(delete_stop,Gtk::PACK_SHRINK);
        auto close = Gtk::make_managed<Gtk::Button>(_("Close"));
        bar.pack_end(*close,Gtk::PACK_SHRINK);
        box->pack_start(view);
        view.set_size_request(480,210);
        view.set_can_focus(true);
        view.add_events(Gdk::BUTTON_PRESS_MASK | Gdk::BUTTON_RELEASE_MASK | Gdk::BUTTON1_MOTION_MASK);
        view.signal_grab_broken_event().connect([this](GdkEventGrabBroken *){ return finish(false); });
        view.signal_draw().connect(sigc::mem_fun(*this,&Unfolded::draw));
        view.signal_button_press_event().connect(sigc::mem_fun(*this,&Unfolded::press));
        view.signal_motion_notify_event().connect(sigc::mem_fun(*this,&Unfolded::motion));
        view.signal_button_release_event().connect([this](GdkEventButton *e){ return e->button == 1 && finish(true); });
        signal_key_press_event().connect(sigc::mem_fun(*this,&Unfolded::keyboard),false);
        signal_hide().connect([this]{ invalidate(); });
        close->signal_clicked().connect([this]{ hide(); });
        method.signal_changed().connect([this] {
            if (target() && !panel->updating) panel->interpolation.set_active(method.get_active_row_number());
        });
        add_key.signal_clicked().connect([this]{ if (target()) panel->insert.clicked(); });
        remove_key.signal_clicked().connect([this]{ if (target()) panel->erase_key.clicked(); });
        delete_stop.signal_clicked().connect([this]{ if (target()) panel->remove.clicked(); });
        box->pack_start(values,Gtk::PACK_SHRINK);
        auto help = Gtk::make_managed<Gtk::Label>(_("Drag diamonds along or across. Drag circles to move stops. Double-click a line to add a stop or the field to add a station."));
        help->set_line_wrap(true);
        help->set_max_width_chars(88);
        help->set_justify(Gtk::JUSTIFY_CENTER);
        box->pack_start(*help,Gtk::PACK_SHRINK);
        show_all_children();
    }

    ~Unfolded() override {
        finish(false);
    }

    void openFor(PowerGradientEditor &source) {
        show();
        if (!target()) {
            pending.disconnect();
            rebind();
        }
        if (target()) {
            panel->index = source.index;
            panel->key = source.key;
            panel->sync();
        }
        present();
    }

    void refresh() {
        auto pg = target();
        if (!pg) return disabled();
        auto side = pg->canvasSide();
        auto g = panel->vector(panel->active);
        auto stop = g ? sp_get_nth_stop(g,panel->index) : nullptr;
        if (!stop) return disabled();
        auto label = panel->path->label();
        if (!label || !*label) label = panel->path->getId();
        set_title(Glib::ustring::compose(_("Power Gradient — Unfolded editor · %1"), label ? label : ""));
        view.set_sensitive(true);
        auto keys = panel->visibleKeys();
        auto name = side == 1 ? panel->center.get_label() : panel->labels[side].get_text();
        auto offset = offsetOf(panel->active,panel->index,stop);
        bool interior = interiorSide(side);
        double u = interior && drag.kind != Kind::Stop ? keys[panel->key][0] : offset;
        std::ostringstream info;
        info << std::fixed << std::setprecision(2) << name;
        if (interior && drag.kind != Kind::Stop) info << "    " << _("Station") << " " << panel->key+1;
        info << "    " << _("Along") << " " << 100*along(u) << "%    " << _("Across") << " "
             << 100*across(curve(),side,u) << "%      " << _("Stop") << " " << panel->index+1
             << "    " << _("Offset") << " " << 100*offset << "%";
        values.set_text(info.str());
        method.set_active(pg->smoothPositions() ? 1 : 0);
        method.set_sensitive(pg->use_center);
        add_key.set_sensitive(pg->use_center && keys.size() < 32);
        remove_key.set_sensitive(pg->use_center && keys.size() > 1);
        delete_stop.set_sensitive(panel->remove.get_sensitive());
        view.queue_draw();
    }
};

void PowerGradientEditor::openUnfolded()
{
    if (!desktop || !effect() || desktop->getSelection()->singleItem() != path) return;
    auto &window = Unfolded::windows()[desktop];
    if (!window) window = std::make_unique<Unfolded>(desktop);
    window->openFor(*this);
}

void PowerGradientEditor::refreshUnfolded()
{
    if (unfolded && unfolded->get_visible()) unfolded->refresh();
}


Gtk::Widget *LPEPowerGradient::newWidget()
{
    return newWidget(SP_ACTIVE_DESKTOP);
}

Gtk::Widget *LPEPowerGradient::newWidget(SPDesktop *desktop)
{
    auto path = desktop ? dynamic_cast<SPShape *>(desktop->getSelection()->singleItem()) : nullptr;
    if (!path || treatment(path) != this) return Effect::newWidget();
    return Gtk::make_managed<PowerGradientEditor>(path, desktop);
}

} // namespace Inkscape::LivePathEffect
