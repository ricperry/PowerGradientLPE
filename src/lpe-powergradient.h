// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "live_effects/effect.h"
#include "live_effects/parameter/bool.h"
#include "live_effects/parameter/enum.h"
#include "live_effects/parameter/message.h"

class SPStyle;

namespace Inkscape {
struct NRStyleData;

namespace LivePathEffect {

class LPEPowerGradient final : public Effect {
public:
    explicit LPEPowerGradient(LivePathEffectObject *object);

    // Paint only. Keep the incoming curve (including a PowerStroke outline) intact.
    void doEffect(SPCurve *) override {}
    void doOnRemove(SPLPEItem const *) override;
    static void applyPaint(SPStyle const &style, NRStyleData &drawing);
    static SPLPEItem *flatten(SPLPEItem *item);

private:
    EnumParam<unsigned> mapping;
    BoolParam reverse;
    MessageParam instructions;
};

} // namespace LivePathEffect
} // namespace Inkscape
