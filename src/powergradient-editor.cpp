// SPDX-License-Identifier: GPL-2.0-or-later
#include "live_effects/lpe-powergradient.h"

#include <algorithm>
#include <array>
#include <glibmm/i18n.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/grid.h>
#include <gtkmm/label.h>
#include <gtkmm/spinbutton.h>

#include "desktop.h"
#include "desktop-style.h"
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

bool onFill(SPPath *path)
{
    for (auto effect : path->getPathEffects()) {
        if (effect->isVisible() && effect->effectType() == POWERSTROKE) return true;
    }
    return false;
}

SPLinearGradient *primary(SPPath *path)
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
void createPaint(SPPath *path)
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

PG *treatment(SPPath *path)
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

std::vector<SPPath *> members(SPDocument *doc, char const *href = nullptr)
{
    std::vector<SPPath *> paths;
    auto scan = [&](auto &&self, SPObject *parent) -> void {
        for (auto &obj : parent->children) {
            if (auto path = dynamic_cast<SPPath *>(&obj)) {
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

void assignPaint(SPPath *path, SPGradient *vector)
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
    sp_style_set_property_url(path, onFill(path) ? "fill" : "stroke", doc->getObjectByRepr(node), false);
    GC::release(node);
}

void copySettings(XML::Node *from, XML::Node *to)
{
    for (auto key : {"mapping", "reverse", "smooth_shading", "use_center", "edge_source", "strip_positions"}) {
        to->setAttribute(key, from->attribute(key));
    }
}
} // namespace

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

std::string LPEPowerGradient::scope(SPPath *path)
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
        std::vector<SPPath *> failed;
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
    std::vector<SPPath *> targets;
    for (auto item : selection->items()) if (auto path = dynamic_cast<SPPath *>(item)) targets.push_back(path);
    if (targets.empty()) return _("Select one or more paths.");
    auto undo = [&](char const *label) {
        DocumentUndo::done(doc, label, "dialog-path-effects");
        return std::string(label);
    };
    if (cmd == "members") {
        auto pg = treatment(targets.front());
        if (!pg || pg->preset.get_value().empty()) return _("Select a linked path first.");
        auto paths = members(doc, pg->preset.get_value().c_str());
        selection->setList(paths);
        return std::to_string(paths.size()) + _(" linked paths selected");
    }
    auto split = cmd.find(' ');
    auto action = cmd.substr(0, split);
    auto name = split == std::string::npos ? "" : cmd.substr(split+1);
    PG *source = master(doc, name.c_str());
    if (!source) {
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
            return _("Select one painted Power Gradient path.");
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
        if (!pg || targets.size() != 1) return _("Select one Power Gradient path.");
        targets.front()->forkPathEffectsIfNecessary(1, false, true);
        treatment(targets.front())->setting("strip_positions", name);
        return undo(_("Moved Power Gradient strips"));
    }
    bool linked = action == "linked", detach = action == "detach";
    if (!detach && ((!linked && action != "independent") || !source || !source->primary_ref.get()))
        return _("Choose a saved preset.");
    size_t count = 0;
    for (auto path : targets) {
        auto pg = treatment(path);
        if (detach && (!pg || pg->preset.get_value().empty())) continue;
        if (!pg) Effect::createAndApply(POWERGRADIENT, doc, path);
        path->forkPathEffectsIfNecessary(1, false, true);
        pg = treatment(path);
        if (!pg) continue;
        auto from = detach ? pg : source;
        auto repr = pg->getRepr();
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
    if (!count) return _("No eligible paths.");
    return undo(detach ? _("Detached Power Gradient") : linked ? _("Applied linked preset") :
                _("Applied independent preset")) + " · " + std::to_string(count);
}

Gtk::Widget *LPEPowerGradient::studio()
{
    auto panel = Gtk::make_managed<Gtk::Expander>(_("Power Gradient presets & checks"));
    auto box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL, 3);
    panel->add(*box);
    auto name = Gtk::make_managed<Gtk::Entry>();
    name->set_placeholder_text(_("New preset name"));
    auto choices = Gtk::make_managed<Gtk::ComboBoxText>();
    choices->set_popup_fixed_width(false);
    choices->set_tooltip_text(_("Reopen this section to refresh the document list after undo or paste."));
    auto status = Gtk::make_managed<Gtk::Label>();
    status->set_line_wrap(true);
    status->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    status->set_max_width_chars(32);
    auto reload = [=] {
        auto desktop = SP_ACTIVE_DESKTOP;
        choices->remove_all();
        if (!desktop) return;
        for (auto pg : library(desktop->doc())) {
            auto id = std::string("#")+pg->getLPEObj()->getId();
            auto label = pg->preset_name.get_value();
            if (label.size() > 16) label = label.substr(0, 15) + "…";
            choices->append(id, label + " · " + id);
        }
        choices->set_active(0);
    };
    panel->property_expanded().signal_changed().connect(reload);
    auto button = [=](char const *label, std::string action) {
        auto b = Gtk::make_managed<Gtk::Button>(label);
        box->pack_start(*b, Gtk::PACK_SHRINK);
        b->signal_clicked().connect([=] {
            auto desktop = SP_ACTIVE_DESKTOP;
            if (!desktop) return;
            auto value = action == "save" ? name->get_text() : choices->get_active_id();
            auto cmd = action == "find" || action == "members" || action == "detach" ? action : action + " " + value.raw();
            status->set_text(command(desktop->getSelection(), cmd));
            if (action == "save") reload();
        });
    };
    box->pack_start(*name, Gtk::PACK_SHRINK);
    button(_("Save current treatment"), "save");
    box->pack_start(*choices, Gtk::PACK_SHRINK);
    button(_("Apply independently"), "independent");
    button(_("Apply linked"), "linked");
    button(_("Select linked paths"), "members");
    button(_("Detach"), "detach");
    button(_("Find & select fallbacks"), "find");
    box->pack_start(*status, Gtk::PACK_SHRINK);
    panel->show_all();
    return panel;
}


void LPEPowerGradient::initialize(SPPath *path)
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
    if (auto path = dynamic_cast<SPPath *>(sp_lpe_item)) {
        auto const &paint = onFill(path) ? static_cast<SPIPaint const &>(path->style->fill) : path->style->stroke;
        if (paint.isColor()) createPaint(path);
        if (mapping == PARALLEL) initialize(path);
    }
}

// Both canvas and panel edits use the same copy-on-write rules. In
// particular, clicking a linked guide must never fork a preset vector.
SPGradient *LPEPowerGradient::laneVector(SPPath *path, unsigned lane, bool edit)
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
    SPPath *path;
    Gtk::ComboBoxText mapping, edges;
    Gtk::Box edge_row{Gtk::ORIENTATION_HORIZONTAL, 5};
    Gtk::CheckButton center{_("Centerline")};
    Gtk::CheckButton smooth{_("Smooth shading")};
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
    Gtk::ComboBoxText lane, station;
    Gtk::SpinButton along, across;
    Gtk::Button insert{_("Add")}, erase_key{_("Remove")}, reset{_("Center")};
    size_t key = 0;
    int slot = 2;
    std::string last_scope, last_positions;
    unsigned handle_layout = 0;

    void refreshHandles(PG *pg, bool three) {
        unsigned shape = three ? 4*pg->profile().size() + (pg->inner_left.get() ? 1 : 0)
                                                         + (pg->inner_right.get() ? 2 : 0) : 0;
        auto value = pg->positions.get_value().raw();
        if (handle_layout == shape && value == last_positions) return;
        bool rebuild = shape != handle_layout;
        handle_layout = shape;
        last_positions = value;
        auto desktop = SP_ACTIVE_DESKTOP;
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
    auto_connection released, modified, picking, idle, selection_changed;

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
        auto desktop = SP_ACTIVE_DESKTOP;
        if (notify && desktop && desktop->getSelection()->singleItem() == path) {
            desktop->emit_gradient_stop_selected(this, sp_get_nth_stop(vector(lane), index));
        }
    }

    void followSelection(SPDesktop *desktop, SPStop *stop) {
        if (updating || !path || !is_visible() || desktop->getSelection()->singleItem() != path) return;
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

    void syncLayout(PG *pg) {
        left.set_active(pg->inner_left.get());
        right.set_active(pg->inner_right.get());
        if ((slot == 1 && !left.get_active()) || (slot == 3 && !right.get_active())) slot = 2;
        lane.remove_all();
        if (left.get_active()) lane.append("1", _("Inner left"));
        lane.append("2", _("Center"));
        if (right.get_active()) lane.append("3", _("Inner right"));
        lane.set_active_id(std::to_string(slot));
        auto keys = pg->profile();
        key = std::min(key, keys.size()-1);
        station.remove_all();
        for (size_t i = 0; i < keys.size(); ++i) station.append(std::to_string(i+1));
        station.set_active(key);
        auto k = keys[key];
        bool seam = closed() && keys.front()[0] == 0 && k[0] == 1;
        across.set_sensitive(!seam);
        across.set_tooltip_text(seam ? _("Station 1 controls this closed seam. Move Along below 100% to separate it.")
                                     : _("Measured from the left edge. 50% follows the spine."));
        auto low = key ? keys[key-1][0]+.001 : 0.;
        auto high = key+1 < keys.size() ? keys[key+1][0]-.001 : closed() ? .999 : 1.;
        along.set_range(100*std::min(low,k[0]), 100*std::max(high,k[0]));
        along.set_value(100*k[0]);
        if (seam) k = keys.front();
        across.set_range(slot == 1 ? .5 : slot == 2 && !left.get_active() ? 1. : 100*k[slot-1]+.5,
                         slot == 3 ? 99.5 : slot == 2 && !right.get_active() ? 99. : 100*k[slot+1]-.5);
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

    void makeLayout() {
        controls.pack_start(layout, Gtk::PACK_SHRINK);
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL, 3);
        layout.add(*box);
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
                profile[key][spin == &along ? 0 : slot] = spin->get_value()/100;
                effect()->setProfile(profile);
                DocumentUndo::maybeDone(path->document, spin == &along ? "pg:along" : "pg:across",
                                        _("Position strip"), "dialog-path-effects");
                schedule();
            });
        }
        station.signal_changed().connect([this] {
            if (updating || station.get_active_row_number() < 0) return;
            key = station.get_active_row_number();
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
            privateEffect();
            auto profile = effect()->profile();
            auto copy = profile.front();
            key = 0;
            if (!closed() && copy[0] >= .001) copy[0] = 0;
            else if (!closed() && profile.back()[0] <= .999) {
                key = profile.size();
                copy = profile.back();
                copy[0] = 1;
            } else {
                double widest = 0;
                for (size_t i = 1; i < profile.size()+closed(); ++i) {
                    auto a = profile[i-1], b = profile[i%profile.size()];
                    if (i == profile.size()) b[0] += 1;
                    if (b[0]-a[0] <= widest) continue;
                    widest = b[0]-a[0];
                    key = i;
                    for (int j = 0; j <= 3; ++j) copy[j] = (a[j]+b[j])/2;
                }
                if (copy[0] >= 1) {
                    copy[0] -= 1;
                    key = 0;
                }
            }
            profile.insert(profile.begin()+key, copy);
            effect()->setProfile(profile);
            done(_("Add strip station"));
        });
        erase_key.signal_clicked().connect([this] {
            if (!effect()) return;
            privateEffect();
            auto profile = effect()->profile();
            if (profile.size() <= 1 || key >= profile.size()) return;
            profile.erase(profile.begin()+key);
            effect()->setProfile(profile);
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
        if (!pg || updating) return;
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
            strips[i].set_focused_stop(active == i ? int(index) : -1);
        }
        if (auto g = vector(active); g && g->getStopCount()) {
            auto stop = sp_get_nth_stop(g, index);
            auto title = active == 1 ? center.get_label() : labels[active].get_text();
            selected.set_markup(Glib::ustring::compose(_("<b>%1</b> · Stop %2 of %3"),
                Glib::Markup::escape_text(title), index+1, g->getStopCount()));
            offset.set_value(100. * stop->offset);
            opacity.set_value(100. * stop->getOpacity());
            auto color = stop->get_rgba32();
            if (swatch.get_current_color() != color) swatch.setRgba32(color);
            previous_stop.set_sensitive(index > 0);
            next_stop.set_sensitive(index + 1 < unsigned(g->getStopCount()));
            remove.set_sensitive(g->getStopCount() > 2);
            paste.set_sensitive(!clipboard.empty());
        }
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
        auto desktop = SP_ACTIVE_DESKTOP;
        if (!desktop || !path || desktop->doc() != path->document) return;
        picking.disconnect();
        UI::Tools::sp_toggle_dropper(desktop);
        if (auto tool = dynamic_cast<UI::Tools::DropperTool *>(desktop->getTool())) {
            picking = tool->onetimepick_signal.connect([this](ColorRGBA *c) {
                picking.disconnect();
                if (auto g = vector(active)) {
                    if (auto stop = sp_get_nth_stop(g, index)) color(SPColor(c->getIntValue()), stop->getOpacity());
                }
            });
        }
    }

    Gtk::Box &row(Gtk::Box &parent) {
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_HORIZONTAL, 5);
        parent.pack_start(*box, Gtk::PACK_SHRINK);
        return *box;
    }

public:
    explicit PowerGradientEditor(SPPath *item) : Gtk::Box(Gtk::ORIENTATION_VERTICAL, 5), path(item) {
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
        pack_start(create, Gtk::PACK_SHRINK);
        pack_start(controls, Gtk::PACK_SHRINK);
        edge_row.pack_start(*Gtk::make_managed<Gtk::Label>(_("Edge colors")), Gtk::PACK_SHRINK);
        for (unsigned i = 0; i <= PG::RIGHT; ++i) {
            edges.append(PG::edges.get_key(i), _(PG::edges.get_label(i).c_str()));
        }
        edge_row.pack_start(edges);
        controls.pack_start(edge_row, Gtk::PACK_SHRINK);
        edges.set_tooltip_text(_("Link both edges to one gradient. Independent restores the saved colors."));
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
        if (auto desktop = SP_ACTIVE_DESKTOP) {
            selection_changed = desktop->connect_gradient_stop_selected([this, desktop](void *sender, SPStop *stop) {
                if (sender != this) followSelection(desktop, stop);
            });
        }
        released = path->connectRelease([this](SPObject *) { path = nullptr; set_sensitive(false); });
        modified = path->connectModified([this](SPObject *, unsigned) { schedule(); });
        show_all_children();
        controls.show_all_children();
        edge_row.show_all_children();
        sync();
    }
};

Gtk::Widget *LPEPowerGradient::newWidget()
{
    auto desktop = SP_ACTIVE_DESKTOP;
    auto path = desktop ? dynamic_cast<SPPath *>(desktop->getSelection()->singleItem()) : nullptr;
    if (!path || path->getFirstPathEffectOfType(POWERGRADIENT) != this) return Effect::newWidget();
    return Gtk::make_managed<PowerGradientEditor>(path);
}

} // namespace Inkscape::LivePathEffect
