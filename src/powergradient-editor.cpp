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
#include "object/sp-linear-gradient.h"
#include "object/sp-path.h"
#include "object/sp-stop.h"
#include "selection.h"
#include "style.h"
#include "ui/controller.h"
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

void LPEPowerGradient::initialize(SPPath *path)
{
    auto paint = primary(path);
    auto original = paint ? paint->getVector() : nullptr;
    if (!original) return;
    for (auto key : {"powergradient-center", "powergradient-right"}) {
        auto href = getRepr()->attribute(key);
        if (href && *href) continue;
        auto gradient = makeVector(path->document, readStops(original));
        getRepr()->setAttribute(key, std::string("#") + gradient->getId());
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
    std::array<Gtk::Label, 3> labels;
    std::array<Gtk::Box *, 3> headers{};
    std::array<Gtk::Button, 3> mirrors;
    std::array<Strip, 3> strips;
    std::array<SPGradient *, 3> bound{};
    std::array<auto_connection, 3> unbind;
    std::shared_ptr<PowerGradientGeometry> geometry;
    Gtk::Label selected;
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

    SPLinearGradient *server(unsigned lane) const {
        auto pg = effect();
        if (!pg) return nullptr;
        return lane == 0 ? primary(path) : lane == 1 ? pg->center.get() : pg->right.get();
    }

    SPGradient *vector(unsigned lane) const {
        auto source = server(lane);
        return source ? source->getVector() : nullptr;
    }

    void link(unsigned lane, SPGradient *gradient) {
        auto pg = effect();
        pg->getRepr()->setAttribute(lane == 1 ? "powergradient-center" : "powergradient-right",
                                    std::string("#") + gradient->getId());
    }

    // Ctrl+D and paste can share paint servers or only their stop vectors.
    // Detach at the first actual mutation, never on selection or document load.
    void privateEffect() {
        if (effect()->getLPEObj()->hrefcount > 1) path->forkPathEffectsIfNecessary(1, false, true);
    }

    SPGradient *edit(unsigned lane) {
        privateEffect();
        auto paint = server(lane);
        auto stops = paint->getVector();
        if (paint->hrefcount <= 1 && stops->hrefcount <= 1 && !stops->isSwatch()) return stops;
        auto doc = path->document;
        auto fork = makeVector(doc, readStops(stops));
        if (lane) {
            link(lane, fork);
        } else {
            // Preserve the source's gradient handles, transform and units.
            auto node = paint->getRepr()->duplicate(doc->getReprDoc());
            node->setAttribute("id", doc->generate_unique_id("powerPaint"));
            while (node->firstChild()) node->removeChild(node->firstChild());
            node->setAttribute("xlink:href", std::string("#") + fork->getId());
            doc->getDefs()->getRepr()->appendChild(node);
            sp_style_set_property_url(path, onFill(path) ? "fill" : "stroke", doc->getObjectByRepr(node), false);
            GC::release(node);
        }
        return fork;
    }

    void done(char const *label) {
        DocumentUndo::done(path->document, label, "dialog-path-effects");
        sync();
    }

    void choose(unsigned lane, unsigned stop, bool notify = true) {
        if (updating || !vector(lane) || stop >= unsigned(vector(lane)->getStopCount())) return;
        if (lane != active || index != stop) DocumentUndo::resetKey(path->document);
        active = lane;
        index = stop;
        sync();
        auto desktop = SP_ACTIVE_DESKTOP;
        if (notify && lane == 0 && desktop && desktop->getSelection()->singleItem() == path) {
            desktop->emit_gradient_stop_selected(this, sp_get_nth_stop(vector(0), index));
        }
    }

    void followSelection(SPDesktop *desktop, SPStop *stop) {
        if (updating || !path || !is_visible() || desktop->getSelection()->singleItem() != path) return;
        auto pg = effect();
        if (!pg || (pg->mapping == PG::PARALLEL && pg->use_center && pg->edge_source == PG::RIGHT)) return;
        if (!stop) {
            // The Gradient tool signals a subselection change with a null
            // stop. Ask for the tagged style just as Fill and Stroke does.
            SPStyle query(desktop->doc());
            sp_desktop_query_style(desktop, &query, QUERY_STYLE_PROPERTY_FILL);
            stop = cast<SPStop>(query.fill.getTag());
        }
        auto g = vector(0);
        if (stop && g && stop->parent == g) choose(0, sp_number_of_stops_before_stop(g, stop), false);
    }

    void schedule() {
        if (!idle.connected()) idle = Glib::signal_idle().connect([this] { sync(); return false; });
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
        if (!parallel || (active == 1 && !pg->use_center)) active = 0;
        if (useLeft && active == 2) active = 0;
        if (useRight && active == 0) active = 2;
        if (!vector(active)) active = 0;
        labels[0].set_text(useLeft ? _("Both edges · Left") : parallel ? _("Left edge") : _("Gradient"));
        labels[2].set_text(useRight ? _("Both edges · Right") : _("Right edge"));
        for (unsigned i = 0; i < 3; ++i) {
            bool visible = i == 0 ? !useRight : i == 1 ? three : parallel && !useLeft;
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
        active = lane;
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
        active = lane;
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
        active = lane;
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
        geometry = effect()->beginEditing();
        set_border_width(5);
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
        for (unsigned i = 0; i < 3; ++i) {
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
        for (auto w : std::initializer_list<Gtk::Widget *>{&create, &controls, &smooth, &edge_row, &strips[0], &strips[1], &strips[2]}) {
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
            effect()->getRepr()->setAttribute("mapping", mapping.get_active_id());
            done(_("Change Power Gradient mapping"));
        });
        edges.signal_changed().connect([this] {
            if (updating || !effect()) return;
            privateEffect();
            effect()->getRepr()->setAttribute("edge_source", edges.get_active_id());
            done(_("Change edge colors"));
        });
        smooth.signal_toggled().connect([this] {
            if (updating || !effect()) return;
            privateEffect();
            effect()->getRepr()->setAttribute("smooth_shading", smooth.get_active() ? "true" : "false");
            done(_("Toggle smooth shading"));
        });
        center.signal_toggled().connect([this] {
            if (updating || !effect()) return;
            privateEffect();
            effect()->initialize(path);
            effect()->getRepr()->setAttribute("use_center", center.get_active() ? "true" : "false");
            active = center.get_active() ? 1 : 0;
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
