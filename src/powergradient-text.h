// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef INKSCAPE_LIVE_EFFECTS_POWERGRADIENT_TEXT_H
#define INKSCAPE_LIVE_EFFECTS_POWERGRADIENT_TEXT_H

#include <map>
#include <set>
#include <vector>

class SPItem;
class SPPath;
namespace Inkscape::XML { class Node; }

namespace Inkscape::LivePathEffect {

// Keep generated strokes out of the normal LPE flattening pass, even when
// the selection contains an entire group or the outline precedes the text.
class TextStrokeTransfers {
public:
    explicit TextStrokeTransfers(std::vector<SPItem *> const &items);
    bool contains(SPItem *item) const { return outlines.count(item); }
    void transfer(SPItem *source, XML::Node *result, std::vector<SPItem *> &selected) const;

private:
    std::map<SPItem *, SPPath *> sources;
    std::set<SPItem *> outlines;
};

} // namespace Inkscape::LivePathEffect
#endif
