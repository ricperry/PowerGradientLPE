// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <memory>
#include "live_effects/effect.h"
#include "live_effects/parameter/bool.h"
#include "live_effects/parameter/enum.h"
#include "object/sp-paint-server-reference.h"

class SPStyle;
class SPPath;
class SPLinearGradient;

namespace Inkscape {
struct NRStyleData;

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
    static void applyPaint(SPStyle const &style, NRStyleData &drawing);
    using Output = PowerGradientOutput;
    static SPLPEItem *flatten(SPLPEItem *item, Output output = Output::Portable);

private:
    friend class PowerGradientEditor;
    std::shared_ptr<PowerGradientGeometry> beginEditing();
    std::weak_ptr<PowerGradientGeometry> geometry;
    void initialize(SPPath *path);
    EnumParam<unsigned> mapping;
    BoolParam reverse;
    BoolParam use_center, smooth;
    EnumParam<unsigned> edge_source;
    PowerGradientRef center, right;
};

} // namespace LivePathEffect
} // namespace Inkscape
