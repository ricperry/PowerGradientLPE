// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <functional>
#include <cairo.h>
#include <map>
#include <memory>

#include "live_effects/effect.h"
#include "live_effects/powergradient-profile.h"
#include "live_effects/parameter/bool.h"
#include "live_effects/parameter/enum.h"
#include "live_effects/parameter/hidden.h"
#include "object/sp-paint-server-reference.h"

class SPStyle;
class SPShape;
class SPLinearGradient;
class SPGradient;

namespace Inkscape {
struct NRStyleData;
class Selection;

namespace LivePathEffect {

// Keep extra vectors in document defs and participate in Inkscape's reference
// counting, including when their strips are hidden or the effect is disabled.
class PowerGradientRef final : public Parameter {
public:
    PowerGradientRef(Effect *effect, char const *key);
    SPLinearGradient *get() const;
    bool param_readSVGValue(char const *value) override;
    Glib::ustring param_getSVGValue() const override { return href; }
    Glib::ustring param_getDefaultSVGValue() const override { return {}; }
    void param_set_default() override { param_readSVGValue(nullptr); }
    void param_update_default(char const *) override {} // IDs are document-local
    ParamType paramType() const override { return ParamType::HIDDEN; }
    Gtk::Widget *param_newWidget() override { return nullptr; }

private:
    void invalidate();
    Glib::ustring href;
    SPPaintServerReference ref;
    auto_connection changed, modified;
};

struct PowerGradientGeometry;
enum class PowerGradientOutput { Portable, Compact, Balanced, Maximum };

class LPEPowerGradient final : public Effect {
public:
    explicit LPEPowerGradient(LivePathEffectObject *object);
    enum Mapping : unsigned { ALONG, MIRRORED, ACROSS, PARALLEL };
    enum EdgeSource : unsigned { INDEPENDENT, LEFT, RIGHT };
    static Util::EnumDataConverter<unsigned> const converter, edges;

    // Paint only. Keep the incoming curve (including a PowerStroke outline) intact.
    void doEffect(SPCurve *) override {}
    void doOnApply(SPLPEItem const *) override;
    void doOnRemove(SPLPEItem const *) override;
    Gtk::Widget *newWidget() override;
    Gtk::Widget *newWidget(SPDesktop *desktop);
    // Keep physical guide selection separate from the editable vector.
    // Linked edges can have distinct curves but the same stop handles.
    struct GuidePoint { double offset; Geom::Point point; };
    using Guide = std::vector<GuidePoint>;
    using Guides = std::array<Guide, 5>;
    Guides canvasGuides(SPShape *path, bool fill);
    unsigned canvasSide() const;
    unsigned sourceLane(unsigned side) const;
    unsigned canvasLane() const { return sourceLane(canvasSide()); }
    static SPGradient *laneVector(SPShape *path, unsigned lane, bool edit);
    double displayOffset(SPShape *path, unsigned lane, unsigned index, double authored) const;
    unsigned canvas_side = 0;

    static void applyPaint(SPStyle const &style, NRStyleData &drawing);
    using Output = PowerGradientOutput;
    static SPLPEItem *flatten(SPLPEItem *item, Output output = Output::Portable);

private:
    friend class PowerGradientEditor;
    // Owned only for the duration of an unfolded drag. No XML or undo
    // transaction until release, including when a vector needs to fork.
    struct Preview {
        SPShape *owner;
        StripCurve::Profile keys;
        unsigned lane = 5, stop = 0;
        double offset = 0;
        bool padded = false;
    };
    std::weak_ptr<Preview> preview;
    static bool drawUnfolded(SPShape *, cairo_t *, double width, double height);
    int selected_station = -1;
    std::shared_ptr<PowerGradientGeometry> beginEditing();
    std::weak_ptr<PowerGradientGeometry> geometry;
    void initialize(SPShape *path);
    // Process-local display state, deliberately outside the SVG parameters.
    static bool high_quality;
    static sigc::signal<void> quality_changed;
    auto_connection quality_connection;
    void watchDisplayScale();
    auto_connection scale_idle;
    std::vector<auto_connection> scale_connections;
    EnumParam<unsigned> mapping;
    BoolParam reverse;
    BoolParam use_center, smooth;
    EnumParam<unsigned> edge_source;
    PowerGradientRef center, right, inner_left, inner_right, primary_ref;
    // The global Set Custom Defaults command must never capture a
    // document's identity, preset membership or local station data.
    struct DocumentParam final : HiddenParam {
        using HiddenParam::HiddenParam;
        void param_update_default(char const *) override {}
    };
    DocumentParam positions, interpolation, splits, preset, preset_name;
    mutable std::map<std::string, std::string> failures;
    bool overlay = false;
    friend class StripHandle;
    void addKnotHolderEntities(KnotHolder *, SPItem *) override;
    void addCanvasIndicators(SPLPEItem const *, std::vector<Geom::PathVector> &) override;
public:
    using Station = StripCurve::Station;
    using Profile = StripCurve::Profile;
    Profile profile() const;
    bool smoothPositions() const { return interpolation.get_value() == "smooth"; }
    StripCurve positionCurve(bool closed) const;
    std::set<double> subdivisions() const;
    void setProfile(Profile const &, std::set<double> const &subdivisions = {});
    void setting(char const *key, std::string const &value);
    static Gtk::Widget *studio(std::function<SPDesktop *()> owner);
    static std::string command(Selection *, std::string const &);
    std::string diagnostic(SPShape *);
    std::string scope(SPShape *);
};

} // namespace LivePathEffect
} // namespace Inkscape
